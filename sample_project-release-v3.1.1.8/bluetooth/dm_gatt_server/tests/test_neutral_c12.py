"""Exercise the C12 pass on the production 50 mm renderer."""
import ctypes as C
import unittest
from test_full_page import Renderer, Config, blob

class Neutral(unittest.TestCase):
    def test_neutral_and_controls(self):
        r = Renderer()
        r.lib.printer_page_neutral_c12.restype = None
        points = [(c,x,y) for c in range(3) for x in range(70) for y in range(256)
                  if (y<64 and y%2==0) or (64<=y<128 and c>0)
                  or (128<=y<192) or (y>=192 and y%16==0)]
        code,p=r.prepare(blob(points),Config(4388,-1,0,0))
        self.assertEqual(code,0)
        self.addCleanup(r.close,p)
        r.lib.printer_page_dark25(C.byref(p),r.yield_cpu)
        size=p.width*p.stride
        raw=C.string_at(p.planes,3*size)
        before=list(p.output_dots)
        r.lib.printer_page_neutral_c12(C.byref(p),r.yield_cpu)
        out=C.string_at(p.planes,3*size)
        self.assertEqual(raw[size:],out[size:])
        self.assertEqual(before[1:],list(p.output_dots)[1:])
        self.assertGreater(p.output_dots[0],before[0])
        for x in range(p.width):
            i=x*p.stride
            self.assertEqual(raw[i+8:i+p.stride],out[i+8:i+p.stride])
            for a,b in zip(raw[i:i+8],out[i:i+8]):
                self.assertEqual(a&b,a)
        self.assertEqual(sum(b.bit_count() for b in out[:size]),p.output_dots[0])
        routed=[0,0]
        for strip in range(p.swaths):
            cols,dots=r.render(p,strip)
            counts=[sum((v>>k)&1 for v in cols) for k in range(2)]
            self.assertEqual(sum(counts),dots[0])
            routed=[a+b for a,b in zip(routed,counts)]
        self.assertEqual(sum(routed),p.output_dots[0])
        self.assertGreater(min(routed),0)

if __name__=='__main__':
    unittest.main()
