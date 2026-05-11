// =============================================================================
// Example 10 - Payload Event Queues (PEQ)
//
// Covers: peq_with_cb_and_phase, scheduling future phase transitions,
//         multiple in-flight transactions, pipeline modeling,
//         SimpleMemoryManager for heap-allocated GPs.
//
// Pipeline model (full 4-phase AT):
//
//   Initiator                        Target (PEQ)
//   ---------                        ------------
//   nb_transport_fw(BEGIN_REQ) ----> enqueue in PEQ at +ACCEPT_LATENCY
//   <-- TLM_ACCEPTED                 ...kernel advances time...
//                                    peq_cb(BEGIN_REQ):
//   <-- nb_transport_bw(END_REQ)       send END_REQ backward
//                                      schedule BEGIN_RESP at +PROCESS_LATENCY
//                                    peq_cb(BEGIN_RESP):
//                                      execute access
//   <-- nb_transport_bw(BEGIN_RESP)    send BEGIN_RESP backward
//   nb_transport_fw(END_RESP) ----->
//
// Multiple transactions can be in-flight simultaneously (pipelined).
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/peq_with_cb_and_phase.h>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <vector>

using namespace sc_core;

static const sc_time ACCEPT_LATENCY (5,  SC_NS);
static const sc_time PROCESS_LATENCY(20, SC_NS);
static const int     N_TRANS = 6;

static const char* phase_name(tlm::tlm_phase p) {
    switch (p) {
        case tlm::BEGIN_REQ:  return "BEGIN_REQ";
        case tlm::END_REQ:    return "END_REQ";
        case tlm::BEGIN_RESP: return "BEGIN_RESP";
        case tlm::END_RESP:   return "END_RESP";
        default:              return "UNKNOWN";
    }
}

// =============================================================================
// SimpleMemoryManager
// Required whenever acquire()/release() are used on heap-allocated GPs.
// Maintains a free-list; release() returns the GP to the pool instead of
// calling delete, so the same object can be reused.
// =============================================================================
class SimpleMemoryManager : public tlm::tlm_mm_interface {
public:
    tlm::tlm_generic_payload* allocate() {
        tlm::tlm_generic_payload* p;
        if (free_list.empty()) {
            p = new tlm::tlm_generic_payload(this);
        } else {
            p = free_list.back();
            free_list.pop_back();
        }
        return p;
    }

    // Called by release() when ref-count reaches zero
    void free(tlm::tlm_generic_payload* p) override {
        p->reset();
        free_list.push_back(p);
    }

private:
    std::vector<tlm::tlm_generic_payload*> free_list;
};

// =============================================================================
// Pipelined AT Target using PEQ
// =============================================================================
SC_MODULE(PeqTarget) {
    tlm_utils::simple_target_socket<PeqTarget> tsock;
    tlm_utils::peq_with_cb_and_phase<PeqTarget> peq;

    static const unsigned MEM_SIZE = 256;
    uint8_t mem[MEM_SIZE];

    SC_CTOR(PeqTarget)
        : tsock("tsock"), peq(this, &PeqTarget::peq_cb) {
        tsock.register_nb_transport_fw(this, &PeqTarget::nb_transport_fw);
        memset(mem, 0, MEM_SIZE);
    }

    // Must return immediately - just enqueue in PEQ
    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase,
                                       sc_time& delay) {
        std::cout << "[Target] nb_transport_fw  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";

        // acquire() keeps the GP alive while it is in the PEQ
        // (requires a memory manager - set via SimpleMemoryManager above)
        trans.acquire();
        peq.notify(trans, phase, delay + ACCEPT_LATENCY);
        return tlm::TLM_ACCEPTED;
    }

    void peq_cb(tlm::tlm_generic_payload& trans, const tlm::tlm_phase& phase) {
        std::cout << "[Target] peq_cb  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";

        if (phase == tlm::BEGIN_REQ) {
            // Stage 1: accept done -> send END_REQ backward
            tlm::tlm_phase bw = tlm::END_REQ;
            sc_time        d  = SC_ZERO_TIME;
            tsock->nb_transport_bw(trans, bw, d);
            // Schedule data processing
            peq.notify(trans, tlm::BEGIN_RESP, PROCESS_LATENCY);

        } else if (phase == tlm::BEGIN_RESP) {
            // Stage 2: execute access, send BEGIN_RESP backward
            uint64_t     addr = trans.get_address();
            unsigned int len  = trans.get_data_length();
            if (addr + len <= MEM_SIZE) {
                if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
                    memcpy(mem + addr, trans.get_data_ptr(), len);
                else
                    memcpy(trans.get_data_ptr(), mem + addr, len);
                trans.set_response_status(tlm::TLM_OK_RESPONSE);
            } else {
                trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            }

            tlm::tlm_phase bw = tlm::BEGIN_RESP;
            sc_time        d  = SC_ZERO_TIME;
            tlm::tlm_sync_enum s = tsock->nb_transport_bw(trans, bw, d);
            if (s == tlm::TLM_COMPLETED) {
                trans.release();  // initiator sent END_RESP inline
            }
            // else: initiator will send END_RESP later -> release in END_RESP

        } else if (phase == tlm::END_RESP) {
            // Initiator acknowledged response
            trans.release();
        }
    }
};

