"""Verify supplemental routing, scan count, and feed/abort order."""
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
#include "printer_interlace_mask.h"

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
static unsigned feeds, scans, aborted, finished, mode;
#if PRINTER_PAGE_FORWARD_TRIAL
static unsigned returns;
#endif
static bool printer_link_is_ready(void) { return true; }
static void *printer_map_psram_alloc(size_t n) { return malloc(n); }
static void printer_map_psram_free(void *p) { free(p); }
static void printer_map_yield_cpu(void) {}
static int tph_mcu_set_head_power(unsigned on) { assert(!on); return 0; }

static uint8_t *expected_scan[62];
static unsigned expected_bits[62];
static int printer_execute_bidirectional_line(const uint8_t *columns, uint8_t direction) {
    assert(direction == !s_bidi_right);
#if PRINTER_PAGE_FORWARD_TRIAL
    if (!direction) {
        assert(!columns && feeds == scans);
        ++returns;
        if (mode == 3U) return -9;
        s_bidi_right = false;
        return 0;
    }
    assert(feeds == scans && returns == feeds);
#else
    assert(feeds == scans && direction == !(feeds & 1U));
#endif
    assert((columns != NULL) == (expected_bits[feeds] != 0U));
    if (columns) assert(memcmp(columns, expected_scan[feeds], 118000U) == 0);
    ++scans;
    s_bidi_right = direction;
    if (mode && scans == mode) return -9;
    return 0;
}
static int printer_bidirectional_feed(uint32_t steps, uint8_t direction, uint32_t *sent) {
    assert(!direction && steps == (feeds + 1U) * 3170U / 8U - feeds * 3170U / 8U);
    assert(scans == feeds + 1U);
    *sent = steps;
    ++feeds;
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
    uint8_t *scratch = malloc(page.width * 72U);
    assert(scratch);
    for (unsigned band = 0; band < 62U; ++band) {
        uint32_t dots[3];
        expected_scan[band] = malloc(118000U);
        assert(expected_scan[band]);
        assert(!printer_page_render_interlaced_band(&page, band * 24U, 24U, !PRINTER_PAGE_FORWARD_TRIAL && (band & 1U),
                expected_scan[band], 118000U, scratch, page.width * 72U, dots, NULL));
        expected_bits[band] = dots[0] + dots[1] + dots[2];
    }
    unsigned supplements = 0, opposite_direction = 0;
    for (unsigned ch = 0; ch < 3U; ++ch) {
        const uint8_t *source = page.planes + ch * plane_size;
        for (unsigned y = 24U; y + 1U < page.height; ++y) {
            const unsigned source_band = y / 24U;
            const unsigned eligible = source_band < 8U ? source_band + 1U : 8U;
            const printer_interlace_choices_t choices = printer_interlace_choices(y % 24U, 24U, eligible);
            for (unsigned x = 1; x + 1U < page.width; ++x) {
                if (x % 4U != y % 4U) continue;
                unsigned count = 0;
                for (unsigned i = x - 1U; i <= x + 1U; ++i)
                    for (unsigned j = y - 1U; j <= y + 1U; ++j)
                        count += (source[i * page.stride + j / 8U] >> (7U - j % 8U)) & 1U;
                if (count != 9U) continue;
                const int primary = (int)printer_interlace_block(x, y, &choices);
                const int preferred[] = {2, -2, primary ? -1 : 1};
                unsigned alternate = eligible;
                for (unsigned i = 0; i < sizeof(preferred) / sizeof(preferred[0]); ++i) {
                    const int candidate = primary + preferred[i];
                    if (candidate >= 0 && (unsigned)candidate < eligible) {
                        alternate = (unsigned)candidate;
                        break;
                    }
                }
                assert(alternate < eligible && alternate != (unsigned)primary);
                if ((alternate ^ (unsigned)primary) & 1U) ++opposite_direction;
                const unsigned band = source_band - alternate;
                const bool reverse = !PRINTER_PAGE_FORWARD_TRIAL && (band & 1U);
                printer_map_config_t route_cfg = cfg;
                if (reverse) route_cfg.x_direction = -route_cfg.x_direction;
                printer_map_route_t route;
                assert(!printer_map_route(ch, y - band * 24U, &route_cfg, &route));
                const unsigned column = (reverse ? page.width - 1U - x : x) + route.delay_columns;
                uint8_t *slot = &expected_scan[band][column * 100U + route.slot];
                assert(!(*slot & route.mask));
                *slot |= route.mask;
                ++expected_bits[band];
                ++supplements;
            }
        }
    }
    assert(opposite_direction && supplements > opposite_direction);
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
    if (mode == 3U) {
        assert(result == -9 && scans == 1U && feeds == 1U && aborted == 1U && !finished);
        assert(printer_run_full_page(bin, (uint32_t)size) == -7);
    } else if (mode) {
        assert(result == -9 && scans == mode && feeds == mode - 1U && aborted == 1U && !finished);
        assert(printer_run_full_page(bin, (uint32_t)size) == -7);
    } else {
        assert(result == 0 && feeds == 61U && finished == 1U && !aborted);
        assert(scans == 62U);
#if PRINTER_PAGE_FORWARD_TRIAL
        assert(returns == 61U);
#endif
    }
    for (unsigned band = 0; band < 62U; ++band) {
        free(expected_scan[band]);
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
    for forward in (0, 1):
        subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
                        f"-DPRINTER_PAGE_FORWARD_TRIAL={forward}", "-I", str(SOURCE),
                        str(root / "test.c"), str(SOURCE / "printer_mapper.c"),
                        str(SOURCE / "printer_page.c"), "-o", str(root / "test")], check=True)
        for mode in range(3 + forward):
            subprocess.run([str(root / "test"), str(root / "test.bin"), str(mode)], check=True,
                           stdout=subprocess.DEVNULL)

print("PASS exact density routing, both direction modes, blank returns, unchanged feed, safe failure stops")
