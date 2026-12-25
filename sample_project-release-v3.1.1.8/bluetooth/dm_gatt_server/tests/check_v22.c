#include "printer_v22.h"
#include <assert.h>
#include <stdio.h>
static uint8_t out[118000],control[118000];
int main(void){
 unsigned dir=1,returns=0,active=0;
 uint32_t dots[3],expected[3];
 for(unsigned i=0;i<42;i++){
  int wanted=v22_direction(i);
  if(wanted>=0 && dir!=(unsigned)wanted){
   assert(v22_band(i,!dir,out,dots)<0);
   returns++;dir=!dir;
  }
  assert(!v22_band(i,!dir,out,dots));
  if(i>=22 && i!=28 && i!=35){
   assert(dir==(i<28?!(i%2):i<35));
   assert(!v21_band(22+i%2,!dir,control,expected));
   assert(!memcmp(out,control,sizeof out));
   assert(dots[0]==7264 && dots[1]==6880 && dots[2]==6880);
   active++;
  }else if(i!=0 && i!=11)assert(!dots[0]&&!dots[1]&&!dots[2]);
  dir=!dir;
 }
 assert(active==18 && returns==12 && dir==1);
 puts("PASS V22: 6 alternating + 6 right + 6 left, 12 dry returns, finish LEFT");
}
