#ifndef U5_FEED_TEST_H
#define U5_FEED_TEST_H
/* Boot-only BK7258 diagnostic. SYNC idles HIGH, no SPI or print jobs. */
static int u5_pin(gpio_id_t pin, int level)
{
    gpio_config_t cfg = {.io_mode = level < 0 ? GPIO_INPUT_ENABLE : GPIO_OUTPUT_ENABLE,
                         .pull_mode = level < 0 ? GPIO_PULL_UP_EN : GPIO_PULL_DISABLE,
                         .func_mode = GPIO_SECOND_FUNC_DISABLE};
    gpio_dev_unmap(pin);
    if (bk_gpio_set_config(pin, &cfg) != BK_OK ||
        (level >= 0 && (bk_gpio_set_output_value(pin, level) != BK_OK ||
                        bk_gpio_get_output(pin) != level))) {
        os_printf("[U5_GPIO_ERROR] pin=%u expected=%d\r\n", (unsigned)pin, level);
        return 0;
    }
    return 1;
}

static void u5_off(void)
{
    bk_gpio_set_output_high(PAPER_MOT_EN);
    bk_gpio_set_output_low(PAPER_MOT_STEP);
    bk_gpio_set_output_low(PAPER_MOT_RES);
    bk_gpio_set_output_low(PAPER_MOT_SLEEP);
    bk_motor_boost_power(0);
}

static void u5_snapshot(const char *stage)
{
    os_printf("[U5_STATE] %s boost13=%u EN44=%u SLEEP54=%u RESET53=%u DIR55=%u STEP18=%u MS=%u%u%u nFAULT45=%u\r\n",
              stage, bk_gpio_get_output(PIN_VDD15V_EN), bk_gpio_get_output(PAPER_MOT_EN),
              bk_gpio_get_output(PAPER_MOT_SLEEP), bk_gpio_get_output(PAPER_MOT_RES),
              bk_gpio_get_output(PAPER_MOT_DIR), bk_gpio_get_output(PAPER_MOT_STEP),
              bk_gpio_get_output(PAPER_MOT_MS1), bk_gpio_get_output(PAPER_MOT_MS2),
              bk_gpio_get_output(PAPER_MOT_MS3), bk_gpio_get_input(PAPER_MOT_nFA));
}

/* Pause stepping on a LOW sample. Confirm persistent LOW before aborting. */
static int u5_fault(unsigned *brief)
{
    if (bk_gpio_get_input(PAPER_MOT_nFA)) return 0;
    for (unsigned i = 0; i < 10; ++i) {
        delay_us(50);
        if (bk_gpio_get_input(PAPER_MOT_nFA)) { ++*brief; return 0; }
    }
    return 1;
}

