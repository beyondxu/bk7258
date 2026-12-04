#ifndef SINGLE_CARRIAGE_PREPARE_H
#define SINGLE_CARRIAGE_PREPARE_H

/* Single-BK board. Direction and microstep pins match the existing print demo.
 * The boot seek measures the stroke from the initial seal position. */
enum {
    SINGLE_OC3_PIN = GPIO_24,
    SINGLE_SHORT_STEPS = 3740,
    SINGLE_SEAL_INSET = 935,
    SINGLE_SEEK_LIMIT = 11315,
    SINGLE_OC3_RELEASE_LIMIT = 374,
    SINGLE_OC3_WINDOW = 128,
    SINGLE_PAD_MARGIN = 187,
    SINGLE_PRELOAD_STEPS = 6240,
    SINGLE_BOOT_SPRAYS = 80,
    SINGLE_PAGE_VISITS = 3,
    SINGLE_PAGE_SPRAYS = 40
};

enum single_motion { SINGLE_CLEAR_PATH, SINGLE_FIND_PAD, SINGLE_LEAVE_PAD };

static bool single_pad_active(void)
{
    return bk_gpio_get_input(SINGLE_OC3_PIN) == 0;
}

static bool single_oc3_init(void)
{
    const gpio_config_t config = {
        .io_mode = GPIO_INPUT_ENABLE,
        .pull_mode = GPIO_PULL_UP_EN,
        .func_mode = GPIO_SECOND_FUNC_DISABLE
    };
    return gpio_dev_unmap(SINGLE_OC3_PIN) == BK_OK &&
           bk_gpio_set_config(SINGLE_OC3_PIN, &config) == BK_OK;
}

static bool single_move_carriage(unsigned steps, bool toward_pad, enum single_motion mode,
                                 unsigned *sent)
{
    *sent = 0;
    if (toward_pad) GPIO_UP(TPH_MOT_DIR);
    else GPIO_DOWN(TPH_MOT_DIR);
    print_delay_us(20);

    const uint64_t start_us = bk_aon_rtc_get_us();
    const unsigned ramp = steps < 400 ? steps / 2 : 200;
    bool released = mode != SINGLE_LEAVE_PAD;
    for (unsigned i = 0; i <= steps; ++i) {
        if (bk_gpio_get_input(TPH_MOT_nFA) == 0 || bk_aon_rtc_get_us() - start_us > 7000000U) return false;

        const bool on_pad = single_pad_active();
        if (mode == SINGLE_FIND_PAD && on_pad) return true;
        if (released && on_pad) return false;
        if (!released) {
            if (!on_pad) released = true;
            else if (i >= SINGLE_OC3_RELEASE_LIMIT) return false;
        }
        if (i == steps) return mode != SINGLE_FIND_PAD && released;

        unsigned low_us = 300;
        if (i < ramp) low_us += 700 * (ramp - i) / ramp;
        else if (i >= steps - ramp) low_us += 700 * (i + ramp + 1 - steps) / ramp;
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        ++*sent;
        print_delay_us(low_us);
    }
    return false;
}

static bool single_flash_on_pad(unsigned rounds)
{
    TphTestColumn_t full;
    memset(&full, 0xFF, sizeof(full));
    tph_power_on();

    unsigned completed = 0;
    for (; completed < rounds; ++completed) {
        if (!single_pad_active() || bk_gpio_get_input(TPH_MOT_nFA) == 0) break;
        tph_fire_one_column(&full);
        if ((completed + 1U) % 8U == 0 && completed + 1U < rounds) rtos_delay_milliseconds(5);
    }

    tph_head_off_keep_boost();
    printf("[SINGLE_PREP] flash completed=%u/%u gpio24=%u head_OFF\r\n",
           completed, rounds, (unsigned)bk_gpio_get_input(SINGLE_OC3_PIN));
    return completed == rounds && single_pad_active() && bk_gpio_get_input(TPH_MOT_nFA) != 0;
}

