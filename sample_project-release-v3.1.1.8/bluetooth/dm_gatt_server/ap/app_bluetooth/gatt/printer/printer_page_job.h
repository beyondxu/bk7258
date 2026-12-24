#ifndef PRINTER_PRESPRAY
#define PRINTER_PRESPRAY 0
#endif
#ifndef PRINTER_PAGE_INTERLACE
#define PRINTER_PAGE_INTERLACE 0
#endif
#if PRINTER_PAGE_INTERLACE && (PRINTER_PAGE_BAND_ROWS != 24 || PRINTER_MAP_REVERSE_Y != 0 || PRINTER_PAGE_COLOR_MODE != 1)
#error Interlaced trial requires24-row feed, combined CMY and forward nozzle Y
#endif
#ifndef PRINTER_STARTUP_PREP
#define PRINTER_STARTUP_PREP 0
#endif
#if PRINTER_PAGE_BIDIRECTIONAL && PRINTER_STARTUP_PREP
#include "printer_startup_prepare.h"
#endif
#ifndef PRINTER_PAGE_BIDIRECTIONAL
#define PRINTER_PAGE_BIDIRECTIONAL 0
#endif
#ifndef PRINTER_PAGE_BAND_ROWS
#define PRINTER_PAGE_BAND_ROWS 192U
#endif
#if PRINTER_PAGE_BAND_ROWS < 1 || PRINTER_PAGE_BAND_ROWS > 192
#error Page band rows must be between1 and192
#endif
#ifndef PRINTER_SERVICE_TRAVEL_TEST
#define PRINTER_SERVICE_TRAVEL_TEST 0
#endif
#if PRINTER_SERVICE_TRAVEL_TEST
#include "printer_service_travel_test.h"
#endif
#ifndef PRINTER_BLACK_PREFIX
#define PRINTER_BLACK_PREFIX 0
#endif
#if PRINTER_BLACK_PREFIX
#include "printer_black_prefix.h"
#endif
#ifndef PRINTER_YELLOW_S1_REMAP
#define PRINTER_YELLOW_S1_REMAP 0
#endif
#if PRINTER_YELLOW_S1_REMAP
#include "printer_yellow_s1_remap.h"
#endif
#ifndef PRINTER_APP_YELLOW_ONLY
#define PRINTER_APP_YELLOW_ONLY 0
#endif
#if PRINTER_APP_YELLOW_ONLY
#include "printer_audit_utils.h"
#if PRINTER_PAGE_COLOR_MODE != 1 || PRINTER_PAGE_TRANSFORM != 0
#error APP yellow-only requires combined-pass layout without image transforms
#endif
#endif
#ifndef PRINTER_IDLE_AB
#define PRINTER_IDLE_AB 0
#endif
#ifndef PRINTER_DOMAIN_PAIR
#define PRINTER_DOMAIN_PAIR 0
#endif
#ifndef PRINTER_CYAN_INVENTORY
#define PRINTER_CYAN_INVENTORY 0
#endif
#ifndef PRINTER_LINE_CONTROL
#define PRINTER_LINE_CONTROL 0
#endif
#ifndef PRINTER_NOZZLE_CHECK
#define PRINTER_NOZZLE_CHECK 0
#endif
#ifndef PRINTER_PAGE_REPEAT_SAME_POWER
#define PRINTER_PAGE_REPEAT_SAME_POWER 0
#endif
#ifndef PRINTER_PAGE_ONLY_SWATH
#define PRINTER_PAGE_ONLY_SWATH (-1) /* default for older hosts: full page */
#endif
#if PRINTER_PAGE_REPEAT_SAME_POWER && (PRINTER_PAGE_ONLY_SWATH != 4 || PRINTER_PAGE_COLOR_MODE != 1)
#error Same-power repeat requires original swath 5 and combined CMY
#endif
#if PRINTER_PAGE_BAND_ROWS != 192 && (PRINTER_PAGE_ONLY_SWATH >= 0 || PRINTER_BLACK_PREFIX || PRINTER_YELLOW_S1_REMAP || PRINTER_PAGE_REPEAT_SAME_POWER)
#error Narrow bands require full actual page without fixed-row or repeated-pass diagnostics
#endif
#if PRINTER_PAGE_BIDIRECTIONAL && (PRINTER_PAGE_COLOR_MODE != 1 || PRINTER_APP_YELLOW_ONLY || PRINTER_IDLE_AB || PRINTER_MAP_X_DIRECTION != -1)
#error Bidirectional page requires actual combined CMY and the forward direction mapping
#endif
#if PRINTER_USER_FEEDBACK && PRINTER_BUFFERED_LINE && PRINTER_PAGE_BIDIRECTIONAL && PRINTER_PAGE_ONLY_SWATH < 0
#include "printer_pickup.h"
#define PRINTER_PAGE_PICKUP_ENABLED 1
#endif
/* Private hardware orchestrator. Included after verified shuttle helpers. */
static int printer_run_full_page(const uint8_t *bin, uint32_t length) {
#if PRINTER_SERVICE_TRAVEL_TEST
    (void)bin; (void)length;
    return printer_run_service_travel_test();
#endif
#if PRINTER_IDLE_AB && !PRINTER_APP_YELLOW_ONLY
    return printer_run_idle_ab(bin, length);
#endif
#if PRINTER_DOMAIN_PAIR && !PRINTER_APP_YELLOW_ONLY
    return printer_run_domain_pair(bin, length);
#endif
#if PRINTER_CYAN_INVENTORY && !PRINTER_APP_YELLOW_ONLY
    return printer_run_cyan_inventory(bin, length);
#endif
#if PRINTER_LINE_CONTROL && !PRINTER_APP_YELLOW_ONLY
    return printer_run_line_control(bin, length);
#endif
#if PRINTER_NOZZLE_CHECK && !PRINTER_APP_YELLOW_ONLY
    return printer_run_nozzle_check(bin, length);
#endif
    static bool failure_locked = false;
    if (failure_locked || !printer_link_is_ready()) {
        os_printf("[PAGE_BLOCKED] previous_failure_or_link_unavailable restart_and_restore_origin\r\n");
        return -7;
    }
#if PRINTER_PAGE_PICKUP_ENABLED && PRINTER_PICKUP_USE_OC2
    if (!printer_panel_paper_ready()) return -20;
#endif
    printer_map_config_t cfg;
    printer_map_default_config(&cfg);
    cfg.x_pitch_centi_um = PRINTER_MAP_X_PITCH_CENTI_UM;
    cfg.x_direction = PRINTER_MAP_X_DIRECTION;
    cfg.first_nozzle = PRINTER_MAP_FIRST_NOZZLE;
    cfg.reverse_y = PRINTER_MAP_REVERSE_Y;
    printer_page_t page;
    int result = printer_page_prepare(bin, length, &cfg, &page,
                         printer_map_psram_alloc, printer_map_psram_free, printer_map_yield_cpu);
    if (result) {
        os_printf("[PAGE_REJECT] code=%d no_motion\r\n", result);
        return result;
    }
#if PRINTER_APP_YELLOW_ONLY
    if (page.output_dots[2] == 0U) {
        os_printf("[APP_YELLOW_EMPTY] no_yellow_pixels no_motion\r\n");
        printer_page_release(&page, printer_map_psram_free);
        return -6;
    }
#endif
    if (PRINTER_PAGE_ONLY_SWATH >= 0 && (uint32_t)PRINTER_PAGE_ONLY_SWATH >= page.swaths) {
        printer_page_release(&page, printer_map_psram_free); return -4;
    }
#if !PRINTER_APP_YELLOW_ONLY && !PRINTER_BLACK_PREFIX && !PRINTER_YELLOW_S1_REMAP
    if (PRINTER_PAGE_ONLY_SWATH < 0 && cfg.x_pitch_centi_um == 4388U) {
        uint32_t before[3];
        memcpy(before, page.output_dots, sizeof(before));
        printer_page_dark25(&page, printer_map_yield_cpu);
        os_printf("[PAGE_DARK25] added_CMY=%lu,%lu,%lu max_gain_pct=25 single_pass_bits\r\n",
                  (unsigned long)(page.output_dots[0] - before[0]),
                  (unsigned long)(page.output_dots[1] - before[1]),
                  (unsigned long)(page.output_dots[2] - before[2]));
    }
#endif
    result = printer_page_transform(&page, PRINTER_PAGE_TRANSFORM, printer_map_yield_cpu);
    if (result) { printer_page_release(&page, printer_map_psram_free); return result; }
#if PRINTER_YELLOW_S1_REMAP
    result = printer_yellow_s1_remap(&page);
    if (result) { printer_page_release(&page, printer_map_psram_free); return result; }
#endif
#if PRINTER_SPLIT_X_V8
    gap11_t *gaps=printer_map_psram_alloc(sizeof(*gaps));
    unsigned removed=page_color12(&page,printer_map_yield_cpu);
    page_rows_t *audit=printer_map_psram_alloc(sizeof(*audit));
    if (!gaps || !audit || page_rows_begin(audit,&page,printer_map_yield_cpu)) {
        if (gaps) printer_map_psram_free(gaps);
        if (audit) printer_map_psram_free(audit);
        printer_page_release(&page,printer_map_psram_free);
        os_printf("[ROW10] init_failed no_motion\r\n");
        return -6;
    }
#endif
#if PRINTER_SPLIT_X_V8
    unsigned extra=gap11_plan(&page,audit,gaps,printer_map_yield_cpu);
    os_printf("[TONE12] removed_each=%u extra_each=%u max_per_row=259 planned_only\r\n",removed,extra);
#endif
    uint8_t *columns = printer_map_psram_alloc(PRINTER_PAGE_COLUMNS * 100U);
    uint8_t *scratch = printer_map_psram_alloc(page.width * 72U);
    uint8_t *pass_columns = PRINTER_PAGE_COLOR_MODE == 2 ? printer_map_psram_alloc(PRINTER_PAGE_COLUMNS * 100U) : NULL;
#if PRINTER_BLACK_PREFIX
    uint8_t *black_columns = NULL;
#endif
    if (!columns || !scratch || (PRINTER_PAGE_COLOR_MODE == 2 && !pass_columns)) { result = -2; goto done; }
#if PRINTER_BLACK_PREFIX
    black_columns = printer_map_psram_alloc(PRINTER_PAGE_COLUMNS * 100U);
    if (!black_columns) { result = -2; goto done; }
    result = printer_build_black_prefix(&page, black_columns, scratch);
    if (result) goto done;
#endif
    const uint32_t bands = (page.height + PRINTER_PAGE_BAND_ROWS - 1U) / PRINTER_PAGE_BAND_ROWS;
    os_printf("[PAGE_BAND_PLAN] rows=%u bands=%lu base_feed_192=%u cumulative_fractional_feed no_duplicate_pixels\r\n",
              (unsigned)PRINTER_PAGE_BAND_ROWS, (unsigned long)bands, (unsigned)PRINTER_PAGE_FEED_STEPS);
#if PRINTER_PAGE_INTERLACE
    os_printf("[PAGE_INTERLACE] v3 mask=coordinate_hash balance=S1_S4 window=192 blocks=8 exact_once leading_edge_adaptive\r\n");
#endif
    os_printf("[PAGE_PLAN] source=1180x1476 output=%lux%lu swaths=%lu columns=1180 max_delay=%lu pitch=%lu y_pitch=4233 direction=%ld feed_steps=%u transform=%u color_mode=%u CANDIDATE_FEED aspect_fit\r\n",
              (unsigned long)page.width, (unsigned long)page.height, (unsigned long)bands,
              (unsigned long)page.max_delay, (unsigned long)cfg.x_pitch_centi_um,
              (long)cfg.x_direction, (unsigned)PRINTER_PAGE_FEED_STEPS, (unsigned)PRINTER_PAGE_TRANSFORM, (unsigned)PRINTER_PAGE_COLOR_MODE);
    os_printf("[PAGE_SIZE] canvas_width_um=%lu canvas_height_um=%lu APP_white_margins_preserved measured_calibration_required\r\n",
              (unsigned long)(((uint64_t)page.width*cfg.x_pitch_centi_um+50U)/100U),
              (unsigned long)(((uint64_t)page.height*PRINTER_PAGE_Y_PITCH+50U)/100U));
    os_printf("[PAGE_DOTS] source_CMY=%lu,%lu,%lu resized_CMY=%lu,%lu,%lu\r\n",
              (unsigned long)page.source_dots[0], (unsigned long)page.source_dots[1], (unsigned long)page.source_dots[2],
              (unsigned long)page.output_dots[0], (unsigned long)page.output_dots[1], (unsigned long)page.output_dots[2]);
#if PRINTER_APP_YELLOW_ONLY
#if PRINTER_YELLOW_S1_REMAP
    os_printf("[APP_YELLOW_PLAN] source_Y=%lu resized_Y=%lu D_mask=30 S1_rows_remapped S3_original no_extra_fires\r\n",
#else
    os_printf("[APP_YELLOW_PLAN] source_Y=%lu resized_Y=%lu D_mask=30 all_original_A_S no_fixed_recipe no_extra_fires\r\n",
#endif
              (unsigned long)page.source_dots[2], (unsigned long)page.output_dots[2]);
#endif
    if (PRINTER_PAGE_ONLY_SWATH >= 0)
        os_printf("[PAGE_ISOLATE] original_swath=%u first_physical_scan=1 no_feed_before_first original_nozzle_rows_and_columns\r\n", (unsigned)PRINTER_PAGE_ONLY_SWATH + 1U);
#if PRINTER_BLACK_PREFIX
    os_printf("[BLACK_PREFIX_BEGIN] scans=1 CMY_overlay D=3F before_yellow_page\r\n");
    failure_locked = true;
    result = printer_execute_cyan_line(black_columns);
    os_printf("[BLACK_PREFIX_END] code=%d ink_unverified\r\n", result);
    if (result) goto done;
#endif
#if PRINTER_PAGE_BIDIRECTIONAL
    uint8_t scan_direction = 1U;
#if PRINTER_STARTUP_PREP
    if (PRINTER_PAGE_ONLY_SWATH < 0) {
        failure_locked = true;
        result = printer_startup_prepare(1U);
        if (result) goto done;
        scan_direction=s_bidi_right?0U:1U;
    }
#endif
#endif
#if PRINTER_SPLIT_X_V8
#if !PRINTER_PAGE_BIDIRECTIONAL || !PRINTER_PAGE_INTERLACE || PRINTER_PAGE_ONLY_SWATH >= 0 || PRINTER_CANVAS_STEP_US != 53 || PRINTER_CANVAS_COLUMN_US != 435
#error V8 needs a full bidirectional interlaced 53/435 page
#endif
    uint32_t emitted[3]={0}, scans=0;
    os_printf("[SPLIT_X8] bands=42 scans=84 route_pitch=4388 sync_advance_steps=2 no_repeat\r\n");
#endif
    for (uint32_t strip = 0; strip < bands; ++strip) {
        if (PRINTER_PAGE_ONLY_SWATH >= 0 && strip != (uint32_t)PRINTER_PAGE_ONLY_SWATH) continue;
#if PRINTER_SPLIT_X_V8
        const uint8_t start_dir = scan_direction;
        for (unsigned leg=0; leg<2; ++leg) {
        if (scan_direction != (start_dir ^ leg)) {result=-7;goto done;}
#endif
        uint32_t dots[3];
#if PRINTER_SPLIT_X_V8
        result = printer_page_render_split_band(&page, strip*24U, 24U, !scan_direction,
                  columns, PRINTER_PAGE_COLUMNS*100U, scratch, page.width*72U, dots, printer_map_yield_cpu);
#elif PRINTER_PAGE_INTERLACE
        result = printer_page_render_interlaced_band(&page, strip * PRINTER_PAGE_BAND_ROWS,
                     PRINTER_PAGE_BAND_ROWS,
#if PRINTER_PAGE_BIDIRECTIONAL
                     !scan_direction,
#else
                     0U,
#endif
                     columns, PRINTER_PAGE_COLUMNS * 100U, scratch, page.width * 72U, dots, printer_map_yield_cpu);
#else
#if PRINTER_PAGE_BIDIRECTIONAL
        if (!scan_direction)
            result = printer_page_render_band_reverse(&page, strip * PRINTER_PAGE_BAND_ROWS, PRINTER_PAGE_BAND_ROWS, columns,
                                    PRINTER_PAGE_COLUMNS * 100U, scratch, page.width * 72U, dots, printer_map_yield_cpu);
        else
#endif
        result = printer_page_render_band(&page, strip * PRINTER_PAGE_BAND_ROWS, PRINTER_PAGE_BAND_ROWS, columns, PRINTER_PAGE_COLUMNS * 100U,
                                    scratch, page.width * 72U, dots, printer_map_yield_cpu);
#endif
        if (result) goto done;
#if PRINTER_APP_YELLOW_ONLY
        for (uint32_t i = 0; i < PRINTER_PAGE_COLUMNS * 100U; ++i) columns[i] &= 0x30U;
        dots[0] = dots[1] = 0;
        os_printf("[APP_YELLOW_SWATH] index=%lu dots_Y=%lu bytes=118000 crc32=%08lX D_mask=30\r\n",
                  (unsigned long)(strip + 1U), (unsigned long)dots[2],
                  (unsigned long)printer_crc32(columns, PRINTER_PAGE_COLUMNS * 100U));
#endif
#if PRINTER_SPLIT_X_V8
        if (gap11_apply(&page,gaps,strip*24U,!scan_direction,columns,dots) ||
            page_rows_count(audit, strip*24U, columns)) {
            os_printf("[ROW10] invalid_or_extra band=%lu leg=%u\r\n",(unsigned long)strip+1,leg);
            result=-6;goto done;
        }
        if (leg==1U) {
            for (unsigned y=strip*24U;y<page.height && y<(strip+1)*24U;++y) {
                const int16_t *left=audit->remaining[y];
                if (left[0] || left[1] || left[2]) {
                    os_printf("[ROW10] y=%u missing_CMY=%d,%d,%d\r\n",y,left[0],left[1],left[2]);
                    result=-6;goto done;
                }
            }
        }
#endif
        os_printf("[PAGE_SWATH] index=%lu/%lu y=%lu dots_CMY=%lu,%lu,%lu\r\n",
                  (unsigned long)(strip + 1U), (unsigned long)bands, (unsigned long)(strip * PRINTER_PAGE_BAND_ROWS),
                  (unsigned long)dots[0], (unsigned long)dots[1], (unsigned long)dots[2]);
        if (PRINTER_PAGE_ONLY_SWATH >= 0 && !(dots[0] || dots[1] || dots[2])) {
            os_printf("[PAGE_ISOLATE_EMPTY] no_motion\r\n"); result = -6; goto done;
        }
        unsigned groups = PRINTER_PAGE_COLOR_MODE == 2 ? 2U : 1U;
        for (unsigned group = 0; group < groups; ++group) {
            unsigned mask = PRINTER_APP_YELLOW_ONLY ? 4U : groups == 1 ? 7U : group == 0 ? 1U : 6U;
            uint32_t pass_dots = 0;
            for (unsigned ch = 0; ch < 3; ++ch) if (mask & (1U << ch)) pass_dots += dots[ch];
#if !PRINTER_PAGE_BIDIRECTIONAL
            if (!pass_dots) continue;
#endif
            const uint8_t *data = columns;
            if (groups == 2) {
                result = printer_page_color_columns(columns, pass_columns, PRINTER_PAGE_COLUMNS * 100U, mask);
                if (result) goto done;
                data = pass_columns;
            }
            os_printf("[PAGE_PASS] swath=%lu group=%u/%u mask=%u dots=%lu no_feed_between_passes\r\n",
                      (unsigned long)(strip + 1U), group + 1U, groups, mask, (unsigned long)pass_dots);
            failure_locked = true;
#if PRINTER_PAGE_BIDIRECTIONAL
            result = printer_execute_bidirectional_line(pass_dots ? data : NULL, scan_direction);
            if (!result) scan_direction = s_bidi_right?0U:1U;
#elif PRINTER_PAGE_REPEAT_SAME_POWER
            result = printer_execute_same_power_repeat(data);
#else
            result = printer_execute_cyan_line(data);
#endif
            if (result) goto done;
#if PRINTER_PRESPRAY
            if(pass_dots)printer_prespray_note_ink();
#endif
        }
#if PRINTER_SPLIT_X_V8
        ++scans;
        for (unsigned c=0;c<3;++c) emitted[c]+=dots[c];
        } /* feed only after both directions */
#endif
        if (PRINTER_PAGE_ONLY_SWATH < 0 && strip + 1U < bands) {
            uint32_t sent = 0;
            failure_locked = true;
            if (tph_mcu_set_head_power(0) != BK_OK) { result = -8; goto done; }
            /* Difference of cumulative floors prevents rounding drift at small feeds. */
            const uint32_t feed_steps = (uint32_t)(((uint64_t)(strip + 1U) * PRINTER_PAGE_BAND_ROWS * PRINTER_PAGE_FEED_STEPS) / 192U
                                      - ((uint64_t)strip * PRINTER_PAGE_BAND_ROWS * PRINTER_PAGE_FEED_STEPS) / 192U);
#if PRINTER_PAGE_BIDIRECTIONAL
            result = printer_bidirectional_feed(feed_steps, PRINTER_PAGE_FEED_DIRECTION, &sent);
#else
            result = motor_page_feed(feed_steps, PRINTER_PAGE_FEED_DIRECTION, &sent);
#endif
            os_printf("[PAGE_FEED] after=%lu pulses=%lu/%u result=%d distance_unverified\r\n",
                      (unsigned long)(strip + 1U), (unsigned long)sent, (unsigned)feed_steps, result);
            if (result != BK_OK || sent != feed_steps) { result = -10; goto done; }
        }
    }
#if PRINTER_PAGE_BIDIRECTIONAL
#if PRINTER_PAGE_PICKUP_ENABLED
    result = printer_finish_with_pickup();
#else
    result = printer_bidirectional_finish();
#endif
    if (result) goto done;
#endif
#if PRINTER_SPLIT_X_V8
    int match = scans==84U && emitted[0]==page.output_dots[0]+extra &&
                emitted[1]==page.output_dots[1]+extra && emitted[2]==page.output_dots[2]+extra;
    os_printf("[SPLIT_X8_DONE] scans=%lu CMY=%lu,%lu,%lu match=%d ink_unverified\r\n",
        (unsigned long)scans,(unsigned long)emitted[0],(unsigned long)emitted[1],(unsigned long)emitted[2],match);
    if(!match){result=-6;goto done;}
    os_printf("[ROW10] rows=992 CMY_counts=PASS ink_position_unverified\r\n");
#endif
    failure_locked = false;
#if PRINTER_PAGE_REPEAT_SAME_POWER
    os_printf("[PAGE_REPEAT_DONE] copies=2 feeds=1 head_sessions=1 ink_unverified\r\n");
#else
    if (PRINTER_PAGE_ONLY_SWATH >= 0)
        os_printf("[PAGE_ISOLATE_DONE] original_swath=%u feed=0 ink_unverified\r\n", (unsigned)PRINTER_PAGE_ONLY_SWATH + 1U);
    else os_printf("[PAGE_DONE] swaths=%lu no_auto_eject feed_distance_and_ink_unverified\r\n", (unsigned long)bands);
#endif
done:
#if PRINTER_PAGE_BIDIRECTIONAL
    if (result) {
#if PRINTER_BUFFERED_LINE
        if(result==PRINTER_OC3_RETURNED && s_bidi_known && s_bidi_at_wiper)
            (void)printer_bidirectional_finish();
        else
#endif
            printer_bidirectional_abort();
    }
#endif
#if PRINTER_BLACK_PREFIX
    if (black_columns) printer_map_psram_free(black_columns);
#endif
#if PRINTER_SPLIT_X_V8
    printer_map_psram_free(gaps);
    printer_map_psram_free(audit);
#endif
    if (columns) printer_map_psram_free(columns);
    if (scratch) printer_map_psram_free(scratch);
    if (pass_columns) printer_map_psram_free(pass_columns);
    printer_page_release(&page, printer_map_psram_free);
    return result;
}
