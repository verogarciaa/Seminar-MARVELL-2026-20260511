// =============================================================================
// smbus_slave.h
// SMBus Slave (Target) - TLM-2.0 Target
//
// Physical bus behavior (AT mode):
//   Two cooperating processes implement the physical SMBus slave:
//
//   1. bus_monitor() — SC_METHOD sensitive to SMBDAT value_changed_event.
//      Detects START, STOP, and repeated START conditions:
//        START / Sr : SMBDAT H→L while SMBCLK=H  → sets m_start_event
//        STOP       : SMBDAT L→H while SMBCLK=H  → sets m_stop_event
//      This SC_METHOD runs in zero time and never misses a condition change.
//
//   2. phy_slave_thread() — SC_THREAD that implements the byte-receive FSM.
//      Uses ONLY wait(event) — never wait(time) — so it never misses a CLK edge.
//      Waits for m_start_event, then receives bytes bit-by-bit on CLK posedge.
//      After each byte drives ACK LOW during the 9th CLK pulse.
//      Exits the byte loop on m_stop_event or m_start_event (repeated START).
//
//   Key design rule: bus_monitor() sets sc_event objects; phy_slave_thread()
//   waits on those events. This cleanly separates condition detection (zero-time
//   SC_METHOD) from sequencing (SC_THREAD with wait(event)).
//
//   ACK timing (per SMBus Spec 3.3.1 Figure 13):
//     After CLK negedge of bit 0 (8th data bit):
//       drive SMBDAT LOW (ACK)
//       wait CLK posedge  (ACK clock HIGH)
//       wait CLK negedge  (ACK clock LOW)
//       release SMBDAT HIGH
//
//   STOP/Sr detection inside bit loop:
//     Each bit wait is: wait(CLK posedge | m_start_event | m_stop_event)
//     If m_start_event fires → repeated START → reset byte counter
//     If m_stop_event fires  → transaction done → back to outer loop
//
// LT mode:
//   b_transport() only — no bus driving. Controller generates waveform for
//   VCD using known TLM results (LT is not cycle-accurate per TLM-2.0 LRM §14.2).
//
// TLM-2.0 compliance:
//   - SC_INCLUDE_DYNAMIC_PROCESSES for peq_with_cb_and_phase
//   - m_peq(nullptr) in initializer list
//   - peq_cb() two-phase dispatch, no wait() (IEEE 1666 §5.2.16)
//   - m_peq deleted in destructor
// =============================================================================
#pragma once
#define SC_INCLUDE_DYNAMIC_PROCESSES
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/peq_with_cb_and_phase.h>
#include <map>
#include <vector>
#include <string>
#include <iostream>
#include "smbus_payload.h"
#include "smbus_timing_config.h"
#include "smbus_bus.h"

