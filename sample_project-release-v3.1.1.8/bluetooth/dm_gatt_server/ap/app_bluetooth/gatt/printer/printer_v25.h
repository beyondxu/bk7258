#ifndef PRINTER_V25_H
#define PRINTER_V25_H
#include "printer_v24.h"
#include "printer_leadin.h"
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
 return printer_add_leadin(reverse,out,dots);
}
#endif
