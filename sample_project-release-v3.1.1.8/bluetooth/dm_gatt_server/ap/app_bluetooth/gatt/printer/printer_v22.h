#ifndef PRINTER_V22_H
#define PRINTER_V22_H
#include "printer_v21.h"
/* Keep V21 data including the orientation check at 0/11. Three equal
 * six-band samples with white separators. Directions 1 right, 0 left. */
static int v22_direction(unsigned band){
 if(band>=29 && band<=34)return 1;
 if(band>=36 && band<=41)return 0;
 return -1;
}
static int v22_band(unsigned band,unsigned reverse,uint8_t *out,uint32_t dots[3]){
 if(band==28 || band==35)return v21_band(1,reverse,out,dots);
 int wanted=v22_direction(band);
 if(wanted>=0 && wanted==(int)reverse)return -4;
 return v21_band(band,reverse,out,dots);
}
#endif
