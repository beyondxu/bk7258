"""Exercise the production CMY density pass with the 50 mm renderer."""
import ctypes as C
import unittest
from test_full_page import Renderer, Config, blob, get_bit


class Dark25(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.r = Renderer()
        cls.r.lib.printer_page_dark25.restype = None

    def prepare(self, points):
        code, page = self.r.prepare(blob(points), Config(4388, -1, 0, 0))
        self.assertEqual(code, 0)
        self.addCleanup(self.r.close, page)
        self.assertEqual((page.width, page.height), (1139, 1477))
        return page

    def test_dark_gain_and_render(self):
        page = self.prepare([(c,x,y) for c in range(3)
                             for x in range(70) for y in range(0,64,2)])
        original = list(page.output_dots)
        self.r.lib.printer_page_dark25(C.byref(page), self.r.yield_cpu)
        # 64 complete tiles gain 8 dots each. Three edge columns stay below threshold.
        self.assertEqual(original, [67*32]*3)
        self.assertEqual(list(page.output_dots), [n+64*8 for n in original])
        size = page.width * page.stride
        self.assertEqual(page.planes[:size], page.planes[size:2*size])
        self.assertEqual(page.planes[:size], page.planes[2*size:3*size])
        for x in range(67):
            for y in range(0,64,2):
                self.assertTrue(get_bit(page,0,x,y))
        totals = [0]*3
        for strip in range(page.swaths):
            packed, counts = self.r.render(page,strip)
            for c in range(3):
                actual = sum(((v>>(2*c))&3).bit_count() for v in packed)
                self.assertEqual(actual, counts[c])
                totals[c] += actual
        self.assertEqual(totals, list(page.output_dots))

    def test_no_change_solid_light_white_or_single_colour(self):
        page = self.prepare([(c,x,y) for c in range(3) for x in range(70)
                             for y in range(192) if y<64 or
                             (y<128 and y%4==0) or (y>=128 and c==1 and y%2==0)])
        n = 3*page.width*page.stride
        before = C.string_at(page.planes,n)
        self.r.lib.printer_page_dark25(C.byref(page), self.r.yield_cpu)
        self.assertEqual(C.string_at(page.planes,n),before)

    def test_partial_tiles_keep_padding_clear(self):
        page = self.prepare([(c,x,y) for c in range(3)
                             for x in range(1160,1180) for y in range(1450,1476,2)])
        self.r.lib.printer_page_dark25(C.byref(page), self.r.yield_cpu)
        for x in range(page.width):
            for c in range(3):
                self.assertEqual(page.planes[(c*page.width+x+1)*page.stride-1]&7,0)


if __name__ == '__main__':
    unittest.main()
