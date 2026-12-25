#include <assert.h>
#include <stdio.h>
#include "printer_v21.h"
static uint8_t out[118000];
int main(void){
 uint32_t dots[3];
 assert(v21_band(42,0,out,dots)<0);
 for(unsigned b=0;b<42;b++){
  assert(!v21_band(b,b%2,out,dots));
  unsigned isolated=b==0||b==11, total=0;
  for(unsigned ch=0;ch<3;ch++){
   unsigned sum=0;
   for(unsigned n=0;n<200;n++){
    printer_map_config_t cfg={3000,b%2?1:-1,n<192?0:8,0};
    printer_map_route_t r;
    assert(!printer_map_route(ch,n-cfg.first_nozzle,&cfg,&r));
    unsigned count=0;
    for(unsigned x=0;x<1180;x++)if(out[100*x+r.slot]&r.mask){
     assert(x>=r.delay_columns && x-r.delay_columns<1119);
     unsigned xx=b%2?1118-(x-r.delay_columns):x-r.delay_columns;
     if(isolated)assert(xx-(40+360*ch+40*(n%8))<26);
     count++;
    }
    if(isolated)assert(count==26);
    else if(b<22 || n>=24)assert(!count);
    else assert(count>=285 && count<=304);
    sum+=count;
   }
   assert(sum==dots[ch]);total+=sum;
  }
  for(unsigned i=0;i<sizeof out;i++)total-=__builtin_popcount(out[i]);
  assert(!total);
 }
 puts("PASS V21 42 sweeps, 2x600 nozzle tracks, 20 blank and 20 seam sweeps");
}
