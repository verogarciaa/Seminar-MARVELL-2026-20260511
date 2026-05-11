// =============================================================================
// Example 05 - Loosely-Timed (LT): Blocking Transport
// Covers: b_transport timing contract, read/write helpers, error handling,
//         wait(delay) after b_transport, response status checking
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <iostream>
#include <iomanip>
#include <cstring>

using namespace sc_core;

// -----------------------------------------------------------------------------
// LT Memory target - 4 KB
// Key rule: b_transport only ANNOTATES delay, never calls wait()
// -----------------------------------------------------------------------------
SC_MODULE(LtMemory) {
    tlm_utils::simple_target_socket<LtMemory> tsock;

    static const unsigned MEM_SIZE = 4096;
    uint8_t mem[MEM_SIZE];

    SC_CTOR(LtMemory) : tsock("tsock") {
        tsock.register_b_transport(this, &LtMemory::b_transport);
        memset(mem, 0, MEM_SIZE);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        tlm::tlm_command cmd  = trans.get_command();
        uint64_t         addr = trans.get_address();
        unsigned char*   ptr  = trans.get_data_ptr();
        unsigned int     len  = trans.get_data_length();

        // --- Address check ---
        if (addr + len > MEM_SIZE) {
            std::cout << "[LtMemory] ERROR: address out of range 0x"
                      << std::hex << addr << "\n";
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }

        // --- Perform operation ---
        if (cmd == tlm::TLM_WRITE_COMMAND)
            memcpy(mem + addr, ptr, len);
        else if (cmd == tlm::TLM_READ_COMMAND)
            memcpy(ptr, mem + addr, len);
        else {
            trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
            return;
        }

        // --- Annotate latency (DO NOT call wait() here) ---
        delay += sc_time(10, SC_NS);
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// -----------------------------------------------------------------------------
// LT Initiator
// Key rule: call wait(delay) after b_transport to advance simulation time
// -----------------------------------------------------------------------------
SC_MODULE(LtInitiator) {
    tlm_utils::simple_initiator_socket<LtInitiator> isock;

    SC_CTOR(LtInitiator) : isock("isock") {
        SC_THREAD(run);
    }

    // Generic helper
    bool do_trans(tlm::tlm_command cmd, uint64_t addr,
                  unsigned char* buf, unsigned int len) {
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

        // Always check for errors
        if (trans.is_response_error()) {
            std::cout << "[LtInitiator] ERROR: "
                      << trans.get_response_string() << "\n";
            return false;
        }

        // Advance simulation time by the annotated latency
        wait(delay);
        return true;
    }

    void run() {
        std::cout << "=== Example 05: LT Blocking Transport ===\n\n";

        // --- Write a sequence of 32-bit words ---
        std::cout << "--- Writing 8 words ---\n";
        for (int i = 0; i < 8; ++i) {
            uint32_t data = 0xA000'0000 + i;
            uint64_t addr = i * 4;
            bool ok = do_trans(tlm::TLM_WRITE_COMMAND, addr,
                               reinterpret_cast<unsigned char*>(&data), 4);
            std::cout << "  WRITE @" << sc_time_stamp()
                      << "  addr=0x" << std::hex << addr
                      << "  data=0x" << data << std::dec
                      << (ok ? "  OK" : "  FAIL") << "\n";
        }

        // --- Read them back and verify ---
        std::cout << "\n--- Reading back ---\n";
        bool all_ok = true;
        for (int i = 0; i < 8; ++i) {
            uint32_t result = 0;
            uint64_t addr   = i * 4;
            do_trans(tlm::TLM_READ_COMMAND, addr,
                     reinterpret_cast<unsigned char*>(&result), 4);
            uint32_t expected = 0xA000'0000 + i;
            bool match = (result == expected);
            if (!match) all_ok = false;
            std::cout << "  READ  @" << sc_time_stamp()
                      << "  addr=0x" << std::hex << addr
                      << "  got=0x" << result
                      << "  exp=0x" << expected << std::dec
                      << (match ? "  OK" : "  MISMATCH") << "\n";
        }

        // --- Trigger an address error ---
        std::cout << "\n--- Triggering address error ---\n";
        uint32_t dummy = 0;
        do_trans(tlm::TLM_WRITE_COMMAND, 0xFFFF'0000,
                 reinterpret_cast<unsigned char*>(&dummy), 4);

        std::cout << "\nVerification: " << (all_ok ? "PASS" : "FAIL") << "\n";
        std::cout << "Final simulation time: " << sc_time_stamp() << "\n";
        sc_stop();
    }
};

// -----------------------------------------------------------------------------
// sc_main
// -----------------------------------------------------------------------------
int sc_main(int /*argc*/, char* /*argv*/[]) {
    LtInitiator init("init");
    LtMemory    mem("mem");
    init.isock.bind(mem.tsock);
    sc_start();
    return 0;
}
