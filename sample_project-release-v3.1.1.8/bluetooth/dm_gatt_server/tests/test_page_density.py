"""Verify supplemental pixels, identical nozzle routing and feed/abort order."""
from pathlib import Path
import subprocess
import tempfile

from test_full_page import blob

SOURCE = Path(__file__).resolve().parents[1] / "ap/app_bluetooth/gatt/printer"
HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "printer_page.h"

#define BK_OK 0
#define PRINTER_PAGE_DENSITY_TRIAL 1
#define PRINTER_BUFFERED_LINE 1
#define PRINTER_PAGE_INTERLACE 1
#define PRINTER_PAGE_BIDIRECTIONAL 1
#define PRINTER_PAGE_BAND_ROWS 24U
#define PRINTER_PAGE_COLOR_MODE 1
#define PRINTER_MAP_X_PITCH_CENTI_UM 4388
#define PRINTER_MAP_X_DIRECTION (-1)
#define PRINTER_MAP_FIRST_NOZZLE 0
#define PRINTER_MAP_REVERSE_Y 0
#define PRINTER_PAGE_FEED_STEPS 3170U
#define PRINTER_PAGE_FEED_DIRECTION 0
#define PRINTER_PAGE_TRANSFORM 0
#define PRINTER_OC3_RETURNED (-15)
#define os_printf printf

static bool s_bidi_right, s_bidi_known = true, s_bidi_at_wiper;
static unsigned feeds, scans, phase, repeats, aborted, finished, mode;
static bool printer_link_is_ready(void) { return true; }
static void *printer_map_psram_alloc(size_t n) { return malloc(n); }
static void printer_map_psram_free(void *p) { free(p); }
static void printer_map_yield_cpu(void) {}
static int tph_mcu_set_head_power(unsigned on) { assert(!on); return 0; }

static const uint8_t *expected_base[62], *expected_extra[62];
static int printer_execute_bidirectional_line(const uint8_t *columns, uint8_t direction) {
    assert(direction == !s_bidi_right);
    const unsigned primary_direction = !(feeds & 1U);
    const uint8_t *expected = phase == 0 ? expected_base[feeds]
                              : phase == 1 ? NULL : expected_extra[feeds];
    assert(direction == (phase == 1 ? !primary_direction : primary_direction));
    assert((columns == NULL) == (expected == NULL));
    if (columns) assert(memcmp(columns, expected, 118000U) == 0);
    ++scans;
    s_bidi_right = direction;
    if (phase == 2) ++repeats;
    ++phase;
    if (mode && phase == mode + 1U) return -9;
    return 0;
}
static int printer_bidirectional_feed(uint32_t steps, uint8_t direction, uint32_t *sent) {
    assert(!direction && steps == (feeds + 1U) * 3170U / 8U - feeds * 3170U / 8U);
    assert(phase == (expected_extra[feeds] ? 3U : 1U));
    *sent = steps;
    ++feeds;
    phase = 0;
    return 0;
}
static int printer_bidirectional_finish(void) { ++finished; return 0; }
static void printer_bidirectional_abort(void) { ++aborted; }
#include "printer_page_job.h"

static void expected(const uint8_t *bin, uint32_t length) {
    printer_map_config_t cfg = {4388, -1, 0, 0};
    printer_page_t page;
    assert(!printer_page_prepare(bin, length, &cfg, &page, malloc, free, NULL));
    assert(page.width == 1139U && page.height == 1477U);
    const unsigned plane_size = page.width * page.stride;
    uint8_t *interior = calloc(3U, plane_size);
    uint8_t *scratch = malloc(page.width * 72U);
    assert(interior && scratch);
    for (unsigned ch = 0; ch < 3U; ++ch) {
        const uint8_t *source = page.planes + ch * plane_size;
        uint8_t *target = interior + ch * plane_size;
        for (unsigned y = 1; y + 1U < page.height; ++y) {
            for (unsigned x = 1; x + 1U < page.width; ++x) {
                if (x % 4U != y % 4U) continue;
                unsigned count = 0;
                for (unsigned i = x - 1U; i <= x + 1U; ++i)
                    for (unsigned j = y - 1U; j <= y + 1U; ++j)
                        count += (source[i * page.stride + j / 8U] >> (7U - j % 8U)) & 1U;
                if (count == 9U) target[x * page.stride + y / 8U] |= 0x80U >> (y % 8U);
            }
        }
    }
    printer_page_t selected = page;
    selected.planes = interior;
    for (unsigned band = 0; band < 62U; ++band) {
        uint8_t *base = malloc(118000U), *extra = malloc(118000U);
        uint32_t dots[3];
        assert(base && extra);
        assert(!printer_page_render_interlaced_band(&page, band * 24U, 24U, band & 1U,
                base, 118000U, scratch, page.width * 72U, dots, NULL));
        if (dots[0] || dots[1] || dots[2]) expected_base[band] = base; else free(base);
        assert(!printer_page_render_interlaced_band(&selected, band * 24U, 24U, band & 1U,
                extra, 118000U, scratch, page.width * 72U, dots, NULL));
        if (dots[0] || dots[1] || dots[2]) expected_extra[band] = extra; else free(extra);
    }
    assert(expected_extra[0] && expected_extra[1] && !expected_extra[61]);
    free(interior);
    free(scratch);
    printer_page_release(&page, free);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    mode = atoi(argv[2]);
    FILE *input = fopen(argv[1], "rb");
    assert(input && !fseek(input, 0, SEEK_END));
    const long size = ftell(input);
    assert(size > 0);
    rewind(input);
    uint8_t *bin = malloc((size_t)size);
    assert(bin && fread(bin, 1, (size_t)size, input) == (size_t)size);
    fclose(input);
    expected(bin, (uint32_t)size);
    const int result = printer_run_full_page(bin, (uint32_t)size);
    if (mode) {
        assert(result == -9 && scans == mode + 1U && aborted == 1U && !feeds && !finished);
        assert(printer_run_full_page(bin, (uint32_t)size) == -7);
    } else {
        assert(result == 0 && feeds == 61U && finished == 1U && !aborted);
        assert(repeats >= 2U && scans == 62U + repeats * 2U);
    }
    for (unsigned band = 0; band < 62U; ++band) {
        free((void *)expected_base[band]);
        free((void *)expected_extra[band]);
    }
    free(bin);
}
"""

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "test.c").write_text(HARNESS)
    points = {(ch, x, y) for ch in range(3) for x in range(200 + 50 * ch, 231 + 50 * ch)
              for y in range(ch, 85)}
    points |= {(ch, 700, 1468) for ch in range(3)}
    (root / "test.bin").write_bytes(blob(points))
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(SOURCE),
                    str(root / "test.c"), str(SOURCE / "printer_mapper.c"),
                    str(SOURCE / "printer_page.c"), "-o", str(root / "test")], check=True)
    for mode in range(3):
        subprocess.run([str(root / "test"), str(root / "test.bin"), str(mode)], check=True,
                       stdout=subprocess.DEVNULL)

print("PASS interior-only subset, identical nozzle bytes, two extra strokes, unchanged feed, safe failure stops")
