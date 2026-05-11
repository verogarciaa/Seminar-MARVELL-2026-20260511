#ifndef FSM_H
#define FSM_H
#include <systemc.h>

// State encoding for the locker FSM
// Door opens (L=1) only when both A and B have been pressed twice each (any order)
#define STATE_Reset 0
#define STATE_A     1   // one A pressed
#define STATE_AA    2   // two A pressed
#define STATE_B     3   // one B pressed
#define STATE_BB    4   // two B pressed
#define STATE_AB    5   // one A + one B
#define STATE_ABB   6   // one A + two B
#define STATE_AAB   7   // two A + one B
#define STATE_AABB  8   // two A + two B -> OPEN

SC_MODULE(fsm)
{
    int CURRENT_STATE;
    int NEXT_STATE;

public:
    sc_in<bool>  a;
    sc_in<bool>  b;
    sc_in<bool>  clk;
    sc_in<bool>  reset;
    sc_out<bool> open;

    SC_CTOR(fsm) {
        // Update_State: sequential, triggered on clock edge; reset is async
        SC_METHOD(Update_State);
        sensitive << clk.pos();
        reset_signal_is(reset, true);

        // Next_State_Proc: combinational, sensitive to inputs
        SC_METHOD(Next_State_Proc);
        sensitive << a << b << clk.pos();
    }

    void Update_State();
    void Next_State_Proc();
};

#endif
