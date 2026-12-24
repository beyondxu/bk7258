"""Decode both sweeps using the physical nozzle routes, including all X and Y edges."""
import ctypes as C
import random
from test_full_page import Renderer,Config,blob
from map_audit import Route,YIELD
from page_preview import Page

r=Renderer()
u=C.c_uint32
ptr=C.POINTER(C.c_uint8)
fn=r.lib.printer_page_render_split_band
fn.argtypes=[C.POINTER(Page),u,u,u,ptr,u,ptr,u,C.POINTER(u),YIELD]
rng=random.Random(84)
raw={(c,x,y) for c in range(3) for x in range(1180) for y in (0,249,250,1475)}
raw.update((c,x,y) for c in range(3) for x in (0,1179) for y in range(1476))
raw.update((c,x,y) for c in range(3) for x in range(110,420) for y in range(340,460))
raw.update((rng.randrange(3),rng.randrange(1180),rng.randrange(1476)) for _ in range(90000))
expected={(c,x*1119//1180,y*992//1476) for c,x,y in raw}
rc,page=r.prepare(blob(raw),Config(3000,-1,0,0))
assert rc==0 and (page.width,page.height)==(1119,992)
grid={round(x*1637/1118):x for x in range(1119) if x!=559}
grid[819]=559
assert len(grid)==1119
buf=(C.c_uint8*118000)()
work=(C.c_uint8*(1119*72))()
dots=(u*3)()
try:
    for first in (0,1):
        remaining=expected.copy()
        audit=(C.c_int16*(992*3+300))()
        assert r.lib.page_rows_begin(audit,C.byref(page),YIELD(0))==0
        gaps=((C.c_uint8*124)*519)()
        extra=r.lib.gap11_plan(C.byref(page),audit,gaps,YIELD(0))
        added=set()
        for q in range(1638):
            if q in grid: continue
            x=grid[q-1]
            assert grid[q+1]==x+1
            for y in range(992):
                if gaps[q-1-x][y//8] & (128>>(y%8)):
                    assert all((c,i,y) in expected for c in range(3) for i in (x,x+1))
                    added.update((c,q,y) for c in range(3))
        assert len(added)==3*extra and extra>0
        assert sum(1 for c,q,y in added if c==0 and y==0)==173
        for scan in range(84):
            rev=first^(scan%2)
            origin=scan//2*24
            assert fn(C.byref(page),origin,24,rev,buf,len(buf),work,len(work),dots,YIELD(0))==0
            assert r.lib.gap11_apply(C.byref(page),gaps,origin,rev,buf,dots)==0
            if scan==0:
                broken=type(audit).from_buffer_copy(audit)
                k=next(i for i,b in enumerate(buf) if b)
                saved=buf[k]
                buf[k]=saved & (saved-1)
                assert r.lib.page_rows_count(broken,origin,buf)==0
                buf[k]=saved
                assert r.lib.page_rows_count(audit,origin,buf)==0
                assert sum(broken)-sum(audit)==1
                buf[k]|=128
                assert r.lib.page_rows_count(broken,origin,buf)!=0
                buf[k]=saved
            else:
                assert r.lib.page_rows_count(audit,origin,buf)==0
            if scan%2:
                assert not any(audit[:min(origin+24,992)*3])
            cfg=Config(4388,1 if rev else -1,0,0)
            payload=bytes(buf)
            found=[0]*3
            for c in range(3):
                for row in range(192):
                    rt=Route()
                    assert r.lib.printer_map_route(c,row,C.byref(cfg),C.byref(rt))==0
                    data=payload[rt.slot::100].translate(bytes(1 if b&rt.mask else 0 for b in range(256)))
                    col=data.find(b'\1')
                    while col>=0:
                        q=2*(col-rt.delay_columns-160)
                        h=1637-q if rev else q
                        if h in grid:
                            remaining.remove((c,grid[h],origin+row))
                        else:
                            added.remove((c,h,origin+row))
                        found[c]+=1
                        col=data.find(b'\1',col+1)
            assert found==list(dots) and sum(found)==sum(b.bit_count() for b in payload)
        assert not remaining and not added
        print("extra_each",extra)
        print('PASS start_reverse',first,'84 scans, exact once:',len(expected))
finally:
    r.close(page)
