"""Run V14 page job against mocked motion, comparing all three pairs."""
from pathlib import Path
import tempfile,subprocess
from test_full_page import blob
d=Path(__file__).resolve().parents[1]/'ap/app_bluetooth/gatt/printer'
h=Path(__file__).with_name('test_bidirectional_page.py').read_text().split("h=r'''")[1].split('static uint32_t s_blank_spi_columns')[0]
h+=r"""
#define PRINTER_V14_SWEEP 1
#define printer_map_psram_alloc malloc
#define printer_map_psram_free free
static void printer_map_yield_cpu(void){}
static bool printer_link_is_ready(void){return true;}
static bool s_bidi_right;
static unsigned feeds,scans;
static unsigned char sample[2][118000];
static int tph_mcu_set_head_power(int on){assert(!on);return 0;}
static int printer_execute_buffered_scan(const uint8_t *data,unsigned dir,unsigned step,bool page){
 assert(data && page && dir==!(scans%2) && step==144+12*(scans/2));
 assert(feeds==scans+scans/2);
 if(scans<2)memcpy(sample[dir],data,118000);
 else assert(!memcmp(sample[dir],data,118000));
 ++scans;s_bidi_right=dir;return 0;
}
static int printer_bidirectional_feed(unsigned n,unsigned dir,uint32_t *sent){
 assert(n==((feeds+1)*3170/8-feeds*3170/8) && n<=500);
 ++feeds;*sent=n;return 0;
}
static int printer_bidirectional_finish(void){assert(!s_bidi_right);return 0;}
static void printer_bidirectional_abort(void){abort();}
#include "printer_page_job.h"
int main(int argc,char**argv){
 FILE *f=fopen(argv[1],"rb");uint8_t *b=malloc(1000000);
 unsigned n=fread(b,1,1000000,f);fclose(f);
 assert(!printer_run_full_page(b,n));free(b);
 assert(scans==6 && feeds==7);
}
"""
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp)
 (p/'t.c').write_text(h)
 (p/'image').write_bytes(blob([(c,x,y) for c in range(3) for x in range(170,950,4) for y in range(430,464)]))
 subprocess.run(['cc','-std=c99','-I'+str(d),str(p/'t.c'),str(d/'printer_page.c'),str(d/'printer_mapper.c'),'-o',str(p/'test')],check=True)
 subprocess.run([p/'test',p/'image'],check=True)
