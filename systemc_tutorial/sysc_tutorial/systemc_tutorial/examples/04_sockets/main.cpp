// =============================================================================
// Example 04 - Sockets: The Glue Between Initiators and Targets
// Covers: simple_initiator_socket, simple_target_socket, bind, callbacks,
//         single write + read transaction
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
// Target: 256-byte memory
// -----------------------------------------------------------------------------
SC_MODULE(SimpleMemory) {
    tlm_utils::simple_target_socket<SimpleMemory> tsock;

    static const unsigned MEM_SIZE = 256;
    uint8_t mem[MEM_SIZE];

    SC_CTOR(SimpleMemory) : tsock("tsock") {
        // Register callbacks - no need to implement full interface classes
        tsock.register_b_transport(this, &SimpleMemory::b_transport);
        tsock.register_transport_dbg(this, &SimpleMemory::transport_dbg);
        memset(mem, 0, MEM_SIZE);
    }

    // b_transport: called by initiator for LT transactions
    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        tlm::tlm_command cmd  = trans.get_command();
        uint64_t         addr = trans.get_address();
        unsigned char*   ptr  = trans.get_data_ptr();
        unsigned int     len  = trans.get_data_length();

        // Validate address range
        if (addr + len > MEM_SIZE) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }

        if (cmd == tlm::TLM_WRITE_COMMAND) {
            memcpy(mem + addr, ptr, len);
            std::cout << "[Memory] b_transport WRITE addr=0x" << std::hex << addr
                      << " len=" << std::dec << len << "\n";
        } else if (cmd == tlm::TLM_READ_COMMAND) {
            memcpy(ptr, mem + addr, len);
            std::cout << "[Memory] b_transport READ  addr=0x" << std::hex << addr
                      << " len=" << std::dec << len << "\n";
        }

        delay += sc_time(10, SC_NS);  // annotate 10 ns latency
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }

    // transport_dbg: zero-time, no side effects
    unsigned int transport_dbg(tlm::tlm_generic_payload& trans) {
        uint64_t     addr = trans.get_address();
        unsigned int len  = trans.get_data_length();
        if (addr + len > MEM_SIZE) return 0;
        if (trans.get_command() == tlm::TLM_READ_COMMAND)
            memcpy(trans.get_data_ptr(), mem + addr, len);
        else
            memcpy(mem + addr, trans.get_data_ptr(), len);
        return len;
    }
};

// -----------------------------------------------------------------------------
// Initiator: issues one write and one read
// -----------------------------------------------------------------------------
SC_MODULE(SimpleInitiator) {
    tlm_utils::simple_initiator_socket<SimpleInitiator> isock;

    SC_CTOR(SimpleInitiator) : isock("isock") {
        SC_THREAD(run);
    }

    // Helper: perform a 32-bit write
    void do_write(uint64_t addr, uint32_t data) {
        tlm::tlm_generic_payload trans;
        sc_time delay = SC_ZERO_TIME;

        trans.set_command(tlm::TLM_WRITE_COMMAND);
        trans.set_address(addr);
        trans.set_data_ptr(reinterpret_cast<unsigned char*>(&data));
        trans.set_data_length(4);
        trans.set_streaming_width(4);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        isock->b_transport(trans, delay);

        if (trans.is_response_error())
            SC_REPORT_ERROR("Initiator", trans.get_response_string().c_str());

        wait(delay);  // advance simulation time by annotated latency
        std::cout << "[Initiator] WRITE 0x" << std::hex << data
                  << " -> addr=0x" << addr << std::dec
                  << "  delay=" << delay << "  now=" << sc_time_stamp() << "\n";
    }

    // Helper: perform a 32-bit read
    uint32_t do_read(uint64_t addr) {
        uint32_t result = 0;
        tlm::tlm_generic_payload trans;
        sc_time delay = SC_ZERO_TIME;

        trans.set_command(tlm::TLM_READ_COMMAND);
        trans.set_address(addr);
        trans.set_data_ptr(reinterpret_cast<unsigned char*>(&result));
        trans.set_data_length(4);
        trans.set_streaming_width(4);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        isock->b_transport(trans, delay);

        if (trans.is_response_error())
            SC_REPORT_ERROR("Initiator", trans.get_response_string().c_str());

        wait(delay);
        std::cout << "[Initiator] READ  addr=0x" << std::hex << addr
                  << " -> 0x" << result << std::dec
                  << "  delay=" << delay << "  now=" << sc_time_stamp() << "\n";
        return result;
    }

    void run() {
        std::cout << "[Initiator] starting @" << sc_time_stamp() << "\n";

        do_write(0x10, 0xDEADBEEF);
        do_write(0x14, 0xCAFEBABE);

        uint32_t v0 = do_read(0x10);
        uint32_t v1 = do_read(0x14);

        std::cout << "\n[Initiator] Verification: ";
        if (v0 == 0xDEADBEEF && v1 == 0xCAFEBABE)
            std::cout << "PASS\n";
        else
            std::cout << "FAIL (got 0x" << std::hex << v0 << ", 0x" << v1 << ")\n";

        sc_stop();
    }
};

// -----------------------------------------------------------------------------
// sc_main
// -----------------------------------------------------------------------------
int sc_main(int /*argc*/, char* /*argv*/[]) {
    std::cout << "=== Example 04: Sockets ===\n\n";

    SimpleInitiator init("init");
    SimpleMemory    mem("mem");

    // Bind sockets - one line replaces all RTL port wiring
    init.isock.bind(mem.tsock);

    sc_start();

    std::cout << "\nEnd time: " << sc_time_stamp() << "\n";
    return 0;
}
