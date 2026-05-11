// =============================================================================
// Example 09 - AT Basic: Non-Blocking Transport
//
// Covers:
//   - nb_transport_fw / nb_transport_bw
//   - tlm_phase, tlm_sync_enum
//   - Single-phase shortcut (TLM_UPDATED + END_RESP on forward path)
//   - Correct GP lifetime management WITHOUT a memory manager:
//       stack-allocated GP, no acquire/release needed
//   - Why you must NOT call nb_transport_fw from inside nb_transport_bw
//       (re-entrant call on the same socket is illegal)
//
// The shortcut flow used here:
//
//   Initiator                          Target
//   ---------                          ------
//   nb_transport_fw(BEGIN_REQ) ------->
//                              <------- return TLM_UPDATED, phase=END_RESP, delay=D
//   wait(D)
//   -- transaction complete --
//
// The target skips END_REQ and BEGIN_RESP entirely and jumps straight to
// END_RESP on the return path.  This is the simplest legal AT exchange.
// No backward nb_transport_bw call is needed in shortcut mode.
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <iostream>
#include <iomanip>
#include <cstring>

using namespace sc_core;

// =============================================================================
// Helpers
// =============================================================================
static const char* phase_name(tlm::tlm_phase p) {
    switch (p) {
        case tlm::BEGIN_REQ:  return "BEGIN_REQ";
        case tlm::END_REQ:    return "END_REQ";
        case tlm::BEGIN_RESP: return "BEGIN_RESP";
        case tlm::END_RESP:   return "END_RESP";
        default:              return "UNKNOWN";
    }
}

static const char* sync_name(tlm::tlm_sync_enum s) {
    switch (s) {
        case tlm::TLM_ACCEPTED:  return "TLM_ACCEPTED";
        case tlm::TLM_UPDATED:   return "TLM_UPDATED";
        case tlm::TLM_COMPLETED: return "TLM_COMPLETED";
        default:                 return "UNKNOWN";
    }
}

// =============================================================================
// AT Target  -  single-phase shortcut
//
// On BEGIN_REQ:
//   1. Execute the access immediately.
//   2. Set phase = END_RESP, delay = access latency.
//   3. Return TLM_UPDATED.
//
// The initiator sees TLM_UPDATED + END_RESP on the return of nb_transport_fw,
// waits for the annotated delay, and considers the transaction done.
// No backward call (nb_transport_bw) is ever made in this mode.
// =============================================================================
SC_MODULE(AtTarget) {
    tlm_utils::simple_target_socket<AtTarget> tsock;

    static const unsigned MEM_SIZE = 256;
    uint8_t mem[MEM_SIZE];

    SC_CTOR(AtTarget) : tsock("tsock") {
        tsock.register_nb_transport_fw(this, &AtTarget::nb_transport_fw);
        memset(mem, 0, MEM_SIZE);
    }

    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase&           phase,
                                       sc_time&                  delay) {
        std::cout << "[Target] nb_transport_fw  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp()
                  << "  delay=" << delay << "\n";

        if (phase != tlm::BEGIN_REQ) {
            // END_RESP sent by initiator after shortcut - just accept it
            // (in pure shortcut mode the initiator does not send END_RESP
            //  back, but be defensive)
            return tlm::TLM_ACCEPTED;
        }

        // --- execute the access ---
        uint64_t     addr = trans.get_address();
        unsigned int len  = trans.get_data_length();

        if (addr + len > MEM_SIZE) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            phase = tlm::END_RESP;
            delay = SC_ZERO_TIME;
            return tlm::TLM_UPDATED;
        }

        if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
            memcpy(mem + addr, trans.get_data_ptr(), len);
        else
            memcpy(trans.get_data_ptr(), mem + addr, len);

        trans.set_response_status(tlm::TLM_OK_RESPONSE);

        // --- shortcut: jump straight to END_RESP ---
        phase = tlm::END_RESP;
        delay = sc_time(10, SC_NS);   // annotated access latency

        std::cout << "[Target] shortcut -> END_RESP  delay=" << delay << "\n";
        return tlm::TLM_UPDATED;
    }
};

