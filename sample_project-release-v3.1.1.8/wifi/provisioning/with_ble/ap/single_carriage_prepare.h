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
    SINGLE_BOOT_STEP_LOW_US = 250,
    SINGLE_CARRIAGE_STEP_LOW_US = 200,
    SINGLE_SEAL_HOLD_MS = 100,
    SINGLE_BOOT_TIMEOUT_US = 9000000,
    SINGLE_BOOT_MAX_FAULT_RESUMES = 4,
    SINGLE_BOOT_FAULT_MIN_GAP_STEPS = 256,
    SINGLE_NFAULT_STABLE_US = 1000,
    SINGLE_NFAULT_POLL_US = 20,
    SINGLE_MOVE_TIMEOUT_US = 7000000,
    SINGLE_PRELOAD_STEPS = 6240,
    SINGLE_BOOT_SPRAYS = 80,
    SINGLE_PAGE_VISITS = 3,
    SINGLE_PAGE_SPRAYS = 40
};

enum single_motion { SINGLE_CLEAR_PATH, SINGLE_FIND_PAD, SINGLE_BOOT_FIND_PAD, SINGLE_LEAVE_PAD };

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

static bool single_move_stop(const char *reason, unsigned steps, bool toward_pad, uint64_t start_us)
{
    printf("[SINGLE_PREP] MOTION_STOP reason=%s steps=%u toward_pad=%u gpio24=%u u4_nfault_monitor=%u elapsed_us=%lu\r\n",
           reason, steps, (unsigned)toward_pad, (unsigned)bk_gpio_get_input(SINGLE_OC3_PIN),
           (unsigned)SINGLE_U4_NFAULT_MONITOR, (unsigned long)(bk_aon_rtc_get_us() - start_us));
    return false;
}

