#include <stdbool.h>
#include <stdio.h>
#include "tph_driver.h"
#include "motor_sdk_driver.h"

/* Direct-pin board, 200RPM17 schematic. P0 is ADC_OC1 and P1 is TSR. */
#define HEAD_VL_ENABLE GPIO_52
#define HEAD_VP_ENABLE GPIO_51
#define HEAD_CE GPIO_32

#define DWT_CONTROL (*(volatile uint32_t *)0xE0001000U)
#define DWT_CYCLES (*(volatile uint32_t *)0xE0001004U)
#define DEMCR (*(volatile uint32_t *)0xE000EDFCU)
#define CYCLES_PER_US 480U
#define SAMPLE_CYCLES (2U * CYCLES_PER_US)

static const gpio_id_t address_pins[] = {
    GPIO_34, GPIO_35, GPIO_33, GPIO_2, GPIO_39, GPIO_4, GPIO_29
};
static const gpio_id_t select_pins[] = {GPIO_38, GPIO_12, GPIO_3, GPIO_36};
static const gpio_id_t data_pins[] = {GPIO_7, GPIO_5, GPIO_6, GPIO_30, GPIO_37, GPIO_28};
static const uint8_t addresses[] = {
    0x07, 0x0B, 0x13, 0x0D, 0x15, 0x19, 0x0E, 0x16, 0x26, 0x1A,
    0x2A, 0x32, 0x1C, 0x2C, 0x4C, 0x34, 0x54, 0x64, 0x38, 0x58,
    0x68, 0x70, 0x23, 0x43, 0x25
};

extern bk_err_t gpio_dev_unmap(gpio_id_t pin);
static bool pins_ready, powered;
static volatile bool abort_requested;

/* Bound the wait even if the cycle counter stops. The physical edge
 * intervals still require a scope check on the direct-pin board. */
static inline bool wait_cycles(uint32_t cycles)
{
    const uint32_t start = DWT_CYCLES;
    for (uint32_t reads = 0; reads < cycles; ++reads) {
        if ((uint32_t)(DWT_CYCLES - start) >= cycles) return true;
    }
    return false;
}

static bk_err_t init_output(gpio_id_t pin, bool high)
{
    gpio_config_t config = {
        .io_mode = GPIO_OUTPUT_ENABLE,
        .pull_mode = GPIO_PULL_DISABLE,
        .func_mode = GPIO_SECOND_FUNC_DISABLE,
    };
    if (gpio_dev_unmap(pin) != BK_OK) return BK_FAIL;
    if (high) GPIO_UP(pin);
    else GPIO_DOWN(pin);
    return bk_gpio_set_config(pin, &config);
}

static void set_address(unsigned address)
{
    for (unsigned bit = 0; bit < 7U; ++bit) {
        if (address & (1U << bit)) GPIO_UP(address_pins[bit]);
        else GPIO_DOWN(address_pins[bit]);
    }
}

static bool select_address(unsigned address)
{
    set_address(address);
    uint32_t state = rtos_disable_int();
    const bool ok = !abort_requested;
    if (ok) GPIO_UP(HEAD_CE);
    rtos_enable_int(state);
    return ok;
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
    uint32_t state = rtos_disable_int();
    bool ok = !abort_requested;
    if (ok) {
        GPIO_UP(data);
        ok = wait_cycles(CYCLES_PER_US);
        if (ok) {
            GPIO_DOWN(select);
            ok = wait_cycles(2U * CYCLES_PER_US);
        }
        GPIO_DOWN(data);
        if (ok) ok = wait_cycles(SAMPLE_CYCLES);
        GPIO_UP(select);
    }
    if (!ok) GPIO_DOWN(HEAD_CE);
    rtos_enable_int(state);
    return ok;
}

void tph_single_bk_abort(void)
{
    abort_requested = true;
    GPIO_DOWN(HEAD_CE);
}

