#ifndef FSM_TB_H
#define FSM_TB_H
#include <systemc.h>

SC_MODULE(fsm_tb)
{
public:
    sc_out<bool> clk;
    sc_out<bool> reset;
    sc_out<bool> a;
    sc_out<bool> b;

    SC_CTOR(fsm_tb) {
        SC_THREAD(clk_gen);
        SC_THREAD(stimuli);
    }

    void clk_gen();
    void stimuli();
};

#endif
