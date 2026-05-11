#include "Mux_tb.h"

void Mux_tb::Mux_stimuli() {
    while (true) {
        // sel=0, all inputs false -> out=false
        sel.write(0); in0.write(false); in1.write(false); in2.write(false); in3.write(false);
        wait(10, SC_NS);

        // sel=0, in0=true -> out=true
        sel.write(0); in0.write(true);  in1.write(false); in2.write(false); in3.write(false);
        wait(10, SC_NS);

        // sel=1, in1=true -> out=true
        sel.write(1); in0.write(false); in1.write(true);  in2.write(false); in3.write(false);
        wait(10, SC_NS);

        // sel=1, in1=false -> out=false
        sel.write(1); in0.write(true);  in1.write(false); in2.write(false); in3.write(false);
        wait(10, SC_NS);

        // sel=2, in2=true -> out=true
        sel.write(2); in0.write(false); in1.write(false); in2.write(true);  in3.write(false);
        wait(10, SC_NS);

        // sel=2, in2=false -> out=false
        sel.write(2); in0.write(true);  in1.write(true);  in2.write(false); in3.write(false);
        wait(10, SC_NS);

        // sel=3, in3=true -> out=true
        sel.write(3); in0.write(false); in1.write(false); in2.write(false); in3.write(true);
        wait(10, SC_NS);

        // sel=3, in3=false -> out=false
        sel.write(3); in0.write(true);  in1.write(true);  in2.write(true);  in3.write(false);
        wait(10, SC_NS);
    }
}
