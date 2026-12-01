"""Actual BK cached protocol and timer motion with independent mock HC column clock."""
from pathlib import Path
import subprocess,tempfile,os
D=Path(__file__).resolve().parents[1]/'ap/app_bluetooth/gatt/printer'
H=Path(os.environ.get('HC32_SOURCE',str(Path(__file__).resolve().parents[4].parent/'hc32f460/projects/ev_hc32f460_lqfp100_v2/examples/spi/spi_dma/source')))
assert (D/'printer_line_protocol.h').read_bytes()==(H/'printer_line_protocol.h').read_bytes(), 'BK/HC32 protocol headers differ'
finish_source=(D/'printer_bidirectional_print.h').read_text()
finish=finish_source[finish_source.index('static int printer_bidirectional_finish(void)'):finish_source.rindex('#endif')]
transport=(D/'tph_driver.c').read_bytes().decode('latin1');transport=transport[transport.index('/* LBUFv1:'):]
h=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "printer_line_cache.h"
#include "printer_service_geometry.h"
#include "printer_canvas_geometry.h"
typedef int bk_err_t;typedef int timer_id_t;typedef void(*timer_isr_t)(timer_id_t);
#define BK_OK 0
#define BK_FAIL -1
#define TIMER_ID4 4
#define TPH_MOT_DIR 50
#define TPH_MOT_STEP 19
#define PIN_BK_SYNC_OUT 1
#define PIN_BK_READY_IN 0
#define SPI_ID_1 1
#define TPH_LOGI printf
#define TPH_LOGE printf
#define os_printf printf
static printer_line_cache_t cache;
static uint64_t now_us,next_bk,next_hc,step_rise_us;
static unsigned prior_step_period,have_step_rise,slow_wipe_edges,page_short_edges,image_cruise_edges,fast_edges;
static unsigned short_trip_pulses[2];
static unsigned full_travel_edges[2];
static unsigned timer_enabled,timer_period,timer_reserved,boost,step,dir,sync_high=1,mode,hc_fires,irq_stall;
static int32_t pos,max_pos;
static unsigned oc3_level=1,oc3_events,oc3_left_edges,oc3_right_pulses;
static void (*oc3_handler)(void);
static int motor_oc3_ready(void){return mode!=20;}
static int motor_oc3_active(void){return !oc3_level;}
static void motor_oc3_set_handler(void(*handler)(void)){oc3_handler=handler;}

