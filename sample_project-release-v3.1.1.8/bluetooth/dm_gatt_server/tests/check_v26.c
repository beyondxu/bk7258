#include "printer_v26.h"
#include <assert.h>
#include <stdio.h>
static uint8_t out[118000],base[118000];
int main(void){
 uint32_t dots[3],ref[3],peak=0,ink=0;
 assert(v26_band(42,0,out,dots)<0);
 for(unsigned b=0;b<42;b++){
  unsigned rev=b%2;
  int pair=-1;
  for(int k=0;k<4;k++)if(b==4U+12*k||b==5U+12*k)pair=k;
  assert(v26_pair(b)==pair);
  assert(v26_band(b,!rev,out,dots)<0);
  int lead=!rev&&pair>=0&&"ABBA"[pair]=='B';
  assert(v26_lead(b)==lead);
  assert(!v26_band(b,rev,out,dots));
  if(pair>=0)ink++;
  assert(!v24_band(pair<0?0:8,rev,base,ref));
  unsigned total=0;
  for(unsigned x=0;x<1180;x++){
   unsigned bits=0;
   for(unsigned s=0;s<100;s++){
    unsigned ix=x*100+s;
    assert((base[ix]&out[ix])==base[ix]);
    bits+=__builtin_popcount(out[ix]);
   }
   if(bits>peak)peak=bits;
   total+=bits;
  }
  printer_map_config_t cfg={3000,rev?1:-1,0,0};
  for(unsigned ch=0;ch<3;ch++){
   assert(dots[ch]==(pair<0?0:lead?4896:3744));
   for(unsigned n=0;n<24;n++){
    printer_map_route_t r;assert(!printer_map_route(ch,n,&cfg,&r));
    unsigned main_count=0,extra=0;
    for(unsigned dx=0;dx<1180;dx++)if(out[100*dx+r.slot]&r.mask){
     unsigned x=dx-r.delay_columns;assert(x<1119);if(rev)x=1118-x;
     int i=(int)x-80-(int)ch*360;
     if(i>=0&&i<234)main_count++;
     else{assert(lead&&(rev?(i>=240&&i<312):(i>=-78&&i< -6)));extra++;}
     total--;
    }
    assert(main_count==(pair<0?0:156)&&extra==(lead?48:0));
   }
  }
  assert(!total);
 }
 assert(ink==8&&peak==16);
 printf("PASS V26: 8 ink, peak=%u, both directions, unchanged main bars\n",peak);
}
