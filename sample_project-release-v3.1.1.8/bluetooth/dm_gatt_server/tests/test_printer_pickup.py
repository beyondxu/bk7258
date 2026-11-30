"""Exercise the real post-print pickup sequence with simulated paper and carriage."""
from pathlib import Path
import subprocess
import tempfile

source = Path(__file__).resolve().parents[1] / "ap/app_bluetooth/gatt/printer"
harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#define BK_OK 0
#define PRINTER_FULL_TRAVEL_STEP_US 68U
#define os_printf printf

static bool s_bidi_known, s_bidi_at_wiper, s_bidi_right;
static int s_bidi_left_offset;
static bool head_off, buzzer, waiting;
static unsigned sample, moves, parks, mode;

static bool printer_panel_paper_ready(void) {
    return !(mode == 2U && sample >= 12U);
}
static bool printer_panel_paper_present(void) {
    assert(head_off && !s_bidi_right && buzzer && waiting);
    if (mode == 2U) return false; /* Already clear cannot arm pickup. */
    return sample < 7U || sample == 10U; /* Short false-clear then actual removal. */
}
static int tph_mcu_set_head_power(unsigned power) {
    assert(!power && !buzzer && !waiting);
    head_off = true;
    return 0;
}
static int printer_execute_buffered_line_at_speed(const void *row, unsigned dir, unsigned cruise) {
    assert(head_off && !row && !dir && cruise == 68U && s_bidi_right && !buzzer);
    ++moves;
    s_bidi_right = false;
    return 0;
}
static void printer_panel_buzzer(bool on) {
    assert(!on || (head_off && !s_bidi_right));
    buzzer = on;
}
static void printer_protocol_set_pickup_wait(bool on) {
    assert(on == buzzer);
    waiting = on;
}
static void rtos_delay_milliseconds(unsigned ms) {
    assert(ms == 25U && waiting && buzzer && head_off && !parks);
    ++sample;
}
static int printer_bidirectional_finish(void) {
    assert(mode != 2U && waiting && buzzer && head_off && !s_bidi_right && sample >= 16U);
    ++parks;
    return mode == 3U ? -14 : 0;
}

#include "printer_pickup.h"
int main(void) {
    for (mode = 0; mode < 4U; ++mode) {
        s_bidi_known = true;
        s_bidi_right = mode == 1U;
        head_off = false;
        sample = moves = parks = 0U;
        int result = printer_finish_with_pickup();
        assert(result == (mode == 2U ? -20 : mode == 3U ? -14 : 0));
        assert(moves == (mode == 1U) && parks == (mode != 2U));
        assert(!waiting && !buzzer);
    }
    puts("PASS pickup holds while paper is present, rejects bounce and stops buzzer on success or failure");
}
'''

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "test.c").write_text(harness)
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-I", str(source), str(root / "test.c"), "-o", str(root / "test")], check=True)
    subprocess.run([str(root / "test")], check=True)