namespace smbus {

SC_MODULE(SMBusSlave) {
    tlm_utils::simple_target_socket<SMBusSlave> socket;

    // VCD-traceable signals — mirror shared bus wired-AND lines
    sc_core::sc_signal<bool>    sig_smbclk {"slave_smbclk", true};
    sc_core::sc_signal<bool>    sig_smbdat {"slave_smbdat", true};
    sc_core::sc_signal<bool>    sig_busy   {"slave_busy",   false};
    sc_core::sc_signal<bool>    sig_ack    {"slave_ack",    false};
    sc_core::sc_signal<uint8_t> sig_addr   {"slave_addr",   0};
    sc_core::sc_signal<uint8_t> sig_data   {"slave_data",   0};
    sc_core::sc_signal<uint8_t> sig_reg    {"slave_reg",    0};

    uint8_t           slave_address;
    ModelingStyle     style;
    SMBusTimingConfig timing;
    SMBusBus*         bus;
    int               bus_id;
    std::string       name_str;

    std::map<uint8_t, uint8_t> registers;

    tlm_utils::peq_with_cb_and_phase<SMBusSlave>* m_peq;

    // Events posted by bus_monitor() SC_METHOD, consumed by phy_slave_thread()
    sc_core::sc_event m_start_event;  // START or repeated START detected
    sc_core::sc_event m_stop_event;   // STOP detected

    SC_HAS_PROCESS(SMBusSlave);

    SMBusSlave(sc_core::sc_module_name nm,
               uint8_t addr,
               SMBusBus* bus_,
               ModelingStyle style_ = ModelingStyle::LT,
               const std::string& timing_json = "")
        : sc_module(nm), socket("socket"),
          slave_address(addr), style(style_),
          bus(bus_), name_str(std::string(nm)),
          m_peq(nullptr)
    {
        if (!timing_json.empty()) timing.load(timing_json);
        bus_id = bus->register_device();

        for (int i = 0; i < 16; i++)
            registers[i] = (uint8_t)(0xA0 + i);

        // SC_METHOD: mirror shared bus onto slave VCD signals (LT and AT)
        SC_METHOD(mirror_bus_signals);
        sensitive << bus->SMBCLK << bus->SMBDAT;

        if (style == ModelingStyle::LT) {
            socket.register_b_transport(this, &SMBusSlave::b_transport);
        } else {
            m_peq = new tlm_utils::peq_with_cb_and_phase<SMBusSlave>(
                        this, &SMBusSlave::peq_cb);
            socket.register_nb_transport_fw(this, &SMBusSlave::nb_transport_fw);

            // SC_METHOD: detect START/STOP/Sr on SMBDAT changes while CLK=H
            // Posts m_start_event or m_stop_event for phy_slave_thread
            SC_METHOD(bus_monitor);
            sensitive << bus->SMBDAT.value_changed_event();

            // SC_THREAD: physical byte-receive FSM, drives ACK on bus
            SC_THREAD(phy_slave_thread);
        }

        bus->drive_clk(bus_id, true);
        bus->drive_dat(bus_id, true);
    }

    ~SMBusSlave() { delete m_peq; }

    uint8_t read_reg(uint8_t reg) {
        auto it = registers.find(reg);
        return (it != registers.end()) ? it->second : 0xFF;
    }
    void write_reg(uint8_t reg, uint8_t val) { registers[reg] = val; }

private:
    // =========================================================================
    // SC_METHOD: mirror shared bus lines onto slave VCD signals
    // =========================================================================
    void mirror_bus_signals() {
        sig_smbclk.write(bus->SMBCLK.read());
        sig_smbdat.write(bus->SMBDAT.read());
    }

    // =========================================================================
    // SC_METHOD: bus_monitor — detects START, STOP, repeated START
    //
    // Fires on every SMBDAT value change. Checks SMBCLK to determine condition:
    //   SMBDAT H→L while SMBCLK=H → START or repeated START → notify m_start_event
    //   SMBDAT L→H while SMBCLK=H → STOP                   → notify m_stop_event
    //
    // Uses SC_ZERO_TIME notify so phy_slave_thread wakes in the same delta cycle.
    // =========================================================================
    bool m_prev_dat = true;  // tracks previous SMBDAT value

    void bus_monitor() {
        bool cur_dat = bus->SMBDAT.read();
        bool cur_clk = bus->SMBCLK.read();

        if (cur_clk) {
            if (!cur_dat && m_prev_dat) {
                // SMBDAT H→L while SMBCLK=H → START or repeated START
                m_start_event.notify(sc_core::SC_ZERO_TIME);
            } else if (cur_dat && !m_prev_dat) {
                // SMBDAT L→H while SMBCLK=H → STOP
                m_stop_event.notify(sc_core::SC_ZERO_TIME);
            }
        }
        m_prev_dat = cur_dat;
    }

    // =========================================================================
    // SC_THREAD: phy_slave_thread — physical SMBus slave byte-receive FSM
    //
    // Design principles:
    //   - Uses ONLY wait(event) — never wait(time) — no CLK edges are missed
    //   - START/STOP/Sr detected by bus_monitor() SC_METHOD via events
    //   - Each bit received by waiting for CLK posedge
    //   - Each bit wait also sensitive to m_start_event and m_stop_event
    //     so Sr and STOP inside a byte are handled immediately
    //   - ACK driven LOW from CLK negedge of bit 0 through CLK negedge of ACK clock
    //
    // FSM states:
    //   IDLE     → wait m_start_event → ADDR
    //   ADDR     → receive 8 bits → check address → ACK/NACK → DATA
    //   DATA     → receive 8 bits → ACK → check for STOP/Sr
    //   STOP     → back to IDLE
    //   Sr       → back to ADDR (re-address)
    // =========================================================================
    void phy_slave_thread() {
        bus->drive_dat(bus_id, true);  // idle: release bus (open-drain HIGH)

        while (true) {
            // ================================================================
            // IDLE: wait for START condition
            // ================================================================
            wait(m_start_event);
            sig_busy.write(true);

            bool addressed = false;   // true after our address matched
            bool transaction_done = false;

            // ================================================================
            // TRANSACTION: receive bytes until STOP
            // ================================================================
            while (!transaction_done) {
                // ------------------------------------------------------------
                // Receive 8 data bits, MSB first, on CLK posedge
                // Each bit wait is also sensitive to START/STOP events so
                // Sr and STOP inside a byte are handled immediately.
                // ------------------------------------------------------------
                uint8_t rx = 0;
                bool    got_start = false;
                bool    got_stop  = false;

                for (int b = 7; b >= 0; b--) {
                    // Wait for CLK posedge OR START (Sr) OR STOP
                    wait(bus->SMBCLK.posedge_event() |
                         m_start_event               |
                         m_stop_event);

                    if (m_stop_event.triggered()) {
                        got_stop = true;
                        break;
                    }
                    if (m_start_event.triggered()) {
                        // Repeated START mid-byte — restart byte receive
                        got_start = true;
                        addressed = false;
                        break;
                    }

                    // CLK posedge: sample SMBDAT (data stable during CLK HIGH)
                    bool bit = bus->SMBDAT.read();
                    rx = (uint8_t)((rx << 1) | (bit ? 1 : 0));

                    // Wait for CLK negedge before next bit
                    // Also sensitive to START/STOP (can occur while CLK=H)
                    wait(bus->SMBCLK.negedge_event() |
                         m_start_event               |
                         m_stop_event);

                    if (m_stop_event.triggered()) {
                        got_stop = true;
                        break;
                    }
                    if (m_start_event.triggered()) {
                        got_start = true;
                        addressed = false;
                        break;
                    }
                }

                if (got_stop) {
                    transaction_done = true;
                    break;
                }
                if (got_start) {
                    // Repeated START: re-enter byte loop for re-address
                    continue;
                }

                // ------------------------------------------------------------
                // Byte complete: determine ACK/NACK
                // ------------------------------------------------------------
                bool should_ack = false;
                if (!addressed) {
                    // First byte after START/Sr = address + R/W
                    uint8_t addr = rx >> 1;
                    if (addr == slave_address) {
                        addressed = true;
                        sig_addr.write(addr);
                        should_ack = true;
                    }
                } else {
                    // Subsequent bytes (command code, data) — ACK all
                    should_ack = true;
                }

                // ------------------------------------------------------------
                // Drive ACK or NACK during 9th CLK pulse (Figure 13/14)
                //
                // We are now at CLK negedge of bit 0 (8th data bit).
                // Drive SMBDAT LOW for ACK (or leave HIGH for NACK).
                // Wait for CLK posedge (ACK clock HIGH) — sample window.
                // Wait for CLK negedge (ACK clock LOW) — end of ACK.
                // Release SMBDAT.
                // ------------------------------------------------------------
                if (should_ack) {
                    bus->drive_dat(bus_id, false);  // pull LOW = ACK
                    sig_ack.write(true);
                }

                // Wait for ACK clock rising edge
                // Also sensitive to START/STOP (controller may abort)
                wait(bus->SMBCLK.posedge_event() |
                     m_start_event               |
                     m_stop_event);

                if (m_stop_event.triggered()) {
                    bus->drive_dat(bus_id, true);
                    sig_ack.write(false);
                    transaction_done = true;
                    break;
                }
                if (m_start_event.triggered()) {
                    bus->drive_dat(bus_id, true);
                    sig_ack.write(false);
                    addressed = false;
                    continue;
                }

                // Wait for ACK clock falling edge
                wait(bus->SMBCLK.negedge_event() |
                     m_start_event               |
                     m_stop_event);

                // Release bus after ACK clock
                bus->drive_dat(bus_id, true);
                sig_ack.write(false);

                if (m_stop_event.triggered()) {
                    transaction_done = true;
                    break;
                }
                if (m_start_event.triggered()) {
                    // Repeated START immediately after ACK clock
                    addressed = false;
                    continue;
                }

                // Normal: continue to next byte
            }

            // ================================================================
            // STOP: release bus, back to IDLE
            // ================================================================
            sig_busy.write(false);
            sig_ack.write(false);
            bus->drive_dat(bus_id, true);
        }
    }

    // =========================================================================
    // LT: b_transport — no wait(), timing annotated by initiator
    // =========================================================================
    void b_transport(tlm::tlm_generic_payload& trans, sc_core::sc_time& delay) {
        SMBusExtension* ext = nullptr;
        trans.get_extension(ext);
        if (!ext) { trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE); return; }
        if (ext->slave_addr != slave_address) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE); return;
        }

        sig_busy.write(true);
        sig_addr.write(ext->slave_addr);
        sig_ack.write(true);
        delay += timing.tSU_DAT;

        bool ok = process_transaction(ext, delay);
        trans.set_response_status(ok ? tlm::TLM_OK_RESPONSE
                                     : tlm::TLM_GENERIC_ERROR_RESPONSE);
        sig_busy.write(false);
        sig_ack.write(false);

        std::cout << "[" << sc_core::sc_time_stamp() << "+"
                  << delay << "] " << name_str << " LT RX "
                  << ext->cmd_name()
                  << " addr=0x" << std::hex << (int)ext->slave_addr
                  << " ok=" << ok << std::dec << "\n";
    }

    // =========================================================================
    // AT: nb_transport_fw — non-blocking, no wait()
    // =========================================================================
    tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                        tlm::tlm_phase& phase,
                                        sc_core::sc_time& t)
    {
        if (phase == tlm::BEGIN_REQ) {
            m_peq->notify(trans, phase, t);
            return tlm::TLM_ACCEPTED;
        } else if (phase == tlm::END_RESP) {
            return tlm::TLM_COMPLETED;
        }
        return tlm::TLM_ACCEPTED;
    }

    // =========================================================================
    // AT: PEQ callback — SC_METHOD, no wait() (IEEE 1666 §5.2.16)
    // =========================================================================
    void peq_cb(tlm::tlm_generic_payload& trans, const tlm::tlm_phase& phase) {
        if (phase == tlm::BEGIN_REQ) {
            SMBusExtension* ext = nullptr;
            trans.get_extension(ext);
            if (!ext || ext->slave_addr != slave_address) {
                trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
                tlm::tlm_phase resp = tlm::BEGIN_RESP;
                sc_core::sc_time t  = sc_core::SC_ZERO_TIME;
                socket->nb_transport_bw(trans, resp, t);
                return;
            }
            sc_core::sc_time proc_time =
                timing.byte_time_at() * (1 + (int)ext->data.size());
            m_peq->notify(trans, tlm::END_REQ, proc_time);

        } else if (phase == tlm::END_REQ) {
            SMBusExtension* ext = nullptr;
            trans.get_extension(ext);

            sc_core::sc_time dummy = sc_core::SC_ZERO_TIME;
            bool ok = process_transaction(ext, dummy);
            trans.set_response_status(ok ? tlm::TLM_OK_RESPONSE
                                         : tlm::TLM_GENERIC_ERROR_RESPONSE);

            std::cout << "[" << sc_core::sc_time_stamp() << "] "
                      << name_str << " AT RX "
                      << (ext ? ext->cmd_name() : "?")
                      << " addr=0x" << std::hex
                      << (int)(ext ? ext->slave_addr : 0)
                      << " ok=" << ok << std::dec << "\n";

            tlm::tlm_phase resp = tlm::BEGIN_RESP;
            sc_core::sc_time t  = sc_core::SC_ZERO_TIME;
            socket->nb_transport_bw(trans, resp, t);
        }
    }

    // =========================================================================
    // Common transaction processing (LT and AT)
    // =========================================================================
    bool process_transaction(SMBusExtension* ext, sc_core::sc_time& delay) {
        if (!ext) return false;

        if (ext->use_pec && !ext->rw) {
            std::vector<uint8_t> pec_data = {
                (uint8_t)((ext->slave_addr << 1) | 0), ext->command_code};
            pec_data.insert(pec_data.end(), ext->data.begin(), ext->data.end());
            if (compute_pec(pec_data) != ext->pec_byte) {
                std::cerr << "[" << name_str << "] PEC error!\n";
                return false;
            }
        }

        switch (ext->cmd_type) {
            case SMBusCmd::QUICK_COMMAND:
                sig_reg.write(0); break;
            case SMBusCmd::SEND_BYTE:
                if (!ext->data.empty()) {
                    sig_data.write(ext->data[0]);
                    registers[0] = ext->data[0];
                }
                break;
            case SMBusCmd::RECEIVE_BYTE:
                ext->data.resize(1);
                ext->data[0] = read_reg(0);
                sig_data.write(ext->data[0]);
                break;
            case SMBusCmd::WRITE_BYTE:
                sig_reg.write(ext->command_code);
                if (!ext->data.empty()) {
                    write_reg(ext->command_code, ext->data[0]);
                    sig_data.write(ext->data[0]);
                }
                break;
            case SMBusCmd::WRITE_WORD:
                sig_reg.write(ext->command_code);
                if (ext->data.size() >= 2) {
                    write_reg(ext->command_code,     ext->data[0]);
                    write_reg(ext->command_code + 1, ext->data[1]);
                    sig_data.write(ext->data[0]);
                }
                break;
            case SMBusCmd::READ_BYTE:
                sig_reg.write(ext->command_code);
                ext->data.resize(1);
                ext->data[0] = read_reg(ext->command_code);
                sig_data.write(ext->data[0]);
                break;
            case SMBusCmd::READ_WORD:
                sig_reg.write(ext->command_code);
                ext->data.resize(2);
                ext->data[0] = read_reg(ext->command_code);
                ext->data[1] = read_reg(ext->command_code + 1);
                sig_data.write(ext->data[0]);
                break;
            case SMBusCmd::PROCESS_CALL:
                sig_reg.write(ext->command_code);
                if (ext->data.size() >= 2) {
                    uint16_t in  = (uint16_t)(ext->data[0] | (ext->data[1] << 8));
                    uint16_t out = (uint16_t)(~in);
                    ext->data[0] = out & 0xFF;
                    ext->data[1] = (out >> 8) & 0xFF;
                    sig_data.write(ext->data[0]);
                }
                break;
            case SMBusCmd::BLOCK_WRITE:
                sig_reg.write(ext->command_code);
                for (size_t i = 0; i < ext->data.size(); i++)
                    write_reg((uint8_t)(ext->command_code + i), ext->data[i]);
                break;
            case SMBusCmd::BLOCK_READ:
                sig_reg.write(ext->command_code);
                ext->data.resize(ext->byte_count);
                for (size_t i = 0; i < ext->data.size(); i++)
                    ext->data[i] = read_reg((uint8_t)(ext->command_code + i));
                break;
            default:
                return false;
        }
        delay += timing.tSU_DAT;
        return true;
    }
};

} // namespace smbus
