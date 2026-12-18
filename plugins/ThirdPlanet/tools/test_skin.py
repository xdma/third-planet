"""Structural tests of the generated skin (skins/TUI.json, skins/Q-Links.json):

    python3 -m unittest plugins/ThirdPlanet/tools/test_skin.py

They read the committed skins/ and build/params.json (build first), so run gen_skin.py before them.
"""
import json
import os
import re
import struct
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_skin  # noqa: E402
import layout as L  # noqa: E402

SKINS = os.path.join(HERE, "..", "skins")
PARAMS = os.path.join(HERE, "..", "build", "params.json")
HANDLE = re.compile(r"^(?:WithName\[[^\]]*\]/)?Parameter (\d+)$")


def rect(c):
    return tuple(int(v) for v in c["bounds"]["bounds"].split())


def overlap(a, b):
    ax, ay, aw, ah = a
    bx, by, bw, bh = b
    return ax < bx + bw and bx < ax + aw and ay < by + bh and by < ay + ah


def inside(a, b):
    """Is rect a inside rect b?"""
    return b[0] <= a[0] and b[1] <= a[1] and a[0] + a[2] <= b[0] + b[2] and a[1] + a[3] <= b[1] + b[3]


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    return struct.unpack(">II", head[16:24])


@unittest.skipUnless(os.path.isfile(PARAMS), "build the plugin first (no build/params.json)")
class SkinTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pd = json.load(open(os.path.join(SKINS, "TUI.json")))["pageData"]
        cls.ql = json.load(open(os.path.join(SKINS, "Q-Links.json")))
        cls.plist = json.load(open(PARAMS))["params"]
        cls.controls, cls.disp = gen_skin.parameter_maps(cls.plist)
        cls.tabs = {t["tabName"]: t for t in cls.pd["tabs"]}
        cls.sky = cls.tabs["SKY"]["componentDefinition"]["componentsData"]
        cls.defs = {d["key"]: d["value"] for d in cls.pd["componentDefinitions"]["localComponentDefinitions"]}

    def of_type(self, kind):
        return [c for c in self.sky if c["componentData"]["type"] == kind]

    def test_overlay_version_pairs(self):
        # An overlay widget's data carries two "version" keys (the widget's, then its overlay base's), as gen_ui and
        # Akai's own skins write them. json.load would drop the first, so check the raw text.
        text = open(os.path.join(SKINS, "TUI.json")).read()
        heads = gen_skin.OVERLAY_HEAD.findall(text)
        self.assertTrue(heads)
        types = {t for _, t, _ in heads}
        self.assertTrue({"MenuOverlay", "KnobOverlay"} <= types, types)
        for _, t, versions in heads:
            self.assertEqual(len(re.findall(r'"version"', versions)), 2, t)

    def test_no_menu_overlay_opened(self):
        for d in self.pd["componentDefinitions"]["localComponentDefinitions"]:
            for a in d["value"].get("actions", []):
                self.assertFalse(a.get("additionalData", "").endswith("menu overlay"), d["key"])

    def test_tab_order(self):
        names = [t["tabName"] for t in self.pd["tabs"]]
        self.assertEqual(names[:3], ["SKY", "PLAY", "LAYERS"])
        self.assertNotIn("MAIN", names)
        self.assertEqual([t["fnKeyIndex"] for t in self.pd["tabs"]], list(range(len(names))))
        self.assertEqual([e["Tab"] for e in self.ql["Screen Mode Q-Links"]["map"]], list(range(1, len(names) + 1)))

    def test_definition_keys_unique(self):
        keys = [d["key"] for d in self.pd["componentDefinitions"]["localComponentDefinitions"]]
        self.assertEqual(len(keys), len(set(keys)))

    def test_pucks_on_their_orbits(self):
        """R12, R23: pucks 1-2 (the Sequence) on the inner pad, 3-4 (Sequence 2) on the outer."""
        pads = self.of_type("XYPad")
        self.assertEqual(len(pads), 4)
        for i, c in enumerate(pads, 1):
            data = c["componentData"]["data"]
            self.assertEqual(data["xPositionHandle"], "Parameter %d" % self.disp["d_px%d" % i])
            self.assertEqual(data["yPositionHandle"], "Parameter %d" % self.disp["d_py%d" % i])
            self.assertEqual(data["image"], "puck.png")
            self.assertEqual(rect(c), L.ORBIT_INNER if i <= 2 else L.ORBIT_OUTER)

    def test_z_order(self):
        """The background pieces first; the disc after every puck (parked pucks hide behind it); the cover last, a
        blank Name label over both pads."""
        names = [c["componentData"]["name"] for c in self.sky]
        n = len(L.SKY_BG)
        self.assertEqual([self.sky[i]["componentData"]["data"]["image"] for i in range(n)], list(L.SKY_BG))
        self.assertTrue(all(name.startswith("background") for name in names[:n]))
        self.assertFalse(any(name.startswith("background") for name in names[n:]))
        first_puck = min(i for i, c in enumerate(self.sky) if c["componentData"]["type"] == "XYPad")
        self.assertEqual(first_puck, n)
        last_puck = max(i for i, c in enumerate(self.sky) if c["componentData"]["type"] == "XYPad")
        self.assertGreater(names.index("disc"), last_puck)
        cover = self.sky[-1]
        self.assertEqual(cover["componentData"]["name"], "cover")
        data = cover["componentData"]["data"]
        self.assertEqual(data["type"], "Name")
        self.assertTrue(data["handleName"].startswith("WithName[ ]/"))
        self.assertEqual(data["textStyle"]["colour"][:2], "00")
        for pad in self.of_type("XYPad"):
            self.assertTrue(inside(rect(pad), rect(cover)))

    def test_handles_resolve(self):
        """Every SKY handle names an existing parameter; component instances remap Data to one."""
        n = len(self.plist)
        for c in self.sky:
            data = c["componentData"]["data"]
            handles = [data[k] for k in ("handleName", "xPositionHandle", "yPositionHandle") if k in data]
            if c["componentData"]["type"] in self.defs:
                self.assertEqual(handles, ["Data"])
                handles = [e["value"] for e in c["handle remapping"]["map"] if e["key"] == "Data"]
                self.assertEqual(len(handles), 1, c["componentData"]["name"])
            for h in handles:
                m = HANDLE.match(h)
                self.assertIsNotNone(m, (c["componentData"]["name"], h))
                self.assertLess(int(m.group(1)), n)

    def test_images(self):
        """Every image exists; a film strip's frames match layout.ASSETS; a Regular image (not scaled on the MPC)
        sits at its native size, and so does every film strip but the ring (R22: drawn at half size, scaled up)."""
        for c in self.of_type("Image"):
            data = c["componentData"]["data"]
            path = os.path.join(SKINS, data["image"])
            self.assertTrue(os.path.isfile(path), data["image"])
            w, h = png_size(path)
            fw, fh, frames = L.ASSETS[data["image"]]
            self.assertEqual((w, h), (fw, fh * frames), data["image"])
            if data["imageType"] == "FilmStrip":
                self.assertEqual(data["numFrames"], frames, data["image"])
            if data["image"] == "ring.png":
                self.assertEqual(data["imageType"], "FilmStrip")
                self.assertEqual(rect(c), L.RING)
                self.assertEqual((fw, fh), (L.RING[2] // 2, L.RING[3] // 2))
            else:
                self.assertEqual(rect(c)[2:], (fw, fh), data["image"])

    def test_no_background_under_the_pads(self):
        """R22: SKY's background is Regular pieces at their places, none overlapping the outer orbit pad (an image
        under the pucks costs screen time on the MPC); the full-screen bg_sky.png is gone."""
        bgs = [c for c in self.of_type("Image") if c["componentData"]["name"].startswith("background")]
        self.assertEqual(len(bgs), len(L.SKY_BG))
        for c in bgs:
            data = c["componentData"]["data"]
            self.assertEqual(data["imageType"], "Regular")
            self.assertEqual(rect(c), L.SKY_BG[data["image"]])
            self.assertFalse(overlap(rect(c), L.ORBIT_OUTER), data["image"])
        self.assertFalse(any(c["componentData"]["data"]["image"] == "bg_sky.png" for c in self.of_type("Image")))
        self.assertFalse(os.path.exists(os.path.join(SKINS, "bg_sky.png")))

    def test_images_total_size(self):
        total = sum(os.path.getsize(os.path.join(SKINS, f)) for f in os.listdir(SKINS) if f.endswith(".png"))
        self.assertLess(total, 1200 * 1000)

    def test_no_label_over_a_control(self):
        """A label drawn over a control takes its touches: no Label after a strip cell overlaps it, and SKY has no
        Button. (The cover over the pucks is the one wanted case.)"""
        self.assertEqual(self.of_type("Button"), [])
        for i, c in enumerate(self.sky):
            if c["componentData"]["type"] not in self.defs:
                continue
            for later in self.sky[i + 1:]:
                if later["componentData"]["type"] == "Label":
                    self.assertFalse(overlap(rect(c), rect(later)),
                                     (c["componentData"]["name"], later["componentData"]["name"]))

    def test_strip_and_qlinks(self):
        """The 16 cells are MAIN's 16 controls in the brief's order, each in its group's Q-Link rectangle, on the
        knob row of its group (RowTopDown: bank 1 = Q-Links 13-16 = the first group)."""
        cells = [c for c in self.sky if c["componentData"]["type"] in self.defs]
        want = ["Filter", "Evolve", "Motion", "Drift", "Energy", "Wet", "Sweep", "Volume",
                "Drone", "Sequence", "Lead", "Sequence 2", "Piece", "Tempo", "Root", "Mode"]
        self.assertEqual(len(cells), 16)
        bounds = [tuple(int(v) for v in b.split()) for b in self.tabs["SKY"]["qlinkBoundsData"]]
        self.assertEqual(len(bounds), 4)
        entry = self.ql["Screen Mode Q-Links"]["map"][0]
        self.assertEqual(entry["Bank Direction"], "RowTopDown")
        for i, (c, name) in enumerate(zip(cells, want)):
            idx = self.controls[name]
            self.assertEqual(c["handle remapping"]["map"], [{"key": "Data", "value": "Parameter %d" % idx}])
            self.assertEqual(c["bounds"]["acceptsHWFocus"], "Yes")
            self.assertTrue(inside(rect(c), bounds[i // 4]), name)
            self.assertEqual(entry["Q-Links"]["Q-Link %d" % (13 - 4 * (i // 4) + i % 4)], idx, name)
            overlay = self.defs[c["componentData"]["type"]]["actions"][1]["additionalData"]
            self.assertIn(overlay, self.defs, name)
            kind = next(p["kind"] for p in self.plist if p["index"] == idx)
            # No control opens the menu overlay: on the MPC it lists nothing for a VST2 parameter (no_menu_overlays).
            self.assertNotEqual(overlay, "menu overlay", name)
            if kind == "choice":
                self.assertIn("Parameter %d" % idx, {e["key"] for e in self.pd["replacementStrings"]}, name)

    def test_choices_have_their_names(self):
        """Every choice a control is bound to has its names in replacementStrings, whatever overlay the control opens:
        the knob overlay and the data wheel show them."""
        bound = set()
        for tab in self.pd["tabs"]:
            for c in tab["componentDefinition"]["componentsData"]:
                for e in c.get("handle remapping", {}).get("map", []):
                    m = re.fullmatch(r"Parameter (\d+)", str(e.get("value", "")))
                    if m:
                        bound.add(int(m.group(1)))
        repl = {e["key"]: e["value"] for e in self.pd["replacementStrings"]}
        choices = [p for p in self.plist if p["index"] in bound and p.get("kind") == "choice"]
        self.assertTrue(choices)
        for p in choices:
            key = "Parameter %d" % p["index"]
            self.assertIn(key, repl, p["name"])
            self.assertEqual(repl[key], p["choices"], p["name"])

    def test_strip_geometry(self):
        """The strip is readable (names 22 px, values 28 px) and its cells follow layout: each cell is its name and
        value rects, its definition (focus outline, value label) is the cell's width, the groups' Q-Link rectangles
        do not touch, and the strip lies below the orbits' black area and on the screen."""
        cells = [c for c in self.sky if c["componentData"]["type"] in self.defs]
        names = [c for c in self.sky if c["componentData"]["name"].startswith("strip ")
                 and c["componentData"]["name"].endswith(" name")]
        self.assertEqual(len(names), 16)
        for i, (c, n) in enumerate(zip(cells, names)):
            self.assertEqual(rect(n), L.STRIP_NAMES[i])
            self.assertEqual(n["componentData"]["data"]["textStyle"]["font"]["height"], L.STRIP_NAME_SIZE)
            x, y, w, h = rect(c)
            self.assertEqual((x, y, w), L.STRIP_NAMES[i][:3])
            self.assertEqual(y + h, L.STRIP_VALUES[i][1] + L.STRIP_VALUES[i][3])
            parts = {p["componentData"]["type"]: p for p in self.defs[c["componentData"]["type"]]["componentsData"]}
            self.assertEqual(rect(parts["Focus"]), (0, 0, w, h))
            self.assertEqual(rect(parts["Label"]), (0, L.STRIP_VALUE_Y - y, w, L.STRIP_VALUE_H))
            self.assertEqual(parts["Label"]["componentData"]["data"]["textStyle"]["font"]["height"],
                             L.STRIP_VALUE_SIZE)
        self.assertGreaterEqual(L.STRIP_NAME_SIZE, 22)
        self.assertGreaterEqual(L.STRIP_VALUE_SIZE, 26)
        bounds = [tuple(int(v) for v in b.split()) for b in self.tabs["SKY"]["qlinkBoundsData"]]
        for a, b in zip(bounds, bounds[1:]):
            self.assertLess(a[0] + a[2], b[0])
        self.assertGreaterEqual(bounds[0][0], 0)
        self.assertLessEqual(bounds[-1][0] + bounds[-1][2], L.SCREEN_W)
        self.assertLessEqual(bounds[0][1] + bounds[0][3], L.SCREEN_H)
        self.assertGreater(L.STRIP_RULE_Y, L.SKY_CY + L.BLACK_RY)      # the rule is not cut by the black area
        self.assertGreater(L.STRIP_NAME_Y, L.ORBIT_OUTER[1] + L.ORBIT_OUTER[3])
        for r in (L.LOG_LINES[-1], L.PLANETS[-1], L.PLANET_LABELS[-1]):
            self.assertLess(r[1] + r[3], L.STRIP_RULE_Y)

    # The longest value each strip cell can show (src/ThirdPlanet.cpp label(); the choices come from params.json).
    LONGEST = {"Filter": ["Open 100", "Shut 100"], "Evolve": ["100"], "Motion": ["100"], "Energy": ["-50", "+50"],
               "Wet": ["-100", "+100"], "Sweep": ["100"], "Volume": ["200%"], "Drone": ["100"], "Sequence": ["100"],
               "Lead": ["100"], "Sequence 2": ["100"], "Tempo": ["160"]}

    def test_strip_texts_fit(self):
        """Every name and every value a strip cell can show fits its cell with 4 px to spare each side, measured in
        the SDK's Titillium Web at a JUCE-style height (ascent + descent), as preview_ui.py draws it."""
        try:
            from PIL import ImageFont
        except ImportError:
            self.skipTest("Pillow is not installed")
        path = os.path.join(HERE, "..", "..", "..", "deps", "mpc-plugin-sdk", "tools", "fonts",
                            "TitilliumWeb-SemiBold.ttf")
        font = ImageFont.truetype(path, 1000)
        asc, desc = font.getmetrics()
        width = lambda t, h: font.getlength(t) * h / (asc + desc)
        for i, (title, pname, _) in enumerate(gen_skin.SKY_STRIP):
            w = L.STRIP_CELL_WS[i]
            self.assertLessEqual(width(title, L.STRIP_NAME_SIZE), w - 8, title)
            choices = next(p["choices"] for p in self.plist if p["index"] == self.controls[pname])
            for v in choices or self.LONGEST[pname]:
                self.assertLessEqual(width(v, L.STRIP_VALUE_SIZE), w - 8, (pname, v))

    def test_header_and_hot_log(self):
        """R17, R18, R20: the header binds d_tempo (not Tempo or d_ext) and d_solo; the hot log label sits on line 1,
        in the accent, after the cream one."""
        by = {c["componentData"]["name"]: c for c in self.sky}
        handle = lambda n: by[n]["componentData"]["data"]["handleName"]
        self.assertEqual(handle("tempo"), "Parameter %d" % self.disp["d_tempo"])
        self.assertEqual(handle("solo"), "Parameter %d" % self.disp["d_solo"])
        used = {c["componentData"]["data"].get("handleName") for c in self.sky}
        self.assertNotIn("Parameter %d" % self.disp["d_ext"], used)
        self.assertNotIn("Parameter %d" % self.controls["Tempo"], used)
        names = [c["componentData"]["name"] for c in self.sky]
        self.assertGreater(names.index("log 1 hot"), names.index("log 1"))
        self.assertEqual(rect(by["log 1 hot"]), rect(by["log 1"]))
        self.assertEqual(handle("log 1 hot"), "Parameter %d" % self.disp["d_log1hot"])
        self.assertEqual(by["log 1 hot"]["componentData"]["data"]["textStyle"]["colour"], L.argb(L.ACCENT))
        self.assertEqual(by["log 1"]["componentData"]["data"]["textStyle"]["colour"], L.argb(L.CREAM))

    def test_midi_signal(self):
        """LAYERS: each note layer's signal is written in the form measured to be drawn on MPC OS 3.11 (an animated
        film strip of layout's frames naming its out as handle), shown only while its out is MIDI or Both and Play is on, right of its title and clear of the next column; no
        other page has it."""
        layers = self.tabs["LAYERS"]["componentDefinition"]["componentsData"]
        sig = [c for c in layers if c["componentData"]["name"].startswith("signal ")]
        if not gen_skin.MIDI_SIGNAL:
            self.assertEqual(sig, [])
            return
        play = "Parameter %d" % self.controls["Play"]
        self.assertEqual(len(sig), 2 * len(gen_skin.LAYER_OUTS))
        for c in sig:
            layer, _, choice = c["componentData"]["name"][len("signal "):].rpartition(" ")
            out = "Parameter %d" % self.controls["%s out" % layer]
            data = c["componentData"]["data"]
            self.assertEqual(data["imageType"], "FilmStrip")
            self.assertEqual(data["numFrames"], L.ASSETS["signal.png"][2])
            self.assertEqual(data["handleName"], out)
            self.assertIs(data["animated"], True)
            k = ("Sound", "MIDI", "Both").index(choice)
            self.assertIn(k, (1, 2))
            self.assertEqual(c["bounds"]["additionalInvalidatingHandles"],
                             ["IndexedEnabling/%d/3/%s" % (k, out), "IndexedEnabling/1/2/%s" % play])
            col = [n for _, n in gen_skin.LAYERS].index(layer)
            x = rect(c)[0]
            self.assertGreater(x, gen_skin.LAYER_X0 + col * gen_skin.LAYER_DX)
            self.assertLessEqual(x + rect(c)[2], gen_skin.LAYER_X0 + (col + 1) * gen_skin.LAYER_DX - 40)
            self.assertGreater(rect(c)[1], L.STATUS_RULE_Y)                          # below the status line's rule
            self.assertLessEqual(rect(c)[1] + rect(c)[3], gen_skin.LAYER_Y0)          # above the first button
        for name, t in self.tabs.items():
            if name != "LAYERS":
                self.assertNotIn("signal.png", json.dumps(t), name)

    def test_names_unique(self):
        """R19: no two parameters share a name (d_next is "Next", the one-shot "Next chord")."""
        names = [p["name"] for p in self.plist]
        self.assertEqual(len(names), len(set(names)))

    def test_no_one_shot_on_a_qlink(self):
        """The one-shots (and the PLAY page's Next chord, not d_next) stay off the knobs."""
        play = self.tabs["PLAY"]["componentDefinition"]["componentsData"]
        nxt = next(c for c in play if c["componentData"]["name"] == "Next chord")
        self.assertEqual(nxt["handle remapping"]["map"][0]["value"], "Parameter %d" % self.controls["Next chord"])
        self.assertLess(self.controls["Next chord"], self.disp["d_pad"])
        one_shot = {i for n, i in self.controls.items() if gen_skin.ONE_SHOT.match(n)}
        for e in self.ql["Screen Mode Q-Links"]["map"]:
            self.assertFalse(one_shot & set(e["Q-Links"].values()), e["Tab"])

    def test_encoded_values_as_text_only(self):
        """d_drift* and d_density are encoded numbers: anywhere in the skin they are bound only as Value text."""
        encoded = {"Parameter %d" % self.disp[k] for k in self.disp if k.startswith("d_drift") or k == "d_density"}
        for t in self.pd["tabs"]:
            for c in t["componentDefinition"]["componentsData"]:
                data = c["componentData"]["data"]
                hs = {data.get(k) for k in ("handleName", "xPositionHandle", "yPositionHandle")}
                hs |= {e["value"] for e in c["handle remapping"]["map"]}
                if hs & encoded:
                    self.assertEqual((c["componentData"]["type"], data.get("type")), ("Label", "Value"))

    def test_palette_and_fonts(self):
        """SKY's text uses the three MPC fonts and the palette's cream, dim and one accent (or transparent)."""
        colours = {L.argb(L.CREAM), L.argb(L.DIM), L.argb(L.ACCENT)}
        texts = [c["componentData"]["data"]["textStyle"] for c in self.of_type("Label")]
        for k in {gen_skin.sky_cell_kind(i) for i in range(16)}:
            texts += [w["componentData"]["data"]["textStyle"] for w in self.defs[k]["componentsData"]
                      if w["componentData"]["type"] == "Label"]
        for st in texts:
            self.assertIn(st["font"]["name"], ("Titillium Web", "Nexa", "Roboto"))
            self.assertTrue(st["colour"] in colours or st["colour"].startswith("00"), st["colour"])


if __name__ == "__main__":
    unittest.main()
