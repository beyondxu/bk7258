"""Compare all 42 bidirectional band payloads against the historical renderer.
Run with the f557bab commit available in the local Git object database.
"""
import ctypes as C
import random
import subprocess
import tempfile
from pathlib import Path
from test_full_page import Renderer, Config, blob
import page_preview

reference = "f557bab4e1384d525a0b9ed3b39a0cf8d1f64e5a"
def render(r, raw):
    rc,p = r.prepare(raw,Config(3000,-1,0,0))
    assert rc==0 and (p.width,p.height,p.max_delay)==(1119,992,61)
    totals=[0,0,0]
    try:
        for i in range(42):
            fn = r.lib.printer_page_render_band_reverse if i%2 else r.lib.printer_page_render_band
            data=(C.c_uint8*118000)()
            scratch=(C.c_uint8*(p.width*72))()
            dots=(C.c_uint32*3)()
            assert fn(C.byref(p),24*i,24,data,len(data),scratch,len(scratch),dots,r.yield_cpu)==0
            totals=[a+b for a,b in zip(totals,dots)]
            yield bytes(data),list(dots)
        assert totals==list(p.output_dots)
    finally:
        r.close(p)

here=page_preview.SRC
root=Path(subprocess.check_output(['git','rev-parse','--show-toplevel'],text=True).strip())
with tempfile.TemporaryDirectory() as directory:
    current=Renderer()
    page_preview.SRC=Path(directory)
    for name in ['printer_mapper.c','printer_mapper.h','printer_page.c','printer_page.h','printer_nozzle_table.h','printer_audit_utils.h']:
        (page_preview.SRC/name).write_bytes(subprocess.check_output(
            ['git','show',reference+':'+str((here/name).relative_to(root))],cwd=root))
    old=Renderer()
    rng=random.Random(1718)
    raw=blob([(rng.randrange(3),rng.randrange(1180),rng.randrange(1476)) for _ in range(45000)]
             +[(c,x,y) for c in range(3) for x in [0,1179] for y in [0,1475]])
    for i,(a,b) in enumerate(zip(render(current,raw),render(old,raw),strict=True)):
        assert a==b,i
    assert i==41
    print('PASS 42 bands, 4956000 payload bytes and all channel counts match f557bab')
