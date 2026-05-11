#ifndef MUX_TB_H
#define MUX_TB_H
#include <systemc.h>

SC_MODULE(Mux_tb)
{
public:
    sc_out<unsigned int> sel;
    sc_out<bool> in0;
    sc_out<bool> in1;
    sc_out<bool> in2;
    sc_out<bool> in3;

    SC_CTOR(Mux_tb) {
        SC_THREAD(Mux_stimuli);
    }

    void Mux_stimuli();
};

#endif
