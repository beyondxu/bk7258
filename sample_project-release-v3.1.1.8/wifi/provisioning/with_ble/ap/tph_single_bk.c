#include <stdbool.h>
#include <stdio.h>
#include "tph_driver.h"

#define BK_CORE_CYCLES_PER_US 480U
#define D_SETUP_CYCLES BK_CORE_CYCLES_PER_US
#define FIRE_CYCLES (2U * BK_CORE_CYCLES_PER_US)
#define SAMPLE_CYCLES (2U * BK_CORE_CYCLES_PER_US)
#define REFILL_CYCLES (60U * BK_CORE_CYCLES_PER_US)
#define DWT_CYCLE_COUNT (*(volatile uint32_t *)0xE0001004U)

static const gpio_id_t address_pins[] = {
    PIN_TPH_A1, PIN_TPH_A2, PIN_TPH_A3, PIN_TPH_A4, PIN_TPH_A5, PIN_TPH_A6, PIN_TPH_A7
};
static const gpio_id_t select_pins[] = { PIN_TPH_S1, PIN_TPH_S2, PIN_TPH_S3, PIN_TPH_S4 };
static const gpio_id_t data_pins[] = {
    PIN_TPH_D1, PIN_TPH_D2, PIN_TPH_D3, PIN_TPH_D4, PIN_TPH_D5, PIN_TPH_D6
};

extern void dwt_delay_init(void);
static bool timing_failed;

/* The cycle counter times GPIO writes at the voted 480 MHz. Bound the wait
 * even if the counter stops. Scope at the head to verify actual edge timing. */
static inline bool wait_cycles(uint32_t cycles)
{
    const uint32_t start = DWT_CYCLE_COUNT;
    for (uint32_t reads = 0; reads < cycles; ++reads) {
        if ((uint32_t)(DWT_CYCLE_COUNT - start) >= cycles) return true;
    }
    return false;
}

static void set_address(unsigned address)
{
    for (unsigned bit = 0; bit < 7U; ++bit) {
        if (address & (1U << bit)) GPIO_UP(address_pins[bit]);
        else GPIO_DOWN(address_pins[bit]);
    }
}

static bool sample_zero(void)
{
    for (unsigned s = 0; s < 4U; ++s) {
        GPIO_DOWN(select_pins[s]);
        bool ok = wait_cycles(SAMPLE_CYCLES);
        GPIO_UP(select_pins[s]);
        if (!ok) return false;
    }
    return true;
}

static inline bool fire_dot(gpio_id_t select, gpio_id_t data)
{
    uint32_t irq_state = rtos_disable_int();
    GPIO_UP(data);
    bool ok = wait_cycles(D_SETUP_CYCLES);
    if (ok) {
        GPIO_DOWN(select);
        ok = wait_cycles(FIRE_CYCLES);
    }
    GPIO_DOWN(data);
    if (ok) ok = wait_cycles(SAMPLE_CYCLES);
    GPIO_UP(select);
    if (!ok) GPIO_DOWN(PIN_TPH_CE);
    rtos_enable_int(irq_state);
    return ok;
}

static void handle_timing_failure(void)
{
    GPIO_DOWN(PIN_TPH_CE);
    GPIO_DOWN(PIN_TPH_ENABLE);
    timing_failed = true;
    printf("[BK_SINGLE] timing counter failed; CE=LOW VP=OFF\r\n");
}

bool tph_single_bk_ready(void)
{
    dwt_delay_init();
    timing_failed = false;
    if (!wait_cycles(FIRE_CYCLES)) handle_timing_failure();
    return !timing_failed;
}

bool tph_single_bk_failed(void)
{
    return timing_failed;
}

__IRAM_SEC void tph_fire_one_column(const TphTestColumn_t *column)
{
    if (!column || timing_failed) return;
    const uint8_t *planes[] = { column->c_data, column->m_data, column->y_data };
    for (unsigned address = 0; address < 25U; ++address) {
        set_address(TPH_ADDR_TABLE[address]);
        GPIO_UP(PIN_TPH_CE);
        for (unsigned s = 0; s < 4U; ++s) {
            unsigned index = 2U * (25U * s + address);
            for (unsigned d = 0; d < 6U; ++d) {
                unsigned bit = index + (d & 1U);
                if ((planes[d / 2U][bit / 8U] & (1U << (bit % 8U))) &&
                    !fire_dot(select_pins[s], data_pins[d])) {
                    handle_timing_failure();
                    return;
                }
            }
        }
        if (!sample_zero()) {
            handle_timing_failure();
            return;
        }
        GPIO_DOWN(PIN_TPH_CE);
    }
    set_address(0);
    GPIO_UP(PIN_TPH_CE);
    bool ok = sample_zero();
    GPIO_DOWN(PIN_TPH_CE);
    if (!ok || !wait_cycles(REFILL_CYCLES)) handle_timing_failure();
}

int tph_single_bk_probe(bool powered)
{
    tph_gpio_init();
    if (!tph_single_bk_ready()) return -1;
    printf("[BK_SINGLE] probe=%s S1=GPIO38 D1=GPIO7 CE=GPIO32 trigger=GPIO0 "
           "nominal_fire_us=2 nominal_post_sample_us=2 pulses=8\r\n",
           powered ? "one_nozzle" : "rails_off");
    if (powered) tph_power_on();

    bool ok = true;
    for (unsigned i = 0; i < 8U && ok; ++i) {
        set_address(TPH_ADDR_TABLE[0]);
        GPIO_UP(PIN_SCOPE_TRIGGER);
        if (powered) GPIO_UP(PIN_TPH_CE);
        ok = fire_dot(PIN_TPH_S1, PIN_TPH_D1) && sample_zero();
        GPIO_DOWN(PIN_TPH_CE);
        GPIO_DOWN(PIN_SCOPE_TRIGGER);
        rtos_delay_milliseconds(5);
    }
    if (!ok) handle_timing_failure();

    set_address(0);
    if (powered) {
        if (ok) {
            GPIO_UP(PIN_TPH_CE);
            ok = sample_zero();
            GPIO_DOWN(PIN_TPH_CE);
        }
        tph_power_off();
    }
    return ok ? 0 : -1;
}