static void u5_feed_test(void)
{
    const char *result = "gpio_init_error";
    unsigned sent = 0, brief = 0, phase = 0, total = 0;
    os_printf("[U5_TEST] DUAL_U5_FEED_V3 fault_check=on forward_only U4=off no_SPI no_BLE no_print\r\n");
    bk_gpio_driver_init();
    if (!u5_pin(PIN_VDD15V_EN,0) || !u5_pin(PIN_BK_SYNC_OUT,1) ||
        !u5_pin(TPH_MOT_EN,1) || !u5_pin(TPH_MOT_SLEEP,0) || !u5_pin(TPH_MOT_RES,0) ||
        !u5_pin(PAPER_MOT_EN,1) || !u5_pin(PAPER_MOT_SLEEP,0) || !u5_pin(PAPER_MOT_RES,0) ||
        !u5_pin(PAPER_MOT_STEP,0) || !u5_pin(PAPER_MOT_DIR,0) ||
        !u5_pin(PAPER_MOT_MS1,1) || !u5_pin(PAPER_MOT_MS2,1) || !u5_pin(PAPER_MOT_MS3,1) ||
        !u5_pin(PAPER_MOT_nFA,-1)) goto done;
    u5_snapshot("idle");
    rtos_delay_milliseconds(3000);
    for (phase = 1; phase <= 2; ++phase) {
        const unsigned steps = phase == 1 ? 780U : 1560U;
        sent = 0;
        result = "key_stop";
        if (u5_shutdown || !bk_gpio_get_input(PIN_POWER_KEY)) goto done;
        os_printf("[U5_BEGIN] phase=%u steps=%u low_us=%u\r\n",phase,steps,phase==1?3000U:1000U);
        bk_motor_boost_power(1);
        rtos_delay_milliseconds(60);
        if (phase == 1) {
            os_printf("[U5_VM] C50 window_ms=10000 U5_disabled STEP=0 boost_command=1\r\n");
            for (unsigned i=0;i<500;++i) {
                if (u5_shutdown || !bk_gpio_get_input(PIN_POWER_KEY)) goto done;
                rtos_delay_milliseconds(20);
            }
        }
        if (u5_shutdown || !bk_gpio_get_input(PIN_POWER_KEY)) goto done;
        os_printf("[U5_ENABLE] phase=%u STEP=0\r\n",phase);
        bk_motor_set_state(0,1);
        rtos_delay_milliseconds(10);
        u5_snapshot("enabled");
        if (!bk_gpio_get_output(PIN_VDD15V_EN) || bk_gpio_get_output(PAPER_MOT_EN) ||
            !bk_gpio_get_output(PAPER_MOT_SLEEP) || !bk_gpio_get_output(PAPER_MOT_RES) ||
            !bk_gpio_get_output(TPH_MOT_EN) || bk_gpio_get_output(PAPER_MOT_DIR) ||
            !bk_gpio_get_output(PAPER_MOT_MS1) || !bk_gpio_get_output(PAPER_MOT_MS2) ||
            !bk_gpio_get_output(PAPER_MOT_MS3)) { result="control_error"; goto done; }
        os_printf("[U5_HOLD] phase=%u ms=1000 STEP=0\r\n",phase);
        for (unsigned i=0;i<100;++i) {
            if (u5_shutdown || !bk_gpio_get_input(PIN_POWER_KEY)) goto done;
            if (u5_fault(&brief)) { result="nfault_low"; goto done; }
            rtos_delay_milliseconds(10);
        }
        os_printf("[U5_MOVE] phase=%u steps=%u\r\n",phase,steps);
        while (sent < steps) {
            if (u5_shutdown || !bk_gpio_get_input(PIN_POWER_KEY)) goto done;
            if (u5_fault(&brief)) { result="nfault_low"; goto done; }
            unsigned edge = sent < steps-1U-sent ? sent : steps-1U-sent;
            unsigned low = phase==1 ? 3000U : edge<250U ? 3000U-8U*edge : 1000U;
            if (bk_gpio_set_output_high(PAPER_MOT_STEP)!=BK_OK ||
                !bk_gpio_get_output(PAPER_MOT_STEP)) { result="step_high_error"; goto done; }
            delay_us(4);
            if (bk_gpio_set_output_low(PAPER_MOT_STEP)!=BK_OK ||
                bk_gpio_get_output(PAPER_MOT_STEP)) { result="step_low_error"; goto done; }
            ++sent; ++total;
            delay_us(low);
            if (sent % 390U == 0 && sent < steps)
                os_printf("[U5_PROGRESS] phase=%u sent=%u brief_low=%u\r\n",phase,sent,brief);
            if ((sent & 31U)==0) rtos_delay_milliseconds(1);
        }
        if (u5_fault(&brief)) { result="nfault_low"; goto done; }
        u5_off();
        os_printf("[U5_DONE] phase=%u sent=%u brief_low_total=%u\r\n",phase,sent,brief);
        if (phase==1) rtos_delay_milliseconds(1500);
    }
    phase=2;
    result="pulses_complete";
done:
    u5_off();
    u5_snapshot("off");
    os_printf("[U5_END] status=%s phase=%u sent=%u total=%u brief_low=%u motion_unverified\r\n",
              result,phase,sent,total,brief);
}
#endif
