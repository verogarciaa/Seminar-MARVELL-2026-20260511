// =============================================================================
// Example 02 - What is TLM-2.0 and Why It Exists
//
// Demonstrates the same memory traffic at two abstraction levels:
//
//   --ut   Untimed (UT): b_transport with no delay annotation.
//          Simulation time stays at 0.  Pure functional correctness.
//
//   --lt   Loosely-Timed (LT): b_transport with delay annotation.
//          Initiator calls wait(delay) after each transaction so
//          simulation time advances by the annotated latency.
//
// Usage:
//   ./02_tlm_concepts --ut
//   ./02_tlm_concepts --lt
//
// Both modes perform N write transactions followed by N read-back
// transactions and verify data integrity.
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <cstdlib>
#include <string>

using namespace sc_core;
using namespace sc_dt;

// =============================================================================
// Shared constants
// =============================================================================
static const unsigned MEM_SIZE   = 256;   // bytes
static const int      N_TRANS    = 20;    // transactions per phase
static const uint64_t WR_LATENCY = 10;    // ns annotated by target (LT only)
static const uint64_t RD_LATENCY = 5;     // ns annotated by target (LT only)

// =============================================================================
// Memory target - works for both UT and LT.
// In UT mode the initiator passes delay by reference but never calls wait(),
// so the annotation is irrelevant.  In LT mode the initiator calls wait(delay).
// =============================================================================
SC_MODULE(Memory) {
    tlm_utils::simple_target_socket<Memory> tsock;
    uint8_t mem[MEM_SIZE];
    bool    lt_mode;   // true -> annotate latency; false -> leave delay alone

    SC_CTOR(Memory) : tsock("tsock"), lt_mode(false) {
        tsock.register_b_transport(this, &Memory::b_transport);
        memset(mem, 0xAB, MEM_SIZE);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t     addr = trans.get_address();
        unsigned int len  = trans.get_data_length();
        uint8_t*     ptr  = trans.get_data_ptr();

        if (addr + len > MEM_SIZE) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }

        if (trans.get_command() == tlm::TLM_WRITE_COMMAND) {
            memcpy(mem + addr, ptr, len);
            if (lt_mode) delay += sc_time(WR_LATENCY, SC_NS);
        } else {
            memcpy(ptr, mem + addr, len);
            if (lt_mode) delay += sc_time(RD_LATENCY, SC_NS);
        }
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// =============================================================================
// Initiator - UT mode: never calls wait().
//             LT mode: calls wait(delay) after each transaction so that
//                      simulation time advances by the annotated latency.
// =============================================================================
SC_MODULE(Initiator) {
    tlm_utils::simple_initiator_socket<Initiator> isock;
    bool lt_mode;
    int  errors;

    SC_CTOR(Initiator) : isock("isock"), lt_mode(false), errors(0) {
        SC_THREAD(run);
    }

    // Helper: build and fire one transaction
    void do_trans(tlm::tlm_command cmd, uint64_t addr,
                  uint8_t* buf, unsigned int len) {
        tlm::tlm_generic_payload trans;
        sc_time delay = SC_ZERO_TIME;

        trans.set_command(cmd);
        trans.set_address(addr);
        trans.set_data_ptr(buf);
        trans.set_data_length(len);
        trans.set_streaming_width(len);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        isock->b_transport(trans, delay);

        if (trans.get_response_status() != tlm::TLM_OK_RESPONSE) {
            std::cout << "  [ERROR] transaction failed at addr=0x"
                      << std::hex << addr << std::dec << "\n";
            ++errors;
        }

        // LT: honour the annotated delay - this is what advances sim time
        if (lt_mode)
            wait(delay);
        // UT: ignore delay entirely - sim time stays at 0
    }

    void run() {
        const char* mode = lt_mode ? "LT" : "UT";
        std::cout << "\n[" << mode << "] --- Write phase ---\n";

        // Write N_TRANS words
        for (int i = 0; i < N_TRANS; ++i) {
            uint32_t data = 0xDEAD0000 | (uint32_t)i;
            uint64_t addr = (uint64_t)(i % (MEM_SIZE / 4)) * 4;
            do_trans(tlm::TLM_WRITE_COMMAND, addr,
                     reinterpret_cast<uint8_t*>(&data), 4);
            std::cout << "  [" << mode << "] @" << std::setw(8)
                      << sc_time_stamp()
                      << "  WR addr=0x" << std::hex << std::setw(2)
                      << std::setfill('0') << addr
                      << "  data=0x" << std::setw(8) << data
                      << std::dec << std::setfill(' ') << "\n";
        }

        std::cout << "\n[" << mode << "] --- Read-back phase ---\n";

        // Read back and verify
        for (int i = 0; i < N_TRANS; ++i) {
            uint32_t expected = 0xDEAD0000 | (uint32_t)i;
            uint32_t readback = 0;
            uint64_t addr     = (uint64_t)(i % (MEM_SIZE / 4)) * 4;
            do_trans(tlm::TLM_READ_COMMAND, addr,
                     reinterpret_cast<uint8_t*>(&readback), 4);
            bool ok = (readback == expected);
            if (!ok) ++errors;
            std::cout << "  [" << mode << "] @" << std::setw(8)
                      << sc_time_stamp()
                      << "  RD addr=0x" << std::hex << std::setw(2)
                      << std::setfill('0') << addr
                      << "  got=0x"  << std::setw(8) << readback
                      << (ok ? "  OK" : "  MISMATCH")
                      << std::dec << std::setfill(' ') << "\n";
        }

        std::cout << "\n[" << mode << "] Done."
                  << "  sim_time=" << sc_time_stamp()
                  << "  errors=" << errors << "\n";

        if (lt_mode) {
            std::cout << "[LT]  Expected sim_time = "
                      << N_TRANS << " writes x " << WR_LATENCY << " ns"
                      << " + " << N_TRANS << " reads x " << RD_LATENCY << " ns"
                      << " = "
                      << sc_time((double)(N_TRANS * WR_LATENCY
                                        + N_TRANS * RD_LATENCY), SC_NS)
                      << "\n";
        } else {
            std::cout << "[UT]  sim_time stays at 0 - no timing information\n";
        }

        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int argc, char* argv[]) {
    // --- parse --lt / --ut ---------------------------------------------------
    bool use_lt = false;
    bool use_ut = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg(argv[i]);
        if (arg == "--lt") use_lt = true;
        else if (arg == "--ut") use_ut = true;
    }

    if (!use_lt && !use_ut) {
        std::cerr << "Usage: " << argv[0] << " --lt | --ut\n"
                  << "  --lt  Run Loosely-Timed mode (b_transport + wait(delay))\n"
                  << "  --ut  Run Untimed mode       (b_transport, no wait)\n";
        return 1;
    }
    if (use_lt && use_ut) {
        std::cerr << "Error: specify only one of --lt or --ut\n";
        return 1;
    }

    // --- print concept table -------------------------------------------------
    std::cout << "=== Example 02: TLM-2.0 Abstraction Levels ===\n\n";
    std::cout << "  Level               | Time model           | Speedup vs RTL\n";
    std::cout << "  --------------------+----------------------+----------------\n";
    std::cout << "  RTL                 | Cycle-accurate       | 1x\n";
    std::cout << "  Approximately-Timed | Multiple time points | 10-100x\n";
    std::cout << "  Loosely-Timed  (LT) | Start+end annotated  | 100-1000x\n";
    std::cout << "  Untimed        (UT) | No time at all       | >1000x\n";
    std::cout << "\n";

    std::cout << "  TLM-2.0 key interfaces:\n";
    std::cout << "    b_transport(trans, delay)  -- blocking, used by LT and UT\n";
    std::cout << "    nb_transport_fw/bw(...)    -- non-blocking, used by AT\n";
    std::cout << "    get_direct_mem_ptr(...)    -- DMI bypass\n";
    std::cout << "    transport_dbg(...)         -- zero-time debug\n";
    std::cout << "\n";

    if (use_lt) {
        std::cout << "Mode: LOOSELY-TIMED (LT)\n";
        std::cout << "  - Target annotates delay: WR=" << WR_LATENCY
                  << " ns, RD=" << RD_LATENCY << " ns\n";
        std::cout << "  - Initiator calls wait(delay) -> sim time advances\n";
        std::cout << "  - " << N_TRANS << " writes + " << N_TRANS
                  << " reads = "
                  << N_TRANS * WR_LATENCY + N_TRANS * RD_LATENCY
                  << " ns total expected\n";
    } else {
        std::cout << "Mode: UNTIMED (UT)\n";
        std::cout << "  - Target does NOT annotate delay\n";
        std::cout << "  - Initiator does NOT call wait()\n";
        std::cout << "  - Simulation time stays at 0 throughout\n";
    }

    // --- instantiate and connect ---------------------------------------------
    Initiator init("initiator");
    Memory    mem("memory");

    init.lt_mode = use_lt;
    mem.lt_mode  = use_lt;

    init.isock.bind(mem.tsock);

    // --- run -----------------------------------------------------------------
    sc_start();

    return (init.errors == 0) ? 0 : 1;
}
