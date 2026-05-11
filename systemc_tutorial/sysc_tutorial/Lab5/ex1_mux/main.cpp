#include <systemc.h>
#include "Mux.h"
#include "Mux_tb.h"

int sc_main(int argc, char* argv[]) {

    sc_report_handler::set_actions("/IEEE_Std_1666/deprecated", SC_DO_NOTHING);
    sc_set_time_resolution(1, SC_NS);

    // Signals connecting testbench and multiplexer
    sc_signal<unsigned int> sel_tb;
    sc_signal<bool> in0_tb, in1_tb, in2_tb, in3_tb;
    sc_signal<bool> out0_tb;

    // Testbench instance and port mapping
    Mux_tb *Mux_tb_inst = new Mux_tb("Mux_tb");
    Mux_tb_inst->sel(sel_tb);
    Mux_tb_inst->in0(in0_tb);
    Mux_tb_inst->in1(in1_tb);
    Mux_tb_inst->in2(in2_tb);
    Mux_tb_inst->in3(in3_tb);

    // Multiplexer instance and port mapping
    Mux *Mux_inst = new Mux("Mux");
    Mux_inst->sel(sel_tb);
    Mux_inst->in0(in0_tb);
    Mux_inst->in1(in1_tb);
    Mux_inst->in2(in2_tb);
    Mux_inst->in3(in3_tb);
    Mux_inst->out0(out0_tb);

    // Create VCD trace file
    sc_trace_file *tf = sc_create_vcd_trace_file("trace_mux");
    sc_trace(tf, sel_tb,  "sel");
    sc_trace(tf, in0_tb,  "in0");
    sc_trace(tf, in1_tb,  "in1");
    sc_trace(tf, in2_tb,  "in2");
    sc_trace(tf, in3_tb,  "in3");
    sc_trace(tf, out0_tb, "out0");

    // Start simulation
    sc_start(500, SC_NS);
    std::cout << " Finish Simulation\n";

    sc_close_vcd_trace_file(tf);
    return 0;
}
