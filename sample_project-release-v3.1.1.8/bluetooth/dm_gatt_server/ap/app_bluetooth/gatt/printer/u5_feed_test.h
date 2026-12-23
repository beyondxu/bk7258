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
    os_printf("[U5_STATE] %s boost13=%u EN44=%u SLEEP54=%u RESET53=%u DIR55=%u STEP18=%u MS=%u%u%u nFAULT45=not_sampled\r\n",
              stage, bk_gpio_get_output(PIN_VDD15V_EN), bk_gpio_get_output(PAPER_MOT_EN),
              bk_gpio_get_output(PAPER_MOT_SLEEP), bk_gpio_get_output(PAPER_MOT_RES),
              bk_gpio_get_output(PAPER_MOT_DIR), bk_gpio_get_output(PAPER_MOT_STEP),
              bk_gpio_get_output(PAPER_MOT_MS1), bk_gpio_get_output(PAPER_MOT_MS2),
              bk_gpio_get_output(PAPER_MOT_MS3));
}

static void u5_feed_test(void)
{
    const char *result = "gpio_init_error";
    const unsigned steps = 11700U; /* 390 pulses/mm, 1/16 step */
    unsigned sent = 0;
    os_printf("[U5_TEST] DUAL_U5_FEED_V4 continuous_30mm fault_check=off forward_only U4=off no_SPI no_BLE no_print\r\n");
    bk_gpio_driver_init();
    if (!u5_pin(PIN_VDD15V_EN,0) || !u5_pin(PIN_BK_SYNC_OUT,1) ||
        !u5_pin(TPH_MOT_EN,1) || !u5_pin(TPH_MOT_SLEEP,0) || !u5_pin(TPH_MOT_RES,0) ||
        !u5_pin(PAPER_MOT_EN,1) || !u5_pin(PAPER_MOT_SLEEP,0) || !u5_pin(PAPER_MOT_RES,0) ||
        !u5_pin(PAPER_MOT_STEP,0) || !u5_pin(PAPER_MOT_DIR,0) ||
        !u5_pin(PAPER_MOT_MS1,1) || !u5_pin(PAPER_MOT_MS2,1) || !u5_pin(PAPER_MOT_MS3,1) ||
        /* Preserve V1 input pull-up. Never drive or sample GPIO45 in this build. */
        !u5_pin(PAPER_MOT_nFA,-1)) goto done;
    u5_snapshot("idle");
    rtos_delay_milliseconds(3000);
    result = "key_stop";
    if (u5_shutdown || !bk_gpio_get_input(PIN_POWER_KEY)) goto done;
    os_printf("[U5_BEGIN] steps=%u cruise_low_us=1000\r\n",steps);
    bk_motor_boost_power(1);
    rtos_delay_milliseconds(60);
    if (u5_shutdown || !bk_gpio_get_input(PIN_POWER_KEY)) goto done;
    bk_motor_set_state(0,1);
    rtos_delay_milliseconds(10);
    u5_snapshot("enabled");
    if (!bk_gpio_get_output(PIN_VDD15V_EN) || bk_gpio_get_output(PAPER_MOT_EN) ||
        !bk_gpio_get_output(PAPER_MOT_SLEEP) || !bk_gpio_get_output(PAPER_MOT_RES) ||
        !bk_gpio_get_output(TPH_MOT_EN) || bk_gpio_get_output(PAPER_MOT_DIR) ||
        !bk_gpio_get_output(PAPER_MOT_MS1) || !bk_gpio_get_output(PAPER_MOT_MS2) ||
        !bk_gpio_get_output(PAPER_MOT_MS3)) { result="control_error"; goto done; }
    while (sent < steps) {
        if (u5_shutdown || !bk_gpio_get_input(PIN_POWER_KEY)) goto done;
        unsigned edge = sent < steps-1U-sent ? sent : steps-1U-sent;
        unsigned low = edge<250U ? 3000U-8U*edge : 1000U;
        if (bk_gpio_set_output_high(PAPER_MOT_STEP)!=BK_OK ||
            !bk_gpio_get_output(PAPER_MOT_STEP)) { result="step_high_error"; goto done; }
        delay_us(4);
        if (bk_gpio_set_output_low(PAPER_MOT_STEP)!=BK_OK ||
            bk_gpio_get_output(PAPER_MOT_STEP)) { result="step_low_error"; goto done; }
        ++sent;
        delay_us(low);
        if ((sent & 31U)==0) rtos_delay_milliseconds(1);
    }
    result="pulses_complete";
done:
    u5_off();
    u5_snapshot("off");
    os_printf("[U5_END] status=%s sent=%u requested=%u motion_unverified\r\n",
              result,sent,steps);
}
#endif
