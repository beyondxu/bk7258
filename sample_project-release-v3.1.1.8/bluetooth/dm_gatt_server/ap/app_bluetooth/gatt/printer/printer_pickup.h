#ifndef PRINTER_PICKUP_H
#define PRINTER_PICKUP_H

#if PRINTER_PICKUP_USE_OC2
static bool printer_wait_for_paper_removed(void)
{
    os_printf("[PAPER_PICKUP_WAIT] endpoint=PRINT_LEFT oc2_present=%u head_OFF\r\n",
              (unsigned)printer_panel_paper_present());

    /* Require a stable occupied-to-clear transition. An inactive, disconnected
     * or bouncing input must not release the carriage by itself. */
    bool saw_paper = false;
    unsigned stable = 0U;
    while (printer_panel_paper_ready()) {
        if (printer_panel_paper_present() != saw_paper) {
            if (++stable == 6U) {
                if (saw_paper) {
                    os_printf("[PAPER_PICKUP_CLEAR] oc2_debounce_ms=125 parking=SEAL\r\n");
                    return printer_panel_paper_ready();
                }
                saw_paper = true;
                os_printf("[PAPER_PICKUP_SEEN] oc2_present=1\r\n");
                stable = 0U;
            }
        } else {
            stable = 0U;
        }
        rtos_delay_milliseconds(25U);
    }
    return false;
}
#endif

/* Stop at PRINT_LEFT before the final short move into the seal. */
static int printer_finish_with_pickup(void)
{
#if PRINTER_PICKUP_USE_OC2
    if (!printer_panel_paper_ready()) return -20;
#else
    if (printer_panel_shutting_down()) return -20;
#endif
    if (!s_bidi_known || s_bidi_at_wiper) return -7;
    if (tph_mcu_set_head_power(0) != BK_OK) return -8;
    if (s_bidi_right) {
        int result = printer_execute_buffered_line_at_speed(NULL, 0U, PRINTER_FULL_TRAVEL_STEP_US);
        if (result) return result;
    }
    if (s_bidi_left_offset) return -7;

#if PRINTER_PICKUP_USE_OC2
    printer_panel_buzzer(true);
#endif
    printer_protocol_set_pickup_wait(true);
#if PRINTER_PICKUP_USE_OC2
    bool can_park = printer_wait_for_paper_removed();
#else
    os_printf("[PAPER_PICKUP_REMINDER] beeps=5 gap_ms=250 oc2=disabled head_OFF\r\n");
    for (unsigned i = 0; i < 5U && !printer_panel_shutting_down(); ++i) {
        printer_panel_beep();
        if (i < 4U && !printer_panel_shutting_down()) rtos_delay_milliseconds(250U);
    }
    bool can_park = true;
#endif
    int result = can_park && !printer_panel_shutting_down() ? printer_bidirectional_finish() : -20;
    printer_panel_buzzer(false);
    printer_protocol_set_pickup_wait(false);
    os_printf("[PAPER_PICKUP_DONE] code=%d\r\n",result);
    return result;
}
#endif