// =============================================================================
// AT Initiator
//
// Uses stack-allocated GP (no memory manager needed, no acquire/release).
// Handles only the shortcut return (TLM_UPDATED + END_RESP).
// The backward socket (nb_transport_bw) is registered but will never be
// called in shortcut mode - it is here for completeness.
// =============================================================================
SC_MODULE(AtInitiator) {
    tlm_utils::simple_initiator_socket<AtInitiator> isock;

    SC_CTOR(AtInitiator) : isock("isock") {
        isock.register_nb_transport_bw(this, &AtInitiator::nb_transport_bw);
        SC_THREAD(run);
    }

    // Backward path - not called in shortcut mode.
    // Included so the socket is fully registered (good practice).
    tlm::tlm_sync_enum nb_transport_bw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase&           phase,
                                       sc_time&                  delay) {
        // In full 4-phase AT the target would call this with BEGIN_RESP.
        // In shortcut mode this is never reached.
        std::cout << "[Initiator] nb_transport_bw  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";
        (void)trans; (void)delay;
        return tlm::TLM_ACCEPTED;
    }

    // Issue one AT transaction using the shortcut.
    // GP is stack-allocated: lifetime is the scope of this function,
    // which is safe because nb_transport_fw returns before we leave.
    void do_trans(tlm::tlm_command cmd, uint64_t addr,
                  unsigned char* buf, unsigned int len,
                  const char* label) {
        // Stack-allocated GP - no memory manager, no acquire/release
        tlm::tlm_generic_payload trans;
        trans.set_command(cmd);
        trans.set_address(addr);
        trans.set_data_ptr(buf);
        trans.set_data_length(len);
        trans.set_streaming_width(len);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

        tlm::tlm_phase phase = tlm::BEGIN_REQ;
        sc_time        delay = SC_ZERO_TIME;

        std::cout << "\n[Initiator] " << label
                  << "  BEGIN_REQ @" << sc_time_stamp() << "\n";

        tlm::tlm_sync_enum status = isock->nb_transport_fw(trans, phase, delay);

        std::cout << "[Initiator] returned: " << sync_name(status)
                  << "  phase=" << phase_name(phase)
                  << "  delay=" << delay << "\n";

        if (status == tlm::TLM_UPDATED && phase == tlm::END_RESP) {
            // Shortcut path: transaction is done, honour the annotated delay
            wait(delay);
            std::cout << "[Initiator] shortcut complete @" << sc_time_stamp() << "\n";

        } else if (status == tlm::TLM_COMPLETED) {
            // Target completed with zero delay - nothing to wait for
            std::cout << "[Initiator] TLM_COMPLETED (zero delay) @"
                      << sc_time_stamp() << "\n";

        } else {
            // TLM_ACCEPTED: full 4-phase, backward path will follow.
            // Not exercised in this example - covered in ex11.
            SC_REPORT_ERROR("AtInitiator",
                "TLM_ACCEPTED returned but full 4-phase not implemented here");
        }

        if (trans.is_response_error())
            SC_REPORT_ERROR("AtInitiator",
                            trans.get_response_string().c_str());
    }

    void run() {
        std::cout << "=== Example 09: AT Basic (single-phase shortcut) ===\n";

        // --- WRITE ---
        uint32_t wdata = 0xDEADBEEF;
        do_trans(tlm::TLM_WRITE_COMMAND, 0x10,
                 reinterpret_cast<unsigned char*>(&wdata), 4,
                 "WRITE 0xDEADBEEF -> addr=0x10");

        // --- READ back ---
        uint32_t rdata = 0;
        do_trans(tlm::TLM_READ_COMMAND, 0x10,
                 reinterpret_cast<unsigned char*>(&rdata), 4,
                 "READ  addr=0x10");

        std::cout << "\n--- Result ---\n";
        std::cout << "  read back: 0x" << std::hex << rdata << std::dec
                  << "  " << (rdata == 0xDEADBEEF ? "PASS" : "FAIL") << "\n";
        std::cout << "  final sim_time: " << sc_time_stamp() << "\n";

        // --- second pair to show time accumulation ---
        uint32_t wdata2 = 0xCAFEBABE;
        do_trans(tlm::TLM_WRITE_COMMAND, 0x20,
                 reinterpret_cast<unsigned char*>(&wdata2), 4,
                 "WRITE 0xCAFEBABE -> addr=0x20");

        uint32_t rdata2 = 0;
        do_trans(tlm::TLM_READ_COMMAND, 0x20,
                 reinterpret_cast<unsigned char*>(&rdata2), 4,
                 "READ  addr=0x20");

        std::cout << "\n--- Result ---\n";
        std::cout << "  read back: 0x" << std::hex << rdata2 << std::dec
                  << "  " << (rdata2 == 0xCAFEBABE ? "PASS" : "FAIL") << "\n";
        std::cout << "  final sim_time: " << sc_time_stamp() << "\n";

        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    AtInitiator init("init");
    AtTarget    tgt("tgt");
    init.isock.bind(tgt.tsock);
    sc_start();
    return 0;
}
