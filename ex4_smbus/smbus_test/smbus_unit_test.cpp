// =============================================================================
// smbus_unit_test.cpp
// SMBus TLM-2.0 Unit Test Suite for SMBusSlave
//
// Tests are self-checking: each test prints PASS/FAIL and returns a result.
// The sc_main returns 0 only if ALL tests pass.
//
// Test cases:
//   TC01  WRITE_BYTE  : write a single byte to a register
//   TC02  READ_BYTE   : read back the byte written in TC01 — verify value matches
//   TC03  WRITE_WORD  : write two bytes to consecutive registers
//   TC04  READ_WORD   : read back the word written in TC03 — verify both bytes
//   TC05  WRITE_BYTE  : write to slave1 (different address)
//   TC06  READ_BYTE   : read back from slave1 — verify value
//   TC07  SEND_BYTE   : send a byte (no register address)
//   TC08  RECEIVE_BYTE: receive a byte (no register address)
//   TC09  PROCESS_CALL: write word, get bitwise-NOT back
//   TC10  WRONG_ADDR  : transaction to non-existent address — expect error
//   TC11  WRITE_BYTE  : write with PEC enabled
//   TC12  READ_BYTE   : read back PEC-written value — verify
//   TC13  WRITE_WORD  : write with seed=1234 (configurable seed test)
//   TC14  READ_WORD   : read back TC13 value — verify
//
// Command-line options:
//   --lt          : LT modeling style (default)
//   --at          : AT modeling style
//   --json=<file> : timing config JSON (default: smbus_timing_100khz_min.json)
//   --seed=<N>    : rand() seed (default: 100)
//   --verbose     : print all transaction details
// =============================================================================
#define SC_INCLUDE_DYNAMIC_PROCESSES
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <vector>
#include <string>
#include <iostream>
#include <iomanip>
#include <sstream>

#include "smbus_bus.h"
#include "smbus_controller.h"
#include "smbus_slave.h"
#include "smbus_vcd_name.h"

using namespace smbus;
using namespace sc_core;

// =============================================================================
// Test result tracking
// =============================================================================
struct TestResult {
    int         id;
    std::string name;
    bool        passed;
    std::string detail;
};

static std::vector<TestResult> g_results;
static bool                    g_verbose = false;

static void record(int id, const std::string& name, bool passed,
                   const std::string& detail = "")
{
    g_results.push_back({id, name, passed, detail});
    std::string status = passed ? "\033[32mPASS\033[0m" : "\033[31mFAIL\033[0m";
    std::cout << "  [TC" << std::setw(2) << std::setfill('0') << id << "] "
              << status << "  " << name;
    if (!detail.empty() || !passed)
        std::cout << "  -- " << detail;
    std::cout << "\n";
}

