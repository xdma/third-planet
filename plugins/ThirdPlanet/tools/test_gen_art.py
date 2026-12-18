"""Tests for gen_art.py: python3 -m unittest plugins/ThirdPlanet/tools/test_gen_art.py"""
import math
import os
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_art  # noqa: E402
import layout  # noqa: E402


def read_png(path):
    """(width, height, rows of RGBA bytes) for the 8-bit RGBA, filter-0 PNGs gen_art writes."""
    with open(path, "rb") as f:
        data = f.read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    pos, idat = 8, b""
    w = h = None
    while pos < len(data):
        n, tag = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if tag == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            assert (depth, ctype) == (8, 6), path
        elif tag == b"IDAT":
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    stride = 4 * w + 1
    rows = []
    for y in range(h):
        line = raw[y * stride:(y + 1) * stride]
        assert line[0] == 0, "%s: row %d uses filter %d" % (path, y, line[0])
        rows.append(line[1:])
    return w, h, rows


def pixel(rows, x, y):
    i = 4 * int(x)
    return tuple(rows[int(y)][i:i + 4])


class GenArtTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.out = cls.tmp.name
        cls.result = gen_art.generate(cls.out)
        cls.cache = {}
        cls.sky_whole = gen_art.bg_sky().rows()     # SKY's background as drawn, before the cut (R22)
        cls.sky_ground = gen_art.sky_glow().rows()  # its ground alone: BG and the night sky's glow

    def sky_shipped(self):
        """SKY's background as the MPC shows it: the SKY_BG pieces in place, plain BG under the outer pad."""
        rows = [bytearray(bytes(layout.BG) * layout.SCREEN_W) for _ in range(layout.SCREEN_H)]
        for name, (x, y, w, h) in layout.SKY_BG.items():
            for yy, r in enumerate(self.png(name)[2]):
                rows[y + yy][4 * x:4 * (x + w)] = r
        return [bytes(r) for r in rows]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def png(self, name):
        if name not in self.cache:
            self.cache[name] = read_png(os.path.join(self.out, name))
        return self.cache[name]

    def frame_rows(self, name, f):
        w, h, frames = layout.ASSETS[name]
        return self.png(name)[2][f * h:(f + 1) * h]

    def test_sizes(self):
        self.assertEqual(set(self.result), set(layout.ASSETS))
        for name, (w, h, frames) in layout.ASSETS.items():
            self.assertEqual(self.result[name], (w, h, frames), name)
            pw, ph, _ = self.png(name)
            self.assertEqual((pw, ph), (w, h * frames), name)

    def test_black_orbit(self):
        rows = self.sky_shipped()
        n = 0
        for y in range(layout.SCREEN_H):
            for x in range(layout.SCREEN_W):
                if layout.in_black(x + 0.5, y + 0.5):
                    n += 1
                    self.assertEqual(pixel(rows, x, y), layout.BG, "bg_sky (%d, %d)" % (x, y))
        rx, ry = layout.ORBIT_RX + 8, layout.ORBIT_RY + 8
        self.assertAlmostEqual(n, math.pi * rx * ry, delta=0.01 * math.pi * rx * ry)

    def test_backgrounds_opaque(self):
        for name in layout.BACKGROUNDS + tuple(layout.SKY_BG):
            w, _, rows = self.png(name)
            for y, r in enumerate(rows):
                self.assertEqual(r[3::4].count(255), w, "%s row %d has a see-through pixel" % (name, y))

    def test_backgrounds_carry_art(self):
        """Each background has something on it besides black (a hairline at least)."""
        bg = bytes(layout.BG)
        for name in layout.BACKGROUNDS:
            _, _, rows = self.png(name)
            self.assertTrue(any(r != bg * layout.SCREEN_W for r in rows), name)
        self.assertTrue(any(r != bg * layout.SCREEN_W for r in self.sky_shipped()), "SKY")

    def test_sky_background_cut(self):
        """R22: SKY's background pieces are the whole picture's pixels, none lies under the outer orbit pad, and
        with the pad they tile the screen."""
        for name, (x, y, w, h) in layout.SKY_BG.items():
            pw, ph, rows = self.png(name)
            self.assertEqual((pw, ph), (w, h), name)
            self.assertEqual(rows, [r[4 * x:4 * (x + w)] for r in self.sky_whole[y:y + h]], name)
            self.assertEqual(layout.rect_overlap((x, y, w, h), layout.ORBIT_OUTER), 0, name)
            for other, r in layout.SKY_BG.items():
                if other != name:
                    self.assertEqual(layout.rect_overlap((x, y, w, h), r), 0, (name, other))
        pw, ph = layout.ORBIT_OUTER[2:]
        self.assertEqual(sum(w * h for _, _, w, h in layout.SKY_BG.values()) + pw * ph,
                         layout.SCREEN_W * layout.SCREEN_H)

    def ring_dot(self, k):
        """Centre of dot k in a ring.png frame: RING_R is in screen pixels, the frame is RING scaled down."""
        a = 2 * math.pi * k / layout.RING_DOTS - math.pi / 2
        w = layout.ASSETS["ring.png"][0]
        z = w / layout.RING[2]
        return w / 2 + z * layout.RING_R * math.cos(a), w / 2 + z * layout.RING_R * math.sin(a)

    def test_ring_frames(self):
        """R22: 130 px frames scaled into the 260 px RING; at that size an unlit dot's centre pixel is only mostly
        covered, so the colour is checked and the coverage has a floor."""
        self.assertEqual(layout.ASSETS["ring.png"], (130, 130, 100))
        self.assertEqual(layout.RING[2:], (260, 260))
        rows0 = self.frame_rows("ring.png", 0)
        self.assertTrue(all(not any(r[3::4]) for r in rows0), "frame 0 (no ring) must be empty")
        for f in range(1, 100):
            state, k = divmod(f - 1, layout.RING_FRAMES_PER_STATE)
            rows = self.frame_rows("ring.png", f)
            lit = layout.CREAM if state == 0 else layout.ACCENT
            unlit = layout.DIM_ACCENT if state == 2 else layout.DIM
            for j in range(layout.RING_DOTS):
                x, y = self.ring_dot(j)
                p = pixel(rows, x, y)
                want = lit if j < k else unlit
                self.assertEqual(p[:3], want[:3], "ring frame %d dot %d" % (f, j))
                self.assertGreaterEqual(p[3], 255 if j < k else 160, "ring frame %d dot %d" % (f, j))

    def test_ring_starts_at_twelve_clockwise(self):
        x0, y0 = self.ring_dot(0)
        x1, y1 = self.ring_dot(1)
        c = layout.ASSETS["ring.png"][0] / 2
        self.assertAlmostEqual(x0, c)
        self.assertLess(y0, c)
        self.assertGreater(x1, x0)
        # between the disc and the inner orbit, less a puck
        self.assertGreater(layout.RING_R - 4, layout.DISC_R)
        self.assertLess(layout.RING_R + 4, layout.ORBIT_INNER[3] / 2 - layout.PUCK / 2)

    def test_phrase_frames(self):
        w, h, _ = layout.ASSETS["phrase.png"]
        for f in range(layout.PHRASE_BARS + 1):
            rows = self.frame_rows("phrase.png", f)
            for b in range(layout.PHRASE_BARS):
                x, y = gen_art.phrase_dot(b)
                want = layout.CREAM if b == f - 1 else layout.DIM
                self.assertEqual(pixel(rows, x, y), want, "phrase frame %d bar %d" % (f, b + 1))

    def test_star_frames(self):
        c = layout.ASSETS["star.png"][0] // 2
        centres = [pixel(self.frame_rows("star.png", f), c, c) for f in range(4)]
        self.assertEqual(centres[3], layout.ACCENT)        # playing
        self.assertEqual(centres[2], layout.CREAM)         # written
        self.assertEqual(centres[1], layout.DIM)           # walk
        self.assertEqual(centres[0][3], 0)                 # a gap is a hollow ring
        for f in range(3):
            rows = self.frame_rows("star.png", f)
            self.assertFalse(any(pixel(rows, x, y)[:3] == layout.ACCENT[:3] and pixel(rows, x, y)[3]
                                 for y in range(len(rows)) for x in range(c * 2)), "accent only when playing")

    def test_planet_frames(self):
        frames = [self.frame_rows("planet.png", f) for f in range(24)]
        self.assertEqual(len({b"".join(r) for r in frames}), 24, "every planet frame differs")
        for f, rows in enumerate(frames):
            for r in rows:
                for x in range(0, len(r), 4):
                    if r[x + 3]:
                        self.assertNotEqual(tuple(r[x:x + 3]), layout.ACCENT[:3], "no accent on planets")
        # the fill grows with the level (heard)
        lit = [sum(r[3::4].count(255) for r in frames[lv * 3]) for lv in range(8)]
        self.assertEqual(lit, sorted(lit))
        self.assertLess(lit[0], lit[7])

    def test_puck_disc_cursor(self):
        c = pixel(self.frame_rows("puck.png", 0), 6, 6)
        self.assertEqual(c, layout.CREAM)
        disc = self.frame_rows("disc.png", 0)
        self.assertEqual(pixel(disc, 75, 75), layout.BG)
        self.assertEqual(pixel(disc, 0, 0)[3], 0)
        self.assertTrue(all(not any(r[3::4]) for r in self.frame_rows("cursor.png", 0)))
        self.assertTrue(any(any(r[3::4]) for r in self.frame_rows("cursor.png", 1)))

    def test_signal_still(self):
        """The MIDI signal is one still picture in every frame of its strip (MPC OS 3.11 never advances an animated
        strip): the source dot and each of its three arcs are drawn, opaque on the horizontal, and the corners are
        clear."""
        w, h, frames = layout.ASSETS["signal.png"]
        rows = self.frame_rows("signal.png", 0)
        for f in range(1, frames):
            self.assertEqual(self.frame_rows("signal.png", f), rows, f)
        sx, _ = layout.SIGNAL_SOURCE
        self.assertEqual(pixel(rows, sx, h // 2), layout.SIGNAL)
        for r in layout.SIGNAL_RADII:
            self.assertLess(sx + r, w)
            self.assertEqual(pixel(rows, sx + r, h // 2), layout.SIGNAL, r)
            a = math.radians(layout.SIGNAL_HALF_ANGLE - 10)
            self.assertGreater(pixel(rows, sx + r * math.cos(a), h / 2 - r * math.sin(a))[3], 128, r)
        for x, y in ((0, 0), (w - 1, 0), (0, h - 1), (w - 1, h - 1)):
            self.assertEqual(pixel(rows, x, y)[3], 0, (x, y))

    def test_total_size(self):
        total = sum(os.path.getsize(os.path.join(self.out, n)) for n in layout.ASSETS)
        self.assertLess(total, 1200 * 1000)

    def test_font(self):
        self.assertRaises(KeyError, gen_art.text_width, "~", 1)
        for text in ["ARC", "PHRASE", "NEXT", "LOG", layout.PAD_MAP_CAPTION, "SEQ 2"]:
            gen_art.text_width(text, 2)
        for letter, title, x, w, cells in layout.PAD_BANKS:
            gen_art.text_width(letter + "  " + title, 2)
            for name in cells:
                self.assertLessEqual(gen_art.text_width(name, 2), w - 6, name)

    def assert_plain(self, name, rects, rows=None, ground=None):
        """No art under rects: each row there is plain BG, or exactly ground's (SKY's glow) when given."""
        rows = rows or self.png(name)[2]
        bg = bytes(layout.BG)
        for (x, y, w, h) in rects:
            for yy in range(y, y + h):
                want = ground[yy][4 * x:4 * (x + w)] if ground else bg * w
                self.assertEqual(rows[yy][4 * x:4 * (x + w)], want, "%s: art under the widget at %s, row %d"
                                 % (name, (x, y, w, h), yy))

    def test_nothing_under_live_widgets(self):
        """No field star, line or caption under a SKY or CHORDS widget (text and strips must read clean): on SKY only
        the glow's smooth ground, on CHORDS plain black."""
        self.assert_plain("SKY", layout.SKY_LIVE_RECTS, self.sky_shipped(), self.sky_ground)
        self.assert_plain("bg_chords.png", layout.CHORDS_STARS + layout.CHORDS_LABELS)

    def test_sky_glow(self):
        """SKY's night-sky glow: deep blue (blue over green over red) and faint (never past SKY_GLOW_PEAK of the way to
        SKY_GLOW), there to be seen, BG at the screen's edges and all round the outer orbit pad (which has no
        picture under it: no seam), and the cream text keeps a strong contrast on it under every live widget."""
        g = self.sky_ground
        top = layout.mix(layout.BG, layout.SKY_GLOW, layout.SKY_GLOW_PEAK)
        brightest = layout.BG
        for y in range(layout.SCREEN_H):
            for x in range(layout.SCREEN_W):
                p = pixel(g, x, y)
                if p != layout.BG:
                    self.assertTrue(p[2] > p[0] and p[2] >= p[1] >= p[0], (x, y, p))
                    self.assertTrue(all(p[k] <= top[k] for k in range(3)), (x, y, p))
                    brightest = max(brightest, p, key=lambda c: c[2])
        self.assertGreaterEqual(brightest[2], layout.BG[2] + 0.8 * (top[2] - layout.BG[2]), brightest)
        for x in range(layout.SCREEN_W):
            self.assertEqual(pixel(g, x, 0), layout.BG)
            self.assertEqual(pixel(g, x, layout.SCREEN_H - 1), layout.BG)
        for y in range(layout.SCREEN_H):
            self.assertEqual(pixel(g, 0, y), layout.BG)
            self.assertEqual(pixel(g, layout.SCREEN_W - 1, y), layout.BG)
        px, py, pw, ph = layout.ORBIT_OUTER        # (a field star may lie there: the glow may not)
        for x in range(px - 1, px + pw + 1):
            self.assertEqual(pixel(g, x, py - 1), layout.BG, (x, py - 1))
            self.assertEqual(pixel(g, x, py + ph), layout.BG, (x, py + ph))
        for y in range(py - 1, py + ph + 1):
            self.assertEqual(pixel(g, px - 1, y), layout.BG, (px - 1, y))
            self.assertEqual(pixel(g, px + pw, y), layout.BG, (px + pw, y))

        def luminance(c):
            lin = [(v / 255.0) / 12.92 if v <= 10 else ((v / 255.0 + 0.055) / 1.055) ** 2.4 for v in c[:3]]
            return 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2]
        for (x, y, w, h) in layout.SKY_LIVE_RECTS:
            ground = max((pixel(g, xx, yy) for yy in range(y, y + h) for xx in range(x, x + w)), key=luminance)
            ratio = (luminance(layout.CREAM) + 0.05) / (luminance(ground) + 0.05)
            self.assertGreater(ratio, 12.0, ((x, y, w, h), ground))

    def test_layout_clear_of_black(self):
        """The slot stars, their labels and lines are outside the black area by layout, not by clipping."""
        for (x, y, w, h) in layout.SLOT_STARS + layout.SLOT_LABELS:
            for px, py in ((x, y), (x + w, y), (x, y + h), (x + w, y + h)):
                self.assertFalse(layout.in_black(px, py), (x, y, w, h))
        for (x, y, w, h) in layout.PLANETS + [layout.ARC_VALUE, layout.NEXT_CHORD] + layout.LOG_LINES:
            for px, py in ((x, y), (x + w, y), (x, y + h), (x + w, y + h)):
                self.assertFalse(layout.in_black(px, py), (x, y, w, h))


if __name__ == "__main__":
    unittest.main()
