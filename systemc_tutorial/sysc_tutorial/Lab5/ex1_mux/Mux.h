#ifndef MUX_H
#define MUX_H
#include <systemc.h>

SC_MODULE(Mux)
{
public:
    // Selection signal (0-3 selects one of four inputs)
    sc_in<unsigned int> sel;

    // Four boolean data inputs
    sc_in<bool> in0;
    sc_in<bool> in1;
    sc_in<bool> in2;
    sc_in<bool> in3;

    // Single boolean output
    sc_out<bool> out0;

    SC_CTOR(Mux) {
        SC_METHOD(Mux_Behaviour);
        sensitive << sel << in0 << in1 << in2 << in3;
    }

    void Mux_Behaviour();
};

#endif
