#ifndef PRINTER_V27_H
#define PRINTER_V27_H
#include "printer_mapper.h"
/* Diagnostic only. First use or three skipped bands, per color and nozzle.
 * Reserve a clear six-column guard across all colors on the same row. */
typedef struct { uint8_t last[3][24]; uint32_t added[3], skipped; } v27_plan;
static int v27_apply(v27_plan *p,unsigned band,unsigned rev,uint8_t *out,uint32_t dots[3]){
 if(!p||!out||!dots||band>=42||rev>1)return -4;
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
   unsigned prev=p->last[c][n];
   p->last[c][n]=band+1;
   if(prev && band+1<prev+4)continue;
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
