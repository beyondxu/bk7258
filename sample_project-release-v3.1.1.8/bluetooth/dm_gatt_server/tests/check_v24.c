#include "printer_v24.h"
#include <assert.h>
#include <stdio.h>
static uint8_t out[118000],ref[2][118000];
int main(void){
 uint32_t dots[3],peak=0,scans=0;
 unsigned starts[]={8,11,14,17,20,23,26,29,40};
 assert(v24_band(42,0,out,dots)<0);
 for(unsigned b=0;b<42;b++){
  unsigned rev=b%2;
  int group=-1;
  for(unsigned k=0;k<9;k++)if(b==starts[k]||b==starts[k]+1)group=k%8;
  assert(v24_group(b)==group);
  assert(!v24_band(b,rev,out,dots));
  if(group>=0)scans++;
  if(b==8||b==9)memcpy(ref[rev],out,sizeof out);
  if(b>=40)assert(!memcmp(ref[rev],out,sizeof out));
  printer_map_config_t cfg={3000,rev?1:-1,0,0};
  unsigned total=0;
  for(unsigned x=0;x<1180;x++){
   unsigned bits=0;
   for(unsigned s=0;s<100;s++)bits+=__builtin_popcount(out[100*x+s]);
   if(bits>peak)peak=bits;
   total+=bits;
  }
  for(unsigned ch=0;ch<3;ch++){
   assert(dots[ch]==(group>=0?3744:0));
   for(unsigned n=0;n<192;n++){
    printer_map_route_t r;assert(!printer_map_route(ch,n,&cfg,&r));
    unsigned count=0;
    for(unsigned dx=0;dx<1180;dx++)if(out[100*dx+r.slot]&r.mask){
     unsigned x=dx-r.delay_columns;assert(x<1119);if(rev)x=1118-x;
     unsigned i=x-80-ch*360;
     assert(i<234 && (i+n+ch)%3!=0);count++;total--;
    }
    assert(count==((int)(n/24)==group?156:0));
   }
  }
  assert(!total);
 }
 assert(scans==18 && peak<=24);
 printf("PASS 42 scans, 18 ink, identical first and last pair, peak=%u\n",peak);
}
