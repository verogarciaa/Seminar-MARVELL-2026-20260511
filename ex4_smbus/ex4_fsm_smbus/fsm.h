// =============================================================================
// ex4_fsm_smbus/fsm.h
// FSM module - same logic as ex3, extended with:
//   - key_data: 16-bit word accumulating the button sequence as 0xAABB
//   - open_event: sc_event notified once when AABB state is first reached
// =============================================================================
#ifndef FSM_H
#define FSM_H
#include <systemc.h>

// State encoding (same as ex3)
#define STATE_Reset 0
#define STATE_A     1
#define STATE_AA    2
#define STATE_B     3
#define STATE_BB    4
#define STATE_AB    5
#define STATE_ABB   6
#define STATE_AAB   7
#define STATE_AABB  8   // OPEN

SC_MODULE(fsm)
{
    int CURRENT_STATE;
    int NEXT_STATE;

    // --- Extension: accumulated key data (2-byte word) ---
    // Each button press shifts in the button code:
    //   A = 0xAA, B = 0xBB
    // So pressing A,A,B,B yields 0xAABB stored as a 16-bit word.
    uint16_t key_data;

    // Notified once when open goes true (edge detect)
    sc_core::sc_event open_event;

public:
    sc_in<bool>  a;
    sc_in<bool>  b;
    sc_in<bool>  clk;
    sc_in<bool>  reset;
    sc_out<bool> open;

    SC_CTOR(fsm) : key_data(0) {
        SC_METHOD(Update_State);
        sensitive << clk.pos();
        reset_signal_is(reset, true);

        SC_METHOD(Next_State_Proc);
        sensitive << a << b << clk.pos();
    }

    void Update_State();
    void Next_State_Proc();
};

#endif
