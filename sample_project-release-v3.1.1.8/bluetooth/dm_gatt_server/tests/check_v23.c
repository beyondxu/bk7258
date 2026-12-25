#include <assert.h>
#include <stdio.h>
#include "printer_v23.h"
static uint8_t out[118000],seen[2][4][216][156][3];
int main(void){
 uint32_t dots[3],total[3]={0},peak=0,peak_row=0;
 for(unsigned b=0;b<42;b++){
  unsigned rev=b%2;
  assert(!v23_band(b,rev,out,dots));
  printer_map_config_t cfg={3000,rev?1:-1,0,0};
  unsigned counted=0;
  for(unsigned x=0;x<1180;x++){
   unsigned bits=0;
   for(unsigned s=0;s<100;s++)bits+=__builtin_popcount(out[100*x+s]);
   if(bits>peak)peak=bits;
   counted+=bits;
  }
  if(counted>peak_row)peak_row=counted;
  for(unsigned ch=0;ch<3;ch++){
   unsigned count=0;
   for(unsigned n=0;n<192;n++){
    printer_map_route_t r;assert(!printer_map_route(ch,n,&cfg,&r));
    for(unsigned dx=0;dx<1180;dx++)if(out[100*dx+r.slot]&r.mask){
     unsigned x=dx-r.delay_columns;assert(x<1119);if(rev)x=1118-x;
     unsigned lane=(x-80)/260,i=(x-80)%260;
     unsigned y=b*24+n,bot=y>=33*24;
     y-=(bot?33:17)*24;
     assert(lane<4&&i<156&&y<216);
     if((lane%2)==bot)assert(n<24);
     assert(!seen[bot][lane][y][i][ch]++);
     ++count;
    }
   }
   assert(count==dots[ch]);total[ch]+=count;counted-=count;
  }
  assert(!counted);
 }
 for(unsigned p=0;p<2;p++)for(unsigned l=0;l<4;l++)for(unsigned y=0;y<216;y++)
 for(unsigned i=0;i<156;i++)for(unsigned c=0;c<3;c++)
  assert(seen[p][l][y][i][c]==((!c||l>=2)&&(i+y+c)%3!=0));
 assert(peak<=72);
 printf("PASS exact-once CMY=%u,%u,%u peak=%u per_scan=%u\n",total[0],total[1],total[2],peak,peak_row);
}
