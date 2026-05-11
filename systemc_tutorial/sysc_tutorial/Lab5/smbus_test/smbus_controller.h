// =============================================================================
// smbus_controller.h
// SMBus Controller (Master) - TLM-2.0 Initiator
//
// Signal waveforms comply with SMBus Spec 3.3.1:
//   Figure 6  : timing measurements (tBUF, tHD:STA, tSU:STA, tSU:STO,
//               tHD:DAT, tSU:DAT, tLOW, tHIGH, tR, tF)
//   Figure 11 : START / STOP conditions
//   Figure 12 : byte format (MSB first, 8 data bits + 1 ACK/NACK bit)
//   Figure 13 : ACK  — receiver pulls SMBDAT LOW during 9th clock pulse
//   Figure 14 : NACK — SMBDAT remains HIGH during 9th clock pulse
//
// Waveform rules (from spec):
//   START  : SMBDAT HIGH→LOW while SMBCLK HIGH; hold tHD:STA; CLK LOW; tLOW
//   STOP   : DAT LOW; tSU:STO; CLK HIGH; tHIGH; DAT HIGH; tBUF
//   DATA   : SMBDAT stable while SMBCLK HIGH; changes only when CLK LOW
//   BITS   : MSB first; tSU:DAT before CLK rises; tHIGH; CLK falls; tLOW
//   ACK    : transmitter releases DAT; receiver pulls LOW during 9th CLK HIGH
//   NACK   : DAT remains HIGH during 9th clock pulse
//   Sr     : DAT HIGH; tSU:STA; CLK HIGH; tHIGH; DAT LOW; tHD:STA; CLK LOW; tLOW
//   IDLE   : both lines HIGH >= tBUF after STOP
//
// LT style (TLM-2.0 LRM §14.2):
//   1. Call b_transport() — slave processes register op, sets response + data
//   2. Generate full SMBus waveform for VCD using known result (ACK/NACK
//      driven from TLM response, not from bus reads — LT is not cycle-accurate)
//   3. wait(delay) to advance simulation time
//
// AT style (TLM-2.0 LRM §14.3):
//   Full bit-level waveform with wait() (legal in SC_THREAD), then
//   nb_transport_fw(BEGIN_REQ) with t=0 (time already consumed by waveform).
//   ACK/NACK driven from bus reads (cycle-accurate).
//
// TLM-2.0 compliance:
//   - SC_INCLUDE_DYNAMIC_PROCESSES for peq_with_cb_and_phase
//   - m_peq(nullptr) in initializer list
//   - peq_cb() only notifies event (no nb_transport_fw — §14.4)
//   - SMBusPayloadPool (tlm_mm_interface) for acquire()/release() (§6.3)
//   - m_peq deleted in destructor
// =============================================================================
#pragma once
#define SC_INCLUDE_DYNAMIC_PROCESSES
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/peq_with_cb_and_phase.h>
#include <tlm_utils/tlm_quantumkeeper.h>
#include <vector>
#include <string>
#include "smbus_payload.h"
#include "smbus_timing_config.h"
#include "smbus_bus.h"

