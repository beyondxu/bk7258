"""Actual U5 feed pulse generator: no U4 enable or masked interrupts."""
from pathlib import Path
import subprocess,tempfile
src=Path(__file__).resolve().parents[1]/'ap/app_bluetooth/gatt/printer/motor_sdk_driver.c'
s=src.read_text();func=s[s.index('static bk_err_t motor_page_feed_impl'):s.index('/* Head-OFF service-travel diagnostic.')]
func+=s[s.index('static bk_err_t motor_paper_move_keep_power('):s.index('bk_err_t motor_carriage_service_leg(')]
assert 'rtos_disable_int' not in func and '__disable_irq' not in func
h=r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include "printer_service_geometry.h"
typedef int bk_err_t;
#define BK_OK 0
#define BK_FAIL -1
#define PAPER_MOT_STEP 18
#define PAPER_MOT_DIR 55
#define PAPER_MOT_MS1 46
#define PAPER_MOT_MS2 47
#define PAPER_MOT_MS3 17
#define PAPER_MOT_SLEEP 54
#define PAPER_MOT_RES 53
#define PAPER_MOT_EN 44
static unsigned pulses,high,boost,dir,boost_calls,inits;
static uint64_t clock_us;
static unsigned u4_off_calls,guard_calls;
static int allow_17_steps(void){return guard_calls++<17U;}
static int bk_motor_gpio_config_init(void){boost=0;++inits;return 0;}
static void bk_motor_boost_power(unsigned on){boost=on;++boost_calls;}
static void up(unsigned pin){assert(pin==18||pin==55||pin==46||pin==47||pin==17||pin==54||pin==53);if(pin==18){assert(!high&&boost);high=1;++pulses;}if(pin==55)dir=1;}
static void down(unsigned pin){assert(pin==18||pin==55||pin==44);if(pin==18){assert(high);high=0;}if(pin==55)dir=0;}
#define SET_GPIO_HIGH(p) up(p)
#define SET_GPIO_LOW(p) down(p)
#define SET_GPIO_LEVEL(p,v) do{if(v)up(p);else down(p);}while(0)
static void bk_delay_us(unsigned us){clock_us+=us;if(high)assert(us==4);else assert(us>=50&&us<=3000);}
static void rtos_delay_milliseconds(unsigned ms){assert(!high);clock_us+=(uint64_t)ms*1000;}
static void bk_motor_set_state(unsigned motor,unsigned state){assert(motor<=1&&state==0);if(motor)++u4_off_calls;}
FUNC
int main(void){uint32_t sent;assert(!motor_page_feed(3170,0,&sent));assert(sent==3170&&pulses==3170&&!boost&&!high&&dir==0);assert(motor_page_feed(5001,0,&sent)==-1);boost=1;unsigned calls=boost_calls;assert(!motor_page_feed_keep_power(3170,0,&sent));assert(sent==3170&&pulses==6340&&boost&&boost_calls==calls&&inits==1);assert(motor_page_feed_keep_power(0,0,&sent)==-1);assert(boost_calls==calls);assert(!motor_page_feed(780,0,&sent));assert(sent==780&&pulses==7120&&!boost&&!high);assert(!motor_page_feed(1560,0,&sent));assert(sent==1560&&pulses==8680&&!boost&&!high);
 boost=1;calls=boost_calls;unsigned old_inits=inits,old_u4_off=u4_off_calls;
 for(unsigned count=396;count<=397;count++){
  unsigned before=pulses;uint64_t start=clock_us;
  assert(!motor_page_feed_fast_keep_power(count,0,&sent));
  assert(sent==count&&pulses==before+count&&boost&&!high);
  assert(clock_us-start>200000&&clock_us-start<230000);
 }
 unsigned before=pulses;
 assert(motor_page_feed_fast_keep_power(501,0,&sent)==-1&&!sent);
 assert(motor_page_feed_fast_keep_power(0,0,&sent)==-1&&!sent);
 assert(motor_page_feed_fast_keep_power(396,2,&sent)==-1&&!sent);
 assert(motor_page_feed_fast_keep_power(396,0,NULL)==-1);
 assert(pulses==before&&boost_calls==calls&&inits==old_inits&&boost&&u4_off_calls==old_u4_off);
 uint64_t load_start=clock_us;
 assert(!motor_page_load_keep_power(702,0,&sent));
 assert(sent==702&&pulses==before+702&&boost&&!high&&dir==0);
 assert(clock_us-load_start>1000000U&&clock_us-load_start<2000000U);
 before=pulses;load_start=clock_us;
 assert(!motor_page_load_keep_power(6240,0,&sent));
 assert(sent==6240&&pulses==before+6240&&boost&&!high&&dir==0);
 assert(clock_us-load_start>6800000U&&clock_us-load_start<7300000U);
 before=pulses;
 assert(motor_page_load_keep_power(6241,0,&sent)==-1&&!sent);
 assert(motor_page_load_keep_power(0,0,&sent)==-1&&!sent);
 assert(motor_page_load_keep_power(780,2,&sent)==-1&&!sent);
 assert(motor_page_load_keep_power(780,0,NULL)==-1);
 assert(pulses==before&&boost_calls==calls&&inits==old_inits&&boost&&u4_off_calls==old_u4_off);
 assert(motor_page_load_keep_power_guarded(5001,0,&sent,allow_17_steps)==BK_FAIL&&!sent);
 assert(motor_page_load_keep_power_guarded(3900,0,&sent,allow_17_steps)==BK_FAIL);
 assert(sent==17&&pulses==before+17&&!high&&boost&&u4_off_calls==old_u4_off);
 before=pulses;
 assert(motor_page_feed_fast_keep_power(3170,0,&sent)==BK_FAIL&&!sent&&pulses==before);
 assert(motor_page_load_keep_power_guarded(3170,0,&sent,NULL)==BK_OK);
 assert(sent==3170U&&pulses==before+3170U&&!high&&boost);
 assert(boost_calls==calls&&inits==old_inits&&u4_off_calls==old_u4_off);
}
'''.replace('FUNC',func)
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(h)
 subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-I',str(src.parent),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
