#include "tb_counter.h"

void testbench::clk_gen() {
    while (true) {
        clk.write(true);
        wait(10, SC_NS);
        clk.write(false);
        wait(10, SC_NS);
    }
}

void testbench::stimuli() {
    while (true) {
        // Reset the counter
        reset.write(true);
        count.write(false);
        wait(10, SC_NS);

        // Release reset, start counting
        reset.write(false);
        count.write(true);
        wait(100, SC_NS);

        // Pause counting
        count.write(false);
        wait(40, SC_NS);

        // Resume counting
        count.write(true);
        wait(80, SC_NS);

        // Reset again mid-count
        reset.write(true);
        wait(20, SC_NS);

        reset.write(false);
        count.write(true);
        wait(100, SC_NS);

        count.write(false);
        wait(50, SC_NS);
    }
}
