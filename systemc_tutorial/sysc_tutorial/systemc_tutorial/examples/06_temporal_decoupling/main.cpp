// =============================================================================
// Example 06 - Temporal Decoupling
//
// Demonstrates the difference between tight coupling (wait after every
// transaction) and temporal decoupling (run ahead by a quantum, sync only
// when the quantum is exhausted).
//
// CLI switches:
//   --coupled              Run WITHOUT temporal decoupling (wait per transaction)
//   --decoupled            Run WITH    temporal decoupling (wait per quantum)
//   --quantum  <ns>        Quantum size in nanoseconds (default: 200)
//   --trans    <n>         Number of transactions      (default: 40)
//   --latency  <ns>        Per-transaction latency in ns (default: 10)
//
// Usage examples:
//   ./06_temporal_decoupling --coupled
//   ./06_temporal_decoupling --decoupled
//   ./06_temporal_decoupling --decoupled --quantum 50 --trans 20
//
// Both modes produce identical final simulation time and identical memory
// contents.  The only difference is the number of kernel synchronisation
// points (wait() calls), which is printed at the end.
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/tlm_quantumkeeper.h>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <cstdlib>
#include <string>
#include <stdexcept>

using namespace sc_core;

// =============================================================================
// Runtime configuration (filled from argv before sc_main elaborates modules)
// =============================================================================
struct Config {
    bool     decoupled;       // true = TD, false = coupled
    int      n_trans;         // number of transactions
    uint64_t latency_ns;      // per-transaction latency
    uint64_t quantum_ns;      // quantum (only relevant in TD mode)
};

