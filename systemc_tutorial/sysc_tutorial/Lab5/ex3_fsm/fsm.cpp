#include "fsm.h"

// Sequential process: update current state on clock edge (reset is async high)
void fsm::Update_State() {
    if (reset.read() == true)
        CURRENT_STATE = STATE_Reset;
    else
        CURRENT_STATE = NEXT_STATE;
}

// Combinational process: compute next state and output from current state + inputs
void fsm::Next_State_Proc() {
    // Default output: door closed
    open.write(false);

    switch (CURRENT_STATE) {

        case STATE_Reset:
            if      (a.read() == 1) NEXT_STATE = STATE_A;
            else if (b.read() == 1) NEXT_STATE = STATE_B;
            else                    NEXT_STATE = STATE_Reset;
            break;

        case STATE_A:   // pressed A once
            if      (a.read() == 1) NEXT_STATE = STATE_AA;
            else if (b.read() == 1) NEXT_STATE = STATE_AB;
            else                    NEXT_STATE = STATE_A;
            break;

        case STATE_AA:  // pressed A twice
            if      (b.read() == 1) NEXT_STATE = STATE_AAB;
            else                    NEXT_STATE = STATE_AA;
            break;

        case STATE_B:   // pressed B once
            if      (a.read() == 1) NEXT_STATE = STATE_AB;
            else if (b.read() == 1) NEXT_STATE = STATE_BB;
            else                    NEXT_STATE = STATE_B;
            break;

        case STATE_BB:  // pressed B twice
            if      (a.read() == 1) NEXT_STATE = STATE_ABB;
            else                    NEXT_STATE = STATE_BB;
            break;

        case STATE_AB:  // pressed A once + B once
            if      (a.read() == 1) NEXT_STATE = STATE_AAB;
            else if (b.read() == 1) NEXT_STATE = STATE_ABB;
            else                    NEXT_STATE = STATE_AB;
            break;

        case STATE_ABB: // pressed A once + B twice
            if      (a.read() == 1) NEXT_STATE = STATE_AABB;
            else                    NEXT_STATE = STATE_ABB;
            break;

        case STATE_AAB: // pressed A twice + B once
            if      (b.read() == 1) NEXT_STATE = STATE_AABB;
            else                    NEXT_STATE = STATE_AAB;
            break;

        case STATE_AABB: // A twice + B twice -> OPEN
            open.write(true);
            NEXT_STATE = STATE_AABB; // stays open until reset
            break;

        default:
            NEXT_STATE = CURRENT_STATE;
            break;
    }
}