static bool single_pad_visit(unsigned visit, unsigned rounds, unsigned min_seek, unsigned max_seek,
                             unsigned *measured, const char **stage)
{
    *stage = "seek_pad";
    if (single_pad_active()) return false;
    const bool found = single_move_carriage(max_seek, true, SINGLE_FIND_PAD, measured);
    printf("[SINGLE_PREP] visit=%u seek_steps=%u min=%u cap=%u gpio24=%u\r\n",
           visit, *measured, min_seek, max_seek, (unsigned)bk_gpio_get_input(SINGLE_OC3_PIN));
    if (!found || *measured < min_seek) return false;

    rtos_delay_milliseconds(20);
    *stage = "flash";
    if (!single_pad_active() || !single_flash_on_pad(rounds)) return false;

    *stage = "return";
    unsigned sent;
    if (!single_move_carriage(*measured, false, SINGLE_LEAVE_PAD, &sent)) return false;
    printf("[SINGLE_PREP] visit=%u return_steps=%u endpoint=%s head_OFF\r\n",
           visit, sent, visit == SINGLE_PAGE_VISITS ? "PRINT_START" : "SEAL");
    if (visit != SINGLE_PAGE_VISITS) rtos_delay_milliseconds(200);
    return true;
}

static bool single_print_prepare(unsigned scan_steps, const char **stage)
{
    unsigned full_stroke;
    printf("[SINGLE_PREP] BOOT assume_initial_seal gpio24=%u feed=0\r\n",
           (unsigned)bk_gpio_get_input(SINGLE_OC3_PIN));
    if (!single_pad_visit(0, SINGLE_BOOT_SPRAYS, scan_steps + SINGLE_SEAL_INSET + SINGLE_PAD_MARGIN,
                          SINGLE_SEEK_LIMIT, &full_stroke, stage)) return false;
    printf("[SINGLE_PREP] BOOT_DONE measured_steps=%u parked=SEAL\r\n", full_stroke);

    *stage = "short_round_trip";
    unsigned sent;
    if (!single_move_carriage(SINGLE_SHORT_STEPS, true, SINGLE_CLEAR_PATH, &sent) ||
        !single_move_carriage(SINGLE_SHORT_STEPS, false, SINGLE_CLEAR_PATH, &sent)) return false;
    printf("[SINGLE_PREP] PAGE_SHORT_DONE steps_each=%u rounds=1 head_OFF\r\n", (unsigned)SINGLE_SHORT_STEPS);

    for (unsigned visit = 1; visit <= SINGLE_PAGE_VISITS; ++visit) {
        const bool last = visit == SINGLE_PAGE_VISITS;
        *stage = "print_start_inset";
        if (last && !single_move_carriage(SINGLE_SEAL_INSET, true, SINGLE_CLEAR_PATH, &sent)) return false;

        unsigned expected = full_stroke - (last ? SINGLE_SEAL_INSET : 0);
        unsigned cap = expected + SINGLE_OC3_WINDOW;
        if (cap > SINGLE_SEEK_LIMIT) cap = SINGLE_SEEK_LIMIT;
        unsigned measured;
        if (!single_pad_visit(visit, SINGLE_PAGE_SPRAYS, expected - SINGLE_OC3_WINDOW, cap, &measured, stage)) return false;
    }
    return true;
}

static bool single_preload_paper(void)
{
    GPIO_DOWN(PAPER_MOT_DIR);
    print_delay_us(20);
    const uint64_t start_us = bk_aon_rtc_get_us();
    for (unsigned i = 0; i < SINGLE_PRELOAD_STEPS; ++i) {
        if (bk_gpio_get_input(PAPER_MOT_nFA) == 0 || bk_aon_rtc_get_us() - start_us > 5000000U) return false;
        GPIO_UP(PAPER_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(PAPER_MOT_STEP);
        print_delay_us(250);
    }
    printf("[SINGLE_PREP] PAGE_PRELOAD_DONE steps=%u head_OFF\r\n", (unsigned)SINGLE_PRELOAD_STEPS);
    return true;
}
#endif