// =============================================================================
// Memory target
// Annotates delay with the configured per-transaction latency.
// Also records how many b_transport calls it receives (for verification).
// =============================================================================
SC_MODULE(Memory) {
    tlm_utils::simple_target_socket<Memory> tsock;
    static const unsigned MEM_SIZE = 4096;
    uint8_t  mem[MEM_SIZE];
    uint64_t latency_ns;
    int      call_count;

    SC_CTOR(Memory) : tsock("tsock"), latency_ns(10), call_count(0) {
        tsock.register_b_transport(this, &Memory::b_transport);
        memset(mem, 0, MEM_SIZE);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        ++call_count;
        uint64_t     addr = trans.get_address();
        unsigned int len  = trans.get_data_length();
        uint8_t*     ptr  = trans.get_data_ptr();

        if (addr + len > MEM_SIZE) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
            memcpy(mem + addr, ptr, len);
        else
            memcpy(ptr, mem + addr, len);

        delay += sc_time((double)latency_ns, SC_NS);
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// =============================================================================
// Coupled initiator  (no temporal decoupling)
// Calls wait(delay) after EVERY transaction -> one kernel sync per transaction.
// =============================================================================
SC_MODULE(CoupledInitiator) {
    tlm_utils::simple_initiator_socket<CoupledInitiator> isock;
    int      n_trans;
    int      sync_count;
    int      errors;

    SC_CTOR(CoupledInitiator)
        : isock("isock"), n_trans(40), sync_count(0), errors(0) {
        SC_THREAD(run);
    }

    void run() {
        std::cout << "[COUPLED] start @" << sc_time_stamp() << "\n";

        for (int i = 0; i < n_trans; ++i) {
            uint32_t data = 0xC0DE0000 | (uint32_t)i;
            tlm::tlm_generic_payload trans;
            sc_time delay = SC_ZERO_TIME;

            trans.set_command(tlm::TLM_WRITE_COMMAND);
            trans.set_address((uint64_t)(i % 256) * 4);
            trans.set_data_ptr(reinterpret_cast<uint8_t*>(&data));
            trans.set_data_length(4);
            trans.set_streaming_width(4);
            trans.set_byte_enable_ptr(nullptr);
            trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

            isock->b_transport(trans, delay);

            if (trans.get_response_status() != tlm::TLM_OK_RESPONSE)
                ++errors;

            // Tight coupling: sync with kernel after every single transaction
            wait(delay);
            ++sync_count;

            std::cout << "  [COUPLED] @" << std::setw(10) << sc_time_stamp()
                      << "  tx#" << std::setw(3) << i
                      << "  addr=0x" << std::hex << std::setw(3)
                      << std::setfill('0') << (i % 256) * 4
                      << std::dec << std::setfill(' ')
                      << "  delay=" << delay
                      << "  sync#" << sync_count << "\n";
        }

        std::cout << "\n[COUPLED] done @" << sc_time_stamp()
                  << "  transactions=" << n_trans
                  << "  kernel_syncs=" << sync_count
                  << "  errors=" << errors << "\n";
        sc_stop();
    }
};

// =============================================================================
// Decoupled initiator  (temporal decoupling with tlm_quantumkeeper)
// Runs ahead by up to QUANTUM before syncing with the kernel.
// The quantum is set globally via tlm_quantumkeeper::set_global_quantum().
// =============================================================================
SC_MODULE(DecoupledInitiator) {
    tlm_utils::simple_initiator_socket<DecoupledInitiator> isock;
    int      n_trans;
    uint64_t latency_ns;
    int      sync_count;
    int      errors;

    SC_CTOR(DecoupledInitiator)
        : isock("isock"), n_trans(40), latency_ns(10),
          sync_count(0), errors(0) {
        SC_THREAD(run);
    }

    void run() {
        tlm_utils::tlm_quantumkeeper qk;
        qk.reset();   // local time = 0

        sc_time quantum = tlm_utils::tlm_quantumkeeper::get_global_quantum();

        std::cout << "[DECOUPLED] start @" << sc_time_stamp()
                  << "  quantum=" << quantum << "\n";

        for (int i = 0; i < n_trans; ++i) {
            uint32_t data = 0xC0DE0000 | (uint32_t)i;
            tlm::tlm_generic_payload trans;

            trans.set_command(tlm::TLM_WRITE_COMMAND);
            trans.set_address((uint64_t)(i % 256) * 4);
            trans.set_data_ptr(reinterpret_cast<uint8_t*>(&data));
            trans.set_data_length(4);
            trans.set_streaming_width(4);
            trans.set_byte_enable_ptr(nullptr);
            trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

            // Pass current local time as the delay annotation so the target
            // knows the initiator's local clock offset from sc_time_stamp()
            sc_time delay = qk.get_local_time();
            isock->b_transport(trans, delay);

            if (trans.get_response_status() != tlm::TLM_OK_RESPONSE)
                ++errors;

            // Advance local time by the transaction latency
            qk.inc(sc_time((double)latency_ns, SC_NS));

            bool synced = false;
            if (qk.need_sync()) {
                qk.sync();   // wait() inside - advances sc_time_stamp()
                ++sync_count;
                synced = true;
            }

            std::cout << "  [DECOUPLED] @" << std::setw(10) << sc_time_stamp()
                      << "  local=" << std::setw(10) << qk.get_local_time()
                      << "  tx#" << std::setw(3) << i
                      << "  addr=0x" << std::hex << std::setw(3)
                      << std::setfill('0') << (i % 256) * 4
                      << std::dec << std::setfill(' ')
                      << (synced ? "  <<SYNC>>" : "") << "\n";
        }

        // Final sync: flush any remaining local time
        if (qk.get_local_time() > SC_ZERO_TIME) {
            qk.sync();
            ++sync_count;
        }

        std::cout << "\n[DECOUPLED] done @" << sc_time_stamp()
                  << "  transactions=" << n_trans
                  << "  kernel_syncs=" << sync_count
                  << "  errors=" << errors << "\n";
        sc_stop();
    }
};

// =============================================================================
// Helpers
// =============================================================================
static void usage(const char* prog) {
    std::cerr << "Usage: " << prog << " --coupled | --decoupled"
              << " [--quantum <ns>] [--trans <n>] [--latency <ns>]\n"
              << "\n"
              << "  --coupled              No temporal decoupling: wait() after every tx\n"
              << "  --decoupled            Temporal decoupling: wait() only per quantum\n"
              << "  --quantum  <ns>        Quantum size in ns          (default: 200)\n"
              << "  --trans    <n>         Number of transactions      (default: 40)\n"
              << "  --latency  <ns>        Per-transaction latency ns  (default: 10)\n";
}

static Config parse_args(int argc, char* argv[]) {
    Config cfg;
    cfg.decoupled  = false;
    cfg.n_trans    = 40;
    cfg.latency_ns = 10;
    cfg.quantum_ns = 200;

    bool mode_set = false;
    for (int i = 1; i < argc; ++i) {
        std::string a(argv[i]);
        if (a == "--coupled")   { cfg.decoupled = false; mode_set = true; }
        else if (a == "--decoupled") { cfg.decoupled = true;  mode_set = true; }
        else if ((a == "--quantum" || a == "--trans" || a == "--latency") && i+1 < argc) {
            uint64_t v = (uint64_t)std::stoul(argv[++i]);
            if (a == "--quantum")  cfg.quantum_ns = v;
            else if (a == "--trans")    cfg.n_trans    = (int)v;
            else                        cfg.latency_ns = v;
        } else {
            std::cerr << "Unknown argument: " << a << "\n";
            usage(argv[0]);
            std::exit(1);
        }
    }
    if (!mode_set) { usage(argv[0]); std::exit(1); }
    return cfg;
}

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int argc, char* argv[]) {
    Config cfg = parse_args(argc, argv);

    // Print configuration banner
    std::cout << "=== Example 06: Temporal Decoupling ===\n\n";
    std::cout << "  Mode        : " << (cfg.decoupled ? "DECOUPLED (temporal decoupling ON)"
                                                      : "COUPLED   (wait after every tx)") << "\n";
    std::cout << "  Transactions: " << cfg.n_trans    << "\n";
    std::cout << "  Latency/tx  : " << cfg.latency_ns << " ns\n";
    std::cout << "  Quantum     : " << cfg.quantum_ns << " ns";
    if (!cfg.decoupled)
        std::cout << "  (ignored in coupled mode)";
    std::cout << "\n";

    uint64_t expected_ns = (uint64_t)cfg.n_trans * cfg.latency_ns;
    int expected_syncs_coupled   = cfg.n_trans;
    int expected_syncs_decoupled = (int)(expected_ns / cfg.quantum_ns) + 1;

    std::cout << "  Expected sim time : " << expected_ns << " ns\n";
    std::cout << "  Expected syncs    : ";
    if (cfg.decoupled)
        std::cout << "~" << expected_syncs_decoupled
                  << "  (one per " << cfg.quantum_ns << " ns quantum)\n";
    else
        std::cout << expected_syncs_coupled
                  << "  (one per transaction)\n";
    std::cout << "\n";

    // Set global quantum BEFORE elaboration
    tlm_utils::tlm_quantumkeeper::set_global_quantum(
        sc_time((double)cfg.quantum_ns, SC_NS));

    if (cfg.decoupled) {
        DecoupledInitiator init("initiator");
        Memory             mem("memory");

        init.n_trans    = cfg.n_trans;
        init.latency_ns = cfg.latency_ns;
        mem.latency_ns  = cfg.latency_ns;

        init.isock.bind(mem.tsock);
        sc_start();

        // Summary
        std::cout << "\n--- Summary (DECOUPLED) ---\n";
        std::cout << "  Kernel syncs  : " << init.sync_count
                  << "  (expected ~" << expected_syncs_decoupled << ")\n";
        std::cout << "  Transactions  : " << mem.call_count << "\n";
        std::cout << "  Final sim time: " << sc_time_stamp() << "\n";
        std::cout << "  Savings       : "
                  << cfg.n_trans - init.sync_count
                  << " fewer wait() calls vs coupled\n";
        return init.errors;

    } else {
        CoupledInitiator init("initiator");
        Memory           mem("memory");

        init.n_trans   = cfg.n_trans;
        mem.latency_ns = cfg.latency_ns;

        init.isock.bind(mem.tsock);
        sc_start();

        // Summary
        std::cout << "\n--- Summary (COUPLED) ---\n";
        std::cout << "  Kernel syncs  : " << init.sync_count
                  << "  (one per transaction)\n";
        std::cout << "  Transactions  : " << mem.call_count << "\n";
        std::cout << "  Final sim time: " << sc_time_stamp() << "\n";
        return init.errors;
    }
}
