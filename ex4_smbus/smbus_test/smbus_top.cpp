// =============================================================================
// smbus_top.cpp
// SMBus TLM-2.0 Top-Level Testbench
// Topology: 1 SMBus Controller + 2 SMBus Slaves
// - Random traffic between controller and slaves
// - LT/AT switch via command-line argument
// - Configurable rand() seed via --seed=N (default: 42)
// - VCD trace of all bus and device signals
// - Arbitration via shared SMBusBus wired-AND model
//
// SMBus Spec 3.3.1 compliant timing (Table 2)
// TLM-2.0 compliant (OSCI TLM-2.0 LRM)
//
// SystemC/TLM-2.0 compliance fixes applied:
//  - SMBusArbiter: nb_transport_bw_s0/s1 handlers registered with slave
//    initiator sockets in constructor (backward path was disconnected before)
// =============================================================================
#define SC_INCLUDE_DYNAMIC_PROCESSES   // Required for peq_with_cb_and_phase
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <cstdlib>
#include <ctime>
#include <vector>
#include <string>
#include <iostream>
#include <fstream>

#include "smbus_bus.h"
#include "smbus_controller.h"
#include "smbus_slave.h"
#include "smbus_vcd_name.h"

using namespace smbus;
using namespace sc_core;

// =============================================================================
// SMBus Arbiter: connects controller socket to multiple slave sockets
// Routes transactions by slave address
// =============================================================================
SC_MODULE(SMBusArbiter) {
    tlm_utils::simple_target_socket<SMBusArbiter>    ctrl_socket;
    tlm_utils::simple_initiator_socket<SMBusArbiter> slave0_socket;
    tlm_utils::simple_initiator_socket<SMBusArbiter> slave1_socket;

    // VCD
    sc_signal<uint8_t> sig_routed_addr {"arb_routed_addr", 0};
    sc_signal<bool>    sig_arb_active  {"arb_active", false};

    // Slave address map
    uint8_t addr_slave0, addr_slave1;

    SC_HAS_PROCESS(SMBusArbiter);

    SMBusArbiter(sc_module_name nm, uint8_t a0, uint8_t a1)
        : sc_module(nm), ctrl_socket("ctrl_socket"),
          slave0_socket("slave0_socket"), slave1_socket("slave1_socket"),
          addr_slave0(a0), addr_slave1(a1)
    {
        ctrl_socket.register_b_transport(this,     &SMBusArbiter::b_transport);
        ctrl_socket.register_nb_transport_fw(this, &SMBusArbiter::nb_transport_fw);
        slave0_socket.register_nb_transport_bw(this, &SMBusArbiter::nb_transport_bw_s0);
        slave1_socket.register_nb_transport_bw(this, &SMBusArbiter::nb_transport_bw_s1);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        SMBusExtension* ext = nullptr;
        trans.get_extension(ext);
        sig_arb_active.write(true);
        if (ext) {
            sig_routed_addr.write(ext->slave_addr);
            if      (ext->slave_addr == addr_slave0) slave0_socket->b_transport(trans, delay);
            else if (ext->slave_addr == addr_slave1) slave1_socket->b_transport(trans, delay);
            else trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
        } else {
            trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
        }
        sig_arb_active.write(false);
    }

    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                        tlm::tlm_phase& phase, sc_time& t)
    {
        SMBusExtension* ext = nullptr;
        trans.get_extension(ext);
        sig_arb_active.write(true);
        tlm::tlm_sync_enum ret = tlm::TLM_ACCEPTED;
        if (ext) {
            sig_routed_addr.write(ext->slave_addr);
            if      (ext->slave_addr == addr_slave0) ret = slave0_socket->nb_transport_fw(trans, phase, t);
            else if (ext->slave_addr == addr_slave1) ret = slave1_socket->nb_transport_fw(trans, phase, t);
            else trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
        }
        sig_arb_active.write(false);
        return ret;
    }

    tlm::tlm_sync_enum nb_transport_bw_s0(tlm::tlm_generic_payload& trans,
                                           tlm::tlm_phase& phase, sc_time& t) {
        return ctrl_socket->nb_transport_bw(trans, phase, t);
    }
    tlm::tlm_sync_enum nb_transport_bw_s1(tlm::tlm_generic_payload& trans,
                                           tlm::tlm_phase& phase, sc_time& t) {
        return ctrl_socket->nb_transport_bw(trans, phase, t);
    }
};