static bool single_move_carriage(unsigned steps, bool toward_pad, enum single_motion mode,
                                 unsigned *sent)
{
    *sent = 0;
    if (toward_pad) GPIO_UP(TPH_MOT_DIR);
    else GPIO_DOWN(TPH_MOT_DIR);
    print_delay_us(20);

    const bool boot_seek = mode == SINGLE_BOOT_FIND_PAD;
    const bool seeking = boot_seek || mode == SINGLE_FIND_PAD;
    const unsigned cruise_low_us = boot_seek ? SINGLE_BOOT_STEP_LOW_US : SINGLE_CARRIAGE_STEP_LOW_US;
    const unsigned ramp_span_us = 1000U - cruise_low_us;
    const uint64_t timeout_us = boot_seek ? SINGLE_BOOT_TIMEOUT_US : SINGLE_MOVE_TIMEOUT_US;
    const uint64_t start_us = bk_aon_rtc_get_us();
    const unsigned ramp = steps < 400 ? steps / 2 : 200;
    bool released = mode != SINGLE_LEAVE_PAD;
    unsigned last_resume_step = 0;
    unsigned resumes = 0;
    uint32_t last_step_us = 0, max_step_gap_us = 0;
    for (unsigned i = 0; i <= steps; ++i) {
        if (single_u4_fault_active()) {
            /* Pause with STEP low. Only the initial sensor-referenced seek may resume. */
            print_delay_us(80);
            if (single_u4_fault_active())
                return single_move_stop("U4_NFAULT_HELD_LOW", i, toward_pad, start_us);
            if (!boot_seek || i == 0)
                return single_move_stop("U4_NFAULT_PULSE", i, toward_pad, start_us);
            if (resumes >= SINGLE_BOOT_MAX_FAULT_RESUMES ||
                (resumes && i - last_resume_step < SINGLE_BOOT_FAULT_MIN_GAP_STEPS))
                return single_move_stop("U4_NFAULT_REPEATED", i, toward_pad, start_us);
            for (unsigned quiet = 0; quiet < SINGLE_NFAULT_STABLE_US; quiet += SINGLE_NFAULT_POLL_US) {
                print_delay_us(SINGLE_NFAULT_POLL_US);
                if (single_u4_fault_active())
                    return single_move_stop("U4_NFAULT_REASSERTED", i, toward_pad, start_us);
            }
            last_resume_step = i;
            ++resumes;
            printf("[SINGLE_PREP] U4_NFAULT_RESUME steps=%u count=%u stable_us=%u\r\n",
                   i, resumes, (unsigned)SINGLE_NFAULT_STABLE_US);
            if (single_u4_fault_active())
                return single_move_stop("U4_NFAULT_REASSERTED", i, toward_pad, start_us);
        }
        const uint64_t elapsed_us = bk_aon_rtc_get_us() - start_us;
        if (elapsed_us > timeout_us) return single_move_stop("TIMEOUT", i, toward_pad, start_us);
        if (i) {
            const uint32_t gap_us = (uint32_t)elapsed_us - last_step_us;
            if (gap_us > max_step_gap_us) max_step_gap_us = gap_us;
        }
        last_step_us = (uint32_t)elapsed_us;

        bool on_pad = single_pad_active();
        if (seeking && on_pad) {
            /* Verify the edge with STEP held low. */
            print_delay_us(200);
            on_pad = single_pad_active();
            if (single_u4_fault_active())
                return single_move_stop("U4_NFAULT_DURING_OC3_CONFIRM", i, toward_pad, start_us);
            if (on_pad) break;
        }
        if (released && on_pad) return single_move_stop("UNEXPECTED_OC3_LOW", i, toward_pad, start_us);
        if (!released) {
            if (!on_pad) released = true;
            else if (i >= SINGLE_OC3_RELEASE_LIMIT)
                return single_move_stop("OC3_DID_NOT_RELEASE", i, toward_pad, start_us);
        }
        if (i == steps) {
            if (seeking) return single_move_stop("OC3_NOT_FOUND", i, toward_pad, start_us);
            if (!released) return false;
            break;
        }

        unsigned low_us = cruise_low_us;
        const unsigned ramp_up_step = i - last_resume_step;
        const unsigned ramp_down_step = steps - 1U - i;
        const unsigned ramp_step = ramp_up_step < ramp_down_step ? ramp_up_step : ramp_down_step;
        if (ramp_step < ramp) low_us += ramp_span_us * (ramp - ramp_step) / ramp;
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        ++*sent;
        print_delay_us(low_us);
    }
    printf("[SINGLE_PREP] MOVE_DONE toward_pad=%u steps=%u cruise_low_us=%u max_step_gap_us=%lu elapsed_us=%lu\r\n",
           (unsigned)toward_pad, *sent, cruise_low_us, (unsigned long)max_step_gap_us,
           (unsigned long)(bk_aon_rtc_get_us() - start_us));
    return true;
}

static bool single_flash_on_pad(unsigned rounds)
{
    TphTestColumn_t full;
    memset(&full, 0xFF, sizeof(full));
    tph_head_on_keep_boost();

    unsigned completed = 0;
    for (; completed < rounds; ++completed) {
        if (!single_pad_active() || single_u4_fault_active()) break;
        tph_fire_one_column(&full);
        if ((completed + 1U) % 8U == 0 && completed + 1U < rounds) rtos_delay_milliseconds(5);
    }

    tph_head_off_keep_boost();
    printf("[SINGLE_PREP] flash completed=%u/%u gpio24=%u head_OFF\r\n",
           completed, rounds, (unsigned)bk_gpio_get_input(SINGLE_OC3_PIN));
    return completed == rounds && single_pad_active() && !single_u4_fault_active();
}

static bool single_pad_visit(unsigned visit, unsigned rounds, unsigned min_seek, unsigned max_seek,
                             unsigned *measured, const char **stage)
{
    *stage = "seek_pad";
    if (single_pad_active()) {
        printf("[SINGLE_PREP] MOTION_STOP reason=OC3_LOW_AT_START visit=%u steps=0\r\n", visit);
        return false;
    }
    const enum single_motion mode = visit == 0 ? SINGLE_BOOT_FIND_PAD : SINGLE_FIND_PAD;
    const bool found = single_move_carriage(max_seek, true, mode, measured);
    printf("[SINGLE_PREP] visit=%u seek_steps=%u min=%u cap=%u gpio24=%u\r\n",
           visit, *measured, min_seek, max_seek, (unsigned)bk_gpio_get_input(SINGLE_OC3_PIN));
    if (!found) return false;
    if (*measured < min_seek) {
        printf("[SINGLE_PREP] MOTION_STOP reason=OC3_BEFORE_WINDOW steps=%u min=%u\r\n", *measured, min_seek);
        return false;
    }

    rtos_delay_milliseconds(20);
    *stage = "flash";
    if (!single_pad_active() || !single_flash_on_pad(rounds)) return false;

    *stage = "return";
    unsigned sent;
    if (!single_move_carriage(*measured, false, SINGLE_LEAVE_PAD, &sent)) return false;
    printf("[SINGLE_PREP] visit=%u return_steps=%u endpoint=%s head_OFF\r\n",
           visit, sent, visit == SINGLE_PAGE_VISITS ? "PRINT_START" : "SEAL");
    if (visit != SINGLE_PAGE_VISITS) rtos_delay_milliseconds(SINGLE_SEAL_HOLD_MS);
    return true;
}

