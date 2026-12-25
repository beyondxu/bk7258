#ifndef PRINTER_V29_H
#define PRINTER_V29_H
#include "printer_mapper.h"
#include <string.h>
/* Four equal 8-scan panels. All start RIGHT. Only change U5 between
 * the seven feed moves inside a B panel. Never retain motor current. */
static int v29_panel(unsigned b){
 return b>=2 && b<40 && (b-2)%10<8 ? (int)((b-2)/10) : -1;
}
static int v29_keep(unsigned b){
 int p=v29_panel(b);
 return (p==1||p==2) && (b-2)%10<6;
}
static int v29_band(unsigned b,unsigned rev,uint8_t *out,uint32_t dots[3]){
 if(b>=42||rev!=b%2||!out||!dots)return -4;
 memset(out,0,118000);memset(dots,0,3*sizeof(*dots));
 if(v29_panel(b)<0)return 0;
 printer_map_config_t cfg={3000,rev?1:-1,0,0};
 for(unsigned bank=0;bank<2;bank++)for(unsigned row=0;row<24;row++){
  for(unsigned ch=0;ch<3;ch++){
   printer_map_route_t r;
   unsigned n=24*bank+row;
   if(printer_map_route(ch,n,&cfg,&r)||r.nozzle_row!=n||
      r.slot>=100||r.delay_columns>61||!r.mask||r.mask>32)return -4;
   /* Narrow staggered cyan index, cyan bar, composite bar. */
   for(unsigned part=ch?2:0;part<3;part++){
    unsigned start=30+bank*550+(part==0?24*rev:part==1?96:324);
    unsigned width=part==0?18:part==1?156:180;
    for(unsigned i=0;i<width;i++){
     if(part && (i+row+ch)%3==0)continue;
     unsigned x=start+i;
     unsigned dx=(rev?1118-x:x)+r.delay_columns;
     if(dx>=1180)return -4;
     uint8_t *v=&out[dx*100+r.slot];
     if(*v&r.mask)return -4;
     *v|=r.mask;++dots[ch];
    }
   }
  }
 }
 return 0;
}
#endif
