// =============================================================================
// Example 14 - Complete LT System: CPU + Bus + RAM + UART
// Covers: full LT system integration, address decoding, DMI for RAM,
//         temporal decoupling, UART peripheral with internal state
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/tlm_quantumkeeper.h>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <vector>
#include <queue>
#include <string>

using namespace sc_core;

// Address map
static const uint64_t RAM_BASE   = 0x0000'0000ULL;
static const uint64_t RAM_SIZE   = 0x0001'0000ULL;  // 64 KB
static const uint64_t UART_BASE  = 0x4000'0000ULL;
static const uint64_t UART_SIZE  = 0x0000'0010ULL;

// UART register offsets
static const uint64_t UART_TX   = 0x00;
static const uint64_t UART_RX   = 0x04;
static const uint64_t UART_STAT = 0x08;  // bit0=RX_NONEMPTY

static const sc_time QUANTUM(500, SC_NS);
static const int     N_TARG = 2;

// =============================================================================
// LT RAM with DMI support
// =============================================================================
SC_MODULE(LtRam) {
    tlm_utils::simple_target_socket<LtRam> tsock;
    std::vector<uint8_t> mem;

    SC_CTOR(LtRam) : tsock("tsock"), mem(RAM_SIZE, 0) {
        tsock.register_b_transport(this, &LtRam::b_transport);
        tsock.register_get_direct_mem_ptr(this, &LtRam::get_direct_mem_ptr);
        tsock.register_transport_dbg(this, &LtRam::transport_dbg);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t addr = trans.get_address();
        unsigned int len = trans.get_data_length();
        if (addr + len > RAM_SIZE) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
            memcpy(mem.data() + addr, trans.get_data_ptr(), len);
        else
            memcpy(trans.get_data_ptr(), mem.data() + addr, len);
        trans.set_dmi_allowed(true);
        delay += sc_time(5, SC_NS);
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }

    bool get_direct_mem_ptr(tlm::tlm_generic_payload& /*trans*/,
                            tlm::tlm_dmi& dmi_data) {
        dmi_data.set_dmi_ptr(mem.data());
        dmi_data.set_start_address(0);
        dmi_data.set_end_address(RAM_SIZE - 1);
        dmi_data.set_read_latency(sc_time(2, SC_NS));
        dmi_data.set_write_latency(sc_time(2, SC_NS));
        dmi_data.allow_read_write();
        return true;
    }

    unsigned int transport_dbg(tlm::tlm_generic_payload& trans) {
        uint64_t addr = trans.get_address();
        unsigned int len = trans.get_data_length();
        if (addr + len > RAM_SIZE) return 0;
        if (trans.get_command() == tlm::TLM_READ_COMMAND)
            memcpy(trans.get_data_ptr(), mem.data() + addr, len);
        else
            memcpy(mem.data() + addr, trans.get_data_ptr(), len);
        return len;
    }
};

// =============================================================================
// LT UART peripheral
// =============================================================================
SC_MODULE(LtUart) {
    tlm_utils::simple_target_socket<LtUart> tsock;
    std::queue<uint8_t> rx_fifo;
    std::string tx_log;

    SC_CTOR(LtUart) : tsock("tsock") {
        tsock.register_b_transport(this, &LtUart::b_transport);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t addr = trans.get_address();
        unsigned char* ptr = trans.get_data_ptr();

        if (trans.get_command() == tlm::TLM_WRITE_COMMAND) {
            if (addr == UART_TX) {
                uint8_t ch = ptr[0];
                rx_fifo.push(ch);  // loopback
                tx_log += (char)ch;
                std::cout << "[UART] TX: '" << (char)ch << "'\n";
            }
        } else {
            if (addr == UART_RX) {
                if (!rx_fifo.empty()) { ptr[0] = rx_fifo.front(); rx_fifo.pop(); }
                else ptr[0] = 0;
            } else if (addr == UART_STAT) {
                ptr[0] = rx_fifo.empty() ? 0 : 1;
            }
        }
        delay += sc_time(20, SC_NS);
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }

    const std::string& get_tx_log() const { return tx_log; }
};