// =============================================================================
// Arbiter: same as smbus_top.cpp — routes by slave address
// =============================================================================
SC_MODULE(SMBusArbiter) {
    tlm_utils::simple_target_socket<SMBusArbiter>    ctrl_socket;
    tlm_utils::simple_initiator_socket<SMBusArbiter> slave0_socket;
    tlm_utils::simple_initiator_socket<SMBusArbiter> slave1_socket;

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
        if (ext) {
            if      (ext->slave_addr == addr_slave0) slave0_socket->b_transport(trans, delay);
            else if (ext->slave_addr == addr_slave1) slave1_socket->b_transport(trans, delay);
            else trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
        } else {
            trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
        }
    }

    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                        tlm::tlm_phase& phase, sc_time& t)
    {
        SMBusExtension* ext = nullptr;
        trans.get_extension(ext);
        tlm::tlm_sync_enum ret = tlm::TLM_ACCEPTED;
        if (ext) {
            if      (ext->slave_addr == addr_slave0) ret = slave0_socket->nb_transport_fw(trans, phase, t);
            else if (ext->slave_addr == addr_slave1) ret = slave1_socket->nb_transport_fw(trans, phase, t);
            else trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
        }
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
// Unit Test Runner: SC_MODULE with SC_THREAD that executes all test cases
// rand() seed is configurable via constructor parameter
// =============================================================================
SC_MODULE(SMBusUnitTestRunner) {
    SMBusController* ctrl;
    uint8_t          addr0;   // slave0 address
    uint8_t          addr1;   // slave1 address
    ModelingStyle    style;
    unsigned int     rand_seed;

    SC_HAS_PROCESS(SMBusUnitTestRunner);

    SMBusUnitTestRunner(sc_module_name nm,
                        SMBusController* c,
                        uint8_t a0, uint8_t a1,
                        ModelingStyle s,
                        unsigned int seed = 100)
        : sc_module(nm), ctrl(c), addr0(a0), addr1(a1),
          style(s), rand_seed(seed)
    {
        SC_THREAD(run_tests);
    }

    // -------------------------------------------------------------------------
    // Helper: execute and optionally print details
    // -------------------------------------------------------------------------
    bool do_exec(uint8_t addr, SMBusCmd cmd, uint8_t reg,
                 std::vector<uint8_t>& data, bool rw, bool pec = false)
    {
        bool ok = ctrl->execute(addr, cmd, reg, data, rw, pec);
        if (g_verbose) {
            std::cout << "    [" << sc_time_stamp() << "] "
                      << (rw ? "READ " : "WRITE") << " addr=0x"
                      << std::hex << (int)addr << " reg=0x" << (int)reg
                      << " data=[";
            for (size_t i = 0; i < data.size(); i++)
                std::cout << "0x" << (int)data[i] << (i+1<data.size()?",":"");
            std::cout << "] ok=" << ok << std::dec << "\n";
        }
        return ok;
    }

    // -------------------------------------------------------------------------
    // All test cases run sequentially in this SC_THREAD
    // -------------------------------------------------------------------------
    void run_tests() {
        std::srand(rand_seed);

        // Small delay for elaboration to settle
        wait(sc_time(5, SC_US));

        std::cout << "\n=== SMBus Unit Tests (style="
                  << (style == ModelingStyle::LT ? "LT" : "AT")
                  << ", seed=" << rand_seed << ") ===\n\n";

        // =====================================================================
        // TC01: WRITE_BYTE to slave0, register 0x03, value 0xAB
        // =====================================================================
        {
            uint8_t reg = 0x03, val = 0xAB;
            std::vector<uint8_t> data = {val};
            bool ok = do_exec(addr0, SMBusCmd::WRITE_BYTE, reg, data, false);
            std::ostringstream d;
            d << "WRITE_BYTE addr=0x" << std::hex << (int)addr0
              << " reg=0x" << (int)reg << " val=0x" << (int)val;
            record(1, "WRITE_BYTE slave0 reg=0x03 val=0xAB", ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC02: READ_BYTE from slave0, register 0x03 — must return 0xAB
        // =====================================================================
        {
            uint8_t reg = 0x03;
            std::vector<uint8_t> data = {0x00};
            bool ok = do_exec(addr0, SMBusCmd::READ_BYTE, reg, data, true);
            bool val_ok = (data[0] == 0xAB);
            std::ostringstream d;
            d << "READ_BYTE addr=0x" << std::hex << (int)addr0
              << " reg=0x" << (int)reg
              << " got=0x" << (int)data[0] << " expected=0xAB";
            record(2, "READ_BYTE slave0 reg=0x03 verify=0xAB", ok && val_ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC03: WRITE_WORD to slave0, register 0x05, value [0x12, 0x34]
        // =====================================================================
        {
            uint8_t reg = 0x05;
            std::vector<uint8_t> data = {0x12, 0x34};
            bool ok = do_exec(addr0, SMBusCmd::WRITE_WORD, reg, data, false);
            std::ostringstream d;
            d << "WRITE_WORD addr=0x" << std::hex << (int)addr0
              << " reg=0x" << (int)reg << " val=[0x12,0x34]";
            record(3, "WRITE_WORD slave0 reg=0x05 val=[0x12,0x34]", ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC04: READ_WORD from slave0, register 0x05 — must return [0x12, 0x34]
        // =====================================================================
        {
            uint8_t reg = 0x05;
            std::vector<uint8_t> data = {0x00, 0x00};
            bool ok = do_exec(addr0, SMBusCmd::READ_WORD, reg, data, true);
            bool val_ok = (data[0] == 0x12 && data[1] == 0x34);
            std::ostringstream d;
            d << "READ_WORD addr=0x" << std::hex << (int)addr0
              << " reg=0x" << (int)reg
              << " got=[0x" << (int)data[0] << ",0x" << (int)data[1]
              << "] expected=[0x12,0x34]";
            record(4, "READ_WORD slave0 reg=0x05 verify=[0x12,0x34]", ok && val_ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC05: WRITE_BYTE to slave1, register 0x07, value 0xCD
        // =====================================================================
        {
            uint8_t reg = 0x07, val = 0xCD;
            std::vector<uint8_t> data = {val};
            bool ok = do_exec(addr1, SMBusCmd::WRITE_BYTE, reg, data, false);
            std::ostringstream d;
            d << "WRITE_BYTE addr=0x" << std::hex << (int)addr1
              << " reg=0x" << (int)reg << " val=0x" << (int)val;
            record(5, "WRITE_BYTE slave1 reg=0x07 val=0xCD", ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC06: READ_BYTE from slave1, register 0x07 — must return 0xCD
        // =====================================================================
        {
            uint8_t reg = 0x07;
            std::vector<uint8_t> data = {0x00};
            bool ok = do_exec(addr1, SMBusCmd::READ_BYTE, reg, data, true);
            bool val_ok = (data[0] == 0xCD);
            std::ostringstream d;
            d << "READ_BYTE addr=0x" << std::hex << (int)addr1
              << " reg=0x" << (int)reg
              << " got=0x" << (int)data[0] << " expected=0xCD";
            record(6, "READ_BYTE slave1 reg=0x07 verify=0xCD", ok && val_ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC07: SEND_BYTE to slave0 (no register address, data byte only)
        // =====================================================================
        {
            std::vector<uint8_t> data = {0x55};
            bool ok = do_exec(addr0, SMBusCmd::SEND_BYTE, 0, data, false);
            record(7, "SEND_BYTE slave0 val=0x55", ok,
                   "SEND_BYTE writes to reg[0]");
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC08: RECEIVE_BYTE from slave0 — should return reg[0] = 0x55 (from TC07)
        // =====================================================================
        {
            std::vector<uint8_t> data = {0x00};
            bool ok = do_exec(addr0, SMBusCmd::RECEIVE_BYTE, 0, data, true);
            bool val_ok = (data[0] == 0x55);
            std::ostringstream d;
            d << "got=0x" << std::hex << (int)data[0] << " expected=0x55";
            record(8, "RECEIVE_BYTE slave0 verify=0x55 (from TC07)", ok && val_ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC09: PROCESS_CALL to slave0 — send [0xF0, 0x0F]
        //   in_val  = data[0] | (data[1]<<8) = 0xF0 | (0x0F<<8) = 0x0FF0
        //   out_val = ~0x0FF0 = 0xF00F => lo=0x0F, hi=0xF0
        // =====================================================================
        {
            uint8_t reg = 0x00;
            std::vector<uint8_t> data = {0xF0, 0x0F};
            bool ok = do_exec(addr0, SMBusCmd::PROCESS_CALL, reg, data, false);
            // After PROCESS_CALL, data[] contains the response
            uint16_t in_val  = (uint16_t)(0xF0 | (0x0F << 8)); // 0x0FF0
            uint16_t out_exp = ~in_val;
            uint8_t  exp_lo  = out_exp & 0xFF;
            uint8_t  exp_hi  = (out_exp >> 8) & 0xFF;
            bool val_ok = (data[0] == exp_lo && data[1] == exp_hi);
            std::ostringstream d;
            d << "got=[0x" << std::hex << (int)data[0] << ",0x" << (int)data[1]
              << "] expected=[0x" << (int)exp_lo << ",0x" << (int)exp_hi << "]";
            record(9, "PROCESS_CALL slave0 ~0x0FF0=0xF00F verify", ok && val_ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC10: Transaction to non-existent address 0x10 — expect failure
        // =====================================================================
        {
            std::vector<uint8_t> data = {0xBE};
            bool ok = do_exec(0x10, SMBusCmd::WRITE_BYTE, 0x01, data, false);
            // ok should be false (address error from arbiter)
            record(10, "WRITE_BYTE wrong_addr=0x10 expect FAIL", !ok,
                   ok ? "ERROR: got ok=1 for non-existent address"
                      : "correctly rejected unknown address");
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC11: WRITE_BYTE with PEC enabled to slave0, reg=0x0A, val=0x77
        // =====================================================================
        {
            uint8_t reg = 0x0A, val = 0x77;
            std::vector<uint8_t> data = {val};
            bool ok = do_exec(addr0, SMBusCmd::WRITE_BYTE, reg, data, false, true);
            std::ostringstream d;
            d << "WRITE_BYTE+PEC addr=0x" << std::hex << (int)addr0
              << " reg=0x" << (int)reg << " val=0x" << (int)val;
            record(11, "WRITE_BYTE+PEC slave0 reg=0x0A val=0x77", ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC12: READ_BYTE from slave0, reg=0x0A — verify 0x77 (written in TC11)
        // =====================================================================
        {
            uint8_t reg = 0x0A;
            std::vector<uint8_t> data = {0x00};
            bool ok = do_exec(addr0, SMBusCmd::READ_BYTE, reg, data, true);
            bool val_ok = (data[0] == 0x77);
            std::ostringstream d;
            d << "READ_BYTE addr=0x" << std::hex << (int)addr0
              << " reg=0x" << (int)reg
              << " got=0x" << (int)data[0] << " expected=0x77";
            record(12, "READ_BYTE slave0 reg=0x0A verify=0x77 (PEC write TC11)", ok && val_ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC13: WRITE_WORD with configurable seed — use rand() to pick values
        //       Write to slave1, reg=0x02
        // =====================================================================
        uint8_t  tc13_reg  = 0x02;
        uint8_t  tc13_lo   = (uint8_t)(std::rand() % 256);
        uint8_t  tc13_hi   = (uint8_t)(std::rand() % 256);
        {
            std::vector<uint8_t> data = {tc13_lo, tc13_hi};
            bool ok = do_exec(addr1, SMBusCmd::WRITE_WORD, tc13_reg, data, false);
            std::ostringstream d;
            d << "WRITE_WORD addr=0x" << std::hex << (int)addr1
              << " reg=0x" << (int)tc13_reg
              << " val=[0x" << (int)tc13_lo << ",0x" << (int)tc13_hi << "]"
              << " (seed=" << std::dec << rand_seed << ")";
            record(13, "WRITE_WORD slave1 reg=0x02 rand-val (seed-driven)", ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // TC14: READ_WORD from slave1, reg=0x02 — verify values from TC13
        // =====================================================================
        {
            std::vector<uint8_t> data = {0x00, 0x00};
            bool ok = do_exec(addr1, SMBusCmd::READ_WORD, tc13_reg, data, true);
            bool val_ok = (data[0] == tc13_lo && data[1] == tc13_hi);
            std::ostringstream d;
            d << "READ_WORD addr=0x" << std::hex << (int)addr1
              << " reg=0x" << (int)tc13_reg
              << " got=[0x" << (int)data[0] << ",0x" << (int)data[1]
              << "] expected=[0x" << (int)tc13_lo << ",0x" << (int)tc13_hi << "]";
            record(14, "READ_WORD slave1 reg=0x02 verify TC13 rand-val", ok && val_ok, d.str());
        }
        wait(sc_time(10, SC_US));

        // =====================================================================
        // Print summary
        // =====================================================================
        int passed = 0, failed = 0;
        for (auto& r : g_results) {
            if (r.passed) passed++; else failed++;
        }
        std::cout << "\n=== Test Summary ===\n";
        std::cout << "  Total:  " << g_results.size() << "\n";
        std::cout << "  \033[32mPassed: " << passed << "\033[0m\n";
        if (failed > 0) {
            std::cout << "  \033[31mFailed: " << failed << "\033[0m\n";
            std::cout << "\n  Failed tests:\n";
            for (auto& r : g_results)
                if (!r.passed)
                    std::cout << "    TC" << std::setw(2) << std::setfill('0')
                              << r.id << " " << r.name << " -- " << r.detail << "\n";
        }
        std::cout << "\n  Result: "
                  << (failed == 0 ? "\033[32mALL PASS\033[0m"
                                  : "\033[31mFAILURES DETECTED\033[0m")
                  << "\n\n";

        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int argc, char* argv[]) {
    ModelingStyle style       = ModelingStyle::LT;
    std::string   timing_json = "smbus_timing_100khz_min.json";
    unsigned int  rand_seed   = 100;

    for (int i = 1; i < argc; i++) {
        std::string arg(argv[i]);
        if (arg == "--at" || arg == "-at")  style = ModelingStyle::AT;
        if (arg.find("--json=") == 0)       timing_json = arg.substr(7);
        if (arg.find("--seed=") == 0)       rand_seed = (unsigned int)std::stoul(arg.substr(7));
        if (arg == "--verbose" || arg == "-v") g_verbose = true;
    }

    std::cout << "=== SMBus Unit Test Suite ===\n";
    std::cout << "Style:  " << (style == ModelingStyle::LT ? "LT" : "AT") << "\n";
    std::cout << "Timing: " << timing_json << "\n";
    std::cout << "Seed:   " << rand_seed   << "\n";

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

    SMBusUnitTestRunner runner("smbus_ut_runner",
                               &ctrl, SLAVE0_ADDR, SLAVE1_ADDR,
                               style, rand_seed);

    // VCD for unit test run — auto-named smbus_trace_<STYLE>_<NNN>.vcd
    std::string vcd_style = (style == ModelingStyle::LT ? "LT" : "AT");
    std::string vcd_base  = smbus::smbus_vcd_filename(vcd_style, "smbus_trace");
    sc_trace_file* vcd = sc_create_vcd_trace_file(vcd_base.c_str());
    vcd->set_time_unit(1, SC_NS);
    sc_trace(vcd, bus.SMBCLK,        "bus.SMBCLK");
    sc_trace(vcd, bus.SMBDAT,        "bus.SMBDAT");
    sc_trace(vcd, ctrl.sig_busy,     "ctrl.busy");
    sc_trace(vcd, ctrl.sig_addr,     "ctrl.addr");
    sc_trace(vcd, ctrl.sig_data,     "ctrl.data");
    sc_trace(vcd, slave0.sig_busy,   "slave0.busy");
    sc_trace(vcd, slave0.sig_ack,    "slave0.ack");
    sc_trace(vcd, slave0.sig_addr,   "slave0.addr");
    sc_trace(vcd, slave0.sig_data,   "slave0.data");
    sc_trace(vcd, slave0.sig_reg,    "slave0.reg");
    sc_trace(vcd, slave1.sig_busy,   "slave1.busy");
    sc_trace(vcd, slave1.sig_ack,    "slave1.ack");
    sc_trace(vcd, slave1.sig_addr,   "slave1.addr");
    sc_trace(vcd, slave1.sig_data,   "slave1.data");
    sc_trace(vcd, slave1.sig_reg,    "slave1.reg");

    sc_start(sc_time(10, SC_MS));   // enough for all 14 tests

    sc_close_vcd_trace_file(vcd);
    std::cout << "[UT] VCD written to " << vcd_base << ".vcd\n";

    // Return non-zero if any test failed (for CI/make integration)
    int failed = 0;
    for (auto& r : g_results) if (!r.passed) failed++;
    return failed;
}
