// =============================================================================
// Example 08 - Debug Transport
//
// Covers: transport_dbg, zero-time access, pre-loading memory before sc_start,
//         non-intrusive inspection, comparison with b_transport.
//
// Topology:
//
//   loader.isock --
//                   +--> Router --> DebugMemory
//   cpu.isock    --/
//
// The Router owns two simple_target_sockets (one per upstream initiator) and
// one simple_initiator_socket that drives the single downstream memory.
// It forwards b_transport, transport_dbg, and invalidate_direct_mem_ptr
// transparently.  This is the minimal router needed to avoid the double-bind
// that would crash the SystemC kernel.
//
// Flow:
//   1. Before sc_start(): loader uses transport_dbg to pre-load memory.
//      Simulation time stays at 0.
//   2. After sc_start():  cpu uses b_transport to read back the data.
//      Simulation time advances per transaction.
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <vector>

using namespace sc_core;

// =============================================================================
// Minimal two-to-one router
//
// Exposes:  tsock[0]  <- loader
//           tsock[1]  <- cpu
// Drives:   isock     -> memory
//
// All three TLM interfaces are forwarded:
//   b_transport, transport_dbg, invalidate_direct_mem_ptr
// =============================================================================
SC_MODULE(Router) {
    // Two upstream target sockets (one per initiator)
    tlm_utils::simple_target_socket<Router> tsock0;   // loader
    tlm_utils::simple_target_socket<Router> tsock1;   // cpu

    // One downstream initiator socket
    tlm_utils::simple_initiator_socket<Router> isock;

    SC_CTOR(Router) : tsock0("tsock0"), tsock1("tsock1"), isock("isock") {
        // Register callbacks for both upstream sockets
        tsock0.register_b_transport      (this, &Router::b_transport_0);
        tsock0.register_transport_dbg    (this, &Router::transport_dbg_0);

        tsock1.register_b_transport      (this, &Router::b_transport_1);
        tsock1.register_transport_dbg    (this, &Router::transport_dbg_1);
    }

    // --- b_transport forwarding ---
    void b_transport_0(tlm::tlm_generic_payload& trans, sc_time& delay) {
        isock->b_transport(trans, delay);
    }
    void b_transport_1(tlm::tlm_generic_payload& trans, sc_time& delay) {
        isock->b_transport(trans, delay);
    }

    // --- transport_dbg forwarding ---
    unsigned int transport_dbg_0(tlm::tlm_generic_payload& trans) {
        return isock->transport_dbg(trans);
    }
    unsigned int transport_dbg_1(tlm::tlm_generic_payload& trans) {
        return isock->transport_dbg(trans);
    }
};

// =============================================================================
// Memory target
// Implements b_transport (with latency) and transport_dbg (zero time).
// Keeps separate counters so we can see which interface was used.
// =============================================================================
SC_MODULE(DebugMemory) {
    tlm_utils::simple_target_socket<DebugMemory> tsock;

    static const unsigned MEM_SIZE = 1024;
    uint8_t      mem[MEM_SIZE];
    unsigned int bt_count;    // b_transport calls
    unsigned int dbg_count;   // transport_dbg calls

    SC_CTOR(DebugMemory) : tsock("tsock"), bt_count(0), dbg_count(0) {
        tsock.register_b_transport  (this, &DebugMemory::b_transport);
        tsock.register_transport_dbg(this, &DebugMemory::transport_dbg);
        memset(mem, 0, MEM_SIZE);
    }

    // Functional access - annotates latency, has side effects
    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t     addr = trans.get_address();
        unsigned int len  = trans.get_data_length();
        if (addr + len > MEM_SIZE) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
            memcpy(mem + addr, trans.get_data_ptr(), len);
        else
            memcpy(trans.get_data_ptr(), mem + addr, len);
        delay += sc_time(10, SC_NS);
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
        ++bt_count;
    }

    // Debug access - zero time, no side effects, no response status needed
    unsigned int transport_dbg(tlm::tlm_generic_payload& trans) {
        uint64_t     addr = trans.get_address();
        unsigned int len  = trans.get_data_length();
        if (addr + len > MEM_SIZE) return 0;
        if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
            memcpy(mem + addr, trans.get_data_ptr(), len);
        else
            memcpy(trans.get_data_ptr(), mem + addr, len);
        ++dbg_count;
        // No delay, no response status - that is the contract
        return len;
    }

    void print_stats() const {
        std::cout << "  b_transport  calls : " << bt_count  << "\n";
        std::cout << "  transport_dbg calls: " << dbg_count << "\n";
    }
};

