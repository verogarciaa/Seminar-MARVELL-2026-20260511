// =============================================================================
// ex4_fsm_smbus/main.cpp
// Top-level: FSM + FsmBridge + SmBusWrapperDevice
//
// Command-line options:
//   --lt  : use LT modeling style (default)
//   --at  : use AT modeling style
// =============================================================================
#define SC_INCLUDE_DYNAMIC_PROCESSES
#include <systemc.h>
#include <tlm>
#include <string>
#include <iostream>

#include "fsm.h"
#include "fsm_tb.h"
#include "smbus_wrapper.h"
#include "fsm_bridge.h"

int sc_main(int argc, char* argv[]) {
    //sc_report_handler::set_actions("/IEEE_Std_1666/deprecated", SC_DO_NOTHING);
    sc_set_time_resolution(1, SC_NS);

    // Parse --lt / --at
    smbus::ModelingStyle style = smbus::ModelingStyle::LT;
    for (int i = 1; i < argc; i++) {
        std::string arg(argv[i]);
        if (arg == "--at" || arg == "-at") style = smbus::ModelingStyle::AT;
        if (arg == "--lt" || arg == "-lt") style = smbus::ModelingStyle::LT;
    }

    std::cout << "=== ex4 FSM + SMBus Wrapper ===\n";
    std::cout << "Style: " << (style == smbus::ModelingStyle::LT ? "LT" : "AT") << "\n\n";

    // Timing JSON path (relative to smbus_test folder)
    std::string timing_json = "../smbus_test/smbus_timing.json";

    // -------------------------------------------------------------------------
    // Signals
    // -------------------------------------------------------------------------
    sc_signal<bool> clk_s, reset_s, a_s, b_s, open_s;
    sc_signal<bool> bridge_reset_s;  // bridge -> FSM reset

    // Combined reset: OR of testbench reset and bridge reset
    // We use a simple signal and let the bridge drive it when needed.
    // The FSM reset input is connected to bridge_reset_s;
    // the testbench drives reset_s which is OR'd via a helper signal.
    sc_signal<bool> fsm_reset_s;  // actual reset to FSM

    // -------------------------------------------------------------------------
    // Instantiate modules
    // -------------------------------------------------------------------------

    // Testbench
    fsm_tb* tb = new fsm_tb("fsm_tb");
    tb->clk(clk_s);
    tb->reset(reset_s);
    tb->a(a_s);
    tb->b(b_s);

    // FSM (reset driven by OR of tb reset and bridge reset)
    fsm* fsm_inst = new fsm("fsm");
    fsm_inst->clk(clk_s);
    fsm_inst->reset(fsm_reset_s);
    fsm_inst->a(a_s);
    fsm_inst->b(b_s);
    fsm_inst->open(open_s);

    // SMBus Wrapper Device
    SmBusWrapperDevice* wrapper = new SmBusWrapperDevice("smbus_wrapper",
                                                          style,
                                                          timing_json);

    // FSM Bridge
    FsmBridge* bridge = new FsmBridge("fsm_bridge", fsm_inst);
    bridge->fsm_reset_out(bridge_reset_s);

    // Connect bridge initiator socket to wrapper target socket
    bridge->initiator_socket.bind(wrapper->target_socket);

    // -------------------------------------------------------------------------
    // OR combiner for FSM reset: fsm_reset_s = reset_s | bridge_reset_s
    // Implemented as an SC_METHOD
    // -------------------------------------------------------------------------
    // We use a small lambda-style module via SC_METHOD on a helper
    // Since we can't easily do inline SC_METHOD, we use a simple approach:
    // drive fsm_reset_s from a process sensitive to both reset signals.
    struct ResetOr : sc_module {
        sc_in<bool>  in_tb;
        sc_in<bool>  in_bridge;
        sc_out<bool> out_reset;
        SC_CTOR(ResetOr) {
            SC_METHOD(combine);
            sensitive << in_tb << in_bridge;
        }
        void combine() { out_reset.write(in_tb.read() || in_bridge.read()); }
    };

    ResetOr* reset_or = new ResetOr("reset_or");
    reset_or->in_tb(reset_s);
    reset_or->in_bridge(bridge_reset_s);
    reset_or->out_reset(fsm_reset_s);

    // -------------------------------------------------------------------------
    // VCD trace
    // -------------------------------------------------------------------------
    sc_trace_file* tf = sc_create_vcd_trace_file("trace_ex4");
    sc_trace(tf, clk_s,          "clk");
    sc_trace(tf, reset_s,        "reset_tb");
    sc_trace(tf, bridge_reset_s, "reset_bridge");
    sc_trace(tf, fsm_reset_s,    "reset_fsm");
    sc_trace(tf, a_s,            "a");
    sc_trace(tf, b_s,            "b");
    sc_trace(tf, open_s,         "open");

    // --- SMBusController signals ---
    sc_trace(tf, wrapper->m_ctrl->sig_smbclk,   "smbuscontroller.smbclk");
    sc_trace(tf, wrapper->m_ctrl->sig_smbdat,   "smbuscontroller.smbdat");
    sc_trace(tf, wrapper->m_ctrl->sig_busy,     "smbuscontroller.busy");
    sc_trace(tf, wrapper->m_ctrl->sig_arb_lost, "smbuscontroller.arb_lost");
    sc_trace(tf, wrapper->m_ctrl->sig_addr,     "smbuscontroller.addr");
    sc_trace(tf, wrapper->m_ctrl->sig_data,     "smbuscontroller.data");

    // --- SMBusSlave signals ---
    sc_trace(tf, wrapper->m_slave->sig_smbclk, "smbusslave.smbclk");
    sc_trace(tf, wrapper->m_slave->sig_smbdat, "smbusslave.smbdat");
    sc_trace(tf, wrapper->m_slave->sig_busy,   "smbusslave.busy");
    sc_trace(tf, wrapper->m_slave->sig_ack,    "smbusslave.ack");
    sc_trace(tf, wrapper->m_slave->sig_addr,   "smbusslave.addr");
    sc_trace(tf, wrapper->m_slave->sig_data,   "smbusslave.data");
    sc_trace(tf, wrapper->m_slave->sig_reg,    "smbusslave.reg");

    // -------------------------------------------------------------------------
    // Run
    // -------------------------------------------------------------------------
    sc_start(3, SC_MS);
    std::cout << "\nFinish Simulation at " << sc_time_stamp() << "\n";

    sc_close_vcd_trace_file(tf);
    return 0;
}
