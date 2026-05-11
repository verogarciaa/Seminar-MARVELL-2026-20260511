// =============================================================================
// Example 11 - AT Full 4-Phase Handshake
//
// Covers: complete BEGIN_REQ/END_REQ/BEGIN_RESP/END_RESP state machine,
//         pipelined initiator (exclusion rule), PEQ in target,
//         SimpleMemoryManager, phase tracing.
//
// Full 4-phase flow:
//
//   Initiator                        Target (PEQ)
//   ---------                        ------------
//   nb_transport_fw(BEGIN_REQ) ----> enqueue at +0
//   <-- TLM_ACCEPTED
//                                    peq_cb(BEGIN_REQ) at +ADDR_PHASE:
//   <-- nb_transport_bw(END_REQ)       send END_REQ bw
//                                      schedule BEGIN_RESP at +DATA_PHASE
//   [initiator can send next req]
//                                    peq_cb(BEGIN_RESP) at +DATA_PHASE:
//                                      execute access
//   <-- nb_transport_bw(BEGIN_RESP)    send BEGIN_RESP bw
//   nb_transport_fw(END_RESP) ----->  (from kernel thread, NOT from bw cb)
//   <-- TLM_COMPLETED
//
// Exclusion rule: initiator waits for END_REQ before sending next BEGIN_REQ.
// END_RESP is sent from a dedicated SC_THREAD to avoid re-entrant calls.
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
#include <map>

using namespace sc_core;

static const sc_time ADDR_PHASE(5,  SC_NS);
static const sc_time DATA_PHASE(15, SC_NS);
static const int     N_TRANS = 4;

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
// SimpleMemoryManager (same as ex10)
// =============================================================================
class SimpleMemoryManager : public tlm::tlm_mm_interface {
public:
    tlm::tlm_generic_payload* allocate() {
        tlm::tlm_generic_payload* p;
        if (pool.empty()) {
            p = new tlm::tlm_generic_payload(this);
        } else {
            p = pool.back();
            pool.pop_back();
        }
        return p;
    }
    void free(tlm::tlm_generic_payload* p) override {
        p->reset();
        pool.push_back(p);
    }
private:
    std::vector<tlm::tlm_generic_payload*> pool;
};

// =============================================================================
// Full 4-Phase AT Target with PEQ
// =============================================================================
SC_MODULE(FullAtTarget) {
    tlm_utils::simple_target_socket<FullAtTarget> tsock;
    tlm_utils::peq_with_cb_and_phase<FullAtTarget> peq;

    static const unsigned MEM_SIZE = 512;
    uint8_t mem[MEM_SIZE];

    SC_CTOR(FullAtTarget)
        : tsock("tsock"), peq(this, &FullAtTarget::peq_cb) {
        tsock.register_nb_transport_fw(this, &FullAtTarget::nb_transport_fw);
        memset(mem, 0, MEM_SIZE);
    }

    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase,
                                       sc_time& delay) {
        std::cout << "[Target] nb_transport_fw  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";

        if (phase == tlm::BEGIN_REQ) {
            trans.acquire();
            peq.notify(trans, phase, delay + ADDR_PHASE);
            return tlm::TLM_ACCEPTED;
        }

        if (phase == tlm::END_RESP) {
            // Initiator acknowledges response - release GP
            trans.release();
            return tlm::TLM_COMPLETED;
        }

        return tlm::TLM_ACCEPTED;
    }

    void peq_cb(tlm::tlm_generic_payload& trans, const tlm::tlm_phase& phase) {
        std::cout << "[Target] peq_cb  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";

        if (phase == tlm::BEGIN_REQ) {
            // Address phase done -> send END_REQ backward
            tlm::tlm_phase bw = tlm::END_REQ;
            sc_time        d  = SC_ZERO_TIME;
            tsock->nb_transport_bw(trans, bw, d);
            // Schedule data phase
            peq.notify(trans, tlm::BEGIN_RESP, DATA_PHASE);

        } else if (phase == tlm::BEGIN_RESP) {
            // Data phase: execute access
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

            // Send BEGIN_RESP backward
            tlm::tlm_phase bw = tlm::BEGIN_RESP;
            sc_time        d  = SC_ZERO_TIME;
            tlm::tlm_sync_enum s = tsock->nb_transport_bw(trans, bw, d);
            if (s == tlm::TLM_COMPLETED) {
                // Initiator sent END_RESP inline - we already released in fw
                // Nothing to do here
            }
            // else: initiator will send END_RESP via nb_transport_fw later
        }
    }
};

