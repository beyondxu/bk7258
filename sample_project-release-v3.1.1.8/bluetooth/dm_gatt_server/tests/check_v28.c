#include "printer_v28.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
static uint8_t out[118000],original[118000];
int main(void){
 for(unsigned rev=0;rev<2;rev++){
  printer_map_config_t cfg={3000,rev?1:-1,0,0};
  v28_plan state={0};
  for(unsigned b=0;b<42;b++){
   memset(out,0,sizeof out);uint32_t d[3]={0};
   for(unsigned n=0;n<24;n++)for(unsigned c=0;c<3;c++){
    printer_map_route_t r;assert(!printer_map_route(c,n,&cfg,&r));
    if((n==23&&c==2))continue;
    unsigned x=b==6?1118:(n==0&&c==1?77:78);
    out[(r.delay_columns+x)*100+r.slot]|=r.mask;d[c]++;
   }
   memcpy(original,out,sizeof out);
   assert(!v28_apply(&state,b,rev,out,d));
   unsigned extra=0;
   for(unsigned j=0;j<sizeof out;j++){
    assert((out[j]&original[j])==original[j]);
    extra+=__builtin_popcount(out[j]^original[j]);
   }
   int lead="AABBBBAA"[b%8]=='B';
   assert(extra==(lead?68*48:0));
   if(!lead)assert(!memcmp(out,original,sizeof out));
   if(extra)for(unsigned n=0;n<24;n++)for(unsigned c=0;c<3;c++){
    printer_map_route_t r;assert(!printer_map_route(c,n,&cfg,&r));
    for(unsigned x=0;x<77;x++){
     unsigned want=n&&!(n==23&&c==2)&&x<72&&(x+n+c)%3;
     assert(!!(out[(r.delay_columns+x)*100+r.slot]&r.mask)==want);
    }
   }
  }
  assert(state.skipped==60);
  assert(state.added[0]==20*23*48&&state.added[1]==20*23*48&&state.added[2]==20*22*48);
  memset(out,0,sizeof out);
  uint32_t empty[3]={0};
  assert(!v28_apply(&state,2,rev,out,empty)&&!(empty[0]|empty[1]|empty[2]));
  assert(v28_apply(&state,42,rev,out,empty)<0);
 }
 puts("PASS V28 both directions, 77/78 edge, original dots, empty rows and 42-scan ABBA schedule");
}
