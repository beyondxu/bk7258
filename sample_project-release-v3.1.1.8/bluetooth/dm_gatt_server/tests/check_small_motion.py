"""Verify the centered V3 bitmap in both scan directions on the 50mm grid."""
import ctypes as C
import random
from test_full_page import Renderer, Config, blob, get_bit
from page_preview import Page
from map_audit import Route
rng=random.Random(53)
points=[(c,x,y) for c in range(3) for x in (0,1179) for y in (0,1475)]
points.extend((rng.randrange(3),rng.randrange(1180),rng.randrange(1476)) for _ in range(40000))
raw=blob(points)
r=Renderer()
page=Page()
cfg=Config(4388,-1,0,0)
data=(C.c_uint8*len(raw)).from_buffer_copy(raw)
r.lib.printer_page_small53.argtypes=r.lib.printer_page_prepare.argtypes
assert r.lib.printer_page_small53(data,len(data),C.byref(cfg),C.byref(page),r.allocate,r.release,r.yield_cpu)==0
assert (page.width,page.height,page.max_delay)==(819,992,41)
expected={(c,x*819//1180,y*992//1476) for c,x,y in points}
assert all(get_bit(page,c,x,y) for c,x,y in expected)
assert len(expected)==sum(page.output_dots)
for fn in [r.lib.printer_page_render_band,r.lib.printer_page_render_band_reverse]:
    total=[0]*3
    for i in range(42):
        buf=(C.c_uint8*118000)()
        scratch=(C.c_uint8*(819*72))()
        dots=(C.c_uint32*3)()
        assert fn(C.byref(page),i*24,24,buf,len(buf),scratch,len(scratch),dots,r.yield_cpu)==0
        packed=bytes(buf)
        assert not any(packed[:16000]+packed[-16000:])
        reverse=fn==r.lib.printer_page_render_band_reverse
        direction=Config(4388,1 if reverse else -1,0,0)
        route=Route()
        for c,x,y in expected:
            if y//24!=i: continue
            assert r.lib.printer_map_route(c,y%24,C.byref(direction),C.byref(route))==0
            dx=160+(818-x if reverse else x)+route.delay_columns
            assert packed[dx*100+route.slot]&route.mask
        for ch in range(3):
            assert sum(((b>>(ch*2))&3).bit_count() for b in packed if b)==dots[ch]
            total[ch]+=dots[ch]
    assert total==list(page.output_dots)
r.close(page)
print('PASS 42 bands both directions, four corners, CMY counts, equal 160-column margins')
