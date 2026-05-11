// =============================================================================
// smbus_bus.h
// SMBus Shared Bus (wired-AND arbitration) + VCD signals
// Implements SMBus Spec 3.3.1 Section 3 arbitration rules
// =============================================================================
#pragma once
#include <systemc>
#include <vector>
#include <string>
#include <mutex>
#include <atomic>

namespace smbus {

// Shared bus state visible to all devices
// Wired-AND: any device pulling LOW dominates (open-drain model)
SC_MODULE(SMBusBus) {
    // VCD-traceable signals
    sc_core::sc_signal<bool> SMBCLK {"SMBCLK", true};  // HIGH=idle
    sc_core::sc_signal<bool> SMBDAT {"SMBDAT", true};  // HIGH=idle
    sc_core::sc_signal<bool> bus_busy {"bus_busy", false};

    // Arbitration: per-device driven values (wired-AND)
    // Each device has an index; 0=controller, 1..N=slaves
    static const int MAX_DEVICES = 8;
    sc_core::sc_signal<bool> clk_driven[MAX_DEVICES];
    sc_core::sc_signal<bool> dat_driven[MAX_DEVICES];

    int num_devices;

    SC_CTOR(SMBusBus) : num_devices(0) {
        for (int i = 0; i < MAX_DEVICES; i++) {
            clk_driven[i].write(true);
            dat_driven[i].write(true);
        }
        SC_METHOD(update_bus);
        for (int i = 0; i < MAX_DEVICES; i++) {
            sensitive << clk_driven[i] << dat_driven[i];
        }
    }

    // Wired-AND: result is AND of all driven values
    void update_bus() {
        bool clk_val = true, dat_val = true;
        for (int i = 0; i < num_devices; i++) {
            clk_val &= clk_driven[i].read();
            dat_val &= dat_driven[i].read();
        }
        SMBCLK.write(clk_val);
        SMBDAT.write(dat_val);
    }

    int register_device() {
        int id = num_devices++;
        SC_REPORT_INFO("SMBusBus", ("Registered device id=" + std::to_string(id)).c_str());
        return id;
    }

    // Drive CLK from device id
    void drive_clk(int id, bool val) {
        clk_driven[id].write(val);
    }
    // Drive DAT from device id
    void drive_dat(int id, bool val) {
        dat_driven[id].write(val);
    }
    // Read actual bus state
    bool read_clk() const { return SMBCLK.read(); }
    bool read_dat() const { return SMBDAT.read(); }

    // Is bus idle? Both lines HIGH
    bool is_idle() const { return SMBCLK.read() && SMBDAT.read(); }
};

} // namespace smbus