// =============================================================================
// Pipelined AT Initiator
// Sends all N_TRANS requests back-to-back, then waits for all responses.
// Uses a per-transaction sc_event array to track completions.
// =============================================================================
SC_MODULE(PeqInitiator) {
    tlm_utils::simple_initiator_socket<PeqInitiator> isock;

    SimpleMemoryManager mm;

    // Per-transaction tracking
    // Use a counter + single event: avoids missed-event race when all
    // responses arrive at the same simulation time.
    sc_event                  any_resp_event;
    int                       completed;
    tlm::tlm_generic_payload* trans_ptr[N_TRANS];

    SC_CTOR(PeqInitiator) : isock("isock"), completed(0) {
        for (int i = 0; i < N_TRANS; ++i) trans_ptr[i] = nullptr;
        isock.register_nb_transport_bw(this, &PeqInitiator::nb_transport_bw);
        SC_THREAD(run);
    }

    // Find transaction index by pointer
    int find_idx(tlm::tlm_generic_payload* p) {
        for (int i = 0; i < N_TRANS; ++i)
            if (trans_ptr[i] == p) return i;
        return -1;
    }

    // Backward path: called by target for END_REQ and BEGIN_RESP
    tlm::tlm_sync_enum nb_transport_bw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase,
                                       sc_time& delay) {
        int idx = find_idx(&trans);
        std::cout << "[Initiator] nb_transport_bw  txn=" << idx
                  << "  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";

        if (phase == tlm::END_REQ) {
            // Request accepted by target - pipeline: can send next request now
            return tlm::TLM_ACCEPTED;
        }

        if (phase == tlm::BEGIN_RESP) {
            // Response ready - send END_RESP on forward path
            // NOTE: this is called from the kernel scheduler (not from within
            // nb_transport_fw), so calling nb_transport_fw here is legal.
            tlm::tlm_phase fw = tlm::END_RESP;
            sc_time        d  = SC_ZERO_TIME;
            isock->nb_transport_fw(trans, fw, d);

            // Signal the waiting run() thread
            ++completed;
            any_resp_event.notify();
            return tlm::TLM_COMPLETED;
        }

        return tlm::TLM_ACCEPTED;
    }

    void run() {
        std::cout << "=== Example 10: Payload Event Queues ===\n";
        std::cout << "  Accept latency : " << ACCEPT_LATENCY  << "\n";
        std::cout << "  Process latency: " << PROCESS_LATENCY << "\n";
        std::cout << "  Transactions   : " << N_TRANS << "\n\n";

        uint32_t wdata[N_TRANS];

        // --- Send all requests back-to-back (pipelined) ---
        std::cout << "--- Sending all " << N_TRANS << " requests ---\n";
        for (int i = 0; i < N_TRANS; ++i) {
            wdata[i] = 0xA0000000 + i;

            // Allocate GP from memory manager - acquire() is now safe
            tlm::tlm_generic_payload* trans = mm.allocate();
            trans->acquire();
            trans->set_command(tlm::TLM_WRITE_COMMAND);
            trans->set_address((uint64_t)i * 4);
            trans->set_data_ptr(reinterpret_cast<unsigned char*>(&wdata[i]));
            trans->set_data_length(4);
            trans->set_streaming_width(4);
            trans->set_byte_enable_ptr(nullptr);
            trans->set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

            trans_ptr[i] = trans;

            tlm::tlm_phase phase = tlm::BEGIN_REQ;
            sc_time        delay = SC_ZERO_TIME;

            std::cout << "[Initiator] BEGIN_REQ txn=" << i
                      << "  @" << sc_time_stamp() << "\n";

            tlm::tlm_sync_enum s = isock->nb_transport_fw(*trans, phase, delay);

            if (s == tlm::TLM_UPDATED && phase == tlm::END_RESP) {
                // Shortcut - not expected here but handle it
                wait(delay);
                ++completed;
                any_resp_event.notify();
            }
            // TLM_ACCEPTED: backward path will deliver END_REQ / BEGIN_RESP
            // Do NOT wait here - that is the whole point of pipelining
        }

        // --- Wait for all responses ---
        std::cout << "\n--- Waiting for all " << N_TRANS << " responses ---\n";
        while (completed < N_TRANS) {
            wait(any_resp_event);
            // Drain all completions that arrived in this delta
            while (completed > 0) {
                // Find a completed (released) slot - trans_ptr still set
                // We track completion by checking which trans_ptrs are done
                // via the completed counter; print progress
                std::cout << "[Initiator] completed=" << completed
                          << "  @" << sc_time_stamp() << "\n";
                break; // one notification may cover multiple completions
            }
        }
        // Release all GPs
        for (int i = 0; i < N_TRANS; ++i) {
            if (trans_ptr[i]) { trans_ptr[i]->release(); trans_ptr[i] = nullptr; }
        }

        std::cout << "\nAll " << N_TRANS << " transactions complete"
                  << "  @" << sc_time_stamp() << "\n";
        std::cout << "Pipeline fills after first txn: subsequent completions"
                     " arrive every " << ACCEPT_LATENCY << "\n";
        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    PeqInitiator init("init");
    PeqTarget    tgt("tgt");
    init.isock.bind(tgt.tsock);
    sc_start();
    return 0;
}
