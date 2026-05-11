// =============================================================================
// Example 03 - The Generic Payload
// Covers: all GP fields, response status values, memory management (stack vs
//         heap), acquire/release, user-defined extensions
// =============================================================================
#include <systemc>
#include <tlm>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <cassert>

using namespace sc_core;

// =============================================================================
// User-defined extension
// =============================================================================
struct TransactionIdExt : tlm::tlm_extension<TransactionIdExt> {
    uint32_t txn_id;
    uint8_t  priority;   // 0=low, 1=high

    TransactionIdExt() : txn_id(0), priority(0) {}

    // Required: clone() for deep copy
    tlm::tlm_extension_base* clone() const override {
        TransactionIdExt* e = new TransactionIdExt();
        e->txn_id   = txn_id;
        e->priority = priority;
        return e;
    }

    // Required: copy_from() for assignment
    void copy_from(tlm::tlm_extension_base const& ext) override {
        auto const& src = static_cast<TransactionIdExt const&>(ext);
        txn_id   = src.txn_id;
        priority = src.priority;
    }
};

// =============================================================================
// Helper: print all fields of a generic payload
// =============================================================================
void print_gp(const char* label, tlm::tlm_generic_payload& trans) {
    std::cout << "\n[GP] " << label << "\n";
    std::cout << "  command        : ";
    switch (trans.get_command()) {
        case tlm::TLM_READ_COMMAND:  std::cout << "READ\n";  break;
        case tlm::TLM_WRITE_COMMAND: std::cout << "WRITE\n"; break;
        default:                     std::cout << "IGNORE\n";
    }
    std::cout << "  address        : 0x" << std::hex << trans.get_address() << std::dec << "\n";
    std::cout << "  data_length    : " << trans.get_data_length() << " bytes\n";
    std::cout << "  streaming_width: " << trans.get_streaming_width() << "\n";
    std::cout << "  byte_enables   : "
              << (trans.get_byte_enable_ptr() ? "set" : "nullptr (all enabled)") << "\n";
    std::cout << "  dmi_allowed    : " << (trans.is_dmi_allowed() ? "yes" : "no") << "\n";
    std::cout << "  response       : " << trans.get_response_string() << "\n";

    // Print data bytes
    if (trans.get_data_ptr() && trans.get_data_length() > 0) {
        std::cout << "  data bytes     : ";
        for (unsigned i = 0; i < trans.get_data_length(); ++i)
            std::cout << std::hex << std::setw(2) << std::setfill('0')
                      << (int)trans.get_data_ptr()[i] << " ";
        std::cout << std::dec << "\n";
    }

    // Print extension if present
    TransactionIdExt* ext = nullptr;
    trans.get_extension(ext);
    if (ext) {
        std::cout << "  extension      : txn_id=" << ext->txn_id
                  << "  priority=" << (int)ext->priority << "\n";
    }
}

