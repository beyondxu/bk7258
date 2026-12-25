/* Host mocks for the five-speed diagnostic and its stop paths. */
#include <stdbool.h>
#include <assert.h>
#include <stdio.h>
#define PRINTER_OC3_PREP_SEARCH_STEPS 12345U
#define PL_START_PERIOD_US 400U
#define os_printf printf
static bool s_bidi_known=true,s_bidi_at_wiper=true,s_bidi_right,s_buf_active,s_buf_sync,s_buf_ink;
static unsigned s_bidi_full_stroke,s_buf_steps,s_waste_station_ready,legs,fail,aborts;
static int tph_mcu_set_head_power(unsigned power){assert(!power);return 0;}
static int printer_waste_seek(unsigned cap){assert(cap==12345);return fail==1?-17:0;}
static int printer_waste_park_for_preparation(void){s_bidi_at_wiper=true;s_bidi_full_stroke=11254;return 0;}
static void printer_bidirectional_abort(void){++aborts;}
static bool link_ok=true;
static bool printer_link_is_ready(void){return link_ok;}
static int printer_buffered_leave_wiper(void){s_bidi_at_wiper=false;return 0;}
static bool printer_panel_shutting_down(void){return fail==2;}
static unsigned span=10132;
static unsigned printer_buffered_print_span(void){return span;}
static int printer_execute_buffered_scan(const void *data,bool dir,unsigned speed,bool page){
 static const unsigned expected[]={53,60,68,72,73};
 assert(legs<10 && !data && page && dir==!(legs%2) && speed==expected[legs/2]);
 ++legs;s_buf_steps=fail==3?934:10132;return fail==4?-14:0;
}
static int printer_bidirectional_finish(void){s_bidi_at_wiper=true;return 0;}
#include "../ap/app_bluetooth/gatt/printer/printer_dry17.h"
int main(void){
 assert(dry17_run()==-7 && !legs);
 assert(!dry17_reference());
 link_ok=false;assert(dry17_run()==-7);link_ok=true;
 s_bidi_known=false;assert(dry17_run()==-7);s_bidi_known=true;
 s_bidi_at_wiper=false;assert(dry17_run()==-7);s_bidi_at_wiper=true;
 s_bidi_right=true;assert(dry17_run()==-7);s_bidi_right=false;
 s_bidi_full_stroke=0;assert(dry17_run()==-7);s_bidi_full_stroke=11254;
 s_buf_active=true;assert(dry17_run()==-7);s_buf_active=false;
 assert(!legs && !dry17_run() && legs==2);
 assert(!dry17_run()&&legs==4);
 assert(!dry17_run()&&legs==6);
 assert(!dry17_run()&&legs==8);
 assert(!dry17_run()&&legs==10);
 assert(dry17_run()==-7 && legs==10 && !aborts);
 span=11251;
 assert(!dry17_reference()&&dry17_run()==-14&&legs==10);
 span=10132;
 for(fail=1;fail<=4;fail++){
  legs=0;
  if(fail==1)assert(dry17_reference()!=0);
  else assert(!dry17_reference() && dry17_run()!=0);
  assert(dry17_run()==-7 && legs==(fail>2) && aborts==fail);
 }
}
