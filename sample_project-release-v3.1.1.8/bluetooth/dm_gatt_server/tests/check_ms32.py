"""Run the V9 timer and U4 selection code with mock GPIO and V1 step counts."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

src = (Path(__file__).resolve().parents[1]/"ap/app_bluetooth/gatt/printer/printer_buffered_motion.h").read_text()
code = r"""
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#define BK_OK 0
#define PRINTER_CANVAS_RAMP_STEPS 64U
#define PL_RAMP_STEPS 64U
#define PL_START_PERIOD_US 400U
#define PRINTER_CANVAS_STEP_US 120U
enum {TPH_MOT_STEP, TPH_MOT_MS1, TPH_MOT_MS2, TPH_MOT_MS3};
static bool pins[4],s_buf_active,s_buf_ink;
static uint32_t s_buf_target,s_buf_cruise_step_us;
static bool bk_gpio_get_output(int i){return pins[i];}
static int bk_gpio_set_output_high(int i){pins[i]=true;return 0;}
static int bk_gpio_set_output_low(int i){pins[i]=false;return 0;}
static void delay_us(unsigned t){assert(t>=1);}
"""
code += src[src.index("static bool s_image_ms32;"):src.index("static void printer_buffered_stop(void){")]
code += r"""
int main(void){
 assert(!printer_u4_mode(false) && pins[1] && pins[2] && pins[3]);
 s_buf_active=true; assert(printer_u4_mode(true)<0);
 s_buf_active=false; pins[0]=true; assert(printer_u4_mode(true)<0);
 pins[0]=false; assert(!printer_u4_mode(true) && !pins[1] && pins[2] && !pins[3]);
 s_buf_ink=true;
 for(unsigned n=10000;n<=10500;n++){
  unsigned lead=(n-1179*6)/2;
  assert(lead>64 && lead+1179*6<n-64);
  for(unsigned i=0;i<n;i++){
   s_buf_target=n;s_image_ms32=false;s_buf_cruise_step_us=120;
   unsigned v1=printer_buffered_period(i);
   s_buf_target=2*n;s_image_ms32=true;s_buf_cruise_step_us=60;
   unsigned a=printer_buffered_period(2*i),b=printer_buffered_period(2*i+1);
   assert(a+b==v1 && a>=60 && b>=60);
   if(i>=lead && i<=lead+1179*6)assert(a==60 && b==60);
  }
 }
 assert(!printer_u4_mode(false) && pins[1] && pins[2] && pins[3]);
}
"""
with TemporaryDirectory() as tmp:
    exe=Path(tmp)/"test"
    subprocess.run(["cc","-Wall","-Werror","-x","c","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("PASS MS32 GPIO interlocks, 501 stroke lengths, paired ramp and cruise intervals")
