#ifndef PRINTER_V25_H
#define PRINTER_V25_H
#include "printer_v24.h"
/* Nine pairs at fixed spacing. A/B both start twice in each direction
 * in the first eight pairs. End on the original A for a drift check. */
static int v25_pair(unsigned band){
 if(band<12 || band>37 || (band-12)%3==2)return -1;
 return (int)((band-12)/3);
}
static int v25_lead(unsigned band){
 int pair=v25_pair(band);
 return pair==1||pair==2||pair==5||pair==6;
}
static int v25_band(unsigned band,unsigned reverse,uint8_t *out,uint32_t dots[3]){
 if(band>=42)return -4;
 /* V24 band 8 always uses rows 0..23; band 0 is blank. */
 int rc=v24_band(v25_pair(band)<0?0U:8U,reverse,out,dots);
 if(rc || !v25_lead(band))return rc;
 printer_map_config_t cfg={3000U,reverse?1:-1,0,0};
 for(unsigned ch=0;ch<3;ch++)for(unsigned row=0;row<24;row++){
  printer_map_route_t r;
  if(printer_map_route(ch,row,&cfg,&r)||r.nozzle_row!=row||
     r.slot>=100||r.delay_columns>61||!r.mask||r.mask>32)return -4;
  unsigned start=80+360*ch;
  /* Leading test patch on paper, separated from the unmodified main bar. */
  for(unsigned i=0;i<72;i++){
   if((i+row+ch)%3==0)continue;
   unsigned x=(reverse?start+234+6:start-6-72)+i;
   if(x>=1119)return -4;
   unsigned dx=(reverse?1118-x:x)+r.delay_columns;
   uint8_t *b=&out[100*dx+r.slot];
   if(*b&r.mask)return -4;
   *b|=r.mask;++dots[ch];
  }
 }
 return 0;
}
#endif
