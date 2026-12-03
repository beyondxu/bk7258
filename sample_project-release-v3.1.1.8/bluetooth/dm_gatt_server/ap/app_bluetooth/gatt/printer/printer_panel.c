#include "printer_panel.h"
#include "printer_diagnostics.h"
#include <driver/gpio.h>
#include <driver/pwm.h>
#include <os/os.h>

#define PRINTER_BUZZER_PWM PWM_ID_3 /* BK7258 GPIO9 */
#define PRINTER_BUZZER_PERIOD (26000000U / 2700U)
#define PRINTER_OC2_PIN GPIO_25

extern bk_err_t gpio_dev_unmap(gpio_id_t gpio_id);

static bool s_buzzer_ready;
static bool s_paper_ready;
static bool s_panel_shutdown;

void printer_panel_init(void)
{
#if PRINTER_PICKUP_USE_OC2
    const gpio_config_t paper_config = {
        .io_mode = GPIO_INPUT_ENABLE,
        .pull_mode = GPIO_PULL_DISABLE, /* ADC_OC2 has an external pulldown. */
        .func_mode = GPIO_SECOND_FUNC_DISABLE
    };
    (void)gpio_dev_unmap(PRINTER_OC2_PIN);
    s_paper_ready = bk_gpio_set_config(PRINTER_OC2_PIN, &paper_config) == BK_OK;
#endif

#if PRINTER_SINGLE_BK
    os_printf("[PRINTER_PANEL] single-BK board GPIO14 buzzer PWM disabled\r\n");
#else
    const pwm_init_config_t pwm = {
        .period_cycle = PRINTER_BUZZER_PERIOD,
        .duty_cycle = PRINTER_BUZZER_PERIOD / 2U
    };
    s_buzzer_ready = bk_pwm_driver_init() == BK_OK && bk_pwm_init(PRINTER_BUZZER_PWM, &pwm) == BK_OK;
#if PRINTER_PICKUP_USE_OC2
    os_printf("[PRINTER_PANEL] buzzer_gpio=9 pwm_hz=2700 ready=%u oc2_gpio=25 paper_ready=%u initial_level=%u present_level=%u\r\n",
              (unsigned)s_buzzer_ready, (unsigned)s_paper_ready, (unsigned)bk_gpio_get_input(PRINTER_OC2_PIN),
              (unsigned)PRINTER_OC2_PAPER_PRESENT_LEVEL);
#else
    os_printf("[PRINTER_PANEL] buzzer_gpio=9 pwm_hz=2700 ready=%u pickup_oc2=disabled\r\n",
              (unsigned)s_buzzer_ready);
#endif
#endif
}

bool printer_panel_shutting_down(void)
{
    return __atomic_load_n(&s_panel_shutdown, __ATOMIC_ACQUIRE);
}

void printer_panel_buzzer(bool on)
{
    if (!s_buzzer_ready || printer_panel_shutting_down()) return;
    if (on) {
        (void)bk_pwm_start(PRINTER_BUZZER_PWM);
        /* Power-key shutdown may preempt the start. */
        if (!printer_panel_shutting_down()) return;
    }
    (void)bk_pwm_stop(PRINTER_BUZZER_PWM);
}

void printer_panel_beep(void)
{
    printer_panel_buzzer(true);
    rtos_delay_milliseconds(120U);
    printer_panel_buzzer(false);
}

void printer_panel_shutdown(void)
{
    __atomic_store_n(&s_panel_shutdown, true, __ATOMIC_RELEASE);
    if (s_buzzer_ready) (void)bk_pwm_stop(PRINTER_BUZZER_PWM);
}

void printer_panel_shutdown_beep(void)
{
    if (!s_buzzer_ready || bk_pwm_start(PRINTER_BUZZER_PWM) != BK_OK) return;
    rtos_delay_milliseconds(120U);
    (void)bk_pwm_stop(PRINTER_BUZZER_PWM);
}

bool printer_panel_paper_ready(void)
{
    return s_paper_ready && !printer_panel_shutting_down();
}

bool printer_panel_paper_present(void)
{
    return (unsigned)bk_gpio_get_input(PRINTER_OC2_PIN) == PRINTER_OC2_PAPER_PRESENT_LEVEL;
}