// =============================================================================
// Traffic Generator: generates random SMBus transactions
// rand() seed is configurable via constructor parameter (default: 42)
// =============================================================================
SC_MODULE(SMBusTrafficGen) {
    SMBusController* ctrl;
    uint8_t          slave_addrs[2];
    ModelingStyle    style;
    unsigned int     rand_seed;   // configurable seed for reproducibility

    // VCD
    sc_signal<uint8_t>  sig_tx_addr  {"tgen_tx_addr",  0};
    sc_signal<uint8_t>  sig_tx_cmd   {"tgen_tx_cmd",   0};
    sc_signal<uint8_t>  sig_tx_data  {"tgen_tx_data",  0};
    sc_signal<bool>     sig_tx_active{"tgen_tx_active",false};
    sc_signal<uint32_t> sig_tx_count {"tgen_tx_count", 0};

    SC_HAS_PROCESS(SMBusTrafficGen);

    SMBusTrafficGen(sc_module_name nm, SMBusController* c,
                    uint8_t a0, uint8_t a1, ModelingStyle s,
                    unsigned int seed = 42)
        : sc_module(nm), ctrl(c), style(s), rand_seed(seed)
    {
        slave_addrs[0] = a0;
        slave_addrs[1] = a1;
        SC_THREAD(run);
    }

    void run() {
        std::srand(rand_seed);
        uint32_t count = 0;

        // Wait for power-on reset (tPOR = 500ms per spec, scaled to 5us for sim)
        wait(sc_time(5, SC_US));

        while (true) {
            uint8_t addr    = slave_addrs[std::rand() % 2];
            int     cmd_idx = std::rand() % 8;
            SMBusCmd cmd    = static_cast<SMBusCmd>(cmd_idx);
            uint8_t  reg    = std::rand() % 16;
            bool     rw     = (std::rand() % 2) == 1;
            bool     pec    = (std::rand() % 4) == 0;

            std::vector<uint8_t> data;
            switch (cmd) {
                case SMBusCmd::QUICK_COMMAND: rw = (std::rand() % 2); break;
                case SMBusCmd::SEND_BYTE:
                    data = {(uint8_t)(std::rand() % 256)}; rw = false; break;
                case SMBusCmd::RECEIVE_BYTE:
                    data = {0}; rw = true; break;
                case SMBusCmd::WRITE_BYTE:
                    data = {(uint8_t)(std::rand() % 256)}; rw = false; break;
                case SMBusCmd::WRITE_WORD:
                    data = {(uint8_t)(std::rand()%256),(uint8_t)(std::rand()%256)};
                    rw = false; break;
                case SMBusCmd::READ_BYTE:
                    data = {0}; rw = true; break;
                case SMBusCmd::READ_WORD:
                    data = {0,0}; rw = true; break;
                case SMBusCmd::PROCESS_CALL:
                    data = {(uint8_t)(std::rand()%256),(uint8_t)(std::rand()%256)};
                    rw = false; break;
                default:
                    data = {(uint8_t)(std::rand()%256)}; rw = false; break;
            }

            sig_tx_active.write(true);
            sig_tx_addr.write(addr);
            sig_tx_cmd.write((uint8_t)cmd);
            if (!data.empty()) sig_tx_data.write(data[0]);

            bool ok = ctrl->execute(addr, cmd, reg, data, rw, pec);
            count++;
            sig_tx_count.write(count);
            sig_tx_active.write(false);

            int gap_us = 5 + (std::rand() % 20);
            wait(sc_time(gap_us, SC_US));
        }
    }
};

