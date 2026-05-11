// =============================================================================
// Example 15 - Complete AT System: CPU + Bus + RAM + UART
//
// Covers: full AT system with PEQ in every target, pipelined bus,
//         SimpleMemoryManager, correct END_RESP dispatch from a dedicated
//         thread (no re-entrant socket calls), address decoding in the bus.
//
// Topology:
//   AtCpu.isock --> AtBus.tsock
//                  AtBus.isock0 --> AtRam.tsock
//                  AtBus.isock1 --> AtUart.tsock
//
// Address map:
//   0x0000_0000 .. 0x0000_FFFF  RAM  (64 KB)
//   0x4000_0000 .. 0x4000_000F  UART (16 B)
//
// AT flow per transaction (full 4-phase):
//   CPU  --BEGIN_REQ-->  Bus  --BEGIN_REQ-->  Target
//   CPU  <--END_REQ---   Bus  <--END_REQ---   Target  (via PEQ after ADDR_PHASE)
//   CPU  <--BEGIN_RESP-  Bus  <--BEGIN_RESP-  Target  (via PEQ after DATA_PHASE)
//   CPU  --END_RESP-->   Bus  --END_RESP-->   Target  (from end_resp_thread)
//
// Comparison with Ex.14 (LT):
//   LT: single annotated delay per txn, b_transport, no pipeline
//   AT: separate addr/data phases, nb_transport, pipeline-accurate timing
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
#include <string>

using namespace sc_core;

// Address map
static const uint64_t RAM_BASE  = 0x00000000ULL;
static const uint64_t RAM_SIZE  = 0x00010000ULL;
static const uint64_t UART_BASE = 0x40000000ULL;
static const uint64_t UART_SIZE = 0x00000010ULL;
static const uint64_t UART_TX   = 0x00;
static const uint64_t UART_STAT = 0x08;

// Bus pipeline timing
static const sc_time ADDR_PHASE(5,  SC_NS);
static const sc_time DATA_PHASE(10, SC_NS);

static const int N_TRANS_TEST = 8;