// =============================================================================
// LT Bus Router (2 targets)
// =============================================================================
SC_MODULE(LtBus) {
    tlm_utils::simple_target_socket_tagged<LtBus>    tsock;
    tlm_utils::simple_initiator_socket_tagged<LtBus> isock[N_TARG];

    struct Range { uint64_t base, size; int idx; const char* name; };
    Range map[N_TARG] = {
        { RAM_BASE,  RAM_SIZE,  0, "RAM"  },
        { UART_BASE, UART_SIZE, 1, "UART" },
    };

    SC_CTOR(LtBus) : tsock("tsock") {
        tsock.register_b_transport(this, &LtBus::b_transport, 0);
        tsock.register_get_direct_mem_ptr(this, &LtBus::get_direct_mem_ptr, 0);
        tsock.register_transport_dbg(this, &LtBus::transport_dbg, 0);
        // Register invalidate_direct_mem_ptr on each downstream initiator socket
        // so that when a target invalidates DMI, the bus propagates it upstream.
        for (int i = 0; i < N_TARG; ++i)
            isock[i].register_invalidate_direct_mem_ptr(this, &LtBus::invalidate_dmi, i);
    }

    int decode(uint64_t addr) {
        for (auto& r : map)
            if (addr >= r.base && addr < r.base + r.size) return r.idx;
        return -1;
    }

    void b_transport(int /*id*/, tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t addr = trans.get_address();
        int idx = decode(addr);
        if (idx < 0) { trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE); return; }
        trans.set_address(addr - map[idx].base);
        isock[idx]->b_transport(trans, delay);
        trans.set_address(addr);
    }

    bool get_direct_mem_ptr(int /*id*/, tlm::tlm_generic_payload& trans,
                            tlm::tlm_dmi& dmi_data) {
        uint64_t addr = trans.get_address();
        int idx = decode(addr);
        if (idx < 0) return false;
        trans.set_address(addr - map[idx].base);
        bool ok = isock[idx]->get_direct_mem_ptr(trans, dmi_data);
        trans.set_address(addr);
        if (ok) {
            dmi_data.set_start_address(dmi_data.get_start_address() + map[idx].base);
            dmi_data.set_end_address(dmi_data.get_end_address() + map[idx].base);
        }
        return ok;
    }

    unsigned int transport_dbg(int /*id*/, tlm::tlm_generic_payload& trans) {
        uint64_t addr = trans.get_address();
        int idx = decode(addr);
        if (idx < 0) return 0;
        trans.set_address(addr - map[idx].base);
        unsigned int n = isock[idx]->transport_dbg(trans);
        trans.set_address(addr);
        return n;
    }

    void invalidate_dmi(int /*id*/, sc_dt::uint64 start, sc_dt::uint64 end) {
        // Propagate DMI invalidation upstream to all initiators
        tsock->invalidate_direct_mem_ptr(start, end);
    }
};