// =============================================================================
// sc_main: Top-level instantiation and VCD tracing
// Command-line options:
//   --lt          : use LT modeling style (default)
//   --at          : use AT modeling style
//   --json=<file> : timing config JSON file (default: smbus_timing.json)
//   --seed=<N>    : rand() seed for traffic generator (default: 42)
// =============================================================================
int sc_main(int argc, char* argv[]) {
    ModelingStyle style       = ModelingStyle::LT;
    std::string   timing_json = "smbus_timing.json";
    unsigned int  rand_seed   = 42;

    for (int i = 1; i < argc; i++) {
        std::string arg(argv[i]);
        if (arg == "--at" || arg == "-at")       style = ModelingStyle::AT;
        if (arg.find("--json=") == 0)            timing_json = arg.substr(7);
        if (arg.find("--seed=") == 0)            rand_seed = (unsigned int)std::stoul(arg.substr(7));
    }

    std::cout << "=== SMBus TLM-2.0 Simulation ===\n";
    std::cout << "Style:  " << (style == ModelingStyle::LT ? "LT" : "AT") << "\n";
    std::cout << "Timing: " << timing_json << "\n";
    std::cout << "Seed:   " << rand_seed   << "\n\n";

    const uint8_t SLAVE0_ADDR = 0x48;
    const uint8_t SLAVE1_ADDR = 0x4A;

    SMBusBus        bus    ("smbus_bus");
    SMBusController ctrl   ("smbus_ctrl",   &bus, style, timing_json);
    SMBusSlave      slave0 ("smbus_slave0", SLAVE0_ADDR, &bus, style, timing_json);
    SMBusSlave      slave1 ("smbus_slave1", SLAVE1_ADDR, &bus, style, timing_json);
    SMBusArbiter    arbiter("smbus_arbiter", SLAVE0_ADDR, SLAVE1_ADDR);

    ctrl.socket.bind(arbiter.ctrl_socket);
    arbiter.slave0_socket.bind(slave0.socket);
    arbiter.slave1_socket.bind(slave1.socket);

    SMBusTrafficGen tgen("smbus_tgen", &ctrl, SLAVE0_ADDR, SLAVE1_ADDR, style, rand_seed);

    // VCD Tracing — auto-named smbus_trace_<STYLE>_<NNN>.vcd
    std::string vcd_style = (style == ModelingStyle::LT ? "LT" : "AT");
    std::string vcd_base  = smbus::smbus_vcd_filename(vcd_style);
    sc_trace_file* vcd = sc_create_vcd_trace_file(vcd_base.c_str());
    vcd->set_time_unit(1, SC_NS);

    sc_trace(vcd, bus.SMBCLK,    "bus.SMBCLK");
    sc_trace(vcd, bus.SMBDAT,    "bus.SMBDAT");
    sc_trace(vcd, bus.bus_busy,  "bus.busy");

    sc_trace(vcd, ctrl.sig_smbclk,   "ctrl.SMBCLK");
    sc_trace(vcd, ctrl.sig_smbdat,   "ctrl.SMBDAT");
    sc_trace(vcd, ctrl.sig_busy,     "ctrl.busy");
    sc_trace(vcd, ctrl.sig_arb_lost, "ctrl.arb_lost");
    sc_trace(vcd, ctrl.sig_addr,     "ctrl.addr");
    sc_trace(vcd, ctrl.sig_data,     "ctrl.data");

    sc_trace(vcd, slave0.sig_smbclk, "slave0.SMBCLK");
    sc_trace(vcd, slave0.sig_smbdat, "slave0.SMBDAT");
    sc_trace(vcd, slave0.sig_busy,   "slave0.busy");
    sc_trace(vcd, slave0.sig_ack,    "slave0.ack");
    sc_trace(vcd, slave0.sig_addr,   "slave0.addr");
    sc_trace(vcd, slave0.sig_data,   "slave0.data");
    sc_trace(vcd, slave0.sig_reg,    "slave0.reg");

    sc_trace(vcd, slave1.sig_smbclk, "slave1.SMBCLK");
    sc_trace(vcd, slave1.sig_smbdat, "slave1.SMBDAT");
    sc_trace(vcd, slave1.sig_busy,   "slave1.busy");
    sc_trace(vcd, slave1.sig_ack,    "slave1.ack");
    sc_trace(vcd, slave1.sig_addr,   "slave1.addr");
    sc_trace(vcd, slave1.sig_data,   "slave1.data");
    sc_trace(vcd, slave1.sig_reg,    "slave1.reg");

    sc_trace(vcd, arbiter.sig_routed_addr, "arbiter.routed_addr");
    sc_trace(vcd, arbiter.sig_arb_active,  "arbiter.active");

    sc_trace(vcd, tgen.sig_tx_addr,   "tgen.tx_addr");
    sc_trace(vcd, tgen.sig_tx_cmd,    "tgen.tx_cmd");
    sc_trace(vcd, tgen.sig_tx_data,   "tgen.tx_data");
    sc_trace(vcd, tgen.sig_tx_active, "tgen.tx_active");
    sc_trace(vcd, tgen.sig_tx_count,  "tgen.tx_count");

    sc_trace(vcd, bus.clk_driven[0], "bus.clk_driven_ctrl");
    sc_trace(vcd, bus.clk_driven[1], "bus.clk_driven_slave0");
    sc_trace(vcd, bus.clk_driven[2], "bus.clk_driven_slave1");
    sc_trace(vcd, bus.dat_driven[0], "bus.dat_driven_ctrl");
    sc_trace(vcd, bus.dat_driven[1], "bus.dat_driven_slave0");
    sc_trace(vcd, bus.dat_driven[2], "bus.dat_driven_slave1");

    std::cout << "\n[SIM] Starting simulation...\n";
    sc_start(sc_time(2, SC_MS));
    std::cout << "\n[SIM] Simulation complete at " << sc_time_stamp() << "\n";

    sc_close_vcd_trace_file(vcd);
    std::cout << "[SIM] VCD written to " << vcd_base << ".vcd\n";

    return 0;
}
