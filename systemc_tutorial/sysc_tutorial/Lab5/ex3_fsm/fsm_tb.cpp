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
    // Helper: press a button for one clock cycle then release
    // Initial state: reset everything
    reset.write(true);
    a.write(false);
    b.write(false);
    wait(20, SC_NS);
    reset.write(false);
    wait(20, SC_NS);

    // --- Sequence 1: A, A, B, B  (should open) ---
    a.write(true);  b.write(false); wait(20, SC_NS); // press A
    a.write(false); b.write(false); wait(20, SC_NS); // release
    a.write(true);  b.write(false); wait(20, SC_NS); // press A again
    a.write(false); b.write(false); wait(20, SC_NS); // release
    a.write(false); b.write(true);  wait(20, SC_NS); // press B
    a.write(false); b.write(false); wait(20, SC_NS); // release
    a.write(false); b.write(true);  wait(20, SC_NS); // press B again -> OPEN
    a.write(false); b.write(false); wait(20, SC_NS); // release

    // Verify open stays high, then reset
    wait(20, SC_NS);
    reset.write(true);
    wait(20, SC_NS);
    reset.write(false);
    wait(20, SC_NS);

    // --- Sequence 2: B, A, B, A  (interleaved, should open) ---
    a.write(false); b.write(true);  wait(20, SC_NS); // press B
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS); // press A
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS); // press B again
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS); // press A again -> OPEN
    a.write(false); b.write(false); wait(20, SC_NS);

    wait(20, SC_NS);
    reset.write(true);
    wait(20, SC_NS);
    reset.write(false);
    wait(20, SC_NS);

    // --- Sequence 3: A, B, A, B  (interleaved, should open) ---
    a.write(true);  b.write(false); wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(true);  b.write(false); wait(20, SC_NS);
    a.write(false); b.write(false); wait(20, SC_NS);
    a.write(false); b.write(true);  wait(20, SC_NS); // -> OPEN
    a.write(false); b.write(false); wait(20, SC_NS);

    wait(40, SC_NS);
    sc_stop();
}
