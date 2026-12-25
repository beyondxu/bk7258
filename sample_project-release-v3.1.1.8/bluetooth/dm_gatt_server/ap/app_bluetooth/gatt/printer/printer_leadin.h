#ifndef PRINTER_LEADIN_H
#define PRINTER_LEADIN_H
#include "printer_mapper.h"
/* Append the V25 lead to a valid V24 0..23 main bar. */
static int printer_add_leadin(unsigned reverse,uint8_t *out,uint32_t dots[3]){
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