namespace smbus {

// =============================================================================
// SMBusPayloadPool — TLM-2.0 LRM §6.3: MM required for acquire()/release()
// =============================================================================
class SMBusPayloadPool : public tlm::tlm_mm_interface {
public:
    tlm::tlm_generic_payload* allocate() {
        return new tlm::tlm_generic_payload(this);
    }
    void free(tlm::tlm_generic_payload* trans) override {
        trans->reset();
        delete trans;
    }
};

SC_MODULE(SMBusController) {
    tlm_utils::simple_initiator_socket<SMBusController> socket;

    // VCD-traceable signals — driven bit-by-bit per SMBus spec waveform
    sc_core::sc_signal<bool>    sig_smbclk  {"ctrl_smbclk",   true};
    sc_core::sc_signal<bool>    sig_smbdat  {"ctrl_smbdat",   true};
    sc_core::sc_signal<bool>    sig_busy    {"ctrl_busy",     false};
    sc_core::sc_signal<bool>    sig_arb_lost{"ctrl_arb_lost", false};
    sc_core::sc_signal<uint8_t> sig_addr    {"ctrl_addr",     0};
    sc_core::sc_signal<uint8_t> sig_data    {"ctrl_data",     0};

    ModelingStyle     style;
    SMBusTimingConfig timing;
    SMBusBus*         bus;
    int               bus_id;
    std::string       name_str;

    SMBusPayloadPool             m_mm;
    tlm_utils::tlm_quantumkeeper m_qk;
    tlm_utils::peq_with_cb_and_phase<SMBusController>* m_peq;

    SC_HAS_PROCESS(SMBusController);

    SMBusController(sc_core::sc_module_name nm,
                    SMBusBus* bus_,
                    ModelingStyle style_ = ModelingStyle::LT,
                    const std::string& timing_json = "")
        : sc_module(nm), socket("socket"),
          style(style_), bus(bus_), name_str(std::string(nm)),
          m_peq(nullptr)
    {
        if (!timing_json.empty()) timing.load(timing_json);
        bus_id = bus->register_device();

        if (style == ModelingStyle::AT) {
            m_peq = new tlm_utils::peq_with_cb_and_phase<SMBusController>(
                        this, &SMBusController::peq_cb);
            socket.register_nb_transport_bw(this, &SMBusController::nb_transport_bw);
        }

        // Open-drain idle: both lines HIGH
        drive(true, true);
    }

    ~SMBusController() { delete m_peq; }

    // =========================================================================
    // Public API — called from SC_THREAD context
    // =========================================================================
    bool execute(uint8_t slave_addr, SMBusCmd cmd, uint8_t command_code,
                 std::vector<uint8_t>& data, bool rw = false, bool use_pec = false)
    {
        SMBusExtension* ext = new SMBusExtension();
        ext->slave_addr   = slave_addr;
        ext->rw           = rw;
        ext->command_code = command_code;
        ext->cmd_type     = cmd;
        ext->data         = data;
        ext->byte_count   = (uint8_t)data.size();
        ext->use_pec      = use_pec;
        ext->style        = style;
        ext->phase        = SMBusPhase::IDLE;
        ext->ack          = false;

        if (use_pec) {
            std::vector<uint8_t> pec_data = {
                (uint8_t)((slave_addr << 1) | (rw ? 1 : 0)), command_code};
            pec_data.insert(pec_data.end(), data.begin(), data.end());
            ext->pec_byte = compute_pec(pec_data);
        }

        bool result = false;
        if (style == ModelingStyle::LT) {
            tlm::tlm_generic_payload* trans = new tlm::tlm_generic_payload();
            setup_trans(trans, ext, slave_addr, rw, data);
            result = execute_lt(trans, ext, data);
            trans->release_extension(ext);
            delete trans;
        } else {
            tlm::tlm_generic_payload* trans = m_mm.allocate();
            trans->acquire();
            setup_trans(trans, ext, slave_addr, rw, data);
            result = execute_at(trans, ext);
            if (rw || ext->cmd_type == SMBusCmd::PROCESS_CALL) data = ext->data;
            trans->release_extension(ext);
            trans->release();
        }
        return result;
    }

private:
    // =========================================================================
    // Drive helpers — write local VCD signal AND shared bus wire simultaneously
    // =========================================================================
    void drive(bool clk, bool dat) {
        sig_smbclk.write(clk);  sig_smbdat.write(dat);
        bus->drive_clk(bus_id, clk); bus->drive_dat(bus_id, dat);
    }
    void drive_clk(bool clk) { sig_smbclk.write(clk); bus->drive_clk(bus_id, clk); }
    void drive_dat(bool dat) { sig_smbdat.write(dat); bus->drive_dat(bus_id, dat); }

    // =========================================================================
    // SMBus waveform primitives (Figure 6, 11, 12, 13, 14)
    // All use wait() — legal in SC_THREAD context.
    //
    // START (Figure 11):
    //   Pre: CLK=H, DAT=H
    //   DAT H→L (START event); wait tHD:STA; CLK H→L; wait tLOW
    // =========================================================================
    void waveform_start() {
        drive(true, true);
        wait(timing.tBUF);          // bus free time before START
        drive_dat(false);           // SMBDAT HIGH→LOW while CLK HIGH = START
        wait(timing.tHD_STA);       // hold time after START (tHD:STA)
        drive_clk(false);           // CLK HIGH→LOW
        wait(timing.tLOW);          // first clock low period
    }

    // =========================================================================
    // REPEATED START (Figure 6, spec §5.1.2):
    //   Pre: CLK=L (end of previous bit)
    //   DAT L→H; wait tSU:STA; CLK L→H; wait tHIGH;
    //   DAT H→L (Sr event); wait tHD:STA; CLK H→L; wait tLOW
    // =========================================================================
    void waveform_repeated_start() {
        drive_dat(true);            // release DAT HIGH
        wait(timing.tSU_STA);       // setup time for Sr (tSU:STA)
        drive_clk(true);            // CLK LOW→HIGH
        wait(timing.tHIGH_min);     // clock high period
        drive_dat(false);           // DAT HIGH→LOW while CLK HIGH = Sr
        wait(timing.tHD_STA);       // hold time after Sr
        drive_clk(false);           // CLK HIGH→LOW
        wait(timing.tLOW);          // clock low period
    }

    // =========================================================================
    // STOP (Figure 11):
    //   Pre: CLK=L
    //   DAT→L; wait tSU:STO; CLK L→H; wait tHIGH;
    //   DAT L→H while CLK=H (STOP event); wait tBUF
    // =========================================================================
    void waveform_stop() {
        drive_dat(false);           // ensure DAT LOW before STOP setup
        wait(timing.tSU_STO);       // STOP setup time (tSU:STO)
        drive_clk(true);            // CLK LOW→HIGH
        wait(timing.tHIGH_min);     // clock high period
        drive_dat(true);            // DAT LOW→HIGH while CLK=H = STOP event
        wait(timing.tBUF);          // bus free time after STOP
    }

    // =========================================================================
    // Send one bit (Figure 6, Figure 12):
    //   Pre: CLK=L
    //   DAT = bit (data changes only when CLK LOW); wait tSU:DAT;
    //   CLK L→H; wait tHIGH (data stable); CLK H→L; wait tLOW
    //
    // In AT mode: returns false if arbitration lost (drove H, bus reads L).
    // In LT mode: arbitration not checked (LT is not cycle-accurate).
    // =========================================================================
    bool waveform_send_bit(bool bit, bool check_arb = false) {
        drive_dat(bit);             // set SMBDAT (only when CLK is LOW)
        wait(timing.tSU_DAT);       // data setup time (tSU:DAT)
        drive_clk(true);            // CLK LOW→HIGH
        wait(timing.tHIGH_min);     // data valid window (tHIGH)
        bool arb_ok = true;
        if (check_arb) arb_ok = !(bit && !bus->read_dat());
        drive_clk(false);           // CLK HIGH→LOW
        wait(timing.tLOW);          // clock low period (tLOW)
        return arb_ok;
    }

    // =========================================================================
    // Receive one bit (controller releases DAT, samples during CLK HIGH):
    //   Pre: CLK=L
    //   DAT→H (release); wait tSU:DAT; CLK L→H; wait tHIGH; sample;
    //   CLK H→L; wait tLOW
    // =========================================================================
    bool waveform_recv_bit() {
        drive_dat(true);            // release SMBDAT (open-drain HIGH)
        wait(timing.tSU_DAT);
        drive_clk(true);            // CLK LOW→HIGH
        wait(timing.tHIGH_min);
        bool bit = bus->read_dat(); // sample during CLK HIGH
        drive_clk(false);           // CLK HIGH→LOW
        wait(timing.tLOW);
        return bit;
    }

    // =========================================================================
    // Send one byte MSB first (Figure 12)
    // =========================================================================
    bool waveform_send_byte(uint8_t byte, bool check_arb = false) {
        for (int b = 7; b >= 0; b--)
            if (!waveform_send_bit((byte >> b) & 1, check_arb)) return false;
        return true;
    }

    // =========================================================================
    // Receive one byte MSB first
    // =========================================================================
    uint8_t waveform_recv_byte() {
        uint8_t byte = 0;
        for (int b = 7; b >= 0; b--)
            if (waveform_recv_bit()) byte |= (1 << b);
        return byte;
    }

    // =========================================================================
    // ACK clock pulse — controller drives DAT LOW (Figure 13)
    // =========================================================================
    void waveform_send_ack()  { waveform_send_bit(false); } // ACK  = LOW
    void waveform_send_nack() { waveform_send_bit(true);  } // NACK = HIGH

    // =========================================================================
    // Receive ACK/NACK from target (9th clock pulse):
    //   Controller releases DAT; target pulls LOW for ACK, leaves HIGH for NACK
    //   Returns true = ACK received
    // =========================================================================
    bool waveform_recv_ack() {
        return !waveform_recv_bit(); // LOW=ACK→true, HIGH=NACK→false
    }

    // =========================================================================
    // LT: Loosely-Timed (TLM-2.0 LRM §14.2)
    //
    // Step 1: Call b_transport() — slave processes register op, fills ext->data
    //         for reads, sets TLM_OK_RESPONSE.
    // Step 2: Generate full SMBus waveform for VCD using the known result.
    //         ACK/NACK bits are driven from TLM response (not bus reads) because
    //         LT is not cycle-accurate — the slave does not drive the bus.
    // Step 3: wait(delay) to advance simulation time.
    //
    // Protocol sequences per SMBus Spec 3.3.1 §6.5:
    //   WRITE_BYTE : S | Addr+Wr | A | CmdCode | A | DataByte | A | P
    //   READ_BYTE  : S | Addr+Wr | A | CmdCode | A | Sr | Addr+Rd | A | Data | N | P
    //   WRITE_WORD : S | Addr+Wr | A | CmdCode | A | DataLo | A | DataHi | A | P
    //   READ_WORD  : S | Addr+Wr | A | CmdCode | A | Sr | Addr+Rd | A | Lo | A | Hi | N | P
    //   SEND_BYTE  : S | Addr+Wr | A | DataByte | A | P
    //   RECV_BYTE  : S | Addr+Rd | A | DataByte | N | P
    //   QUICK_CMD  : S | Addr+R/W | A | P
    //   PROC_CALL  : S | Addr+Wr | A | Cmd | A | DataLo | A | DataHi | A |
    //                Sr | Addr+Rd | A | DataLo | A | DataHi | N | P
    // =========================================================================
    bool execute_lt(tlm::tlm_generic_payload* trans,
                    SMBusExtension* ext,
                    std::vector<uint8_t>& caller_data)
    {
        sig_busy.write(true);
        sig_addr.write(ext->slave_addr);

        // --- Step 1: TLM transaction (slave processes register op) ---
        sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
        socket->b_transport(*trans, delay);

        bool ok = (trans->get_response_status() == tlm::TLM_OK_RESPONSE);

        // Copy read data back to caller (slave wrote into ext->data)
        if (ext->rw || ext->cmd_type == SMBusCmd::PROCESS_CALL)
            caller_data = ext->data;

        // --- Step 2: Generate SMBus waveform for VCD ---
        // ACK is driven from TLM result (not bus reads — LT is not cycle-accurate)
        bool needs_cmd = (ext->cmd_type != SMBusCmd::QUICK_COMMAND &&
                          ext->cmd_type != SMBusCmd::SEND_BYTE &&
                          ext->cmd_type != SMBusCmd::RECEIVE_BYTE);
        bool first_rw = (ext->rw && !needs_cmd) ? true : false;

        // START
        waveform_start();

        // Address byte + R/W (first phase always write if cmd code follows)
        uint8_t addr_byte = (uint8_t)((ext->slave_addr << 1) | (first_rw ? 1 : 0));
        waveform_send_byte(addr_byte);
        // ACK from target (driven LOW by target — modelled as known ok result)
        if (ok) waveform_send_ack(); else { waveform_send_nack(); waveform_stop(); goto lt_done; }

        // Command code
        if (needs_cmd) {
            waveform_send_byte(ext->command_code);
            waveform_send_ack(); // target ACKs command code
        }

        // Write data phase
        if (!ext->rw) {
            for (size_t i = 0; i < ext->data.size(); i++) {
                sig_data.write(ext->data[i]);
                waveform_send_byte(ext->data[i]);
                waveform_send_ack();
            }
            if (ext->use_pec) {
                waveform_send_byte(ext->pec_byte);
                waveform_send_ack();
            }
        }

        // PROCESS_CALL write phase (same as WRITE_WORD, then Sr for read)
        if (ext->cmd_type == SMBusCmd::PROCESS_CALL) {
            // data already sent above in !ext->rw branch (PROCESS_CALL has rw=false)
            // Now do Sr + re-address + read response
            waveform_repeated_start();
            waveform_send_byte((uint8_t)((ext->slave_addr << 1) | 1));
            waveform_send_ack();
            for (size_t i = 0; i < ext->data.size(); i++) {
                sig_data.write(ext->data[i]);
                waveform_send_byte(ext->data[i]); // controller clocks out slave data
                if (i == ext->data.size() - 1) waveform_send_nack();
                else                            waveform_send_ack();
            }
        }

        // Read data phase (READ_BYTE, READ_WORD, RECEIVE_BYTE)
        if (ext->rw) {
            if (needs_cmd) {
                // Repeated START + re-address with Rd=1
                waveform_repeated_start();
                waveform_send_byte((uint8_t)((ext->slave_addr << 1) | 1));
                waveform_send_ack();
            }
            for (size_t i = 0; i < ext->data.size(); i++) {
                sig_data.write(ext->data[i]);
                // Controller clocks out the data bits (slave drives SMBDAT)
                // In LT waveform we send the known data value for VCD accuracy
                waveform_send_byte(ext->data[i]);
                if (i == ext->data.size() - 1)
                    waveform_send_nack(); // NACK last byte (Figure 13/14)
                else
                    waveform_send_ack();
            }
            if (ext->use_pec) {
                waveform_send_byte(ext->pec_byte);
                waveform_send_nack();
            }
        }

        // STOP
        waveform_stop();

lt_done:
        // --- Step 3: Advance simulation time ---
        if (delay > sc_core::SC_ZERO_TIME) wait(delay);

        sig_busy.write(false);
        if (!ext->data.empty()) sig_data.write(ext->data[0]);

        std::cout << "[" << sc_core::sc_time_stamp() << "] "
                  << name_str << " LT " << ext->cmd_name()
                  << " addr=0x" << std::hex << (int)ext->slave_addr
                  << " ok=" << ok << std::dec << "\n";
        return ok;
    }

    // =========================================================================
    // AT: Approximately-Timed (TLM-2.0 LRM §14.3)
    //
    // Full bit-level waveform with wait() (legal in SC_THREAD).
    // ACK/NACK read from bus (cycle-accurate — slave drives bus in AT).
    // After waveform, nb_transport_fw(BEGIN_REQ) with t=0 (time already
    // consumed by waveform wait() calls).
    // =========================================================================
    bool execute_at(tlm::tlm_generic_payload* trans, SMBusExtension* ext) {
        while (!bus->is_idle()) wait(timing.tBUF);

        sig_busy.write(true);
        sig_addr.write(ext->slave_addr);

        bool needs_cmd = (ext->cmd_type != SMBusCmd::QUICK_COMMAND &&
                          ext->cmd_type != SMBusCmd::SEND_BYTE &&
                          ext->cmd_type != SMBusCmd::RECEIVE_BYTE);
        bool first_rw = (ext->rw && !needs_cmd) ? true : false;

        // START
        waveform_start();

        // Address + R/W with arbitration check
        uint8_t addr_byte = (uint8_t)((ext->slave_addr << 1) | (first_rw ? 1 : 0));
        bool arb_ok = waveform_send_byte(addr_byte, true);
        if (!arb_ok) {
            waveform_stop();
            sig_arb_lost.write(true);
            wait(sc_core::sc_time(10, sc_core::SC_NS));
            sig_arb_lost.write(false);
            sig_busy.write(false);
            trans->set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
            return false;
        }

        // ACK from target (bus read)
        bool ack = waveform_recv_ack();
        if (!ack) {
            waveform_stop();
            sig_busy.write(false);
            trans->set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
            return false;
        }

        // Command code
        if (needs_cmd) {
            waveform_send_byte(ext->command_code);
            waveform_recv_ack();
        }

        // Write data
        if (!ext->rw) {
            for (size_t i = 0; i < ext->data.size(); i++) {
                sig_data.write(ext->data[i]);
                waveform_send_byte(ext->data[i]);
                waveform_recv_ack();
            }
            if (ext->use_pec) {
                waveform_send_byte(ext->pec_byte);
                waveform_recv_ack();
            }
        }

        // Repeated START for read commands
        if (ext->rw && needs_cmd) {
            waveform_repeated_start();
            waveform_send_byte((uint8_t)((ext->slave_addr << 1) | 1), true);
            waveform_recv_ack();
        }

        // Read data
        if (ext->rw) {
            for (size_t i = 0; i < ext->data.size(); i++) {
                uint8_t b = waveform_recv_byte();
                ext->data[i] = b;
                sig_data.write(b);
                if (i == ext->data.size() - 1) waveform_send_nack();
                else                            waveform_send_ack();
            }
            if (ext->use_pec) {
                uint8_t pec = waveform_recv_byte();
                waveform_send_nack();
                ext->ack = (pec == ext->pec_byte);
            }
        }

        // STOP
        waveform_stop();

        // --- TLM-2.0 AT handshake (t=0: time already consumed by waveform) ---
        sc_core::sc_time t = sc_core::SC_ZERO_TIME;
        tlm::tlm_phase phase = tlm::BEGIN_REQ;
        tlm::tlm_sync_enum status = socket->nb_transport_fw(*trans, phase, t);

        if (status == tlm::TLM_ACCEPTED || status == tlm::TLM_UPDATED) {
            wait(m_at_response_event);  // SC_THREAD — legal
            tlm::tlm_phase end_resp = tlm::END_RESP;
            sc_core::sc_time t2 = sc_core::SC_ZERO_TIME;
            socket->nb_transport_fw(*trans, end_resp, t2);
        }

        sig_busy.write(false);
        if (!ext->data.empty()) sig_data.write(ext->data[0]);

        bool ok = (trans->get_response_status() == tlm::TLM_OK_RESPONSE);
        std::cout << "[" << sc_core::sc_time_stamp() << "] "
                  << name_str << " AT " << ext->cmd_name()
                  << " addr=0x" << std::hex << (int)ext->slave_addr
                  << " ok=" << ok << std::dec << "\n";
        return ok;
    }

    // =========================================================================
    // AT backward path — non-blocking, no wait(), no nb_transport_fw (§14.4)
    // =========================================================================
    sc_core::sc_event m_at_response_event;

    tlm::tlm_sync_enum nb_transport_bw(tlm::tlm_generic_payload& trans,
                                        tlm::tlm_phase& phase,
                                        sc_core::sc_time& t)
    {
        if (phase == tlm::BEGIN_RESP)
            m_peq->notify(trans, phase, t);
        return tlm::TLM_ACCEPTED;
    }

    void peq_cb(tlm::tlm_generic_payload& trans, const tlm::tlm_phase& phase) {
        if (phase == tlm::BEGIN_RESP)
            m_at_response_event.notify(sc_core::SC_ZERO_TIME);
        (void)trans;
    }

    void setup_trans(tlm::tlm_generic_payload* trans,
                     SMBusExtension* ext,
                     uint8_t slave_addr, bool rw,
                     std::vector<uint8_t>& data)
    {
        trans->set_extension(ext);
        trans->set_command(rw ? tlm::TLM_READ_COMMAND : tlm::TLM_WRITE_COMMAND);
        trans->set_address(slave_addr);
        if (!data.empty()) {
            trans->set_data_ptr(ext->data.data());
            trans->set_data_length((unsigned int)ext->data.size());
        }
        trans->set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
    }
};

} // namespace smbus
