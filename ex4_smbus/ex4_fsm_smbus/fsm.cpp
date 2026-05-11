// =============================================================================
// ex4_fsm_smbus/fsm.cpp
// FSM logic - same as ex3 + key_data accumulation + open_event notification
// =============================================================================
#include "fsm.h"

void fsm::Update_State() {
    if (reset.read() == true) {
        CURRENT_STATE = STATE_Reset;
        key_data = 0;
    } else {
        CURRENT_STATE = NEXT_STATE;
    }
}

void fsm::Next_State_Proc() {
    open.write(false);

    switch (CURRENT_STATE) {

        case STATE_Reset:
            if      (a.read() == 1) { NEXT_STATE = STATE_A;  key_data = (key_data << 4) | 0xA; }
            else if (b.read() == 1) { NEXT_STATE = STATE_B;  key_data = (key_data << 4) | 0xB; }
            else                      NEXT_STATE = STATE_Reset;
            break;

        case STATE_A:
            if      (a.read() == 1) { NEXT_STATE = STATE_AA; key_data = (key_data << 4) | 0xA; }
            else if (b.read() == 1) { NEXT_STATE = STATE_AB; key_data = (key_data << 4) | 0xB; }
            else                      NEXT_STATE = STATE_A;
            break;

        case STATE_AA:
            if      (b.read() == 1) { NEXT_STATE = STATE_AAB; key_data = (key_data << 4) | 0xB; }
            else                      NEXT_STATE = STATE_AA;
            break;

        case STATE_B:
            if      (a.read() == 1) { NEXT_STATE = STATE_AB; key_data = (key_data << 4) | 0xA; }
            else if (b.read() == 1) { NEXT_STATE = STATE_BB; key_data = (key_data << 4) | 0xB; }
            else                      NEXT_STATE = STATE_B;
            break;

        case STATE_BB:
            if      (a.read() == 1) { NEXT_STATE = STATE_ABB; key_data = (key_data << 4) | 0xA; }
            else                      NEXT_STATE = STATE_BB;
            break;

        case STATE_AB:
            if      (a.read() == 1) { NEXT_STATE = STATE_AAB; key_data = (key_data << 4) | 0xA; }
            else if (b.read() == 1) { NEXT_STATE = STATE_ABB; key_data = (key_data << 4) | 0xB; }
            else                      NEXT_STATE = STATE_AB;
            break;

        case STATE_ABB:
            if      (a.read() == 1) { NEXT_STATE = STATE_AABB; key_data = (key_data << 4) | 0xA; }
            else                      NEXT_STATE = STATE_ABB;
            break;

        case STATE_AAB:
            if      (b.read() == 1) { NEXT_STATE = STATE_AABB; key_data = (key_data << 4) | 0xB; }
            else                      NEXT_STATE = STATE_AAB;
            break;

        case STATE_AABB:
            open.write(true);
            // Notify open_event only once (first time we enter this state)
            // The bridge will consume it and reset the FSM via the reset signal.
            open_event.notify(sc_core::SC_ZERO_TIME);
            NEXT_STATE = STATE_AABB;
            break;

        default:
            NEXT_STATE = CURRENT_STATE;
            break;
    }
}
