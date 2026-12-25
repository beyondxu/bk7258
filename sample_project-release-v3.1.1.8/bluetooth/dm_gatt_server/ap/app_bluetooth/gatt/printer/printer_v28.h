#ifndef PRINTER_V28_H
#define PRINTER_V28_H
#include "printer_mapper.h"
/* Pair both directions, then ABBA across four pairs. A is untouched.
 * B uses the same 72-column visible edge test as V27 on every eligible row. */
static int v28_lead(unsigned band){return band%8>=2 && band%8<6;}
typedef struct {uint32_t added[3], skipped;} v28_plan;
static int v28_apply(v28_plan *p,unsigned band,unsigned rev,uint8_t *out,uint32_t dots[3]){
 if(!p||!out||!dots||band>=42||rev>1)return -4;
 if(!v28_lead(band))return 0;
 printer_map_config_t cfg={3000,rev?1:-1,0,0};
 for(unsigned n=0;n<24;n++){
  printer_map_route_t r[3];
  unsigned first[3],clear=1;
  for(unsigned c=0;c<3;c++){
   if(printer_map_route(c,n,&cfg,&r[c])||r[c].slot>=100||r[c].delay_columns>61||!r[c].mask)return -4;
   unsigned x=0;
   while(x<1119 && !(out[(x+r[c].delay_columns)*100+r[c].slot]&r[c].mask))++x;
   first[c]=x;
   if(x<78)clear=0;
  }
  for(unsigned c=0;c<3;c++){
   if(first[c]==1119)continue;
   if(!clear){++p->skipped;continue;}
   for(unsigned x=0;x<72;x++){
    if((x+n+c)%3==0)continue;
    uint8_t *v=&out[(x+r[c].delay_columns)*100+r[c].slot];
    if(*v&r[c].mask)return -4;
    *v|=r[c].mask;
   }
   dots[c]+=48;p->added[c]+=48;
  }
 }
 return 0;
}
#endif