// =============================================================================
// CPU model: LT initiator with quantum keeper and DMI
// =============================================================================
SC_MODULE(Cpu) {
    tlm_utils::simple_initiator_socket<Cpu> isock;

    // DMI cache
    bool     dmi_valid;
    uint8_t* dmi_ptr;
    uint64_t dmi_start, dmi_end;
    sc_time  dmi_rd_lat, dmi_wr_lat;

    SC_CTOR(Cpu) : isock("isock"), dmi_valid(false), dmi_ptr(nullptr),
                   dmi_start(0), dmi_end(0) {
        isock.register_invalidate_direct_mem_ptr(this, &Cpu::invalidate_dmi);
        SC_THREAD(run);
    }

    void invalidate_dmi(sc_dt::uint64 s, sc_dt::uint64 e) {
        if (dmi_valid && dmi_end >= s && dmi_start <= e) {
            dmi_valid = false; dmi_ptr = nullptr;
            std::cout << "[CPU] DMI invalidated\n";
        }
    }

    void do_trans(tlm::tlm_command cmd, uint64_t addr,
                  unsigned char* buf, unsigned int len,
                  tlm_utils::tlm_quantumkeeper& qk) {
        // Try DMI for RAM region
        if (dmi_valid && addr >= dmi_start && addr + len <= dmi_end + 1) {
            if (cmd == tlm::TLM_WRITE_COMMAND)
                memcpy(dmi_ptr + (addr - dmi_start), buf, len);
            else
                memcpy(buf, dmi_ptr + (addr - dmi_start), len);
            qk.inc(cmd == tlm::TLM_WRITE_COMMAND ? dmi_wr_lat : dmi_rd_lat);
            if (qk.need_sync()) qk.sync();
            return;
        }

        tlm::tlm_generic_payload trans;
        trans.set_command(cmd);
        trans.set_address(addr);
        trans.set_data_ptr(buf);
        trans.set_data_length(len);
        trans.set_streaming_width(len);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        sc_time local = qk.get_local_time();
        isock->b_transport(trans, local);
        qk.set(local);

        if (trans.is_response_error())
            SC_REPORT_ERROR("CPU", trans.get_response_string().c_str());

        // Acquire DMI if offered
        if (!dmi_valid && trans.is_dmi_allowed()) {
            tlm::tlm_dmi dmi_data;
            if (isock->get_direct_mem_ptr(trans, dmi_data)) {
                dmi_valid  = true;
                dmi_ptr    = dmi_data.get_dmi_ptr();
                dmi_start  = dmi_data.get_start_address();
                dmi_end    = dmi_data.get_end_address();
                dmi_rd_lat = dmi_data.get_read_latency();
                dmi_wr_lat = dmi_data.get_write_latency();
                std::cout << "[CPU] DMI acquired for [0x" << std::hex
                          << dmi_start << ", 0x" << dmi_end << std::dec << "]\n";
            }
        }

        if (qk.need_sync()) qk.sync();
    }

    void run() {
        std::cout << "=== Example 14: Complete LT System ===\n\n";

        tlm_utils::tlm_quantumkeeper qk;
        qk.reset();

        // --- 1. Write a string to UART ---
        std::cout << "--- 1. UART TX ---\n";
        const char* msg = "Hello TLM!\n";
        for (int i = 0; msg[i]; ++i) {
            uint8_t ch = msg[i];
            do_trans(tlm::TLM_WRITE_COMMAND, UART_BASE + UART_TX, &ch, 1, qk);
        }
        qk.sync();

        // --- 2. Write pattern to RAM (first via b_transport to get DMI) ---
        std::cout << "\n--- 2. RAM write (acquires DMI on first access) ---\n";
        uint32_t pattern = 0xDEAD0000;
        do_trans(tlm::TLM_WRITE_COMMAND, RAM_BASE,
                 reinterpret_cast<unsigned char*>(&pattern), 4, qk);

        // --- 3. Bulk write via DMI ---
        std::cout << "\n--- 3. Bulk RAM write via DMI (100 words) ---\n";
        sc_time t0 = sc_time_stamp() + qk.get_local_time();
        for (int i = 0; i < 100; ++i) {
            uint32_t d = 0xA000'0000 + i;
            do_trans(tlm::TLM_WRITE_COMMAND, RAM_BASE + i * 4,
                     reinterpret_cast<unsigned char*>(&d), 4, qk);
        }
        qk.sync();
        sc_time t1 = sc_time_stamp();
        std::cout << "  100 DMI writes in " << (t1 - t0) << "\n";

        // --- 4. Read back and verify ---
        std::cout << "\n--- 4. Verify RAM ---\n";
        bool all_ok = true;
        for (int i = 0; i < 100; ++i) {
            uint32_t result = 0;
            do_trans(tlm::TLM_READ_COMMAND, RAM_BASE + i * 4,
                     reinterpret_cast<unsigned char*>(&result), 4, qk);
            if (result != (uint32_t)(0xA000'0000 + i)) {
                all_ok = false;
                std::cout << "  FAIL at i=" << i << "\n";
            }
        }
        qk.sync();
        std::cout << "  RAM verify: " << (all_ok ? "PASS" : "FAIL") << "\n";

        std::cout << "\nFinal simulation time: " << sc_time_stamp() << "\n";
        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    tlm_utils::tlm_quantumkeeper::set_global_quantum(QUANTUM);

    Cpu    cpu("cpu");
    LtBus  bus("bus");
    LtRam  ram("ram");
    LtUart uart("uart");

    cpu.isock.bind(bus.tsock);
    bus.isock[0].bind(ram.tsock);
    bus.isock[1].bind(uart.tsock);

    sc_start();
    return 0;
}
