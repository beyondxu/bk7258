#ifndef PRINTER_V26_H
#define PRINTER_V26_H
#include "printer_v24.h"
#include "printer_leadin.h"
/* 4 blank scans after load, 10 between pairs. Every pair starts RIGHT.
 * All returns use the same unmodified bar to equalize the prior firing. */
static int v26_pair(unsigned band){
 if(band<4 || band>=42 || (band-4)%12>1)return -1;
 return (int)((band-4)/12);
}
static int v26_lead(unsigned band){return band==16 || band==28;}
static int v26_band(unsigned band,unsigned reverse,uint8_t *out,uint32_t dots[3]){
 if(band>=42||reverse!=band%2)return -4;
 int rc=v24_band(v26_pair(band)<0?0U:8U,reverse,out,dots);
 if(rc || !v26_lead(band))return rc;
 return printer_add_leadin(reverse,out,dots);
}
#endif
