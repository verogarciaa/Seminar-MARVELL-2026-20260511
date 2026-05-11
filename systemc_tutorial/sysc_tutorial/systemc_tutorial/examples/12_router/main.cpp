// =============================================================================
// Example 12 - Interconnect: Router / Bus Bridge
// Covers: multi-socket router, address map, tagged sockets,
//         2 initiators, 3 targets (memory, UART stub, timer stub)
// =============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <queue>
#include <vector>

using namespace sc_core;

// Address map
static const uint64_t RAM_BASE   = 0x0000'0000ULL;
static const uint64_t RAM_SIZE   = 0x0001'0000ULL;  // 64 KB
static const uint64_t UART_BASE  = 0x4000'0000ULL;
static const uint64_t UART_SIZE  = 0x0000'0100ULL;  // 256 B
static const uint64_t TIMER_BASE = 0x5000'0000ULL;
static const uint64_t TIMER_SIZE = 0x0000'0100ULL;  // 256 B

static const int N_INIT = 2;
static const int N_TARG = 3;

// =============================================================================
// Simple RAM target
// =============================================================================
SC_MODULE(Ram) {
    tlm_utils::simple_target_socket<Ram> tsock;
    std::vector<uint8_t> mem;

    SC_CTOR(Ram) : tsock("tsock"), mem(RAM_SIZE, 0) {
        tsock.register_b_transport(this, &Ram::b_transport);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t addr = trans.get_address();
        unsigned int len = trans.get_data_length();
        if (addr + len > RAM_SIZE) {
            trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            return;
        }
        if (trans.get_command() == tlm::TLM_WRITE_COMMAND)
            memcpy(mem.data() + addr, trans.get_data_ptr(), len);
        else
            memcpy(trans.get_data_ptr(), mem.data() + addr, len);
        delay += sc_time(5, SC_NS);
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// =============================================================================
// UART stub target (TX/RX loopback)
// Register map: 0x00=TX_DATA, 0x04=RX_DATA, 0x08=STATUS
// =============================================================================
SC_MODULE(UartStub) {
    tlm_utils::simple_target_socket<UartStub> tsock;

    std::queue<uint8_t> fifo;  // TX->RX loopback

    SC_CTOR(UartStub) : tsock("tsock") {
        tsock.register_b_transport(this, &UartStub::b_transport);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t     addr = trans.get_address();
        unsigned int len  = trans.get_data_length();
        unsigned char* ptr = trans.get_data_ptr();

        if (trans.get_command() == tlm::TLM_WRITE_COMMAND) {
            if (addr == 0x00 && len >= 1) {
                // TX: push byte to loopback FIFO
                fifo.push(ptr[0]);
                std::cout << "[UART] TX: '" << (char)ptr[0] << "' (0x"
                          << std::hex << (int)ptr[0] << std::dec << ")\n";
            }
        } else {
            if (addr == 0x04 && len >= 1) {
                // RX: pop byte from loopback FIFO
                if (!fifo.empty()) {
                    ptr[0] = fifo.front(); fifo.pop();
                    std::cout << "[UART] RX: '" << (char)ptr[0] << "'\n";
                } else {
                    ptr[0] = 0;
                }
            } else if (addr == 0x08 && len >= 1) {
                // STATUS: bit 0 = RX not empty
                ptr[0] = fifo.empty() ? 0 : 1;
            }
        }
        delay += sc_time(20, SC_NS);
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// =============================================================================
// Timer stub target
// Register map: 0x00=COUNT (read-only, increments each access)
// =============================================================================
SC_MODULE(TimerStub) {
    tlm_utils::simple_target_socket<TimerStub> tsock;
    uint32_t counter;

    SC_CTOR(TimerStub) : tsock("tsock"), counter(0) {
        tsock.register_b_transport(this, &TimerStub::b_transport);
    }

    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t addr = trans.get_address();
        if (trans.get_command() == tlm::TLM_READ_COMMAND && addr == 0x00) {
            memcpy(trans.get_data_ptr(), &counter, 4);
            ++counter;
            std::cout << "[Timer] READ count=" << counter - 1 << "\n";
        }
        delay += sc_time(3, SC_NS);
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// =============================================================================
// Router: 2 target sockets (from initiators), 3 initiator sockets (to targets)
// Uses tagged sockets to identify which initiator called
// =============================================================================
SC_MODULE(Router) {
    // Tagged sockets: the integer tag identifies which socket was called
    tlm_utils::simple_target_socket_tagged<Router>    tsock[N_INIT];
    tlm_utils::simple_initiator_socket_tagged<Router> isock[N_TARG];

    struct AddrRange {
        uint64_t base;
        uint64_t size;
        int      targ_idx;
        const char* name;
    };

    AddrRange map[N_TARG] = {
        { RAM_BASE,   RAM_SIZE,   0, "RAM"   },
        { UART_BASE,  UART_SIZE,  1, "UART"  },
        { TIMER_BASE, TIMER_SIZE, 2, "Timer" },
    };

    SC_CTOR(Router) {
        for (int i = 0; i < N_INIT; ++i) {
            char name[16];
            snprintf(name, sizeof(name), "tsock%d", i);
            tsock[i].register_b_transport(this, &Router::b_transport, i);
            tsock[i].register_transport_dbg(this, &Router::transport_dbg, i);
        }
    }

    void b_transport(int init_id, tlm::tlm_generic_payload& trans, sc_time& delay) {
        uint64_t addr = trans.get_address();

        for (auto& r : map) {
            if (addr >= r.base && addr < r.base + r.size) {
                std::cout << "[Router] init=" << init_id
                          << "  addr=0x" << std::hex << addr
                          << " -> " << r.name << std::dec << "\n";
                trans.set_address(addr - r.base);  // offset address
                isock[r.targ_idx]->b_transport(trans, delay);
                trans.set_address(addr);            // restore original address
                return;
            }
        }

        std::cout << "[Router] init=" << init_id
                  << "  addr=0x" << std::hex << addr << std::dec
                  << " -> UNMAPPED\n";
        trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
    }

    unsigned int transport_dbg(int /*init_id*/, tlm::tlm_generic_payload& trans) {
        uint64_t addr = trans.get_address();
        for (auto& r : map) {
            if (addr >= r.base && addr < r.base + r.size) {
                trans.set_address(addr - r.base);
                unsigned int n = isock[r.targ_idx]->transport_dbg(trans);
                trans.set_address(addr);
                return n;
            }
        }
        return 0;
    }
};

// =============================================================================
// Initiator 0: accesses RAM and UART
// =============================================================================
SC_MODULE(Cpu0) {
    tlm_utils::simple_initiator_socket<Cpu0> isock;

    SC_CTOR(Cpu0) : isock("isock") { SC_THREAD(run); }

    void write32(uint64_t addr, uint32_t data) {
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
    }

    uint32_t read32(uint64_t addr) {
        uint32_t result = 0;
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
        return result;
    }

    void run() {
        std::cout << "[CPU0] starting @" << sc_time_stamp() << "\n";

        // Write to RAM
        write32(RAM_BASE + 0x00, 0xDEADBEEF);
        write32(RAM_BASE + 0x04, 0xCAFEBABE);

        // Read back from RAM
        uint32_t v0 = read32(RAM_BASE + 0x00);
        uint32_t v1 = read32(RAM_BASE + 0x04);
        std::cout << "[CPU0] RAM[0]=0x" << std::hex << v0
                  << "  RAM[4]=0x" << v1 << std::dec << "\n";

        // Write to UART TX
        uint32_t ch = 'H';
        write32(UART_BASE + 0x00, ch);
        ch = 'i';
        write32(UART_BASE + 0x00, ch);

        std::cout << "[CPU0] done @" << sc_time_stamp() << "\n";
    }
};

// =============================================================================
// Initiator 1: accesses Timer and RAM
// =============================================================================
SC_MODULE(Cpu1) {
    tlm_utils::simple_initiator_socket<Cpu1> isock;

    SC_CTOR(Cpu1) : isock("isock") { SC_THREAD(run); }

    uint32_t read32(uint64_t addr) {
        uint32_t result = 0;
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
        return result;
    }

    void run() {
        wait(10, SC_NS);  // start slightly after CPU0
        std::cout << "[CPU1] starting @" << sc_time_stamp() << "\n";

        // Read timer 3 times
        for (int i = 0; i < 3; ++i) {
            uint32_t t = read32(TIMER_BASE + 0x00);
            std::cout << "[CPU1] Timer count=" << t
                      << "  @" << sc_time_stamp() << "\n";
        }

        // Read from RAM (written by CPU0)
        uint32_t v = read32(RAM_BASE + 0x00);
        std::cout << "[CPU1] RAM[0]=0x" << std::hex << v << std::dec
                  << "  @" << sc_time_stamp() << "\n";

        std::cout << "[CPU1] done @" << sc_time_stamp() << "\n";
        sc_stop();
    }
};

// =============================================================================
// sc_main
// =============================================================================
int sc_main(int /*argc*/, char* /*argv*/[]) {
    std::cout << "=== Example 12: Router / Interconnect ===\n";
    std::cout << "  RAM  : 0x" << std::hex << RAM_BASE
              << " - 0x" << RAM_BASE + RAM_SIZE - 1 << "\n";
    std::cout << "  UART : 0x" << UART_BASE << "\n";
    std::cout << "  Timer: 0x" << TIMER_BASE << std::dec << "\n\n";

    Cpu0      cpu0("cpu0");
    Cpu1      cpu1("cpu1");
    Router    router("router");
    Ram       ram("ram");
    UartStub  uart("uart");
    TimerStub timer("timer");

    // Connect initiators to router target sockets
    cpu0.isock.bind(router.tsock[0]);
    cpu1.isock.bind(router.tsock[1]);

    // Connect router initiator sockets to targets
    router.isock[0].bind(ram.tsock);
    router.isock[1].bind(uart.tsock);
    router.isock[2].bind(timer.tsock);

    sc_start();
    return 0;
}
