#ifndef PRINTER_V23_H
#define PRINTER_V23_H
#include "printer_mapper.h"
#include <string.h>
/* Two panels on the same 24-row feed grid. Seven leading scans allow
 * every spread pixel to select any of the eight blocks, even at the top.
 * Keep the same logical source mask in all matching bars. */
static int v23_band(unsigned band,unsigned reverse,uint8_t *out,uint32_t dots[3]){
 if(band>=42 || reverse>1 || !out || !dots)return -4;
 memset(out,0,118000);memset(dots,0,3*sizeof(*dots));
 if(band<10)return 0;
 printer_map_config_t cfg={3000U,reverse?1:-1,0,0};
 for(unsigned block=0;block<8;block++){
  unsigned target=band+block;
  if(target<17 || (target>25 && target<33) || target>41)continue;
  unsigned bottom=target>=33;
  for(unsigned row=0;row<24;row++){
   const unsigned y=(target-(bottom?33:17))*24+row;
   printer_map_route_t r[3];
   for(unsigned ch=0;ch<3;ch++){
    if(printer_map_route(ch,block*24+row,&cfg,&r[ch]) || r[ch].slot>=100 ||
       r[ch].delay_columns>61 || !r[ch].mask || r[ch].mask>32)return -4;
   }
   for(unsigned i=0;i<156;i++){
    /* 8-block permutation: target - selected is unique modulo 8.
     * Each scan requests at most one block per local (i,row),
     * and seven rows of bands separate the two panels. */
    uint32_t hash=i*0x9E3779B1U ^ row*0x85EBCA77U;
    hash^=hash>>16;hash*=0x7FEB352DU;hash^=hash>>15;
    unsigned selected=(hash+2U*target)&7U;
    for(unsigned lane=0;lane<4;lane++){
     unsigned spread=(lane&1U)^bottom;
     if(block!=(spread?selected:0U))continue;
     unsigned x=80+lane*260+i;
     for(unsigned ch=0;ch<(lane<2?1U:3U);ch++){
      if((i+y+ch)%3==0)continue;
      unsigned dx=(reverse?1118-x:x)+r[ch].delay_columns;
      uint8_t *b=&out[100*dx+r[ch].slot];
      if(*b&r[ch].mask)return -4;
      *b|=r[ch].mask;++dots[ch];
     }
    }
   }
  }
 }
 return 0;
}
#endif
