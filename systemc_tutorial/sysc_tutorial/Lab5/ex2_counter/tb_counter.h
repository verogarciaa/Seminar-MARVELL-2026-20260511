#ifndef TB_COUNTER_H
#define TB_COUNTER_H
#include <systemc.h>

SC_MODULE(testbench)
{
public:
    sc_out<bool> clk;
    sc_out<bool> count;
    sc_out<bool> reset;

    SC_CTOR(testbench) {
        SC_THREAD(clk_gen);
        SC_THREAD(stimuli);
    }

    void clk_gen();
    void stimuli();
};

#endif