static bool single_print_prepare(unsigned scan_steps, const char **stage)
{
    unsigned full_stroke;
    printf("[SINGLE_PREP] BOOT_V7 assume_initial_seal gpio24=%u u4_nfault_monitor=%u seek_low_us=%u feed=0\r\n",
           (unsigned)bk_gpio_get_input(SINGLE_OC3_PIN), (unsigned)SINGLE_U4_NFAULT_MONITOR,
           (unsigned)SINGLE_BOOT_STEP_LOW_US);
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
    /* Keep U5 asleep during carriage preparation. Enable just before feeding. */
    GPIO_DOWN(PAPER_MOT_STEP);
    GPIO_DOWN(PAPER_MOT_DIR);
    GPIO_UP(PAPER_MOT_MS1);
    GPIO_UP(PAPER_MOT_MS2);
    GPIO_UP(PAPER_MOT_MS3);
    GPIO_UP(PAPER_MOT_SLEEP);
    rtos_delay_milliseconds(5);
    GPIO_UP(PAPER_MOT_RES);
    rtos_delay_milliseconds(2);
    GPIO_DOWN(PAPER_MOT_EN);
    rtos_delay_milliseconds(10);

    printf("[SINGLE_PREP] PAPER_PRELOAD_BEGIN steps=%u dir=0 ms3_gpio=%u nFAULT45=%u head_OFF\r\n",
           (unsigned)SINGLE_PRELOAD_STEPS, (unsigned)PAPER_MOT_MS3, (unsigned)bk_gpio_get_input(PAPER_MOT_nFA));

    const unsigned ramp = 250, cruise_low_us = 1000, ramp_span_us = 2000;
    const uint64_t start_us = bk_aon_rtc_get_us();
    for (unsigned sent = 0; ; ++sent) {
        const unsigned fault_level = (unsigned)bk_gpio_get_input(PAPER_MOT_nFA);
        const uint64_t elapsed_us = bk_aon_rtc_get_us() - start_us;
        if (!fault_level || elapsed_us > 10000000U) {
            GPIO_UP(PAPER_MOT_EN);
            printf("[SINGLE_PREP] PAPER_PRELOAD_STOP reason=%s steps=%u/%u nFAULT45=%u elapsed_us=%lu head_OFF\r\n",
                   fault_level ? "TIMEOUT" : "U5_NFAULT_LOW", sent, (unsigned)SINGLE_PRELOAD_STEPS,
                   fault_level, (unsigned long)elapsed_us);
            return false;
        }
        if (sent == SINGLE_PRELOAD_STEPS) break;

        const unsigned remaining = SINGLE_PRELOAD_STEPS - 1 - sent;
        const unsigned ramp_step = sent < remaining ? sent : remaining;
        unsigned low_us = cruise_low_us;
        if (ramp_step < ramp) low_us += ramp_span_us * (ramp - ramp_step) / ramp;
        GPIO_UP(PAPER_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(PAPER_MOT_STEP);
        print_delay_us(low_us);
        if ((sent & 31U) == 31U) rtos_delay_milliseconds(1);
    }
    printf("[SINGLE_PREP] PAGE_PRELOAD_DONE steps=%u elapsed_us=%lu head_OFF\r\n",
           (unsigned)SINGLE_PRELOAD_STEPS, (unsigned long)(bk_aon_rtc_get_us() - start_us));
    return true;
}
#endif
