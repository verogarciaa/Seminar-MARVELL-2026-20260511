// =============================================================================
// Example 07 - Direct Memory Interface (DMI)
// Covers: get_direct_mem_ptr, dmi_data fields, initiator caching, invalidation,
//         performance comparison with/without DMI
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <iostream>
#include <iomanip>
#include <cstring>

using namespace sc_core;

static const unsigned MEM_SIZE  = 4096;
static const int      N_TRANS   = 200;
static const sc_time  RD_LAT(5, SC_NS);
static const sc_time  WR_LAT(5, SC_NS);
static const sc_time  BT_LAT(10, SC_NS);  // b_transport latency

// -----------------------------------------------------------------------------
// DMI-capable memory target
// -----------------------------------------------------------------------------
SC_MODULE(DmiMemory) {
    tlm_utils::simple_target_socket<DmiMemory> tsock;
    uint8_t mem[MEM_SIZE];

    SC_CTOR(DmiMemory) : tsock("tsock") {
        tsock.register_b_transport(this, &DmiMemory::b_transport);
        tsock.register_get_direct_mem_ptr(this, &DmiMemory::get_direct_mem_ptr);
        tsock.register_transport_dbg(this, &DmiMemory::transport_dbg);
        memset(mem, 0xAB, MEM_SIZE);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t     addr = trans.get_address();
        unsigned int len  = trans.get_data_length();

        if (addr + len > MEM_SIZE) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
            memcpy(mem + addr, trans.get_data_ptr(), len);
        else
            memcpy(trans.get_data_ptr(), mem + addr, len);

        // Hint that DMI is available for this region
        trans.set_dmi_allowed(true);
        delay += BT_LAT;
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }

    // Called by initiator after seeing dmi_allowed=true
    bool get_direct_mem_ptr(tlm::tlm_generic_payload& /*trans*/,
                            tlm::tlm_dmi& dmi_data) {
        dmi_data.set_dmi_ptr(mem);
        dmi_data.set_start_address(0);
        dmi_data.set_end_address(MEM_SIZE - 1);
        dmi_data.set_read_latency(RD_LAT);
        dmi_data.set_write_latency(WR_LAT);
        dmi_data.allow_read_write();
        std::cout << "[DmiMemory] DMI pointer granted: ptr=" << (void*)mem
                  << "  range=[0, " << MEM_SIZE - 1 << "]\n";
        return true;
    }

    unsigned int transport_dbg(tlm::tlm_generic_payload& trans) {
        uint64_t addr = trans.get_address();
        unsigned int len = trans.get_data_length();
        if (addr + len > MEM_SIZE) return 0;
        if (trans.get_command() == tlm::TLM_READ_COMMAND)
            memcpy(trans.get_data_ptr(), mem + addr, len);
        else
            memcpy(mem + addr, trans.get_data_ptr(), len);
        return len;
    }

    // Simulate a memory remap event - invalidate DMI
    void trigger_invalidation() {
        std::cout << "[DmiMemory] Triggering DMI invalidation\n";
        tsock->invalidate_direct_mem_ptr(0, MEM_SIZE - 1);
    }
};

