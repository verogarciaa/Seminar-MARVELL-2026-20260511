#ifndef TOP_H
#define TOP_H
#include <systemc.h>
#include "counter.h"
#include "tb_counter.h"

class top : public sc_module {
public:
    sc_signal<bool> clk_sig;
    sc_signal<bool> count_sig;
    sc_signal<bool> reset_sig;
    sc_signal<int>  q_sig;

    counter   uut;   // Counter instance
    testbench tb;    // Testbench instance

    top(sc_module_name nm) : sc_module(nm), uut("uut"), tb("tb") {
        // Connect testbench outputs to signals
        tb.clk(clk_sig);
        tb.reset(reset_sig);
        tb.count(count_sig);

        // Connect counter inputs/outputs to signals
        uut.clk(clk_sig);
        uut.reset(reset_sig);
        uut.count(count_sig);
        uut.q(q_sig);
    }
};

#endif
