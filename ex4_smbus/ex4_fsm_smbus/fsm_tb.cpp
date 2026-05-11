// =============================================================================
// ex4_fsm_smbus/fsm_tb.cpp
// Testbench stimuli - same sequences as ex3 (A,A,B,B then B,A,B,A then A,B,A,B)
// The bridge will auto-reset the FSM after each open, so sequences run cleanly.
// We add extra wait time after each sequence to allow the SMBus transaction
// to complete before the next sequence starts.
// =============================================================================
#include "fsm_tb.h"

void fsm_tb::clk_gen() {
    while (true) {
        clk.write(true);
        wait(10, SC_NS);
        clk.write(false);
        wait(10, SC_NS);
    }
}

void fsm_tb::stimuli() {
    // Initial reset
    reset.write(true);
    a.write(false);
    b.write(false);
    wait(40, SC_NS);
    reset.write(false);
    wait(20, SC_NS);

    // --- Sequence 1: A, A, B, B -> key_data = 0xAABB -> WRITE to SMBus ---
    a.write(true);  b.write(false); wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS);  // -> OPEN
    a.write(false); b.write(false); wait(20, SC_NS);

    // Wait for bridge to process (SMBus transaction takes ~ms in LT)
    wait(500, SC_US);

    // --- Sequence 2: A, A, B, B again -> key_data = 0xAABB -> READ from SMBus ---
    // (bridge auto-reset the FSM, so we just drive buttons again)
    a.write(true);  b.write(false); wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS);  // -> OPEN -> READ -> OK?
    a.write(false); b.write(false); wait(20, SC_NS);

    wait(500, SC_US);

    // --- Sequence 3: B, A, B, A -> key_data = 0xBABA -> WRITE ---
    a.write(false); b.write(true);  wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS);  // -> OPEN
    a.write(false); b.write(false); wait(20, SC_NS);

    wait(500, SC_US);

    // --- Sequence 4: B, A, B, A again -> key_data = 0xBABA -> READ -> OK? ---
    a.write(false); b.write(true);  wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS);  // -> OPEN -> READ -> OK?
    a.write(false); b.write(false); wait(20, SC_NS);

    wait(500, SC_US);

    sc_stop();
}