bk_err_t tph_mcu_comm_init(void)
{
    if (pins_ready) return BK_OK;
    if (init_output(HEAD_VP_ENABLE, false) != BK_OK ||
        init_output(HEAD_VL_ENABLE, false) != BK_OK ||
        init_output(HEAD_CE, false) != BK_OK) return BK_FAIL;

    for (unsigned bit = 0; bit < 7U; ++bit)
        if (init_output(address_pins[bit], false) != BK_OK) return BK_FAIL;
    for (unsigned d = 0; d < 6U; ++d)
        if (init_output(data_pins[d], false) != BK_OK) return BK_FAIL;
    for (unsigned s = 0; s < 4U; ++s)
        if (init_output(select_pins[s], true) != BK_OK) return BK_FAIL;

    DEMCR |= 1U << 24;
    DWT_CONTROL |= 1U;
    pins_ready = wait_cycles(CYCLES_PER_US);
    printf("[BK_SINGLE] printhead_gpio=%s DWT=%s nominal_fire_us=2 nominal_sample_us=2\r\n",
           pins_ready ? "ready" : "failed", pins_ready ? "running" : "failed");
    return pins_ready ? BK_OK : BK_FAIL;
}

bk_err_t tph_line_probe(void)
{
    return pins_ready && wait_cycles(CYCLES_PER_US) ? BK_OK : BK_FAIL;
}

bk_err_t tph_mcu_set_head_power(uint8_t enable)
{
    if (!pins_ready) return enable ? BK_FAIL : BK_OK;
    if (!enable) {
        GPIO_DOWN(HEAD_CE);
        if (powered) {
            GPIO_DOWN(HEAD_VP_ENABLE);
            rtos_delay_milliseconds(1);
            GPIO_DOWN(HEAD_VL_ENABLE);
            powered = false;
        }
        return BK_OK;
    }
    if (powered) return BK_OK;
    if (tph_line_probe() != BK_OK) return BK_FAIL;
    abort_requested = false;
    set_address(0);
    GPIO_UP(HEAD_VL_ENABLE);
    rtos_delay_milliseconds(10);
    GPIO_UP(HEAD_VP_ENABLE);
    rtos_delay_milliseconds(10);
    powered = true;

    GPIO_UP(HEAD_CE);
    bool ok = sample_zero();
    GPIO_DOWN(HEAD_CE);
    if (!ok) {
        (void)tph_mcu_set_head_power(0);
        return BK_FAIL;
    }
    return BK_OK;
}

void tph_power_on(void)
{
    bk_motor_boost_power(1);
    if (tph_mcu_comm_init() == BK_OK) (void)tph_mcu_set_head_power(1);
}

void tph_power_off(void)
{
    (void)tph_mcu_set_head_power(0);
    bk_motor_boost_power(0);
}

bk_err_t tph_fire_raw_column_bytes(const uint8_t *column)
{
    if (!column || !powered || abort_requested) return BK_FAIL;
    bool fired = false;
    for (unsigned address = 0; address < 25U; ++address) {
        const uint8_t *sections = column + address * 4U;
        if ((sections[0] | sections[1] | sections[2] | sections[3]) == 0) continue;
        if (!select_address(addresses[address])) goto stop;
        for (unsigned s = 0; s < 4U; ++s) {
            for (unsigned d = 0; d < 6U; ++d) {
                if ((sections[s] & (1U << d)) && !fire_dot(select_pins[s], data_pins[d])) goto stop;
            }
        }
        if (!sample_zero()) goto stop;
        GPIO_DOWN(HEAD_CE);
        fired = true;
    }
    if (!fired) return BK_OK;
    if (!select_address(0)) goto stop;
    bool ok = sample_zero();
    GPIO_DOWN(HEAD_CE);
    if (ok && wait_cycles(60U * CYCLES_PER_US) && !abort_requested) return BK_OK;
stop:
    (void)tph_mcu_set_head_power(0);
    printf("[BK_SINGLE] direct column stopped abort=%u\r\n", (unsigned)abort_requested);
    return BK_FAIL;
}

bk_err_t tph_fire_one_column_via_mcu(const TphTestColumn_t *column)
{
    if (!column) return BK_FAIL;
    const uint8_t *planes[] = {column->c_data, column->m_data, column->y_data};
    uint8_t packed[TPH_COLUMN_BYTES] = {0};
    for (unsigned address = 0; address < 25U; ++address) {
        for (unsigned s = 0; s < 4U; ++s) {
            const unsigned nozzle = 2U * (25U * s + address);
            for (unsigned d = 0; d < 6U; ++d) {
                const unsigned bit = nozzle + (d & 1U);
                if (planes[d / 2U][bit / 8U] & (1U << (bit % 8U))) {
                    packed[address * 4U + s] |= 1U << d;
                }
            }
        }
    }
    return tph_fire_raw_column_bytes(packed);
}
