import ctypes as C
import unittest
from test_full_page import Renderer, Config, blob
from map_audit import YIELD

class Tone(unittest.TestCase):
    def test_triples_and_neutrals(self):
        r=Renderer()
        rc,p=r.prepare(blob([]),Config(3000,-1,0,0))
        self.assertEqual(rc,0)
        try:
            size=p.width*p.stride
            def tile(x,counts):
                for c,n in enumerate(counts):
                    for i in range(n):
                        p.planes[c*size+(x+i//8)*124] |= 1<<(i%8)
                    p.output_dots[c]+=n
            tile(0,[64,64,64])
            tile(8,[24,24,24])
            tile(16,[64,40,30])
            tile(24,[0,50,60])
            tile(1112,[14,56,42])
            before=C.string_at(p.planes,3*size)
            counts=list(p.output_dots)
            self.assertEqual(r.lib.page_color12(C.byref(p),YIELD(0)),8)
            after=C.string_at(p.planes,3*size)
            changes=[]
            for c in range(3):
                diff={i:before[c*size+i]^after[c*size+i] for i in range(size)
                      if before[c*size+i]!=after[c*size+i]}
                self.assertEqual(sum(b.bit_count() for b in diff.values()),8)
                self.assertTrue(all((16<=i//124<24 or i//124>=1112) and i%124==0 for i in diff))
                self.assertEqual(counts[c]-p.output_dots[c],8)
                changes.append(diff)
            self.assertEqual(changes[0],changes[1])
            self.assertEqual(changes[1],changes[2])
        finally:
            r.close(p)
