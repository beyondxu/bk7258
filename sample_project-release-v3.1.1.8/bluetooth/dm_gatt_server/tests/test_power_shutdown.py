"""Verify the real BK latch shutdown sequence with hardware stubs."""
from pathlib import Path
import subprocess
import tempfile

app = Path(__file__).resolve().parents[1] / "ap/ap_main.c"
source = app.read_text()
shutdown = source[source.index("void pwr_system_shutdown(void)"):source.index("static void pwr_key_monitor_task")]
harness = r'''
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#define PRINTER_USER_FEEDBACK 1
#define PIN_POWER_HOLD 14
#define PIN_POWER_KEY 40
#define os_printf printf

static char events[16];
static unsigned n, button_reads;
static jmp_buf test_done;
static void record(char event) {assert(n<sizeof(events)-1);events[n++]=event;}
static void printer_protocol_block_for_shutdown(void) {record('B');}
static void printer_panel_shutdown(void) {record('S');}
static void tph_power_off(void) {record('H');}
static void bk_motor_set_state(unsigned motor,unsigned on) {assert(!on);record(motor?'C':'P');}
static int bk_gpio_get_input(unsigned pin) {assert(pin==40);return button_reads++!=0;}
static void printer_panel_shutdown_beep(void) {record('T');}
static void GPIO_DOWN(unsigned pin) {assert(pin==14);record('L');}
static void rtos_delay_milliseconds(unsigned ms) {
    if(ms==1000) longjmp(test_done,1);
    assert(ms==50||ms==100);record(ms==50?'W':'D');
}
SHUTDOWN
int main(void) {
    if(!setjmp(test_done)) pwr_system_shutdown();
    assert(!strcmp(events,"BSHCPWDTL"));
    puts("PASS stop accepting jobs, disable print power, wait for key release, beep, cut latch");
}
'''.replace("SHUTDOWN", shutdown)

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "test.c").write_text(harness)
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", str(root / "test.c"),
                    "-o", str(root / "test")], check=True)
    subprocess.run([str(root / "test")], check=True)
