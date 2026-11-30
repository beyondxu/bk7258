#ifndef PRINTER_PICKUP_H
#define PRINTER_PICKUP_H

/* Printing ends at either side. Stop at PRINT_LEFT, one inset from the seal,
 * and keep U4 holding its phase while the user takes the paper. */
static int printer_finish_with_pickup(void)
{
    if (!printer_panel_paper_ready()) return -20;
    if (!s_bidi_known || s_bidi_at_wiper) return -7;
    if (tph_mcu_set_head_power(0) != BK_OK) return -8;
    if (s_bidi_right) {
        int result = printer_execute_buffered_line_at_speed(NULL, 0U, PRINTER_FULL_TRAVEL_STEP_US);
        if (result) return result;
    }
    if (s_bidi_left_offset) return -7;

    printer_panel_buzzer(true);
    printer_protocol_set_pickup_wait(true);
    os_printf("[PAPER_PICKUP_WAIT] endpoint=PRINT_LEFT oc2_present=%u head_OFF\r\n",
              (unsigned)printer_panel_paper_present());

    /* Require a stable occupied-to-clear transition. An inactive, disconnected
     * or bouncing input must not release the carriage by itself. */
    bool saw_paper = false;
    unsigned stable = 0U;
    int result = -20;
    while (printer_panel_paper_ready()) {
        if (printer_panel_paper_present() != saw_paper) {
            if (++stable == 6U) {
                if (saw_paper) {
                    os_printf("[PAPER_PICKUP_CLEAR] oc2_debounce_ms=125 parking=SEAL\r\n");
                    if (printer_panel_paper_ready()) result = printer_bidirectional_finish();
                    break;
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
    printer_panel_buzzer(false);
    printer_protocol_set_pickup_wait(false);
    os_printf("[PAPER_PICKUP_DONE] code=%d\r\n",result);
    return result;
}
#endif