// =============================================================================
// Full 4-Phase AT Initiator
//
// Key design points:
//  1. END_RESP is sent from a dedicated SC_THREAD (end_resp_thread), NOT from
//     inside nb_transport_bw. This avoids the illegal re-entrant call on the
//     same socket.
//  2. Exclusion rule: wait for END_REQ before sending next BEGIN_REQ.
//  3. GP lifetime: allocated from SimpleMemoryManager, released after
//     BEGIN_RESP is processed.
// =============================================================================
SC_MODULE(FullAtInitiator) {
    tlm_utils::simple_initiator_socket<FullAtInitiator> isock;

    SimpleMemoryManager mm;

    // Per-transaction state
    sc_event end_req_event [N_TRANS];
    sc_event begin_resp_event[N_TRANS];
    // Queue of (trans*, delay) pairs pending END_RESP dispatch
    sc_event                                          end_resp_trigger;
    std::vector<std::pair<tlm::tlm_generic_payload*,
                          sc_time>>                   end_resp_queue;

    tlm::tlm_generic_payload* trans_ptr[N_TRANS];

    SC_CTOR(FullAtInitiator) : isock("isock") {
        for (int i = 0; i < N_TRANS; ++i) trans_ptr[i] = nullptr;
        isock.register_nb_transport_bw(this, &FullAtInitiator::nb_transport_bw);
        SC_THREAD(run);
        SC_THREAD(end_resp_thread);
    }

    int find_idx(tlm::tlm_generic_payload* p) {
        for (int i = 0; i < N_TRANS; ++i)
            if (trans_ptr[i] == p) return i;
        return -1;
    }

    // Backward path - must NOT call nb_transport_fw from here (re-entrant)
    tlm::tlm_sync_enum nb_transport_bw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase,
                                       sc_time& delay) {
        int idx = find_idx(&trans);
        std::cout << "[Initiator] nb_transport_bw  txn=" << idx
                  << "  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";

        if (phase == tlm::END_REQ) {
            if (idx >= 0) end_req_event[idx].notify(delay);
            return tlm::TLM_ACCEPTED;
        }

        if (phase == tlm::BEGIN_RESP) {
            // Queue END_RESP to be sent by end_resp_thread (not from here)
            end_resp_queue.push_back({&trans, delay});
            end_resp_trigger.notify(SC_ZERO_TIME);
            if (idx >= 0) begin_resp_event[idx].notify(delay);
            return tlm::TLM_ACCEPTED;  // we will send END_RESP separately
        }

        return tlm::TLM_ACCEPTED;
    }

    // Dedicated thread to send END_RESP - avoids re-entrant socket call
    void end_resp_thread() {
        while (true) {
            wait(end_resp_trigger);
            while (!end_resp_queue.empty()) {
                auto [trans, delay] = end_resp_queue.front();
                end_resp_queue.erase(end_resp_queue.begin());
                wait(delay);  // honour the annotated delay
                tlm::tlm_phase fw = tlm::END_RESP;
                sc_time        d  = SC_ZERO_TIME;
                std::cout << "[Initiator] sending END_RESP"
                          << "  @" << sc_time_stamp() << "\n";
                isock->nb_transport_fw(*trans, fw, d);
            }
        }
    }

    void send_begin_req(int idx, tlm::tlm_command cmd,
                        uint64_t addr, uint32_t* data_buf) {
        tlm::tlm_generic_payload* trans = mm.allocate();
        trans->acquire();
        trans->set_command(cmd);
        trans->set_address(addr);
        trans->set_data_ptr(reinterpret_cast<unsigned char*>(data_buf));
        trans->set_data_length(4);
        trans->set_streaming_width(4);
        trans->set_byte_enable_ptr(nullptr);
        trans->set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        trans_ptr[idx] = trans;

        tlm::tlm_phase phase = tlm::BEGIN_REQ;
        sc_time        delay = SC_ZERO_TIME;

        std::cout << "[Initiator] BEGIN_REQ  txn=" << idx
                  << "  addr=0x" << std::hex << addr << std::dec
                  << "  @" << sc_time_stamp() << "\n";

        tlm::tlm_sync_enum s = isock->nb_transport_fw(*trans, phase, delay);
        if (s == tlm::TLM_UPDATED && phase == tlm::END_RESP) {
            // Shortcut (not expected from this target)
            begin_resp_event[idx].notify(delay);
        }
    }

    void run() {
        std::cout << "=== Example 11: AT Full 4-Phase Handshake ===\n";
        std::cout << "  Addr phase  : " << ADDR_PHASE << "\n";
        std::cout << "  Data phase  : " << DATA_PHASE << "\n";
        std::cout << "  Transactions: " << N_TRANS    << "\n\n";

        uint32_t wdata[N_TRANS];
        uint32_t rdata[N_TRANS] = {};

        // --- Write phase (pipelined with exclusion rule) ---
        std::cout << "--- Write phase ---\n";
        for (int i = 0; i < N_TRANS; ++i) {
            wdata[i] = 0xB0000000 + i;
            // Exclusion rule: wait for previous END_REQ before next BEGIN_REQ
            if (i > 0) {
                wait(end_req_event[i-1]);
                std::cout << "[Initiator] END_REQ txn=" << i-1
                          << "  @" << sc_time_stamp() << "\n";
            }
            send_begin_req(i, tlm::TLM_WRITE_COMMAND, (uint64_t)i * 4, &wdata[i]);
        }
        // Wait for all write responses
        for (int i = 0; i < N_TRANS; ++i) {
            wait(begin_resp_event[i]);
            std::cout << "[Initiator] BEGIN_RESP txn=" << i
                      << "  @" << sc_time_stamp() << "\n";
            trans_ptr[i]->release();
            trans_ptr[i] = nullptr;
        }

        // --- Read phase (pipelined with exclusion rule) ---
        std::cout << "\n--- Read phase ---\n";
        for (int i = 0; i < N_TRANS; ++i) {
            if (i > 0) {
                wait(end_req_event[i-1]);
                std::cout << "[Initiator] END_REQ txn=" << i-1
                          << "  @" << sc_time_stamp() << "\n";
            }
            send_begin_req(i, tlm::TLM_READ_COMMAND, (uint64_t)i * 4, &rdata[i]);
        }
        for (int i = 0; i < N_TRANS; ++i) {
            wait(begin_resp_event[i]);
            std::cout << "[Initiator] BEGIN_RESP txn=" << i
                      << "  @" << sc_time_stamp() << "\n";
            trans_ptr[i]->release();
            trans_ptr[i] = nullptr;
        }

        // --- Verify ---
        std::cout << "\n--- Verification ---\n";
        bool all_ok = true;
        for (int i = 0; i < N_TRANS; ++i) {
            bool ok = (rdata[i] == wdata[i]);
            if (!ok) all_ok = false;
            std::cout << "  txn=" << i
                      << "  wrote=0x" << std::hex << wdata[i]
                      << "  read=0x"  << rdata[i] << std::dec
                      << (ok ? "  OK" : "  FAIL") << "\n";
        }
        std::cout << "\nResult: " << (all_ok ? "PASS" : "FAIL") << "\n";
        std::cout << "Final sim_time: " << sc_time_stamp() << "\n";
        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    FullAtInitiator init("init");
    FullAtTarget    tgt("tgt");
    init.isock.bind(tgt.tsock);
    sc_start();
    return 0;
}
