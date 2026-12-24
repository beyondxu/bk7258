"""Decode actual shadow commands, including both possible carriage starts."""
from test_full_page import Renderer
from page_preview import Page, Renderer, Config, YIELD
from map_audit import Route
import ctypes as C
from collections import Counter

r=Renderer()
u=C.c_uint32
ptr=C.POINTER(C.c_uint8)
base=r.lib.printer_page_render_interlaced_band
base.argtypes=[C.POINTER(Page),u,u,u,ptr,u,ptr,u,C.POINTER(u),YIELD]
shadow=r.lib.printer_page_shadow15
shadow.argtypes=[C.POINTER(Page),u,u,ptr,u,C.POINTER(u),YIELD]
p=Page()
p.width,p.height,p.stride,p.max_delay=819,992,124,41
p.cfg=Config(4388,-1,0,0)
planes=(C.c_uint8*(819*124*3))()
p.planes=planes
# Dense left edge, narrow right tile, single color, sparse gray and half fill.
for c in range(3):
    for x in range(819):
        val=255 if x<24 or x>=816 or (c==0 and x<56) else 0x55 if 64<=x<72 else 0x11 if 72<=x<80 else 0
        for b in range(124):
            planes[(c*819+x)*124+b]=val
out=(C.c_uint8*118000)()
scratch=(C.c_uint8*(819*72))()
dots=(u*3)()
assert shadow(C.byref(p),1,0,out,len(out),dots,YIELD(0))<0
assert shadow(C.byref(p),0,0,out,100,dots,YIELD(0))<0
maps=[]
for rev in (0,1):
    routes={}
    cfg=Config(4388,1 if rev else -1,0,0)
    for c in range(3):
        for row in range(192):
            rt=Route()
            assert r.lib.printer_map_route(c,row,C.byref(cfg),C.byref(rt))==0
            routes[rt.slot,rt.mask]=(c,row,rt.delay_columns)
    maps.append(routes)
for first in (0,1):
    original={}
    extras={}
    peak=0
    for i in range(42):
        rev=(first+i)%2
        assert base(C.byref(p),24*i,24,rev,out,len(out),scratch,len(scratch),dots,YIELD(0))==0
        prior=bytes(out)
        before=list(dots)
        assert shadow(C.byref(p),24*i,rev,out,len(out),dots,YIELD(0))==0
        delta=[dots[c]-before[c] for c in range(3)]
        assert len(set(delta))==1
        totals=[0]*3
        active=0
        for k,v in enumerate(bytes(out)):
            assert v<64 and prior[k]&v==prior[k]
            if k%4==0: active=0
            active+=v.bit_count()
            peak=max(peak,active)
            while v:
                bit=v&-v
                v-=bit
                c,row,d=maps[rev][k%100,bit]
                x=k//100-160-d
                x=818-x if rev else x
                key=(c,x,24*i+row)
                dest=original if prior[k]&bit else extras
                assert key not in dest
                dest[key]=(i,row)
                totals[c]+=1
        assert totals==list(dots)
    assert peak<=24
    tiles=Counter()
    assert len(original)==sum(b.bit_count() for b in planes)
    for key,(i,row) in extras.items():
        c,x,y=key
        j,other=original[key]
        assert abs(i-j)==4 and abs(row-other)==96
        assert y>=168 and (x<24 or x>=816 or (64<=x<72 and y%2==1))
        assert all(extras[ch,x,y]==(i,row) for ch in range(3))
        if c==0:tiles[x//8,y//8]+=1
    for y in range(21,124):
        for x,n in [(0,9),(1,9),(2,9),(8,4),(102,3)]:
            assert tiles[x,y]==n
    print('PASS start',first,'base',len(original),'extra',len(extras),'peak address bits',peak)