// =============================================================================
// Loader - uses transport_dbg only (called before sc_start)
// =============================================================================
SC_MODULE(Loader) {
    tlm_utils::simple_initiator_socket<Loader> isock;

    SC_CTOR(Loader) : isock("isock") {}

    // Pre-load a byte image into memory via transport_dbg
    void preload(uint64_t addr, const uint8_t* data, unsigned int len) {
        tlm::tlm_generic_payload trans;
        trans.set_command(tlm::TLM_WRITE_COMMAND);
        trans.set_address(addr);
        trans.set_data_ptr(const_cast<uint8_t*>(data));
        trans.set_data_length(len);
        trans.set_streaming_width(len);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
        unsigned int n = isock->transport_dbg(trans);
        std::cout << "[Loader] transport_dbg WRITE  addr=0x"
                  << std::hex << std::setw(3) << std::setfill('0') << addr
                  << std::dec << std::setfill(' ')
                  << "  len=" << len << "  written=" << n
                  << "  sim_time=" << sc_time_stamp() << "\n";
    }

    // Read back and verify via transport_dbg
    bool verify(uint64_t addr, const uint8_t* expected, unsigned int len) {
        std::vector<uint8_t> buf(len);
        tlm::tlm_generic_payload trans;
        trans.set_command(tlm::TLM_READ_COMMAND);
        trans.set_address(addr);
        trans.set_data_ptr(buf.data());
        trans.set_data_length(len);
        trans.set_streaming_width(len);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
        isock->transport_dbg(trans);
        bool ok = (memcmp(buf.data(), expected, len) == 0);
        std::cout << "[Loader] transport_dbg VERIFY addr=0x"
                  << std::hex << std::setw(3) << std::setfill('0') << addr
                  << std::dec << std::setfill(' ')
                  << "  len=" << len
                  << "  sim_time=" << sc_time_stamp()
                  << "  " << (ok ? "PASS" : "FAIL") << "\n";
        return ok;
    }
};

