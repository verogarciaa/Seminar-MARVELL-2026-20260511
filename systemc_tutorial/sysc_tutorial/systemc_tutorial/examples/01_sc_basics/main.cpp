// =============================================================================
// Example 01 - SystemC Refresher: Modules, Ports, Processes
// Covers: SC_MODULE, SC_CTOR, SC_THREAD, SC_METHOD, sc_event,
//         wait(time), wait(event), sc_time_stamp(), cooperative scheduling
// =============================================================================
#include <systemc>
#include <iostream>
#include <iomanip>

using namespace sc_core;

// -----------------------------------------------------------------------------
// A simple producer: fires an event every 20 ns, 5 times
// -----------------------------------------------------------------------------
SC_MODULE(Producer) {
    sc_out<int>  data_out;
    sc_out<bool> valid_out;

    SC_CTOR(Producer) {
        SC_THREAD(produce);
    }

    void produce() {
        valid_out.write(false);
        data_out.write(0);

        for (int i = 1; i <= 5; ++i) {
            wait(20, SC_NS);                    // suspend for 20 ns
            data_out.write(i * 10);
            valid_out.write(true);
            std::cout << "[Producer] @" << sc_time_stamp()
                      << "  sent data=" << i * 10 << "\n";
            wait(1, SC_NS);                     // pulse valid for 1 ns
            valid_out.write(false);
        }
        std::cout << "[Producer] done @" << sc_time_stamp() << "\n";
    }
};

// -----------------------------------------------------------------------------
// A consumer: SC_METHOD triggered on valid rising edge
// SC_METHOD cannot call wait() - it re-runs on every trigger
// -----------------------------------------------------------------------------
SC_MODULE(Consumer) {
    sc_in<int>  data_in;
    sc_in<bool> valid_in;

    SC_CTOR(Consumer) {
        SC_METHOD(consume);
        sensitive << valid_in.pos();  // trigger on rising edge of valid
        dont_initialize();
    }

    void consume() {
        // SC_METHOD: no wait() allowed, runs to completion each time
        std::cout << "[Consumer] @" << sc_time_stamp()
                  << "  received data=" << data_in.read() << "\n";
    }
};

// -----------------------------------------------------------------------------
// A timer: demonstrates sc_event and wait(event)
// -----------------------------------------------------------------------------
SC_MODULE(Timer) {
    sc_event tick_event;

    SC_CTOR(Timer) {
        SC_THREAD(ticker);
        SC_THREAD(listener);
    }

    void ticker() {
        for (int i = 0; i < 3; ++i) {
            wait(30, SC_NS);
            std::cout << "[Timer]    @" << sc_time_stamp()
                      << "  tick! (notifying event)\n";
            tick_event.notify();            // immediate notification
        }
    }

    void listener() {
        while (true) {
            wait(tick_event);               // suspend until event fires
            std::cout << "[Timer]    @" << sc_time_stamp()
                      << "  listener woke up\n";
        }
    }
};

// -----------------------------------------------------------------------------
// Demonstrate the cooperative scheduling rule:
// A thread that never calls wait() will hang the simulation.
// This module shows a thread that DOES yield correctly.
// -----------------------------------------------------------------------------
SC_MODULE(CoopDemo) {
    SC_CTOR(CoopDemo) {
        SC_THREAD(cooperative_thread);
    }

    void cooperative_thread() {
        std::cout << "[CoopDemo] @" << sc_time_stamp()
                  << "  starting - will yield every 15 ns\n";
        for (int i = 0; i < 4; ++i) {
            wait(15, SC_NS);    // MUST call wait() to let other processes run
            std::cout << "[CoopDemo] @" << sc_time_stamp()
                      << "  step " << i << "\n";
        }
        std::cout << "[CoopDemo] @" << sc_time_stamp() << "  done\n";
    }
};

// -----------------------------------------------------------------------------
// sc_main: wire everything up and run
// -----------------------------------------------------------------------------
int sc_main(int /*argc*/, char* /*argv*/[]) {
    std::cout << "=== Example 01: SystemC Refresher ===\n\n";

    // Signals connecting Producer <-> Consumer
    sc_signal<int>  data_sig;
    sc_signal<bool> valid_sig;

    Producer  prod("prod");
    Consumer  cons("cons");
    Timer     tmr("tmr");
    CoopDemo  coop("coop");

    // Port binding
    prod.data_out(data_sig);
    prod.valid_out(valid_sig);
    cons.data_in(data_sig);
    cons.valid_in(valid_sig);

    std::cout << "Simulation start time: " << sc_time_stamp() << "\n\n";

    sc_start(120, SC_NS);   // run for 120 ns

    std::cout << "\nSimulation end time: " << sc_time_stamp() << "\n";
    std::cout << "\nKey rules demonstrated:\n";
    std::cout << "  1. SC_THREAD can call wait() - suspends and resumes\n";
    std::cout << "  2. SC_METHOD cannot call wait() - re-runs on trigger\n";
    std::cout << "  3. sc_event: notify() schedules, wait(event) suspends\n";
    std::cout << "  4. Cooperative: kernel runs only when all threads yield\n";
    return 0;
}
