"""Compile the actual protocol with storage/notification stubs; no SDK needed."""
from pathlib import Path
import os
import subprocess
import tempfile
source = Path(__file__).resolve().parents[1] / 'ap/app_bluetooth/gatt/printer/printer_protocol.c'
harness = r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define os_printf printf
static uint8_t storage[4096], rsp[128];
static uint32_t stored;
static uint32_t clock_ms;
static uint32_t rtos_get_time(void) {return clock_ms;}
static int starts, fail_append, maintenance_starts, fail_maintenance;
static uint8_t maintenance_mode;
int printer_ntf_data(uint8_t *p, uint16_t n) {memcpy(rsp,p,n); return 0;}
void hw_printer_create_task(void) {}
bool hw_printer_prepare_buffer(uint32_t n) {stored=0; return n<=sizeof(storage);}
bool hw_printer_append_data(const uint8_t *p,uint32_t n) {
 if(fail_append || n>sizeof(storage)-stored) return false;
 memcpy(storage+stored,p,n);stored+=n;return true;
}
void hw_printer_clear_buffer(void) {stored=0;}
void hw_printer_start_job_async(void) {++starts;}
bool hw_printer_start_maintenance_async(uint8_t mode){if(fail_maintenance)return false;maintenance_mode=mode;++maintenance_starts;return true;}
#include "SOURCE"
static unsigned frame(uint8_t *p, uint8_t sub, const uint8_t *params,unsigned n) {
 uint8_t h[]={0x1d,0,(uint8_t)(5+n),0,6,sub,1,(uint8_t)n,0};
 memcpy(p,h,9);if(n)memcpy(p+9,params,n);memset(p+9+n,0,4);p[13+n]=0x1e;return n+14;
}
static unsigned start(uint8_t *p, const uint8_t *bin,unsigned n,uint32_t crc) {
 uint8_t params[]={1,2,0,0x22,0x11,2,4,0,(uint8_t)n,(uint8_t)(n>>8),0,0,
                   3,4,0,(uint8_t)crc,(uint8_t)(crc>>8),(uint8_t)(crc>>16),(uint8_t)(crc>>24)};
 return frame(p,3,params,sizeof(params));
}
int main(void) {
 uint8_t f[128],finish[32],id[]={0x22,0x11};
 uint8_t bin[]={0x1d,0,5,0,6,8,1,0,0,0,0,0,0,0x1e,0x1b,0x25,0x36,0x80};
 uint32_t crc=printer_crc32(bin,sizeof(bin));
 assert(printer_crc32((const uint8_t*)"123456789",9)==0xCBF43926);
 assert(!printer_protocol_try_idle_shutdown()); /* Startup is still in progress. */
 printer_protocol_init();
 unsigned n=start(f,bin,sizeof(bin),crc);
 printer_process_data(f,20);assert(s_job.state==JOB_STATE_IDLE);
 printer_process_data(f+20,n-20);assert(s_job.state==JOB_STATE_RECEIVING_BIN && rsp[9]==0);
 for(unsigned i=0;i<sizeof(bin);i++)printer_process_data(bin+i,1);
 assert(stored==sizeof(bin) && !memcmp(storage,bin,stored));
 unsigned m=frame(finish,4,id,2);printer_process_data(finish,m);
 assert(starts==1 && s_job.state==JOB_STATE_PRINTING && rsp[17]==2);
 printer_protocol_set_pickup_wait(true);
 assert(rsp[4]==6&&rsp[5]==0x0B&&rsp[6]==1&&rsp[7]==3&&rsp[9]==0x22&&rsp[10]==0x11&&rsp[11]==1);
 assert(s_job.state==JOB_STATE_PRINTING&&s_status.work);
 printer_protocol_reset();assert(stored==sizeof(bin)); /* disconnect must not free worker memory */
 n=frame(f,1,id,0);printer_process_data(f,n); /* reconnect can recover the pending notice */
 assert(rsp[5]==0x0B&&rsp[11]==1);
 n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);
 assert(starts==1&&rsp[9]==1&&s_job.state==JOB_STATE_PRINTING);
 printer_protocol_set_pickup_wait(false);
 assert(rsp[5]==0x0B&&rsp[11]==0);
 uint32_t saved=stored;hw_printer_clear_buffer();printer_protocol_audit_complete(saved,crc);
 assert(s_job.state==JOB_STATE_IDLE && rsp[17]==0);
 /* CRC mismatch cannot start the worker. */
 n=start(f,bin,sizeof(bin),crc^1);printer_process_data(f,n);
 printer_process_data(bin,sizeof(bin));printer_process_data(finish,m);
 assert(starts==1 && rsp[17]==1 && stored==0);
 /* Start+BIN+finish in one BLE callback works with declared lengths. */
 uint8_t batch[256];n=start(batch,bin,sizeof(bin),crc);
 memcpy(batch+n,bin,sizeof(bin));memcpy(batch+n+sizeof(bin),finish,m);
 printer_process_data(batch,n+sizeof(bin)+m);assert(starts==2);
 saved=stored;hw_printer_clear_buffer();printer_protocol_audit_complete(saved,crc);
 /* A mismatched finish ID cannot be reported as success. */
 n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);
 printer_process_data(bin,sizeof(bin));
 uint8_t wrong_id[]={0x23,0x11};unsigned bad_finish=frame(finish,4,wrong_id,2);
 printer_process_data(finish,bad_finish);assert(starts==2 && rsp[17]==1);
 m=frame(finish,4,id,2);
 /* Truncated TLV is rejected without allocating a job. */
 uint8_t bad[]={1,4,0,1};n=frame(f,3,bad,sizeof(bad));printer_process_data(f,n);
 assert(rsp[9]==1 && s_job.state==JOB_STATE_IDLE);
 /* Failed storage writes do not advance receive count or launch a worker. */
 n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);fail_append=1;
 printer_process_data(bin,sizeof(bin));assert(starts==2 && s_job.state==JOB_STATE_IDLE);
 /* Execution failures retain failed finish without claiming corrupt input. */
 fail_append=0;
 const int results[]={-7,-8,-9,-10,-12,-2,-11,-4,-1,0};
 for(unsigned mode=0;mode<2;mode++)for(unsigned i=0;i<sizeof(results)/sizeof(results[0]);i++){
  n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);
  printer_process_data(bin,sizeof(bin));printer_process_data(finish,m);
  assert(s_job.state==JOB_STATE_PRINTING);
  saved=stored;hw_printer_clear_buffer();
  int rc=results[i];
  if(mode)printer_protocol_bounded_complete(saved,crc,rc);
  else printer_protocol_page_complete(saved,crc,rc);
  assert(s_job.state==JOB_STATE_IDLE&&!s_status.work);
  assert(rsp[17]==(rc?1:0));
  assert(s_status.fault==((rc==-11||rc==-4||rc==-1)?8:0));
 }
 for(unsigned mode=0;mode<2;mode++){
  n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);
  printer_process_data(bin,sizeof(bin));printer_process_data(finish,m);
  saved=stored;hw_printer_clear_buffer();
  if(mode)printer_protocol_bounded_complete(saved,crc^1,-7);
  else printer_protocol_page_complete(saved,crc^1,-7);
  assert(rsp[17]==1&&s_status.fault==8&&s_job.state==JOB_STATE_IDLE);
 }
 const int audit_codes[]={0,-2,-3,-4,-11};
 for(unsigned i=0;i<sizeof(audit_codes)/sizeof(audit_codes[0]);i++){
  n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);
  printer_process_data(bin,sizeof(bin));printer_process_data(finish,m);
  saved=stored;hw_printer_clear_buffer();int rc=audit_codes[i];
  printer_protocol_payload_complete(saved,crc,rc);
  assert(s_job.state==JOB_STATE_IDLE&&!s_status.work&&rsp[17]==(rc?1:0));
  assert(s_status.fault==((rc&&rc!=-2)?8:0));
 }
 n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);
 printer_process_data(bin,sizeof(bin));printer_process_data(finish,m);
 saved=stored;hw_printer_clear_buffer();printer_protocol_payload_complete(saved,crc^1,0);
 assert(s_status.fault==8&&rsp[17]==1&&s_job.state==JOB_STATE_IDLE);

 /* Maintenance reserves the worker; default now cleans the confirmed waste pad. */
 s_status.fault=0;uint8_t clean[]={1},check[]={0},waste[]={2},badmode[]={3},extra[]={0,0};
 n=frame(f,8,NULL,0);printer_process_data(f,5);assert(!maintenance_starts);printer_process_data(f+5,n-5);
 assert(maintenance_starts==1&&maintenance_mode==2&&s_job.state==JOB_STATE_MAINTAINING&&s_status.work);
 n=frame(f,8,check,1);printer_process_data(f,n);assert(rsp[9]==2&&maintenance_starts==1);
 printer_protocol_reset();assert(s_job.state==JOB_STATE_MAINTAINING&&s_status.work);
 n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);assert(rsp[9]==1&&s_job.state==JOB_STATE_MAINTAINING);
 m=frame(finish,4,id,2);printer_process_data(finish,m);assert(s_job.state==JOB_STATE_MAINTAINING&&s_status.work);
 printer_protocol_maintenance_complete(0,0);assert(s_job.state==JOB_STATE_MAINTAINING);
 printer_protocol_maintenance_complete(2,0);assert(s_job.state==JOB_STATE_IDLE&&!s_status.work&&!s_status.fault);
 /* Waste cleaning accepts absent paper and must not load/feed it. */
 s_status.paper=1;n=frame(f,8,waste,1);printer_process_data(f,n);
 assert(maintenance_starts==2&&maintenance_mode==2&&s_job.state==JOB_STATE_MAINTAINING);
 printer_protocol_maintenance_complete(2,0);s_status.paper=0;
 n=frame(f,8,badmode,1);printer_process_data(f,n);assert(rsp[9]==3);
 n=frame(f,8,extra,2);printer_process_data(f,n);assert(rsp[9]==3);
 s_status.paper=1;n=frame(f,8,check,1);printer_process_data(f,n);assert(rsp[9]==5&&!s_status.work);s_status.paper=0;
 fail_maintenance=1;printer_process_data(f,n);assert(rsp[9]==4&&s_job.state==JOB_STATE_IDLE&&!s_status.work);fail_maintenance=0;
 printer_process_data(f,n);assert(maintenance_starts==3&&maintenance_mode==0);
 printer_protocol_maintenance_complete(0,-10);assert(!s_status.fault&&s_job.state==JOB_STATE_IDLE&&!s_status.work);
 s_status.fault=0;printer_process_data(f,n);assert(maintenance_starts==4);printer_protocol_maintenance_complete(0,-2);assert(!s_status.fault);
 n=frame(f,8,clean,1);printer_process_data(f,n);assert(maintenance_mode==1&&s_job.state==JOB_STATE_MAINTAINING);
 printer_protocol_maintenance_complete(1,0);
 /* A valid clean frame cannot steal a completed BIN awaiting its finish. */
 n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);printer_process_data(bin,sizeof(bin));
 unsigned old_maintenance=maintenance_starts;n=frame(f,8,clean,1);printer_process_data(f,n);
 assert(rsp[9]==2&&maintenance_starts==old_maintenance&&stored==sizeof(bin)&&s_job.state==JOB_STATE_RECEIVING_BIN);
 m=frame(finish,4,id,2);printer_process_data(finish,m);assert(s_job.state==JOB_STATE_PRINTING);
 saved=stored;hw_printer_clear_buffer();printer_protocol_page_complete(saved,crc,0);

 /* Exercise the actual power reservation across the 32-bit clock wrap. */
 clock_ms=UINT32_MAX-9999U;
 n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);
 assert(s_job.state==JOB_STATE_RECEIVING_BIN);
 clock_ms+=151000U;
 assert(!printer_protocol_try_idle_shutdown()); /* Slow/partial download. */
 printer_process_data(bin,sizeof(bin));printer_process_data(finish,m);
 clock_ms+=153000U;
 assert(s_job.state==JOB_STATE_PRINTING&&!printer_protocol_try_idle_shutdown());
 printer_protocol_set_pickup_wait(true);
 clock_ms+=152000U;
 assert(!printer_protocol_try_idle_shutdown());
 printer_protocol_set_pickup_wait(false);
 saved=stored;hw_printer_clear_buffer();
 clock_ms=UINT32_MAX-9999U;
 printer_protocol_page_complete(saved,crc,0);
 clock_ms+=149999U;
 assert(!printer_protocol_try_idle_shutdown());
 n=frame(f,8,waste,1);printer_process_data(f,n);
 assert(s_job.state==JOB_STATE_MAINTAINING);
 clock_ms+=151000U;
 assert(!printer_protocol_try_idle_shutdown());
 printer_protocol_maintenance_complete(2,0);
 clock_ms+=149999U;
 assert(!printer_protocol_try_idle_shutdown());
 uint8_t quality[]={2};
 n=frame(f,7,quality,1);printer_process_data(f,n);
 ++clock_ms;assert(!printer_protocol_try_idle_shutdown()); /* App setting renewed idle time. */
 clock_ms+=149998U;
 printer_protocol_note_activity(); /* Short power-key release. */
 ++clock_ms;assert(!printer_protocol_try_idle_shutdown());
 clock_ms+=149998U;
 n=frame(f,1,NULL,0);printer_process_data(f,n); /* Status polling is not user activity. */
 printer_protocol_reset(); /* Disconnect while idle does not extend the deadline. */
 ++clock_ms;
 assert(printer_protocol_try_idle_shutdown());
 n=start(f,bin,sizeof(bin),crc);printer_process_data(f,n);
 assert(s_job.state==JOB_STATE_IDLE&&!stored&&!printer_protocol_try_idle_shutdown());
 puts("PASS 150s idle power-off, user activity renewal, clock wrap and busy phases");
 puts("PASS: maintenance async acceptance, worker ownership, busy/stale-finish/disconnect handling, errors, paper and waste-station guards");
 puts("PASS: execution errors preserve failed finish; real data faults retain bit3");
 puts("PASS: fragmented/coalesced frames, binary frame signatures, CRC, TLV bounds, storage failure, worker ownership");
}
'''.replace('SOURCE',str(source))
with tempfile.TemporaryDirectory() as tmp:
 root=Path(tmp)
 for name in ('components/log.h','os/mem.h','os/str.h','os/os.h'):
  p=root/name;p.parent.mkdir(exist_ok=True);p.write_text('/* host stub */\n')
 (root/'test.c').write_text(harness)
 subprocess.run(['cc','-std=c99','-DPRINTER_APP_PAYLOAD_AUDIT=0','-fsanitize=address,undefined','-g','-I',tmp,str(root/'test.c'),'-o',str(root/'test')],check=True)
 subprocess.run([str(root/'test')],check=True,env={**os.environ,"ASAN_OPTIONS":"detect_leaks=0"})
 # Disabled waste builds refuse both default/explicit requests, without silently
 # falling back to paper ink; the original legacy parser also refuses safely.
 disabled=harness[:harness.index('int main(void)')]+r'''