[[maybe_unused]] static const char* phase_name(tlm::tlm_phase p) {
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
// Required for acquire()/release() on heap-allocated GPs.
// =============================================================================
class SimpleMemoryManager : public tlm::tlm_mm_interface {
public:
    tlm::tlm_generic_payload* allocate() {
        tlm::tlm_generic_payload* p;
        if (pool.empty())
            p = new tlm::tlm_generic_payload(this);
        else { p = pool.back(); pool.pop_back(); }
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
// AT RAM target
// =============================================================================
SC_MODULE(AtRam) {
    tlm_utils::simple_target_socket<AtRam> tsock;
    tlm_utils::peq_with_cb_and_phase<AtRam> peq;
    std::vector<uint8_t> mem;

    SC_CTOR(AtRam)
        : tsock("tsock"), peq(this, &AtRam::peq_cb), mem(RAM_SIZE, 0) {
        tsock.register_nb_transport_fw(this, &AtRam::nb_transport_fw);
    }

    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase, sc_time& delay) {
        if (phase == tlm::BEGIN_REQ) {
            trans.acquire();
            peq.notify(trans, phase, delay + ADDR_PHASE);
            return tlm::TLM_ACCEPTED;
        }
        if (phase == tlm::END_RESP) {
            trans.release();
            return tlm::TLM_COMPLETED;
        }
        return tlm::TLM_ACCEPTED;
    }

    void peq_cb(tlm::tlm_generic_payload& trans, const tlm::tlm_phase& phase) {
        if (phase == tlm::BEGIN_REQ) {
            tlm::tlm_phase bw = tlm::END_REQ;
            sc_time d = SC_ZERO_TIME;
            tsock->nb_transport_bw(trans, bw, d);
            peq.notify(trans, tlm::BEGIN_RESP, DATA_PHASE);

        } else if (phase == tlm::BEGIN_RESP) {
            uint64_t addr = trans.get_address();
            unsigned int len = trans.get_data_length();
            if (addr + len <= RAM_SIZE) {
                if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
                    memcpy(mem.data() + addr, trans.get_data_ptr(), len);
                else
                    memcpy(trans.get_data_ptr(), mem.data() + addr, len);
                trans.set_response_status(tlm::TLM_OK_RESPONSE);
            } else {
                trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            }
            tlm::tlm_phase bw = tlm::BEGIN_RESP;
            sc_time d = SC_ZERO_TIME;
            tsock->nb_transport_bw(trans, bw, d);
            // END_RESP arrives via nb_transport_fw -> release there
        }
    }
};

// =============================================================================
// AT UART target
// =============================================================================
SC_MODULE(AtUart) {
    tlm_utils::simple_target_socket<AtUart> tsock;
    tlm_utils::peq_with_cb_and_phase<AtUart> peq;
    std::string tx_log;

    SC_CTOR(AtUart)
        : tsock("tsock"), peq(this, &AtUart::peq_cb) {
        tsock.register_nb_transport_fw(this, &AtUart::nb_transport_fw);
    }

    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase, sc_time& delay) {
        if (phase == tlm::BEGIN_REQ) {
            trans.acquire();
            peq.notify(trans, phase, delay + ADDR_PHASE);
            return tlm::TLM_ACCEPTED;
        }
        if (phase == tlm::END_RESP) {
            trans.release();
            return tlm::TLM_COMPLETED;
        }
        return tlm::TLM_ACCEPTED;
    }

    void peq_cb(tlm::tlm_generic_payload& trans, const tlm::tlm_phase& phase) {
        if (phase == tlm::BEGIN_REQ) {
            tlm::tlm_phase bw = tlm::END_REQ;
            sc_time d = SC_ZERO_TIME;
            tsock->nb_transport_bw(trans, bw, d);
            peq.notify(trans, tlm::BEGIN_RESP, DATA_PHASE);

        } else if (phase == tlm::BEGIN_RESP) {
            uint64_t addr = trans.get_address();
            unsigned char* ptr = trans.get_data_ptr();
            if (trans.get_command() == tlm::TLM_WRITE_COMMAND && addr == UART_TX) {
                char ch = (char)ptr[0];
                tx_log += ch;
                std::cout << "[AtUART] TX: '" << ch << "'"
                          << "  @" << sc_time_stamp() << "\n";
            } else if (trans.get_command() == tlm::TLM_READ_COMMAND
                       && addr == UART_STAT) {
                ptr[0] = 1;
            }
            trans.set_response_status(tlm::TLM_OK_RESPONSE);
            tlm::tlm_phase bw = tlm::BEGIN_RESP;
            sc_time d = SC_ZERO_TIME;
            tsock->nb_transport_bw(trans, bw, d);
        }
    }

    const std::string& get_tx_log() const { return tx_log; }
};

// =============================================================================
// AT Bus
//
// Two named initiator sockets (isock0 -> RAM, isock1 -> UART).
// One tagged target socket (upstream from CPU, tag=0).
// Two tagged initiator sockets (downstream, tag=target index).
//
// Forward path (BEGIN_REQ): decode addr, subtract base, forward downstream.
// Backward path (END_REQ/BEGIN_RESP): restore addr, forward upstream.
// Forward path (END_RESP): restore local addr, forward downstream.
// =============================================================================
SC_MODULE(AtBus) {
    tlm_utils::simple_target_socket_tagged<AtBus>    tsock;
    tlm_utils::simple_initiator_socket_tagged<AtBus> isock0;
    tlm_utils::simple_initiator_socket_tagged<AtBus> isock1;

    struct Range { uint64_t base, size; };
    Range ranges[2] = {
        { RAM_BASE,  RAM_SIZE  },   // idx 0 -> isock0 -> RAM
        { UART_BASE, UART_SIZE },   // idx 1 -> isock1 -> UART
    };

    // GP* -> {original_addr, target_idx}
    std::map<tlm::tlm_generic_payload*, std::pair<uint64_t,int>> pending;

    SC_CTOR(AtBus)
        : tsock("tsock"), isock0("isock0"), isock1("isock1") {
        tsock .register_nb_transport_fw(this, &AtBus::nb_transport_fw,  0);
        isock0.register_nb_transport_bw(this, &AtBus::nb_transport_bw,  0);
        isock1.register_nb_transport_bw(this, &AtBus::nb_transport_bw,  1);
    }

    int decode(uint64_t addr) {
        for (int i = 0; i < 2; ++i)
            if (addr >= ranges[i].base && addr < ranges[i].base + ranges[i].size)
                return i;
        return -1;
    }

    // Helper: forward on the correct downstream socket
    tlm::tlm_sync_enum fw_downstream(int idx,
                                     tlm::tlm_generic_payload& trans,
                                     tlm::tlm_phase& phase, sc_time& delay) {
        if (idx == 0) return isock0->nb_transport_fw(trans, phase, delay);
        else          return isock1->nb_transport_fw(trans, phase, delay);
    }

    // Forward path: CPU -> Bus -> Target
    tlm::tlm_sync_enum nb_transport_fw(int /*id*/,
                                       tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase, sc_time& delay) {
        if (phase == tlm::BEGIN_REQ) {
            uint64_t orig = trans.get_address();
            int idx = decode(orig);
            if (idx < 0) {
                trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
                phase = tlm::END_RESP;
                return tlm::TLM_UPDATED;
            }
            pending[&trans] = {orig, idx};
            trans.set_address(orig - ranges[idx].base);
            tlm::tlm_sync_enum s = fw_downstream(idx, trans, phase, delay);
            trans.set_address(orig);
            return s;
        }

        if (phase == tlm::END_RESP) {
            auto it = pending.find(&trans);
            if (it != pending.end()) {
                uint64_t orig = it->second.first;
                int      idx  = it->second.second;
                pending.erase(it);
                trans.set_address(orig - ranges[idx].base);
                tlm::tlm_sync_enum s = fw_downstream(idx, trans, phase, delay);
                trans.set_address(orig);
                return s;
            }
        }
        return tlm::TLM_ACCEPTED;
    }

    // Backward path: Target -> Bus -> CPU
    tlm::tlm_sync_enum nb_transport_bw(int /*id*/,
                                       tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase, sc_time& delay) {
        auto it = pending.find(&trans);
        if (it != pending.end())
            trans.set_address(it->second.first);
        return tsock->nb_transport_bw(trans, phase, delay);
    }
};

// =============================================================================
// AT CPU Initiator
//
// Issues transactions one at a time (sequential, waits for each response).
// END_RESP is dispatched from a dedicated SC_THREAD to avoid re-entrant calls.
// =============================================================================
SC_MODULE(AtCpu) {
    tlm_utils::simple_initiator_socket<AtCpu> isock;

    SimpleMemoryManager mm;

    sc_event resp_ready;
    sc_event end_resp_trigger;

    struct PendingEndResp {
        tlm::tlm_generic_payload* trans;
        sc_time delay;
    };
    std::vector<PendingEndResp> end_resp_queue;

    int txn_count;
    int errors;

    SC_CTOR(AtCpu) : isock("isock"), txn_count(0), errors(0) {
        isock.register_nb_transport_bw(this, &AtCpu::nb_transport_bw);
        SC_THREAD(run);
        SC_THREAD(end_resp_thread);
    }

    // Backward path - must NOT call nb_transport_fw from here (re-entrant)
    tlm::tlm_sync_enum nb_transport_bw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase, sc_time& delay) {
        if (phase == tlm::END_REQ)   return tlm::TLM_ACCEPTED;
        if (phase == tlm::BEGIN_RESP) {
            end_resp_queue.push_back({&trans, delay});
            end_resp_trigger.notify(SC_ZERO_TIME);
            resp_ready.notify(delay);
            return tlm::TLM_ACCEPTED;
        }
        return tlm::TLM_ACCEPTED;
    }

    // Dedicated thread: sends END_RESP after annotated delay
    void end_resp_thread() {
        while (true) {
            wait(end_resp_trigger);
            while (!end_resp_queue.empty()) {
                PendingEndResp pr = end_resp_queue.front();
                end_resp_queue.erase(end_resp_queue.begin());
                if (pr.delay != SC_ZERO_TIME) wait(pr.delay);
                tlm::tlm_phase fw = tlm::END_RESP;
                sc_time        d  = SC_ZERO_TIME;
                std::cout << "[CPU] END_RESP"
                          << "  @" << sc_time_stamp() << "\n";
                isock->nb_transport_fw(*pr.trans, fw, d);
            }
        }
    }

    void do_trans(tlm::tlm_command cmd, uint64_t addr,
                  unsigned char* buf, unsigned int len) {
        tlm::tlm_generic_payload* trans = mm.allocate();
        trans->acquire();
        trans->set_command(cmd);
        trans->set_address(addr);
        trans->set_data_ptr(buf);
        trans->set_data_length(len);
        trans->set_streaming_width(len);
        trans->set_byte_enable_ptr(nullptr);
        trans->set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        tlm::tlm_phase phase = tlm::BEGIN_REQ;
        sc_time        delay = SC_ZERO_TIME;

        std::cout << "[CPU] " << (cmd == tlm::TLM_WRITE_COMMAND ? "WR" : "RD")
                  << "  addr=0x" << std::hex << std::setw(8) << std::setfill('0')
                  << addr << std::dec
                  << "  @" << sc_time_stamp() << "\n";

        tlm::tlm_sync_enum s = isock->nb_transport_fw(*trans, phase, delay);

        if (s == tlm::TLM_UPDATED && phase == tlm::END_RESP) {
            wait(delay);
        } else {
            wait(resp_ready);
        }

        if (trans->is_response_error()) {
            std::cout << "[CPU] ERROR: " << trans->get_response_string()
                      << "  addr=0x" << std::hex << addr << std::dec << "\n";
            ++errors;
        }

        trans->release();
        ++txn_count;
    }

    void run() {
        std::cout << "=== Example 15: Complete AT System ===\n";
        std::cout << "  Addr phase    : " << ADDR_PHASE << "\n";
        std::cout << "  Data phase    : " << DATA_PHASE << "\n";
        std::cout << "  Per-txn time  : " << (ADDR_PHASE + DATA_PHASE) << "\n\n";

        sc_time t0 = sc_time_stamp();

        // --- 1. UART TX ---
        std::cout << "--- 1. UART TX ---\n";
        const char* msg = "Hello AT!\n";
        for (int i = 0; msg[i]; ++i) {
            uint8_t ch = (uint8_t)msg[i];
            do_trans(tlm::TLM_WRITE_COMMAND, UART_BASE + UART_TX, &ch, 1);
        }

        // --- 2. RAM write ---
        std::cout << "\n--- 2. RAM write (" << N_TRANS_TEST << " words) ---\n";
        for (int i = 0; i < N_TRANS_TEST; ++i) {
            uint32_t d = 0xC0000000 + i;
            do_trans(tlm::TLM_WRITE_COMMAND, RAM_BASE + (uint64_t)i * 4,
                     reinterpret_cast<unsigned char*>(&d), 4);
        }

        // --- 3. RAM read and verify ---
        std::cout << "\n--- 3. RAM verify ---\n";
        bool all_ok = true;
        for (int i = 0; i < N_TRANS_TEST; ++i) {
            uint32_t result = 0;
            do_trans(tlm::TLM_READ_COMMAND, RAM_BASE + (uint64_t)i * 4,
                     reinterpret_cast<unsigned char*>(&result), 4);
            bool ok = (result == (uint32_t)(0xC0000000 + i));
            if (!ok) {
                all_ok = false;
                std::cout << "  FAIL i=" << i
                          << "  got=0x" << std::hex << result << std::dec << "\n";
            }
        }
        std::cout << "  RAM verify: " << (all_ok ? "PASS" : "FAIL") << "\n";

        sc_time t1 = sc_time_stamp();

        std::cout << "\n--- Performance Summary ---\n";
        std::cout << "  Total transactions: " << txn_count << "\n";
        std::cout << "  Total sim time    : " << t1 << "\n";
        std::cout << "  Time per txn      : " << (t1 - t0) / txn_count << "\n";
        std::cout << "  Expected per txn  : " << (ADDR_PHASE + DATA_PHASE) << "\n";

        std::cout << "\n--- LT (Ex.14) vs AT (Ex.15) ---\n";
        std::cout << "  LT: b_transport + annotated delay, no pipeline\n";
        std::cout << "  AT: nb_transport, separate addr/data phases\n";
        std::cout << "  AT models bus pipeline and contention accurately\n";
        std::cout << "  AT sim time per txn = ADDR_PHASE + DATA_PHASE = "
                  << (ADDR_PHASE + DATA_PHASE) << "\n";

        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    AtCpu  cpu ("cpu");
    AtBus  bus ("bus");
    AtRam  ram ("ram");
    AtUart uart("uart");

    cpu.isock .bind(bus.tsock);
    bus.isock0.bind(ram.tsock);
    bus.isock1.bind(uart.tsock);

    sc_start();
    return 0;
}
