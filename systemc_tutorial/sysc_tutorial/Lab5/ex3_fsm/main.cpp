#include <systemc.h>
#include "fsm.h"
#include "fsm_tb.h"

int sc_main(int argc, char* argv[]) {

    sc_report_handler::set_actions("/IEEE_Std_1666/deprecated", SC_DO_NOTHING);
    sc_set_time_resolution(1, SC_NS);

    // Signals connecting testbench and FSM
    sc_signal<bool> clk_s, reset_s, a_s, b_s, open_s;

    // Testbench instance
    fsm_tb *tb_inst = new fsm_tb("fsm_tb");
    tb_inst->clk(clk_s);
    tb_inst->reset(reset_s);
    tb_inst->a(a_s);
    tb_inst->b(b_s);

    // FSM instance
    fsm *fsm_inst = new fsm("fsm");
    fsm_inst->clk(clk_s);
    fsm_inst->reset(reset_s);
    fsm_inst->a(a_s);
    fsm_inst->b(b_s);
    fsm_inst->open(open_s);

    // VCD trace file
    sc_trace_file *tf = sc_create_vcd_trace_file("trace_fsm");
    sc_trace(tf, clk_s,   "clk");
    sc_trace(tf, reset_s, "reset");
    sc_trace(tf, a_s,     "a");
    sc_trace(tf, b_s,     "b");
    sc_trace(tf, open_s,  "open");

    // Run simulation
    sc_start(1000, SC_NS);
    std::cout << " Finish Simulation\n";

    sc_close_vcd_trace_file(tf);
    return 0;
}