int main(void){
 uint8_t f[128],waste[]={2},check[]={0},paper[]={1};
 printer_protocol_init();unsigned n=frame(f,8,NULL,0);printer_process_data(f,n);
 assert(rsp[9]==4&&!maintenance_starts&&s_job.state==JOB_STATE_IDLE);
 n=frame(f,8,waste,1);printer_process_data(f,n);assert(rsp[9]==4&&!maintenance_starts);
#if PRINTER_MAINTENANCE
 n=frame(f,8,check,1);printer_process_data(f,n);assert(maintenance_mode==0&&maintenance_starts==1);
 printer_protocol_maintenance_complete(0,0);
 n=frame(f,8,paper,1);printer_process_data(f,n);assert(maintenance_mode==1&&maintenance_starts==2);
 printer_protocol_maintenance_complete(1,0);
#endif
 puts("PASS disabled waste/legacy build: explicit refusal, no default paper fallback");
}
'''
 (root/'disabled.c').write_text(disabled)
 for flags in [[],['-DPRINTER_DATA_AUDIT=0','-DPRINTER_MAINTENANCE=0','-DPRINTER_BOUNDED_PRINT=0','-DPRINTER_BOUNDED_LINE=0','-DPRINTER_MAP_AUDIT=0']]:
  subprocess.run(['cc','-std=c99','-DPRINTER_WASTE_MAINTENANCE=0','-DPRINTER_PRESPRAY=0',*flags,'-fsanitize=address,undefined','-I',tmp,str(root/'disabled.c'),'-o',str(root/'disabled')],check=True)
  subprocess.run([str(root/'disabled')],check=True,env={**os.environ,"ASAN_OPTIONS":"detect_leaks=0"})
