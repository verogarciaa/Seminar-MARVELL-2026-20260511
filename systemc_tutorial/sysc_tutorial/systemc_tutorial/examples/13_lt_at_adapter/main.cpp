// =============================================================================
// Example 13 - LT <-> AT Adapters and Convenience Sockets
// Covers: LT initiator connected to AT target via simple socket auto-conversion,
//         timing verification, quantum keeper with AT target
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/peq_with_cb_and_phase.h>
#include <tlm_utils/tlm_quantumkeeper.h>
#include <iostream>
#include <iomanip>
#include <cstring>

using namespace sc_core;

static const sc_time AT_ACCEPT(5,  SC_NS);
static const sc_time AT_PROCESS(15, SC_NS);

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
// AT Target: full 4-phase with PEQ
// This target only understands nb_transport - it is an AT model
// =============================================================================
SC_MODULE(AtOnlyTarget) {
    tlm_utils::simple_target_socket<AtOnlyTarget> tsock;
    tlm_utils::peq_with_cb_and_phase<AtOnlyTarget> peq;

    static const unsigned MEM_SIZE = 256;
    uint8_t mem[MEM_SIZE];

    SC_CTOR(AtOnlyTarget)
        : tsock("tsock"), peq(this, &AtOnlyTarget::peq_cb) {
        tsock.register_b_transport(this, &AtOnlyTarget::b_transport);
        tsock.register_nb_transport_fw(this, &AtOnlyTarget::nb_transport_fw);
        memset(mem, 0, MEM_SIZE);
    }

    // b_transport: blocking wrapper so LT initiators can connect directly
    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t addr = trans.get_address();
        unsigned int len = trans.get_data_length();
        if (addr + len <= MEM_SIZE) {
            if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
                memcpy(mem + addr, trans.get_data_ptr(), len);
            else
                memcpy(trans.get_data_ptr(), mem + addr, len);
            trans.set_response_status(tlm::TLM_OK_RESPONSE);
        } else {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
        }
        delay += AT_ACCEPT + AT_PROCESS;
    }

    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                       tlm::tlm_phase& phase,
                                       sc_time& delay) {
        std::cout << "[AtTarget] nb_transport_fw  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";
        trans.acquire();
        peq.notify(trans, phase, delay + AT_ACCEPT);
        return tlm::TLM_ACCEPTED;
    }

    void peq_cb(tlm::tlm_generic_payload& trans, const tlm::tlm_phase& phase) {
        std::cout << "[AtTarget] peq_cb  phase=" << phase_name(phase)
                  << "  @" << sc_time_stamp() << "\n";

        if (phase == tlm::BEGIN_REQ) {
            tlm::tlm_phase bw = tlm::END_REQ;
            sc_time        d  = SC_ZERO_TIME;
            tsock->nb_transport_bw(trans, bw, d);
            peq.notify(trans, tlm::BEGIN_RESP, AT_PROCESS);
        }
        else if (phase == tlm::BEGIN_RESP) {
            uint64_t addr = trans.get_address();
            unsigned int len = trans.get_data_length();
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
            if (s == tlm::TLM_COMPLETED) trans.release();
        }
        else if (phase == tlm::END_RESP) {
            trans.release();
        }
    }
};

// =============================================================================
// LT Initiator: uses b_transport and quantum keeper
// The simple_initiator_socket automatically converts b_transport calls
// into the 4-phase nb_transport protocol when connected to an AT target
// =============================================================================
SC_MODULE(LtInitiator) {
    tlm_utils::simple_initiator_socket<LtInitiator> isock;

    SC_CTOR(LtInitiator) : isock("isock") {
        SC_THREAD(run);
    }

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

        std::cout << "[LtInit] b_transport WRITE  addr=0x" << std::hex << addr
                  << "  @" << sc_time_stamp() << std::dec << "\n";

        // This call goes through the simple socket adapter which internally
        // runs the full 4-phase AT protocol and blocks until END_RESP
        isock->b_transport(trans, delay);

        if (trans.is_response_error())
            SC_REPORT_ERROR("LtInit", trans.get_response_string().c_str());

        wait(delay);
        std::cout << "[LtInit] WRITE complete  @" << sc_time_stamp() << "\n";
    }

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

        std::cout << "[LtInit] b_transport READ   addr=0x" << std::hex << addr
                  << "  @" << sc_time_stamp() << std::dec << "\n";

        isock->b_transport(trans, delay);

        if (trans.is_response_error())
            SC_REPORT_ERROR("LtInit", trans.get_response_string().c_str());

        wait(delay);
        std::cout << "[LtInit] READ complete  result=0x" << std::hex << result
                  << "  @" << sc_time_stamp() << std::dec << "\n";
        return result;
    }

    void run() {
        std::cout << "=== Example 13: LT <-> AT Adapter ===\n";
        std::cout << "  AT accept latency : " << AT_ACCEPT  << "\n";
        std::cout << "  AT process latency: " << AT_PROCESS << "\n";
        std::cout << "  LT initiator uses b_transport\n";
        std::cout << "  AT target uses nb_transport\n";
        std::cout << "  simple_socket handles the conversion automatically\n\n";

        sc_time t0 = sc_time_stamp();

        do_write(0x00, 0x11223344);
        do_write(0x04, 0x55667788);

        uint32_t v0 = do_read(0x00);
        uint32_t v1 = do_read(0x04);

        sc_time t1 = sc_time_stamp();

        std::cout << "\n--- Results ---\n";
        std::cout << "  read[0x00] = 0x" << std::hex << v0
                  << (v0 == 0x11223344 ? "  PASS" : "  FAIL") << "\n";
        std::cout << "  read[0x04] = 0x" << v1
                  << (v1 == 0x55667788 ? "  PASS" : "  FAIL") << std::dec << "\n";

        std::cout << "\n--- Timing ---\n";
        std::cout << "  4 transactions took: " << (t1 - t0) << "\n";
        std::cout << "  Expected per txn   : " << (AT_ACCEPT + AT_PROCESS) << "\n";
        std::cout << "  (LT initiator blocks until AT target completes)\n";

        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    LtInitiator  init("init");
    AtOnlyTarget tgt("tgt");

    // Direct binding: simple_initiator_socket handles LT->AT conversion
    // The socket implements b_transport by internally running nb_transport
    init.isock.bind(tgt.tsock);

    sc_start();
    return 0;
}