static timer_isr_t callback;
static uint32_t s_blank_spi_columns,s_blank_spi_steps[2];
static bool s_bidi_at_wiper=false;
static int32_t s_bidi_left_offset;
static bool s_bidi_right=false,s_bidi_known=true,s_bidi_power=false;
typedef struct {uint32_t token,period_us,crc;}tph_line_ticket_t;
static void advance(unsigned us);
static uint64_t bk_aon_rtc_get_us(void){return now_us/32U*32U;}
static void delay_us(unsigned n){assert(n==PRINTER_CANVAS_STEP_HIGH_US||n==50);now_us+=n;}
static uint64_t last_step_fall;
static bool last_step_was_wipe;
static bool test_wipe_profile(void);
static bool test_page_endpoint(void);
static unsigned short_page_turns[2];
static void check_turn_hold(void){
 if(!last_step_fall)return;
 if(last_step_was_wipe){
  if(oc3_level)assert(now_us-last_step_fall<1000000U);
 }else if(test_page_endpoint()&&now_us-last_step_fall<300000U){
  assert(now_us-last_step_fall>=200000U);
  ++short_page_turns[dir];
 }else{
  assert(now_us-last_step_fall>=1000000U);
 }
}
static void up(unsigned p){
 if(p==50){assert(!timer_enabled&&!step);if(!dir)check_turn_hold();dir=1;have_step_rise=0;return;}
 assert(p==19&&boost&&!step);
 if(test_wipe_profile())++short_trip_pulses[dir];
 if(have_step_rise&&prior_step_period==82U&&timer_period==82U){assert(now_us-step_rise_us==82U);++fast_edges;}
 if(have_step_rise&&prior_step_period==68U&&timer_period==68U){assert(now_us-step_rise_us==68U);++full_travel_edges[dir];}
 if(have_step_rise&&prior_step_period==164U&&timer_period==164U){assert(now_us-step_rise_us==164U);++slow_wipe_edges;}
 if(have_step_rise&&prior_step_period==77U&&timer_period==77U){
  assert(test_wipe_profile()&&now_us-step_rise_us==77U);
  ++page_short_edges;
 }
 if(have_step_rise&&prior_step_period==53U&&timer_period==53U){assert(now_us-step_rise_us==53U);++image_cruise_edges;}
 prior_step_period=timer_period;have_step_rise=1;step_rise_us=now_us;step=1;pos+=dir?1:-1;
 if(pos>max_pos)max_pos=pos;
 assert(pos>=(int32_t)PRINTER_OC3_REFERENCE_STEPS-(int32_t)PRINTER_OC3_PREP_RETURN_STEPS-23&&pos<=(int32_t)PRINTER_OC3_PREP_SEARCH_STEPS);
 if(dir){
  ++oc3_right_pulses;
  unsigned trip=mode==15?3001U:mode==22?10301U:mode==16?10001U:mode==17?61U:101U;
  if(((mode==13||mode==15||mode==16||mode==17||mode==18||mode==21||mode==22||mode==31)&&!oc3_events&&oc3_right_pulses==trip)||((mode==6||mode==11||mode==23||mode==29||mode==30)&&oc3_level&&pos==(int32_t)PRINTER_OC3_REFERENCE_STEPS)){
   /* An optical edge fixes RIGHT even if the previous counted origin was wrong. */
   ++oc3_events;oc3_level=0;pos=PRINTER_OC3_REFERENCE_STEPS;
   if(mode!=21){assert(oc3_handler);oc3_handler();} /* mode21 tests level fallback */
  }
 }else if(!oc3_level){
  if(++oc3_left_edges>=8&&mode!=18&&mode!=24)oc3_level=1;
 }
}
static void down(unsigned p){if(p==50){assert(!timer_enabled&&!step);if(dir)check_turn_hold();dir=0;have_step_rise=0;return;}assert(p==19&&step);assert(now_us-step_rise_us==27U);step=0;last_step_fall=now_us;last_step_was_wipe=test_wipe_profile();}
#define GPIO_UP(p) up(p)
#define GPIO_DOWN(p) down(p)
static void bk_gpio_set_output_low(unsigned pin){
 assert(pin==1);sync_high=0;
 if(cache.state==PL_ARMED){
  cache.state=PL_RUNNING;cache.fired=0;hc_fires=0;
  assert(timer_enabled);assert(pos==(dir?(int32_t)PRINTER_CANVAS_LEAD_STEPS:((int32_t)PRINTER_SERVICE_SPAN_STEPS)-(int32_t)PRINTER_CANVAS_LEAD_STEPS));
  assert(cache.period_us==PRINTER_CANVAS_COLUMN_US);
  ++cache.fired;++hc_fires;next_hc=now_us+cache.period_us;
 }
}
static void bk_gpio_set_output_high(unsigned pin){assert(pin==1);sync_high=1;if(cache.state==PL_RUNNING)pl_fail(&cache,PL_CANCELED);}
static unsigned bk_gpio_get_input(unsigned pin){assert(pin==0);return !sync_high&&(cache.state==PL_RUNNING||cache.state==PL_DONE)?0U:1U;}
static bk_err_t wait_hc32_level(unsigned level){assert(!timer_enabled);return bk_gpio_get_input(0)==level?0:0;}
static bk_err_t bk_spi_read_bytes(unsigned id,void*p,unsigned n){
 assert(id==1&&n==100&&!timer_enabled);pl_status(&cache,p);
 uint8_t *status=p;
 if(mode==1)status[2]^=1;
 if(mode==32){status[10]&=~PL_CAP_NORMAL_435US;pl_put32(status+96,pl_crc(status,96));}
 return 0;
}
static bk_err_t tph_mcu_set_head_power(uint8_t on){assert(!on&&!timer_enabled);cache.state=PL_IDLE;cache.error=PL_OK;return 0;}
static bk_err_t tph_fire_raw_column_bytes(const uint8_t*p){
 assert(!timer_enabled);
 if(mode==29&&cache.state==PL_LOADING&&cache.received==PL_COLUMNS-1U)advance(220000U);
 if(mode==2&&cache.state==PL_LOADING&&cache.received==500){uint8_t bad[100];memcpy(bad,p,100);bad[8]^=1;pl_receive(&cache,bad);}else pl_receive(&cache,p);
 return 0;
}
TRANSPORT
static int bk_timer_driver_init(void){return 0;}
static uint32_t bk_timer_get_enable_status(void){return mode==3?(1U<<4):timer_enabled?(1U<<4):0;}
static uint32_t bk_timer_get_period(timer_id_t id){assert(id==4);return timer_reserved;}
static int bk_timer_stop(timer_id_t id){assert(id==4);timer_enabled=0;return 0;}
static int bk_timer_cancel(timer_id_t id){assert(id==4&&!timer_enabled);timer_reserved=0;return 0;}
static int bk_timer_start_us(timer_id_t id,unsigned period,timer_isr_t cb){assert(id==4&&!timer_enabled);assert(period==400U);timer_period=period;timer_reserved=period;callback=cb;timer_enabled=1;next_bk=now_us+period;return 0;}
static int bk_timer_set_period_us(timer_id_t id,unsigned period){assert(id==4&&timer_enabled);assert(period>=53U&&period<=400U);timer_period=period;timer_reserved=period;return 0;}
static void rtos_delay_milliseconds(unsigned n){assert(n==1);advance(mode==5?7000U:1000U);}
static int printer_bidi_power_up(void){boost=1;s_bidi_power=true;return 0;}
static void printer_bidirectional_abort(void);
static int motor_page_load_keep_power_guarded(uint32_t,uint8_t,uint32_t*,int(*)(void));
#include "printer_buffered_motion.h"
static bool test_wipe_profile(void){return s_buf_short_step_us!=0;}
static bool test_page_endpoint(void){return s_buf_endpoint_page_scan;}
static void printer_bidirectional_abort(void){printer_buffered_stop();boost=0;s_bidi_power=false;s_bidi_known=false;}
#ifndef TEST_LOAD_STEPS
#define TEST_LOAD_STEPS 702U
#endif
#define PRINTER_STARTUP_LOAD_STEPS TEST_LOAD_STEPS
#define PRINTER_PAGE_FEED_DIRECTION 0
#define PRINTER_STARTUP_LOAD_ROUNDS 3U
#define PRINTER_BUFFERED_LINE 1
#define PRINTER_STARTUP_WIPE_STEPS 3740U
static unsigned load_calls,total_paper;
static int motor_page_load_keep_power_guarded(uint32_t steps,uint8_t direction,uint32_t*sent,int(*keep_running)(void)){
 assert(pos==(dir?s_bidi_left_offset:(int32_t)PRINTER_OC3_REFERENCE_STEPS)&&s_bidi_right==!dir&&boost&&timer_enabled&&sync_high&&!hc_fires);
 assert(!s_buf_short_step_us);
 assert(cache.state==PL_IDLE&&steps==702&&!direction&&keep_running);
 int32_t start_pos=pos;++load_calls;*sent=0;
 for(unsigned i=0;i<steps;i++){
  if(!keep_running())return -1;
  if(mode==9&&i==100)return -1;
  advance(1200U);++*sent;++total_paper;
  assert(sync_high&&!hc_fires&&cache.state==PL_IDLE);
 }
 assert(pos!=start_pos); /* carriage progressed while paper was feeding, not afterwards */
 return 0;
}
static void carriage_verified_power_down(void){assert(!timer_enabled);boost=0;}
REAL_FINISH
#define printer_execute_bidirectional_line printer_execute_buffered_line
#include "printer_startup_prepare.h"
static void advance(unsigned us){
 uint64_t target=now_us+us;
 while(timer_enabled || cache.state==PL_RUNNING){
  uint64_t b=timer_enabled?next_bk:UINT64_MAX,h=cache.state==PL_RUNNING?next_hc:UINT64_MAX;
  uint64_t next=b<h?b:h;if(next>target)break;
  now_us=next;
  if(h<=b){
   if(mode!=4){
    int32_t delta=(cache.fired*PRINTER_CANVAS_COLUMN_US+PRINTER_CANVAS_STEP_US-1U)/PRINTER_CANVAS_STEP_US;
    assert(pos==(dir?(int32_t)PRINTER_CANVAS_LEAD_STEPS+delta:((int32_t)PRINTER_SERVICE_SPAN_STEPS)-(int32_t)PRINTER_CANVAS_LEAD_STEPS-delta));
    /* Every column occurs after acceleration and before deceleration. */
    assert(pos>(int32_t)PRINTER_CANVAS_RAMP_STEPS&&pos<((int32_t)PRINTER_SERVICE_SPAN_STEPS)-(int32_t)PRINTER_CANVAS_RAMP_STEPS);
   }
   ++cache.fired;++hc_fires;
   if(cache.fired==1180)cache.state=PL_DONE;else next_hc+=cache.period_us;
  }else{
   uint64_t epoch=next_bk;
   if(!irq_stall&&((mode==4&&s_buf_steps==3000)||((mode==8||mode==10||mode==12)&&s_buf_steps==60))){irq_stall=1;next_bk+=(mode==8||mode==10||mode==12)?10000U:1000U;continue;}
   callback(4);if(timer_enabled)next_bk=epoch+timer_period;
  }
 }
 if(now_us<target)now_us=target;
}
int main(int argc,char**argv){
 assert(argc==2);mode=atoi(argv[1]);if(mode>=6){pos=-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS;s_bidi_left_offset=pos;s_bidi_at_wiper=true;}
 uint8_t*row=malloc(PL_ROW_BYTES);for(unsigned i=0;i<PL_ROW_BYTES;i++)row[i]=(i*7+i/100)&63U;
 if(mode==32){
  tph_line_ticket_t ticket={0};
  assert(tph_line_prepare(row,435U,&ticket)==BK_FAIL);
  assert(cache.state==PL_IDLE&&!cache.received&&!hc_fires&&!timer_enabled);
  free(row);return 0;
 }
 if(mode==28){
  assert(printer_buffered_boot_round_trip()==PRINTER_OC3_NOT_FOUND&&!s_bidi_known);
  assert(pos==(int32_t)PRINTER_OC3_BOOT_SEARCH_STEPS-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&!timer_enabled&&!load_calls&&!hc_fires);
  free(row);puts("PASS missing OC3: search bounded and no unreferenced full return");return 0;
 }
 if(mode==31){
  assert(printer_buffered_wipe(3740U,2U)==PRINTER_OC3_RETURNED);
  assert(!s_buf_short_step_us&&s_bidi_known&&s_bidi_at_wiper&&!s_bidi_right);
  assert(pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&fast_edges>10000U&&!hc_fires);
  printer_buffered_stop();free(row);puts("PASS wipe optical recovery restores fast positioning profile");return 0;
 }
 if(mode==29){
  assert(PRINTER_CANVAS_STEP_US==53U&&PRINTER_CANVAS_COLUMN_US==435U);
  assert(PL_START_PERIOD_US==400U&&PL_RAMP_STEPS==64U&&PRINTER_CANVAS_RAMP_STEPS==64U);
  assert(PRINTER_CANVAS_STEP_HIGH_US==27U&&PRINTER_CANVAS_STEP_US-PRINTER_CANVAS_STEP_HIGH_US==26U);
  /* Whole-microsecond column rounding stays within0.1% of the old pitch. */
  int32_t pitch_error=(int32_t)(PRINTER_CANVAS_COLUMN_US*120U)-(int32_t)(PRINTER_CANVAS_STEP_US*985U);
  assert(pitch_error>-(int32_t)PRINTER_CANVAS_STEP_US&&pitch_error<(int32_t)PRINTER_CANVAS_STEP_US);
  assert(PRINTER_CANVAS_COLUMN_US==PL_NORMAL_FAST_PERIOD_US);
  assert(PRINTER_SERVICE_SPAN_STEPS==10473U);
  assert(PRINTER_MAINTENANCE_SPAN_STEPS==11221U);
  assert(PRINTER_MAINTENANCE_SPAN_STEPS-PRINTER_SERVICE_SPAN_STEPS==748U);
  assert(PRINTER_OC3_BOOT_RETURN_STEPS==PRINTER_OC3_PREP_RETURN_STEPS);
  assert(PRINTER_OC3_FINAL_RETURN_STEPS==11221U&&PRINTER_OC3_BOOT_RETURN_STEPS==11315U);
  assert(!printer_buffered_boot_round_trip());
  assert(full_travel_edges[0]>10000U&&full_travel_edges[1]>10000U);
  assert(s_buf_steps==11315U&&pos==-468&&s_bidi_at_wiper);
  assert(!printer_startup_prepare(1U)&&pos==0&&total_paper==4212);
  assert(!printer_execute_buffered_line(row,1)&&pos==10473);
  assert(!printer_execute_buffered_line(row,0)&&pos==0);
  assert(!printer_execute_buffered_line(NULL,1)&&pos==10473);
  assert(short_page_turns[0]==1U&&short_page_turns[1]==1U);
  assert(image_cruise_edges>20000U);
  assert(!printer_bidirectional_finish()&&pos==-374);
  free(row);puts("PASS unified service11221, print10473, each endpoint inset374, feed unchanged");return 0;
 }
 if(mode>=13){
  if(mode==14){pos=PRINTER_OC3_REFERENCE_STEPS;oc3_level=0;}
  if(mode==13||mode==14||mode==18||mode==21){
   int result=printer_buffered_boot_round_trip();
   assert(result==(mode==18?PRINTER_OC3_STUCK:0));
   assert(pos==-468&&!load_calls&&!hc_fires);
   assert(!timer_enabled&&sync_high);
   if(mode==14)assert(!oc3_right_pulses);
   if(mode==18)assert(!s_bidi_known&&!oc3_level);else assert(s_bidi_known&&s_bidi_at_wiper&&oc3_level);
  }else if(mode==15){
   pos=0;s_bidi_at_wiper=false;
   assert(printer_execute_buffered_line(row,1U)==PRINTER_OC3_RETURNED);
   assert(hc_fires>0&&hc_fires<1180&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&s_bidi_at_wiper&&s_bidi_known);
   assert(oc3_right_pulses==3001&&!timer_enabled&&sync_high&&oc3_level);
  }else if(mode==16){
   assert(!printer_buffered_load_while_moving(702U,0U));
   assert(s_bidi_right&&!s_bidi_at_wiper&&total_paper==702&&oc3_level==0);
   assert(!printer_buffered_load_while_moving(702U,0U));
   assert(!s_bidi_right&&s_bidi_at_wiper&&total_paper==1404&&oc3_level);
   assert(pos==-468&&!hc_fires);
  }else if(mode==17){
   assert(!printer_buffered_load_while_moving(702U,0U));
   assert(total_paper==702&&!hc_fires&&s_bidi_known&&s_bidi_right&&!oc3_level);
   assert(!printer_buffered_load_while_moving(702U,0U));
   assert(total_paper==1404&&s_bidi_at_wiper&&oc3_level&&pos==-468);
  }else if(mode==19){
   pos=PRINTER_SERVICE_SPAN_STEPS;s_bidi_at_wiper=false;s_bidi_right=true;oc3_level=0;
   assert(!printer_buffered_park_at_wiper()&&oc3_level&&!hc_fires);
   assert(pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&!oc3_events);
  }else if(mode==20){
   pos=0;s_bidi_at_wiper=false;
   assert(printer_execute_buffered_line(row,1U)==-14&&!timer_enabled&&!hc_fires&&pos==0);
  }
  if(mode==24){
   pos=PRINTER_SERVICE_SPAN_STEPS;s_bidi_at_wiper=false;s_bidi_right=true;oc3_level=0;
   assert(printer_execute_buffered_line(row,0U)==PRINTER_OC3_STUCK&&!s_bidi_known);
   assert(pos==0&&!timer_enabled);
  }
  if(mode==22){
   pos=0;s_bidi_at_wiper=false;
   assert(!printer_execute_buffered_line(row,1U)&&s_bidi_right&&hc_fires==1180);
   assert(!printer_execute_buffered_line(row,0U)&&!s_bidi_right&&hc_fires==1180);
   assert(pos==0&&oc3_level);
   assert(!printer_bidirectional_finish()&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS);
  }
  if(mode==23){
   assert(!printer_startup_prepare(1U)&&load_calls==6&&total_paper==4212&&oc3_events==3&&pos==0);
   for(unsigned pair=0;pair<2;pair++){
    assert(!printer_execute_buffered_line(row,1U)&&s_bidi_right&&hc_fires==1180);
    assert(!printer_execute_buffered_line(row,0U)&&!s_bidi_right&&hc_fires==1180);
    assert(pos==0&&oc3_level);
   }
   assert(oc3_events==3&&total_paper==4212);
   assert(!printer_bidirectional_finish()&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS);
  }
  printer_buffered_stop();free(row);puts("PASS OC3: edge/poll/initial-LOW stop, fixed LEFT return, no retrigger on LEFT, partial-print abort, late/early feed handling, stuck/input-init failure");return 0;
 }
 if(mode==7||mode==8){
  assert(printer_buffered_wipe(0U,2U)==-7&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS);
  assert(printer_buffered_wipe(PRINTER_MAINTENANCE_SPAN_STEPS,2U)==-7&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS);
  assert(printer_buffered_wipe(3740U,3U)==-7&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS);
  int wipe=printer_buffered_wipe(3740U,2U);
  assert(!s_buf_short_step_us);
  if(mode==7){
   assert(!wipe&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&s_bidi_known&&!s_bidi_right&&max_pos==3740-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS);
   assert(slow_wipe_edges>14000U);
   assert(s_blank_spi_steps[0]==7480&&s_blank_spi_steps[1]==7480);
  }
  else assert(wipe==-14&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS+60&&!s_bidi_known);
  assert(!hc_fires&&!timer_enabled&&sync_high);printer_buffered_stop();free(row);
  puts("PASS short timer wipe: zero fires, exact excursions, no blind return on IRQ fault");return 0;
 }
 if(mode==9||mode==10){
  int result=printer_buffered_load_while_moving(702U,0U);
  assert(result==(mode==9?-10:-14)&&!s_bidi_known&&!timer_enabled&&!hc_fires&&sync_high);
  if(mode==9)assert(pos>-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&pos<(int32_t)PRINTER_SERVICE_SPAN_STEPS);
  else assert(pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS+60);
  free(row);puts("PASS concurrent loading fault: both motors stop, no image fires and no blind return");return 0;
 }
 if(mode==11){
  assert(!printer_buffered_boot_round_trip());
  assert(pos==-468&&s_bidi_at_wiper&&!s_bidi_right&&s_bidi_known&&!load_calls&&!hc_fires);
  assert(s_buf_steps==PRINTER_OC3_BOOT_RETURN_STEPS);printer_buffered_stop();free(row);return 0;
 }
 if(mode==12){
  pos=PRINTER_SERVICE_SPAN_STEPS;s_bidi_at_wiper=false;s_bidi_right=true;
  assert(printer_buffered_park_at_wiper()==-14&&!s_bidi_known&&pos==(int32_t)PRINTER_SERVICE_SPAN_STEPS-60);
  assert(!timer_enabled&&!hc_fires);free(row);return 0;
 }
 if(mode==6){
  assert(!printer_startup_prepare(1U));
  assert(short_trip_pulses[0]==3740U&&short_trip_pulses[1]==3740U);
  assert(!full_travel_edges[0]&&!full_travel_edges[1]);
  assert(page_short_edges>7000U&&!slow_wipe_edges&&!image_cruise_edges);
  assert(s_bidi_known&&!hc_fires&&!timer_enabled&&sync_high);
#if PRINTER_STARTUP_LOAD_STEPS > 0
  assert(load_calls==6&&total_paper==4212&&pos==0&&!s_bidi_right&&!s_bidi_at_wiper);
  assert(!printer_execute_buffered_line(row,1));
  assert(pos==(int32_t)PRINTER_SERVICE_SPAN_STEPS);
  assert(!printer_execute_buffered_line(NULL,0)&&pos==0);
#else
  assert(!load_calls&&pos==0&&!s_bidi_right&&!s_bidi_at_wiper);
  assert(!printer_execute_buffered_line(row,1));
  assert(pos==(int32_t)PRINTER_SERVICE_SPAN_STEPS);
  assert(!printer_execute_buffered_line(NULL,0)&&pos==0);
#endif
  assert(hc_fires==1180&&cache.state==PL_DONE);
  assert(!printer_bidirectional_finish()&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&s_bidi_at_wiper&&!boost);
  printer_buffered_stop();free(row);puts("PASS startup: two 20mm wipes, six concurrent 1.8mm feeds, total 10.8mm, final LEFT, no fires until loading completes, image row starts from actual endpoint");return 0;
 }
 int rc=printer_execute_buffered_line(row,1);
 if(!mode||mode==5){
  assert(!rc&&pos==((int32_t)PRINTER_SERVICE_SPAN_STEPS)&&s_bidi_right&&hc_fires==1180&&s_blank_spi_columns==1180&&cache.state==PL_DONE);
  assert(!memcmp(cache.data,row,PL_ROW_BYTES));
  assert(!printer_execute_buffered_line(row,0));assert(pos==0&&!s_bidi_right&&hc_fires==1180);
  const unsigned blank_edges=full_travel_edges[1];
  assert(!printer_execute_buffered_line(NULL,1));assert(pos==((int32_t)PRINTER_SERVICE_SPAN_STEPS)&&s_blank_spi_columns==0);
  assert(full_travel_edges[1]-blank_edges>10000U);
  assert(!printer_execute_buffered_line(NULL,0));assert(pos==0);
  assert(!printer_buffered_park_at_wiper()&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&s_buf_steps==PRINTER_MAINTENANCE_EXTRA_STEPS);
  assert(!printer_buffered_leave_wiper()&&pos==0);
  assert(!printer_execute_buffered_line(NULL,1)&&pos==(int32_t)PRINTER_SERVICE_SPAN_STEPS);
  const unsigned return_edges=full_travel_edges[0];
  assert(!printer_bidirectional_finish()&&pos==-(int32_t)PRINTER_MAINTENANCE_EXTRA_STEPS&&s_buf_steps==PRINTER_SERVICE_SPAN_STEPS+PRINTER_MAINTENANCE_EXTRA_STEPS&&!boost);
  assert(full_travel_edges[0]-return_edges>10000U);
  assert(!printer_buffered_leave_wiper()&&pos==0);printer_buffered_stop();
 }else if(mode==4){assert(rc==-14&&!s_bidi_known&&s_buf_steps==3000&&!timer_enabled&&pos==3000);}
 else {assert(rc==(mode==3?-14:-13));assert(pos==0&&!s_blank_spi_steps[0]&&!s_blank_spi_steps[1]&&!timer_enabled&&!hc_fires);}
 free(row);puts("PASS real BK cache transport and timer engine: both directions, fixed HC column clock, worker stall, blank moves, bad peer/CRC/busy timer and late IRQ stop");
}
'''.replace('TRANSPORT',transport).replace('REAL_FINISH',finish)
with tempfile.TemporaryDirectory() as t:
 p=Path(t);(p/'test.c').write_text(h);(p/'driver').mkdir();(p/'driver/timer.h').write_text('/* timer API provided by deterministic test platform */\n')
 subprocess.run(['cc','-std=c99','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(p),'-I'+str(D),'-I'+str(H),str(p/'test.c'),'-o',str(p/'test')],check=True)
 for mode in list(range(25))+[28,29,31,32]:subprocess.run([str(p/'test'),str(mode)],check=True,env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0'})

 # Also exercise the explicitly disabled loading configuration.
 subprocess.run(['cc','-std=c99','-O1','-Wall','-Wextra','-Werror','-DTEST_LOAD_STEPS=0','-fsanitize=address,undefined','-I'+str(p),'-I'+str(D),'-I'+str(H),str(p/'test.c'),'-o',str(p/'test-zero')],check=True)
 subprocess.run([str(p/'test-zero'),'6'],check=True,env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0'})
