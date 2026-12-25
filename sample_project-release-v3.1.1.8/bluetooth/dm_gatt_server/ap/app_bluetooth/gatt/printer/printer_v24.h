#ifndef PRINTER_V24_H
#define PRINTER_V24_H
#include "printer_mapper.h"
#include <string.h>
/* Sample each V23 block twice, once in each direction. One blank
 * advance before switching blocks leaves a gap even with zero Y offset.
 * Repeat block 0 at the end to detect changes during the test. */
static int v24_group(unsigned band){
 if(band==40 || band==41)return 0;
 if(band<8 || band>=32 || (band-8)%3==2)return -1;
 return (int)((band-8)/3);
}
static int v24_band(unsigned band,unsigned reverse,uint8_t *out,uint32_t dots[3]){
 if(band>=42 || reverse>1 || !out || !dots)return -4;
 memset(out,0,118000);memset(dots,0,3*sizeof(*dots));
 int group=v24_group(band);
 if(group<0)return 0;
 printer_map_config_t cfg={3000U,reverse?1:-1,0,0};
 for(unsigned ch=0;ch<3;ch++)for(unsigned row=0;row<24;row++){
  printer_map_route_t r;
  unsigned n=24U*(unsigned)group+row;
  if(printer_map_route(ch,n,&cfg,&r)||r.nozzle_row!=n||
     r.slot>=100 || r.delay_columns>61 || !r.mask || r.mask>32)return -4;
  for(unsigned i=0;i<234;i++){
   if((i+row+ch)%3==0)continue;
   unsigned x=80+ch*360+i;
   unsigned dx=(reverse?1118-x:x)+r.delay_columns;
   uint8_t *b=&out[100*dx+r.slot];
   if(*b&r.mask)return -4;
   *b|=r.mask; ++dots[ch];
  }
 }
 return 0;
}
#endif