// =============================================================================
// sc_main: demonstrate GP usage patterns
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    std::cout << "=== Example 03: Generic Payload ===\n";

    // -------------------------------------------------------------------------
    // 1. Stack-allocated GP (LT pattern)
    // -------------------------------------------------------------------------
    std::cout << "\n--- 1. Stack-allocated GP (LT pattern) ---\n";
    {
        uint32_t write_data = 0xDEADBEEF;
        uint8_t  buf[4];
        memcpy(buf, &write_data, 4);

        tlm::tlm_generic_payload trans;
        trans.set_command(tlm::TLM_WRITE_COMMAND);
        trans.set_address(0x1000);
        trans.set_data_ptr(buf);
        trans.set_data_length(4);
        trans.set_streaming_width(4);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_dmi_allowed(false);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        print_gp("WRITE before transport", trans);

        // Simulate target processing
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
        print_gp("WRITE after transport", trans);
    }  // trans destroyed here - safe because it was on the stack

    // -------------------------------------------------------------------------
    // 2. Heap-allocated GP with reference counting (AT pattern)
    // -------------------------------------------------------------------------
    std::cout << "\n--- 2. Heap-allocated GP with acquire/release (AT pattern) ---\n";
    {
        tlm::tlm_generic_payload* p = new tlm::tlm_generic_payload;
        uint32_t read_buf = 0;

        p->set_command(tlm::TLM_READ_COMMAND);
        p->set_address(0x2000);
        p->set_data_ptr(reinterpret_cast<unsigned char*>(&read_buf));
        p->set_data_length(4);
        p->set_streaming_width(4);
        p->set_byte_enable_ptr(nullptr);
        p->set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        p->acquire();  // ref count = 1
        std::cout << "  After acquire: ref_count = 1 (conceptual)\n";

        // Simulate passing to a second owner (e.g., a PEQ)
        p->acquire();  // ref count = 2
        std::cout << "  After second acquire: ref_count = 2\n";

        p->release();  // ref count = 1 - not deleted yet
        std::cout << "  After first release: ref_count = 1 - still alive\n";

        p->set_response_status(tlm::TLM_OK_RESPONSE);
        print_gp("READ (heap)", *p);

        p->release();  // ref count = 0 - deleted
        std::cout << "  After final release: deleted\n";
    }

    // -------------------------------------------------------------------------
    // 3. Response status values
    // -------------------------------------------------------------------------
    std::cout << "\n--- 3. Response status values ---\n";
    {
        tlm::tlm_generic_payload trans;
        uint8_t dummy[4] = {0};
        trans.set_data_ptr(dummy);
        trans.set_data_length(4);
        trans.set_streaming_width(4);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_address(0);
        trans.set_command(tlm::TLM_READ_COMMAND);

        struct { tlm::tlm_response_status s; const char* name; } statuses[] = {
            { tlm::TLM_OK_RESPONSE,              "TLM_OK_RESPONSE" },
            { tlm::TLM_INCOMPLETE_RESPONSE,      "TLM_INCOMPLETE_RESPONSE" },
            { tlm::TLM_GENERIC_ERROR_RESPONSE,   "TLM_GENERIC_ERROR_RESPONSE" },
            { tlm::TLM_ADDRESS_ERROR_RESPONSE,   "TLM_ADDRESS_ERROR_RESPONSE" },
            { tlm::TLM_COMMAND_ERROR_RESPONSE,   "TLM_COMMAND_ERROR_RESPONSE" },
        };
        for (auto& s : statuses) {
            trans.set_response_status(s.s);
            std::cout << "  " << std::left << std::setw(35) << s.name
                      << " is_error=" << (trans.is_response_error() ? "yes" : "no")
                      << "  string=\"" << trans.get_response_string() << "\"\n";
        }
    }

    // -------------------------------------------------------------------------
    // 4. User-defined extension
    // -------------------------------------------------------------------------
    std::cout << "\n--- 4. User-defined extension ---\n";
    {
        tlm::tlm_generic_payload trans;
        uint32_t data = 0xCAFEBABE;
        trans.set_command(tlm::TLM_WRITE_COMMAND);
        trans.set_address(0x3000);
        trans.set_data_ptr(reinterpret_cast<unsigned char*>(&data));
        trans.set_data_length(4);
        trans.set_streaming_width(4);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        // Attach extension
        TransactionIdExt* ext = new TransactionIdExt();
        ext->txn_id   = 42;
        ext->priority = 1;
        trans.set_extension(ext);

        print_gp("with extension", trans);

        // Retrieve extension
        TransactionIdExt* retrieved = nullptr;
        trans.get_extension(retrieved);
        assert(retrieved != nullptr);
        assert(retrieved->txn_id == 42);
        std::cout << "  Extension retrieved: txn_id=" << retrieved->txn_id << "  PASS\n";

        // Extensions are freed when GP is destroyed (if registered as sticky)
        // For non-sticky: must free manually
        trans.clear_extension(ext);
        delete ext;
    }

    // -------------------------------------------------------------------------
    // 5. Byte enables
    // -------------------------------------------------------------------------
    std::cout << "\n--- 5. Byte enables ---\n";
    {
        uint32_t data = 0x12345678;
        uint8_t  be[4] = { 0xFF, 0x00, 0xFF, 0x00 };  // enable bytes 0 and 2 only

        tlm::tlm_generic_payload trans;
        trans.set_command(tlm::TLM_WRITE_COMMAND);
        trans.set_address(0x4000);
        trans.set_data_ptr(reinterpret_cast<unsigned char*>(&data));
        trans.set_data_length(4);
        trans.set_streaming_width(4);
        trans.set_byte_enable_ptr(be);
        trans.set_byte_enable_length(4);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        std::cout << "  Byte enables: ";
        for (int i = 0; i < 4; ++i)
            std::cout << (be[i] ? "EN " : "DIS ");
        std::cout << "\n  (bytes 0 and 2 will be written, 1 and 3 masked)\n";
    }

    std::cout << "\n=== Example 03 complete ===\n";
    return 0;
}