// -----------------------------------------------------------------------------
// Initiator that uses DMI when available
// -----------------------------------------------------------------------------
SC_MODULE(DmiInitiator) {
    tlm_utils::simple_initiator_socket<DmiInitiator> isock;

    // Cached DMI data
    bool     dmi_valid;
    uint8_t* dmi_ptr;
    uint64_t dmi_start;
    uint64_t dmi_end;
    sc_time  dmi_rd_lat;
    sc_time  dmi_wr_lat;

    DmiMemory* mem_ref;  // for triggering invalidation in demo

    SC_CTOR(DmiInitiator)
        : isock("isock"), dmi_valid(false), dmi_ptr(nullptr),
          dmi_start(0), dmi_end(0), mem_ref(nullptr) {
        isock.register_invalidate_direct_mem_ptr(
            this, &DmiInitiator::invalidate_dmi);
        SC_THREAD(run);
    }

    // Called by target when DMI region is invalidated
    void invalidate_dmi(sc_dt::uint64 start, sc_dt::uint64 end) {
        if (dmi_valid && dmi_end >= start && dmi_start <= end) {
            std::cout << "[DmiInitiator] DMI invalidated for range ["
                      << start << ", " << end << "]\n";
            dmi_valid = false;
            dmi_ptr   = nullptr;
        }
    }

    // Write using DMI if available, else b_transport
    void write32(uint64_t addr, uint32_t data) {
        if (dmi_valid && addr >= dmi_start && addr + 4 <= dmi_end + 1) {
            memcpy(dmi_ptr + (addr - dmi_start), &data, 4);
            wait(dmi_wr_lat);
        } else {
            tlm::tlm_generic_payload trans;
            sc_time delay = SC_ZERO_TIME;
            trans.set_command(tlm::TLM_WRITE_COMMAND);
            trans.set_address(addr);
            trans.set_data_ptr(reinterpret_cast<unsigned char*>(&data));
            trans.set_data_length(4);
            trans.set_streaming_width(4);
            trans.set_byte_enable_ptr(nullptr);
            trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
            isock->b_transport(trans, delay);
            wait(delay);

            // Try to get DMI after first b_transport
            if (!dmi_valid && trans.is_dmi_allowed()) {
                tlm::tlm_dmi dmi_data;
                if (isock->get_direct_mem_ptr(trans, dmi_data)) {
                    dmi_valid  = true;
                    dmi_ptr    = dmi_data.get_dmi_ptr();
                    dmi_start  = dmi_data.get_start_address();
                    dmi_end    = dmi_data.get_end_address();
                    dmi_rd_lat = dmi_data.get_read_latency();
                    dmi_wr_lat = dmi_data.get_write_latency();
                    std::cout << "[DmiInitiator] DMI acquired @" << sc_time_stamp()
                              << "  lat_wr=" << dmi_wr_lat
                              << "  lat_rd=" << dmi_rd_lat << "\n";
                }
            }
        }
    }

    // Read using DMI if available, else b_transport
    uint32_t read32(uint64_t addr) {
        uint32_t result = 0;
        if (dmi_valid && addr >= dmi_start && addr + 4 <= dmi_end + 1) {
            memcpy(&result, dmi_ptr + (addr - dmi_start), 4);
            wait(dmi_rd_lat);
        } else {
            tlm::tlm_generic_payload trans;
            sc_time delay = SC_ZERO_TIME;
            trans.set_command(tlm::TLM_READ_COMMAND);
            trans.set_address(addr);
            trans.set_data_ptr(reinterpret_cast<unsigned char*>(&result));
            trans.set_data_length(4);
            trans.set_streaming_width(4);
            trans.set_byte_enable_ptr(nullptr);
            trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
            isock->b_transport(trans, delay);
            wait(delay);
        }
        return result;
    }

    void run() {
        std::cout << "=== Example 07: DMI ===\n\n";

        // --- Phase 1: first transaction goes through b_transport, acquires DMI ---
        std::cout << "--- Phase 1: first write (b_transport, acquires DMI) ---\n";
        write32(0x00, 0x11111111);
        std::cout << "  @" << sc_time_stamp() << "  dmi_valid=" << dmi_valid << "\n";

        // --- Phase 2: subsequent transactions use DMI directly ---
        std::cout << "\n--- Phase 2: " << N_TRANS << " writes via DMI ---\n";
        sc_time t0 = sc_time_stamp();
        for (int i = 0; i < N_TRANS; ++i)
            write32((i % (MEM_SIZE/4)) * 4, 0xA0000000 + i);
        sc_time t1 = sc_time_stamp();
        std::cout << "  " << N_TRANS << " DMI writes in " << (t1 - t0)
                  << "  (" << N_TRANS << " x " << dmi_wr_lat << ")\n";

        // --- Phase 3: trigger invalidation ---
        std::cout << "\n--- Phase 3: invalidation ---\n";
        mem_ref->trigger_invalidation();
        std::cout << "  dmi_valid after invalidation: " << dmi_valid << "\n";

        // --- Phase 4: next write re-acquires DMI ---
        std::cout << "\n--- Phase 4: re-acquire DMI ---\n";
        write32(0x00, 0xDEADBEEF);
        std::cout << "  dmi_valid after re-acquire: " << dmi_valid << "\n";

        // --- Verify data ---
        std::cout << "\n--- Verification ---\n";
        uint32_t v = read32(0x00);
        std::cout << "  read32(0x00) = 0x" << std::hex << v << std::dec
                  << (v == 0xDEADBEEF ? "  PASS" : "  FAIL") << "\n";

        sc_stop();
    }
};

// -----------------------------------------------------------------------------
// sc_main
// -----------------------------------------------------------------------------
int sc_main(int /*argc*/, char* /*argv*/[]) {
    DmiInitiator init("init");
    DmiMemory    mem("mem");
    init.isock.bind(mem.tsock);
    init.mem_ref = &mem;
    sc_start();
    return 0;
}