// =============================================================================
// CPU - uses b_transport during simulation (after sc_start)
// =============================================================================
SC_MODULE(Cpu) {
    tlm_utils::simple_initiator_socket<Cpu> isock;
    int errors;

    SC_CTOR(Cpu) : isock("isock"), errors(0) { SC_THREAD(run); }

    uint32_t read32(uint64_t addr) {
        uint32_t val = 0;
        tlm::tlm_generic_payload trans;
        sc_time delay = SC_ZERO_TIME;
        trans.set_command(tlm::TLM_READ_COMMAND);
        trans.set_address(addr);
        trans.set_data_ptr(reinterpret_cast<uint8_t*>(&val));
        trans.set_data_length(4);
        trans.set_streaming_width(4);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
        isock->b_transport(trans, delay);
        wait(delay);   // LT: advance sim time
        if (trans.get_response_status() != tlm::TLM_OK_RESPONSE) ++errors;
        return val;
    }

    void run() {
        std::cout << "\n[Cpu] sc_start() - reading pre-loaded data via b_transport\n";

        // Read back the program section (pre-loaded at 0x000)
        std::cout << "[Cpu] Program section (addr 0x000):\n";
        for (int i = 0; i < 4; ++i) {
            uint32_t val = read32((uint64_t)i * 4);
            std::cout << "  [Cpu] @" << std::setw(8) << sc_time_stamp()
                      << "  mem[0x" << std::hex << std::setw(3)
                      << std::setfill('0') << i * 4 << "] = 0x"
                      << std::setw(8) << val
                      << std::dec << std::setfill(' ') << "\n";
        }

        // Read back the data section (pre-loaded at 0x100)
        std::cout << "[Cpu] Data section (addr 0x100):\n";
        for (int i = 0; i < 4; ++i) {
            uint32_t val = read32(0x100 + (uint64_t)i * 4);
            std::cout << "  [Cpu] @" << std::setw(8) << sc_time_stamp()
                      << "  mem[0x" << std::hex << std::setw(3)
                      << std::setfill('0') << 0x100 + i * 4 << "] = 0x"
                      << std::setw(8) << val
                      << std::dec << std::setfill(' ') << "\n";
        }

        std::cout << "\n[Cpu] done @" << sc_time_stamp()
                  << "  errors=" << errors << "\n";
        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    std::cout << "=== Example 08: Debug Transport ===\n\n";
    std::cout << "Topology:\n";
    std::cout << "  loader.isock --> Router.tsock0 --\\\n";
    std::cout << "                                    +--> Router.isock --> DebugMemory\n";
    std::cout << "  cpu.isock    --> Router.tsock1 --/\n\n";

    // Instantiate modules
    Loader      loader("loader");
    Cpu         cpu("cpu");
    Router      router("router");
    DebugMemory mem("mem");

    // Bind: loader -> router port 0, cpu -> router port 1, router -> mem
    loader.isock.bind(router.tsock0);
    cpu.isock   .bind(router.tsock1);
    router.isock.bind(mem.tsock);

    // -------------------------------------------------------------------------
    // Phase 1: pre-load via transport_dbg BEFORE sc_start()
    // -------------------------------------------------------------------------
    std::cout << "--- Phase 1: Pre-load (before sc_start, sim_time="
              << sc_time_stamp() << ") ---\n";

    // "Program" image at 0x000
    uint8_t program[16] = {
        0x01, 0x00, 0x00, 0x00,
        0x02, 0x00, 0x00, 0x00,
        0x03, 0x00, 0x00, 0x00,
        0x04, 0x00, 0x00, 0x00,
    };
    loader.preload(0x000, program, 16);

    // "Data" section at 0x100
    uint8_t data_sec[16] = {
        0xAA, 0xBB, 0xCC, 0xDD,
        0x11, 0x22, 0x33, 0x44,
        0xDE, 0xAD, 0xBE, 0xEF,
        0xCA, 0xFE, 0xBA, 0xBE,
    };
    loader.preload(0x100, data_sec, 16);

    std::cout << "\n--- Phase 1: Verify pre-load (sim_time="
              << sc_time_stamp() << ") ---\n";
    loader.verify(0x000, program,   16);
    loader.verify(0x100, data_sec,  16);

    std::cout << "\n  sim_time after all transport_dbg calls = "
              << sc_time_stamp() << "  (must be 0)\n";

    // -------------------------------------------------------------------------
    // Phase 2: functional simulation via b_transport AFTER sc_start()
    // -------------------------------------------------------------------------
    std::cout << "\n--- Phase 2: Functional simulation (sc_start) ---\n";
    sc_start();

    // -------------------------------------------------------------------------
    // Summary
    // -------------------------------------------------------------------------
    std::cout << "\n--- Access statistics ---\n";
    mem.print_stats();
    std::cout << "\nKey points:\n";
    std::cout << "  transport_dbg : zero sim time, no side effects, used for pre-load/inspect\n";
    std::cout << "  b_transport   : advances sim time, has side effects, used during simulation\n";
    std::cout << "  Router        : prevents double-bind crash; forwards all TLM interfaces\n";

    return cpu.errors;
}
