#ifndef PRINTER_CANVAS_GEOMETRY_H
#define PRINTER_CANVAS_GEOMETRY_H
#include "printer_service_geometry.h"
/* Reproduce f557bab raster and clock ratio on the current carriage.
 * 504/84 = 6 motor steps per column. The legacy mapping uses a
 * nominal 30 um pitch. Actual width depends on mechanical calibration. */
#define PRINTER_CANVAS_STEP_US 84U
#define PRINTER_CANVAS_BLANK_STEP_US 68U
#define PRINTER_CANVAS_STEP_HIGH_US 27U
#define PRINTER_CANVAS_COLUMN_US 504U
#define PRINTER_PAGE_TURN_HOLD_US 200064U
#define PRINTER_CANVAS_X_PITCH_CENTI_UM 3000U
#define PRINTER_CANVAS_COLUMNS 1180U
#if PRINTER_CANVAS_COLUMN_US != 6U * PRINTER_CANVAS_STEP_US || PRINTER_CANVAS_COLUMN_US < 500U
#error V7 requires six steps per column and HC32 normal timing
#endif
#if PRINTER_CANVAS_STEP_HIGH_US >= PRINTER_CANVAS_STEP_US || \
    PRINTER_CANVAS_STEP_HIGH_US >= PRINTER_CANVAS_BLANK_STEP_US || \
    PRINTER_CANVAS_STEP_HIGH_US >= PRINTER_FULL_TRAVEL_STEP_US || \
    PRINTER_CANVAS_STEP_HIGH_US >= PRINTER_PAGE_SHORT_STEP_US
#error STEP high time must leave a low interval
#endif
/* Mirror the first/last timed column around the configured print-stroke midpoint.
 * Round the start to a whole motor step. Direction registration error from
 * this rounding is less than one measured step (approximately 5.35um). */
#define PRINTER_CANVAS_LEAD_STEPS ((PRINTER_SERVICE_SPAN_STEPS*PRINTER_CANVAS_STEP_US-(PRINTER_CANVAS_COLUMNS-1U)*PRINTER_CANVAS_COLUMN_US)/(2U*PRINTER_CANVAS_STEP_US))
/* V32: short64-step endpoint ramps (~0.34mm each) put most of the
 * stroke at cruise and keeps all columns outside the ramps. */
#define PRINTER_CANVAS_RAMP_STEPS 64U
#if PRINTER_CANVAS_LEAD_STEPS < PRINTER_CANVAS_RAMP_STEPS+50U
#error Canvas must remain entirely inside the constant-speed stroke
#endif
#endif
