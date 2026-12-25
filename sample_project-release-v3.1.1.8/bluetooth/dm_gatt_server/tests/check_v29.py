from pathlib import Path
import subprocess, tempfile
p=Path(__file__).resolve().parents[1]/'ap/app_bluetooth/gatt/printer'
src=(p/'motor_sdk_driver.c').read_text()
c=r'''
#include "printer_v29.h"
#include <assert.h>
#include <stdio.h>
typedef int bk_err_t;
enum {BK_OK=0,BK_FAIL=-1,PRINTER_PAGE_PRELOAD_STEPS=6240};
enum {PAPER_MOT_EN,PAPER_MOT_SLEEP,PAPER_MOT_RES,PAPER_MOT_STEP,PAPER_MOT_DIR,PAPER_MOT_MS1,PAPER_MOT_MS2,PAPER_MOT_MS3};
static int pins[8],pulses;
#define SET_GPIO_HIGH(x) do{pins[x]=1;if(x==PAPER_MOT_STEP){assert(!pins[0]&&pins[1]&&pins[2]);pulses++;}}while(0)
#define SET_GPIO_LOW(x) (pins[x]=0)
#define SET_GPIO_LEVEL(x,v) (pins[x]=(v))
#define bk_delay_us(n) ((void)(n))
#define rtos_delay_milliseconds(n) ((void)(n))
static void bk_motor_set_state(int a,int b){assert(!a&&!b);pins[0]=1;pins[1]=pins[2]=0;}
''' + src[src.index('static bk_err_t motor_paper_move_keep_power'):src.index('bk_err_t motor_carriage_service_leg')] + r'''
static uint8_t out[118000],sample[2][118000];
int main(void){
 unsigned count=0,kept=0,dots[3],max=0;
 for(unsigned b=0;b<42;b++){
  int panel=(b%10>=2)?(int)(b/10):-1;
  assert(panel==v29_panel(b));
  assert(!v29_band(b,b%2,out,dots));
  if(panel>=0){
   count++;
   if(!panel)memcpy(sample[b%2],out,sizeof out);
   else assert(!memcmp(sample[b%2],out,sizeof out));
   assert(dots[0]==11616&&dots[1]==5760&&dots[2]==5760);
  }else assert(!dots[0]&&!dots[1]&&!dots[2]);
  unsigned bits=0;
  for(int x=0;x<1180;x++){
   unsigned n=0;
   for(int s=0;s<100;s++)n+=__builtin_popcount(out[100*x+s]);
   bits+=n;if(n>max)max=n;
  }
  assert(bits==dots[0]+dots[1]+dots[2]);
  if(b==41)break;
  unsigned sent=0,steps=396+(b%4==3);
  int k=v29_keep(b);kept+=k;
  assert(k==((b>=12&&b<=17)||(b>=22&&b<=27)));
  assert(!(k?motor_page_feed_phase:motor_page_feed_fast_keep_power)(steps,0,&sent));
  assert(sent==steps&&pins[0]&&pins[1]==k&&pins[2]==k&&!pins[3]);
 }
 assert(kept==12&&pulses==16246&&count==32&&max<=48);
 printf("PASS 4 identical panels, 41 feeds, %d pulses, %u phase-preserving stops, peak=%u\n",pulses,kept,max);
}
'''
with tempfile.TemporaryDirectory() as t:
 f=Path(t)/'test.c';f.write_text(c)
 subprocess.run(['cc','-O2','-fsanitize=address,undefined','-ffunction-sections','-Wl,--gc-sections','-I'+str(p),str(f),str(p/'printer_mapper.c'),'-o',t+'/run'],check=True)
 subprocess.run([t+'/run'],check=True)
