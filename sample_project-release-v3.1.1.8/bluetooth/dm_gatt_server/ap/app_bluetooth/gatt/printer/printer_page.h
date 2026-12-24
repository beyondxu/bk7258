#ifndef PRINTER_PAGE_H
#define PRINTER_PAGE_H
#include "printer_mapper.h"
#define PRINTER_PAGE_COLUMNS 1180U
#define PRINTER_PAGE_SOURCE_WIDTH 1180U
#define PRINTER_PAGE_SOURCE_HEIGHT 1476U
#define PRINTER_PAGE_SOURCE_PADDED 1536U
#define PRINTER_PAGE_Y_PITCH 4233U
/* Column-major full-page CMY bitmap. All source parsing/resizing finishes
 * before hardware may run; preserve physical aspect inside known travel.
 */
typedef struct {
    uint8_t *planes;
    uint32_t width, height, stride, swaths, max_delay;
    uint32_t source_dots[3], output_dots[3];
    printer_map_config_t cfg;
} printer_page_t;
typedef struct {
    int16_t remaining[992][3];
    uint8_t row[100][6];
} page_rows_t;
typedef struct { uint8_t bits[519][124]; } gap11_t;
unsigned page_color12(printer_page_t *,void (*)(void));
unsigned gap11_plan(const printer_page_t *,page_rows_t *,gap11_t *,void (*)(void));
int gap11_apply(const printer_page_t *,const gap11_t *,unsigned,unsigned,uint8_t *,uint32_t [3]);
int page_rows_begin(page_rows_t *, const printer_page_t *, void (*)(void));
int page_rows_count(page_rows_t *, unsigned, const uint8_t *);
void printer_page_dark25(printer_page_t *page, void (*yield_cpu)(void));
int printer_page_prepare(const uint8_t *bin, uint32_t length,
                         const printer_map_config_t *cfg, printer_page_t *page,
                         void *(*allocate)(size_t), void (*release)(void *), void (*yield_cpu)(void));
/* flags bit0=mirror X, bit1=flip whole-page Y; no motor direction changes. */
/* Color-only filtering: mask bit0=C, bit1=M, bit2=Y. Source stays intact. */
int printer_page_color_columns(const uint8_t *source, uint8_t *target,
                               uint32_t bytes, uint32_t channel_mask);
int printer_page_transform(printer_page_t *page, uint32_t flags, void (*yield_cpu)(void));
void printer_page_release(printer_page_t *page, void (*release)(void *));
/* Place rows [first_row,first_row+rows) on nozzle rows [0,rows), at most192.
 * Caller advances paper by the same row height; never repeat image pixels.
 */
int printer_page_render_band(const printer_page_t *page, uint32_t first_row, uint32_t rows,
                        uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void));
/* Reverse scan: mirror source X and reverse domain delay compensation together. */
int printer_page_render_band_reverse(const printer_page_t *page, uint32_t first_row, uint32_t rows,
                        uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void));
/* Interlaced trial: feed rows per scan, distribute each pixel exactly once
 * across a192-row nozzle window. rows must divide192; reverse_y unsupported.
 * first_row is paper origin, not the complete source range for this scan.
 */
int printer_page_render_interlaced_band(const printer_page_t *page, uint32_t first_row, uint32_t rows,
                        unsigned reverse, uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void));
int printer_page_render_split_band(const printer_page_t *page, uint32_t first_row, uint32_t rows,
                        unsigned reverse, uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void));
int printer_page_render(const printer_page_t *page, uint32_t swath,
                        uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void));
#endif
