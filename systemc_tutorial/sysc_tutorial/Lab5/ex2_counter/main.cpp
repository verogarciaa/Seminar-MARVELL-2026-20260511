#include <systemc.h>
#include "top.h"

int sc_main(int argc, char* argv[]) {

    sc_report_handler::set_actions("/IEEE_Std_1666/deprecated", SC_DO_NOTHING);
    sc_set_time_resolution(1, SC_NS);

    // Instantiate the top-level module (contains counter + testbench)
    top *top_inst = new top("top_inst");

    // Create VCD trace file — trace signals from inside top
    sc_trace_file *tf = sc_create_vcd_trace_file("trace_counter");
    sc_trace(tf, top_inst->clk_sig,   "clk");
    sc_trace(tf, top_inst->reset_sig, "reset");
    sc_trace(tf, top_inst->count_sig, "count");
    sc_trace(tf, top_inst->q_sig,     "q");

    // Run simulation
    sc_start(500, SC_NS);
    std::cout << " Finish Simulation\n";

    sc_close_vcd_trace_file(tf);
    return 0;
}
