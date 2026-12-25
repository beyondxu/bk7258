#ifndef PRINTER_V21_H
#define PRINTER_V21_H
#include "printer_mapper.h"
#include <string.h>
/* Logical X before the normal domain compensation. No change to pulse energy.
 * Two isolated direction samples, then a 24-row seam pattern. */
static int v21_band(unsigned band,unsigned reverse,uint8_t *out,uint32_t dots[3]){
 if(band>=42 || reverse>1 || !out || !dots)return -4;
 memset(out,0,118000);memset(dots,0,3*sizeof(*dots));
 unsigned isolated=band==0 || band==11;
 if(!isolated && band<22)return 0;
 printer_map_config_t cfg={3000U,reverse?1:-1,0,0};
 for(unsigned ch=0;ch<3;ch++)for(unsigned n=0;n<(isolated?200U:24U);n++){
  printer_map_route_t r;
  cfg.first_nozzle=n<192?0:8;
  if(printer_map_route(ch,n-cfg.first_nozzle,&cfg,&r)||r.nozzle_row!=n||
     r.slot>=100 || r.delay_columns>61 || !r.mask || r.mask>32)return -4;
  for(unsigned block=0;block<(isolated?1U:2U);block++){
   unsigned start=isolated?40+360*ch+40*(n%8):block?818:60+250*ch;
   unsigned width=isolated?26:block?230:200;
   for(unsigned i=0;i<width;i++){
    /* Stagger 2/3 coverage so an entire row never fires in lockstep. */
    if(!isolated && (i+n+ch)%3==0)continue;
    unsigned x=start+i;
    unsigned dx=(reverse?1118-x:x)+r.delay_columns;
    if(dx>=1180)return -4;
    uint8_t *b=&out[100*dx+r.slot];
    if(*b&r.mask)return -4;
    *b|=r.mask; ++dots[ch];
   }
  }
  /* Alternating cyan markers span exactly one 24-row advance. */
  if(!isolated && !ch)for(unsigned i=0;i<16;i++){
   unsigned x=8+22*(band%2)+i;
   unsigned dx=(reverse?1118-x:x)+r.delay_columns;
   out[100*dx+r.slot]|=r.mask; ++dots[ch];
  }
 }
 return 0;
}
#endif
