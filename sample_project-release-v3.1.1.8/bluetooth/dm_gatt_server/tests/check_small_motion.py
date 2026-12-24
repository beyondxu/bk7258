"""Compile production period calculation and check each V2 STEP interval."""
from pathlib import Path
import subprocess, tempfile
src = Path(__file__).resolve().parents[1]/'ap/app_bluetooth/gatt/printer'
motion = (src/'printer_buffered_motion.h').read_text()
header = motion[motion.index('#define PL_START_PERIOD_US'):motion.index('#define PRINTER_OC3_RETURNED')]
period = motion[motion.index('static uint32_t printer_buffered_ramp_steps'):motion.index('static void printer_buffered_stop')]
test = '''
#include <stdint.h>
#include <assert.h>
#include "printer_canvas_geometry.h"
#include "printer_line_protocol.h"
static uint32_t s_buf_target, s_buf_cruise_step_us, s_buf_ink;
''' + header + period + '''
int main(void) {
    assert(PRINTER_CANVAS_COLUMN_US==540 && PRINTER_CANVAS_STEP_US==90);
    assert(PRINTER_CANVAS_COLUMN_US>=PL_MIN_PERIOD_US && PRINTER_CANVAS_COLUMN_US<=PL_MAX_PERIOD_US);
    assert(PRINTER_CANVAS_COLUMN_US==6*PRINTER_CANVAS_STEP_US);
    for(unsigned trial=0;trial<2;trial++){
        s_buf_target=trial?PRINTER_SERVICE_SPAN_STEPS:10132;
        s_buf_ink=1;
        s_buf_cruise_step_us=PRINTER_CANVAS_STEP_US;
        unsigned lead=(s_buf_target*PRINTER_CANVAS_STEP_US-(PRINTER_CANVAS_COLUMNS-1)*PRINTER_CANVAS_COLUMN_US)/(2*PRINTER_CANVAS_STEP_US);
        assert(lead>400 && printer_buffered_period(0)==1000);
        unsigned elapsed=0;
        for(unsigned i=0;i<s_buf_target;i++){
            unsigned dt=printer_buffered_period(i);
            assert(dt==printer_buffered_period(s_buf_target-i-1));
            assert(dt>=90 && dt<=1000);
            if(i && i<s_buf_target/2)assert(dt<=printer_buffered_period(i-1));
            if(i>=lead && i<lead+6*PRINTER_CANVAS_COLUMNS){
                assert(dt==90);
                if((i-lead)%6==0)assert(elapsed==((i-lead)/6)*540);
                elapsed+=dt;
            }
        }
        assert(elapsed==1180*540);
        s_buf_ink=0;
        s_buf_cruise_step_us=68;
        assert(printer_buffered_period(0)==400 && printer_buffered_period(64)==68);
    }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'check'
    subprocess.run(['cc','-std=c99','-Wall','-Werror','-I'+str(src),'-x','c','-','-o',str(exe)],input=test,text=True,check=True)
    subprocess.run([exe],check=True)
print('PASS symmetric ramps, 1180 columns at 6 steps/column, service profile unchanged')
