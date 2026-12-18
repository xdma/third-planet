#!/usr/bin/env python3
"""Generates Third Planet's MPC skin into plugins/ThirdPlanet/skins/.

    python3 plugins/ThirdPlanet/tools/gen_skin.py

The pages come from ui.json through the SDK's own generator (tools/gen_ui.py). This script then adds the
status line across the top of every page and moves the 4 x 4 grid down to make room for it, adds the PATTERN
page's steps and accents under its four knobs, builds the LAYERS page (Mute, Solo, Nudge, Shake a layer, and
where each note layer sounds, as a word),
and builds SKY, the star-chart page (spec 8.1), as the first tab: SKY, PLAY, LAYERS, then ui.json's pages.
SKY's art comes from gen_art.py and its geometry from layout.py; its Q-Links are MAIN's 16 controls.
A control of a parameter that a build does not have (OPTIONAL: Link, TP_LINK) is an empty slot in that build.
The status line is live text: `Label` widgets of type Value bound to the plugin's display parameters
(src/ThirdPlanet.cpp, kDispPad on) and to Piece, with `Name` labels as captions. (A `Label` of
type Text did not render on the MPC in Kolo's device check, so there is no fixed text.)

With skins/ present the SDK build copies it and no longer runs gen_ui.py, so rerun this script after a
change to ui.json or to the parameters, and commit skins/. It needs build/params.json, which every
build writes. Standard library only.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_art  # noqa: E402
import layout as L  # noqa: E402

PLUGIN = os.path.normpath(os.path.join(HERE, ".."))
ROOT = os.path.normpath(os.path.join(PLUGIN, "..", ".."))
GEN_UI = os.path.join(ROOT, "deps", "mpc-plugin-sdk", "tools", "gen_ui.py")
PARAMS = os.path.join(PLUGIN, "build", "params.json")
OUT = os.path.join(PLUGIN, "skins")

# Colours (AARRGGBB): the cyan kit's accent, white values, the generator's grey captions.
ACCENT, TEXT, MUTED = "ff19c6e0", "fff1efe8", "ff8a8a8c"

# The grid: gen_ui puts its rows at these tops; they move down under the status line. The Q-Link
# columns start below the line too, and their 38 px "Q" badge (drawn in the top-left corner of the
# focused column) stays clear of the first row.
OLD_ROWS = (45, 196, 346, 497)
NEW_ROWS = (104, 234, 364, 494)
QLINK_Y, QLINK_H = 64, 560
SLOT_H = 107   # gen_ui's slot height
# A Q-Link column's rectangle fits its own controls (validate.py: no rectangle cuts through a control, and its gaps
# are even): the badge's 38 px above the first row, and below the last row as much as a full column leaves on the
# 628 px page (validate.py allows 12 px between the gaps).
QLINK_TOP_GAP, QLINK_BOTTOM_GAP = 38, 27

# The status line, by parameter name (indices come from params.json).
CAPTION_Y, CAPTION_H, VALUE_Y, VALUE_H = 2, 24, 26, 36
STATUS = [
    # (parameter, caption?, bounds x, width, colour)
    ("Piece", True, 23, 300, TEXT),
    ("Chord", True, 343, 300, ACCENT),
    ("Pad", True, 663, 420, TEXT),      # (wide: it also says when another instance plays)
    ("Hold status", False, 1093, 90, ACCENT),
    ("Lock status", False, 1183, 90, ACCENT),
]


def text_style(height, style, colour, case="Original"):
    return {"version": 1, "font": {"version": 1, "name": "Titillium Web", "style": style, "height": float(height)},
            "colour": colour, "justification": "left verticallyCentred", "case": case}


def label(name, kind, index, bounds, style):
    return {
        "version": 2,
        "componentData": {"version": 1, "name": name, "type": "Label",
                          "data": {"version": 1, "textStyle": style, "type": kind,
                                   "handleName": "Parameter %d" % index}},
        "handle remapping": {"version": 1, "map": []},
        "bounds": {"version": 1, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show",
                   "whenVisible": "Always", "boundsType": "Absolute", "bounds": bounds},
    }


def status_line(index_of):
    out = []
    for name, caption, x, w, colour in STATUS:
        i = index_of[name]
        if caption:
            out.append(label("status caption " + name, "Name", i, "%d %d %d %d" % (x, CAPTION_Y, w, CAPTION_H),
                             text_style(22, "Regular", MUTED, "Upper Case")))
        out.append(label("status " + name, "Value", i, "%d %d %d %d" % (x, VALUE_Y, w, VALUE_H),
                         text_style(32, "Bold", colour)))
    return out


def move_row(bounds):
    """A control, or a part of one (a switch's segments sit inside its slot), moves with its row."""
    x, y, w, h = (int(v) for v in bounds.split())
    for old, new in zip(OLD_ROWS, NEW_ROWS):
        if old <= y and y + h <= old + SLOT_H:
            return "%d %d %d %d" % (x, y + new - old, w, h)
    sys.exit("gen_skin: a control at y %d (h %d) is in no row of gen_ui's grid %s; update OLD_ROWS" % (y, h, OLD_ROWS))


def entry(name, ctype, data, bounds, focus="No"):
    return {
        "version": 2,
        "componentData": {"version": 1, "name": name, "type": ctype, "data": data},
        "handle remapping": {"version": 1, "map": []},
        "bounds": {"version": 1, "acceptsHWFocus": focus, "showWhenDataModelInvalid": "Show",
                   "whenVisible": "Always", "boundsType": "Absolute", "bounds": bounds},
    }


def png_copy(out, *names):
    kit = os.path.join(PLUGIN, "build", "ui-kit-cyan")
    for f in names:
        shutil.copy(os.path.join(kit, f), os.path.join(out, f))


def button(name, handle, x, y, on="button_on.png", off="button_off.png", w=120, h=44):
    """A Button straight on a parameter. Nothing may lie over it: a label over a button takes its touches (seen
    on the MPC, 3.10.1), so its caption goes beside it."""
    return entry(name, "Button", {"version": 2, "onImage": on, "offImage": off, "buttonId": 1, "numButtonsInGroup": 1,
                                  "handleName": handle, "gestureBehaviour": "Instant"},
                 "%d %d %d %d" % (x, y, w, h), "Yes")


def caption(name, text, handle, bounds, colour=TEXT, height=22, centred=True):
    """A caption: a `Name` label showing `text` (WithName), since a `Label` of type Text does not render."""
    st = text_style(height, "SemiBold", colour, "Upper Case")
    if centred:
        st["justification"] = "horizontallyCentred verticallyCentred"
    return entry(name, "Label", {"version": 1, "textStyle": st, "type": "Name",
                                 "handleName": "WithName[%s]/%s" % (text, handle)}, bounds)


ONE_SHOT = re.compile(r"^(Forget|Next chord|New chords|Shake all|Reset piece|Nudge .+|Shake .+|Export chords)$")


# LAYERS: a column a layer, as PERFORM's keys and the layers' buttons held: Mute and Solo (switches), Nudge and
# Shake (one-shots). Space has no mute or solo on the FM-1.
LAYERS = [("DRONE", "Drone"), ("SEQ", "Seq"), ("LEAD", "Lead"), ("SEQ 2", "Seq 2"), ("ATMOS", "Atmos"),
          ("SPACE", "Space")]
LAYER_X0, LAYER_DX, LAYER_Y0, LAYER_DY = 46, 206, 112, 116
LAYER_OUTS = ("Drone", "Seq", "Lead", "Seq 2")   # the note layers: each has an out (Sound, MIDI, Both)
# The layers' buttons are the kit's two-way segment (120 x 56: at least 48 px each way for a finger; the kit's own
# button is 44 px high), the caption under each.
LAYER_BUTTON = ("seg2_on.png", "seg2_off.png", 120, 56)

# The MIDI signal (v1.1 design 5): while Play is on, a note layer whose out is MIDI or Both shows a small still
# signal going out to the right of its name, so the page says which layers are playing other instruments. One switch:
# False leaves the signal out of the skin.
MIDI_SIGNAL = True
SIGNAL_DX = 92    # from the column's x: just right of the (centred) title text, well clear of the next column


def midi_signal(pname, out, play, x, y):
    """The signal of one layer: one picture per out choice it shows for (MIDI, Both), each hidden unless the out is at
    that choice and Play is on (IndexedEnabling). Written in the one form measured to be drawn on MPC OS 3.11 (an
    8-frame 64 x 30 "animated" film strip naming the out in its handleName; its frame never advances there, so the
    frames are all the same still picture). Pictures of other sizes and frame counts, Regular ones included, were
    measured not to be drawn on this page. y is the middle of the title's line."""
    w, h, frames = L.ASSETS["signal.png"]
    out_choices = ("Sound", "MIDI", "Both")
    comps = []
    for k in (1, 2):
        e = entry("signal %s %s" % (pname, out_choices[k]), "Image",
                  {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": "signal.png", "numFrames": frames,
                   "handleName": out, "animated": True},
                  "%d %d %d %d" % (x, y - h // 2, w, h))
        e["bounds"]["version"] = 2
        e["bounds"]["additionalInvalidatingHandles"] = ["IndexedEnabling/%d/%d/%s" % (k, len(out_choices), out),
                                                        "IndexedEnabling/1/2/%s" % play]
        comps.append(e)
    return comps


def layers_tab(p, template, have):
    comps = []
    for c, (title, pname) in enumerate(LAYERS):
        x = LAYER_X0 + c * LAYER_DX
        rows = ["Mute", "Solo", "Nudge", "Shake"] if pname != "Space" else ["Nudge", "Shake"]
        first = p("%s %s" % (rows[0], pname))
        comps.append(caption("layer " + pname, title, first, "%d %d 120 30" % (x, LAYER_Y0 - 40), ACCENT, 24))
        if MIDI_SIGNAL and pname in LAYER_OUTS and "%s out" % pname in have:
            comps += midi_signal(pname, p("%s out" % pname), p("Play"), x + SIGNAL_DX, LAYER_Y0 - 40 + 15)
        for r, what in enumerate(rows if pname != "Space" else [None, None] + rows):
            if what is None:
                continue
            h = p("%s %s" % (what, pname))
            y = LAYER_Y0 + r * LAYER_DY
            on, off, bw, bh = LAYER_BUTTON
            comps.append(button("%s %s" % (what, pname), h, x, y, on, off, bw, bh))
            comps.append(caption("%s %s cap" % (what, pname), what, h, "%d %d 120 30" % (x, y + bh + 4)))
        if pname in LAYER_OUTS and "%s out" % pname in have:   # where the layer sounds, as a word (it is set on the PLAY page and the layer's own)
            h = p("%s out" % pname)
            y = LAYER_Y0 + 4 * LAYER_DY - 6
            comps.append(caption("out %s cap" % pname, "OUT", h, "%d %d 50 30" % (x, y), MUTED, 22, False))
            comps.append(entry("out " + pname, "Label", {"version": 1, "textStyle": text_style(22, "SemiBold", TEXT),
                                                         "type": "Value", "handleName": h}, "%d %d 70 30" % (x + 50, y)))
    return {"version": 1, "tabName": "LAYERS", "fnKeyIndex": 0, "fnKeySubIndex": 0,
            "componentDefinition": dict(template, componentsData=comps), "qlinkBoundsData": []}


# PATTERN: below the four knobs from ui.json, the lane's 16 steps and their 16 accents (the white keys, and a black
# key held with one, on the FM-1's Pattern page). A step is the kit's four-way segment at its own size (56 x 56), 16
# across to the right edge of the knob row; each row starts below the Q-Link rectangles of the knobs.
STEP_X0, STEP_DX, STEP_W, STEP_H = 46, 76, 56, 56
STEP_ROWS = (("STEPS", "Step", 292), ("ACCENTS", "Accent", 452))


def pattern_steps(p):
    comps = []
    for title, pname, y in STEP_ROWS:
        comps.append(caption("pattern " + pname, title, p(pname + " 1"), "%d %d 400 30" % (STEP_X0, y - 40), MUTED, 22,
                             False))
        for st in range(16):
            x = STEP_X0 + st * STEP_DX
            h = p("%s %d" % (pname, st + 1))
            comps.append(button("%s %d" % (pname, st + 1), h, x, y, "seg4_on.png", "seg4_off.png", STEP_W, STEP_H))
            comps.append(caption("%s %d cap" % (pname, st + 1), str(st + 1), h, "%d %d %d 28" % (x, y + STEP_H + 4, STEP_W),
                                 MUTED, 22))
    return comps


# ---- Parameters by id ----
# params.json carries no ids (host_sim writes "id": null), so the display parameters are found by their fixed order
# from d_pad on (src/ThirdPlanet.cpp, enum Disp) and each one's name is checked. Controls are looked up by name
# below d_pad.
DISPLAY = ([("d_pad", "Pad"), ("d_chord", "Chord"), ("d_hold", "Hold status"), ("d_lock", "Lock status"),
            ("d_section", "Section"), ("d_phrase", "Phrase bar"), ("d_evolve", "Evolve chance"),
            ("d_next", "Next"), ("d_next_in", "Next chord in"), ("d_prog", "Progression"),
            ("d_ring", "Chord ring")]
           + [("d_slot%d" % i, "Slot %d" % i) for i in range(1, 9)]
           + [("d_slotname%d" % i, "Slot chord %d" % i) for i in range(1, 9)]
           + [("d_px%d" % i, "Particle %d X" % i) for i in range(1, L.PUCKS + 1)]
           + [("d_py%d" % i, "Particle %d Y" % i) for i in range(1, L.PUCKS + 1)]
           + [("d_planet%d" % i, "Planet %d" % i) for i in range(1, 6)]
           + [("d_log%d" % i, "Log line %d" % i) for i in range(1, 4)]
           + [("d_drift%d" % i, "Filter drift %d" % i) for i in range(1, 6)]
           + [("d_density", "Density drift"), ("d_step", "Step playing"), ("d_ext", "Clock"),
              ("d_source", "Harmony source"), ("d_solo", "Solo status"), ("d_log1hot", "Log line 1 hot"),
              ("d_tempo", "Tempo text"), ("d_export", "Export status")])
# Display parameters added at the end since the link baseline (tests/link_null.sh runs this script on its parameters,
# which end before them): absent, they are left out, and so is what shows them.
OPTIONAL_DISPLAY = {"d_export"}


def parameter_maps(plist):
    """(controls by name, display parameters by id), both as indices."""
    by_index = {p["index"]: p["name"] for p in plist}
    pad = min(p["index"] for p in plist if p["name"] == DISPLAY[0][1])
    controls = {}
    for p in plist:
        if p["index"] < pad:
            if p["name"] in controls:
                sys.exit("gen_skin: two controls are named %r" % p["name"])
            controls[p["name"]] = p["index"]
    display = {}
    for k, (pid, name) in enumerate(DISPLAY):
        if pid in OPTIONAL_DISPLAY and pad + k not in by_index and all(
                q in OPTIONAL_DISPLAY for q, _ in DISPLAY[k:]):
            break
        if by_index.get(pad + k) != name:
            sys.exit("gen_skin: parameter %d should be %s (%r) but is %r; update DISPLAY"
                     % (pad + k, pid, name, by_index.get(pad + k)))
        display[pid] = pad + k
    return controls, display


# ---- SKY (spec 8.1) ----

CREAM, DIM, RED = L.argb(L.CREAM), L.argb(L.DIM), L.argb(L.ACCENT)
CENTRED = "horizontallyCentred verticallyCentred"

# The bottom strip: MAIN's 16 controls in 4 groups of 4, group g on the g-th knob row from the top (Q-Links 13-16,
# 9-12, 5-8, 1-4), the same knobs as on the old MAIN page. (strip name, parameter, overlay)
SKY_STRIP = [
    ("FILTER", "Filter", "knob overlay bipolar"), ("EVOLVE", "Evolve", "knob overlay"),
    ("MOTION", "Motion", "knob overlay"), ("DRIFT", "Drift", "menu overlay"),
    ("ENERGY", "Energy", "knob overlay bipolar"), ("WET", "Wet", "knob overlay bipolar"),
    ("SWEEP", "Sweep", "knob overlay"), ("VOLUME", "Volume", "knob overlay"),
    ("DRONE", "Drone", "knob overlay"), ("SEQ", "Sequence", "knob overlay"),
    ("LEAD", "Lead", "knob overlay"), ("SEQ 2", "Sequence 2", "knob overlay"),
    ("PIECE", "Piece", "menu overlay"), ("TEMPO", "Tempo", "knob overlay"),
    ("ROOT", "Root", "menu overlay"), ("MODE", "Mode", "menu overlay"),
]
SKY_OVERLAYS = ("knob overlay", "knob overlay bipolar", "menu overlay")
SKY_CELL = {"knob overlay": "sky knob", "knob overlay bipolar": "sky knob bipolar", "menu overlay": "sky menu"}


def sky_cell_kind(i):
    """The component definition of strip cell i: its overlay's, at its width (the cells differ in width)."""
    return "%s %d" % (SKY_CELL[SKY_STRIP[i][2]], L.STRIP_CELL_WS[i])


def sky_qlink(i):
    """The Q-Link (1..16) of strip cell i: group g on knob row g from the top."""
    g, k = divmod(i, 4)
    return 13 - 4 * g + k


def sky_qlink_bounds():
    """One rectangle per group, in bank order (RowTopDown: bank 1 is Q-Links 13-16, the first group)."""
    m = 4
    return [L.rect_str((x - m, y - m, w + 2 * m, h + 2 * m)) for x, y, w, h in L.STRIP_GROUPS]


def sky_cell_rect(i):
    """A strip cell's touch area: its name and its value."""
    x, y, w, _ = L.STRIP_NAMES[i]
    vx, vy, vw, vh = L.STRIP_VALUES[i]
    return (x, y, w, vy + vh - y)


def style(height, weight, colour, just="left verticallyCentred", case="Original"):
    st = text_style(height, weight, colour, case)
    st["justification"] = just
    return st


def text(name, kind, handle, rect, st):
    """A Label: kind "Value" shows the handle's display text, "Name" its name (WithName[...] for fixed text)."""
    return entry(name, "Label", {"version": 1, "textStyle": st, "type": kind, "handleName": handle}, L.rect_str(rect))


def image(name, file, rect, frames=None, handle=None):
    """A Regular image at its native size, or a film strip whose frame follows handle."""
    if frames is None:
        data = {"version": 2, "imageType": "Regular", "colour": "0", "image": file}
    else:
        data = {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": file, "numFrames": frames,
                "handleName": handle}
    return entry(name, "Image", data, L.rect_str(rect))


def sky_cell_definitions():
    """The strip's value cell (Kolo's value label): a tap focuses its Q-Link bank, a double tap or Enter opens the
    overlay, the data wheel changes it. The name label lies under it, outside the component. One definition per
    overlay and cell width used."""
    defs = []
    h = L.STRIP_VALUE_Y + L.STRIP_VALUE_H - L.STRIP_NAME_Y
    vy = L.STRIP_VALUE_Y - L.STRIP_NAME_Y
    kinds = {}
    for i, (_, _, overlay) in enumerate(SKY_STRIP):
        kinds.setdefault(sky_cell_kind(i), (overlay, L.STRIP_CELL_WS[i]))
    for key, (overlay, w) in kinds.items():
        actions = [{"version": 1, "onAction": on, "handler": handler, "handleName": "Data", "additionalData": extra}
                   for on, handler, extra in (("Mouse Down", "Q-Link", ""), ("Double Click", "Show Overlay", overlay),
                                              ("Enter Pressed", "Show Overlay", overlay))]
        focus = entry("focus", "Focus", {"version": 1, "backgroundColour": "14" + CREAM[2:], "outlineColour": RED,
                                         "backgroundInset": 2.0, "outlineThickness": 1.0}, "0 0 %d %d" % (w, h))
        focus["bounds"]["whenVisible"] = "WhenFocussed"
        value = entry("value", "Label", {"version": 1,
                                         "textStyle": style(L.STRIP_VALUE_SIZE, "SemiBold", CREAM, CENTRED),
                                         "type": "Value", "handleName": "Data"},
                      "0 %d %d %d" % (vy, w, L.STRIP_VALUE_H))
        clear = {"version": 1, "colour": "00000000", "image": ""}
        defs.append({"key": key, "value": {
            "version": 2, "actions": actions, "backgroundData": {"version": 1, "focussed": clear, "unfocussed": clear},
            "ignoreMousePresses": False, "disableCoarseDataWheel": False, "componentsData": [focus, value]}})
    return defs


def sky_tab(c, d):
    """SKY, bottom of the z-order first. c: control indices by name; d: display parameter indices by id."""
    P = lambda i: "Parameter %d" % i
    # The static background in pieces around the outer pad: no image under a puck (R22).
    comps = [image("background " + f[len("bg_sky_"):-len(".png")], f, r) for f, r in L.SKY_BG.items()]
    # The particles (R12, R23): pucks 1-2 are the Sequence on the inner orbit, 3-4 Sequence 2 on the outer.
    # Parked pucks sit at (0.5, 0.5), behind the disc.
    for i in range(1, L.PUCKS + 1):
        pad = L.ORBIT_INNER if i <= L.PUCKS // 2 else L.ORBIT_OUTER
        comps.append(entry("puck %d" % i, "XYPad", {"version": 1, "xPositionHandle": P(d["d_px%d" % i]),
                                                     "yPositionHandle": P(d["d_py%d" % i]), "image": "puck.png"},
                           L.rect_str(pad)))
    comps.append(image("disc", "disc.png", L.DISC))
    comps.append(image("ring", "ring.png", L.RING, L.ASSETS["ring.png"][2], P(d["d_ring"])))
    comps.append(text("chord", "Value", P(d["d_chord"]), L.CHORD_TEXT, style(36, "Bold", CREAM, CENTRED)))
    # The constellation.
    for i in range(8):
        comps.append(image("slot %d" % (i + 1), "star.png", L.SLOT_STARS[i], L.ASSETS["star.png"][2],
                           P(d["d_slot%d" % (i + 1)])))
        comps.append(text("slot chord %d" % (i + 1), "Value", P(d["d_slotname%d" % (i + 1)]), L.SLOT_LABELS[i],
                          style(18, "SemiBold", CREAM, CENTRED)))
    # The left column (its captions ARC, PHRASE, NEXT, LOG are in the background).
    comps += [
        text("section", "Value", P(d["d_section"]), L.ARC_VALUE, style(30, "Bold", CREAM)),
        image("phrase", "phrase.png", L.PHRASE_STRIP, L.ASSETS["phrase.png"][2], P(d["d_phrase"])),
        text("evolve", "Value", P(d["d_evolve"]), L.EVOLVE_TEXT, style(20, "Regular", CREAM)),
        text("next chord", "Value", P(d["d_next"]), L.NEXT_CHORD, style(32, "Bold", CREAM)),
        text("next in", "Value", P(d["d_next_in"]), L.NEXT_IN, style(20, "Regular", CREAM)),
        text("progression", "Value", P(d["d_prog"]), L.NEXT_PROG, style(20, "Regular", DIM)),
    ]
    for i in range(3):
        comps.append(text("log %d" % (i + 1), "Value", P(d["d_log%d" % (i + 1)]), L.LOG_LINES[i],
                          style(20, "Regular", CREAM)))
    # The newest line while it is new (2 s): the plugin sends it here and blanks the cream one, so one shows.
    comps.append(text("log 1 hot", "Value", P(d["d_log1hot"]), L.LOG_LINES[0], style(20, "Regular", RED)))
    # The right column: the five planets and their names.
    for i, name in enumerate(L.PLANET_NAMES):
        h = P(d["d_planet%d" % (i + 1)])
        comps.append(image("planet %d" % (i + 1), "planet.png", L.PLANETS[i], L.ASSETS["planet.png"][2], h))
        comps.append(text("planet %d name" % (i + 1), "Name", "WithName[%s]/%s" % (name, h), L.PLANET_LABELS[i],
                          style(18, "SemiBold", DIM)))
    # The bottom strip: each name under its cell (a label drawn over a control takes its touches).
    for i, (title, pname, overlay) in enumerate(SKY_STRIP):
        comps.append(text("strip %s name" % title.lower(), "Name", "WithName[%s]/%s" % (title, P(c[pname])),
                          L.STRIP_NAMES[i], style(L.STRIP_NAME_SIZE, "SemiBold", DIM, CENTRED)))
    for i, (title, pname, overlay) in enumerate(SKY_STRIP):
        cell = entry("strip " + title.lower(), sky_cell_kind(i), {"version": 1, "handleName": "Data"},
                     L.rect_str(sky_cell_rect(i)), "Yes")
        cell["handle remapping"]["map"] = [{"key": "Data", "value": P(c[pname])}]
        cell["bounds"]["showWhenDataModelInvalid"] = "Hide"
        comps.append(cell)
    # The header.
    hy, hh = 8, 40
    comps += [
        text("title shostak", "Name", "WithName[SHOSTAK]/%s" % P(c["Piece"]), (24, hy, 110, hh),
             style(24, "Bold", RED)),
        text("title third planet", "Name", "WithName[· THIRD PLANET]/%s" % P(c["Piece"]), (132, hy, 220, hh),
             style(24, "Regular", CREAM)),
        text("piece", "Value", P(c["Piece"]), (372, hy, 210, hh), style(26, "SemiBold", CREAM)),
        text("tempo", "Value", P(d["d_tempo"]), (592, hy, 116, hh), style(26, "SemiBold", CREAM)),   # "96 BPM" or "EXT"
        text("root", "Value", P(c["Root"]), (708, hy, 44, hh), style(26, "SemiBold", CREAM, "right verticallyCentred")),
        text("mode", "Value", P(c["Mode"]), (760, hy, 136, hh), style(26, "SemiBold", CREAM)),
        text("hold", "Value", P(d["d_hold"]), (900, hy, 66, hh), style(22, "Bold", RED)),
        text("lock", "Value", P(d["d_lock"]), (968, hy, 66, hh), style(22, "Bold", RED)),
        text("solo", "Value", P(d["d_solo"]), (1036, hy, 66, hh), style(22, "Bold", RED)),
        text("source", "Value", P(d["d_source"]), (1104, hy, 152, hh), style(20, "SemiBold", DIM, "right verticallyCentred")),
    ]
    # Last, the cover: a blank Name label over the orbits, so a finger moves no puck (spike run 4).
    comps.append(text("cover", "Name", "WithName[ ]/%s" % P(d["d_source"]), L.COVER,
                      style(10, "Regular", "00000000")))
    clear = {"version": 1, "colour": L.argb(L.BG), "image": ""}
    return {"version": 1, "tabName": "SKY", "fnKeyIndex": 0, "fnKeySubIndex": 0,
            "componentDefinition": {"version": 2, "actions": [],
                                    "backgroundData": {"version": 1, "focussed": clear, "unfocussed": clear},
                                    "ignoreMousePresses": False, "disableCoarseDataWheel": False,
                                    "componentsData": comps},
            "qlinkBoundsData": sky_qlink_bounds()}


def sky_qlinks(c):
    m = {"Q-Link %d" % n: -1 for n in range(1, 17)}
    for i, (_, pname, _) in enumerate(SKY_STRIP):
        m["Q-Link %d" % sky_qlink(i)] = c[pname]
    return {"Tab": 1, "SubTab": 1, "Bank Direction": "RowTopDown", "Q-Links": m}


# Parameters only some builds have (src/tp_features.h): in a build without one, its ui.json control is an empty
# slot, so the skin is the one before it, byte for byte (tests/link_null.sh).
# CHORDS: Export chords' result, under its button (rows 3 and 4 are free): "Saved TP Phaedra 1", or why not; and under
# it, in grey, the hint the result has no room for: the MPC reads its Progressions folder only at start-up.
EXPORT_STATUS_H = 40
EXPORT_STATUS_INSET = 15   # (in line with the control's own name and value)
EXPORT_STATUS_Y = NEW_ROWS[1] + SLOT_H + QLINK_BOTTOM_GAP + 4   # (row 3, below the Q-Link rectangle of rows 1-2)
EXPORT_HINT = "New files show after a restart"   # (a caption, upper case; the MPC reads Progressions only at start-up)


def export_status(chords, handle):
    """The status label under the Export chords control, from its column to the page's right edge (a Value label of
    the display parameter `handle`); nothing if the page has no Export chords."""
    ctl = next((c for c in chords if c["componentData"]["name"] == "Export chords"), None)
    if ctl is None:
        return []
    x = int(ctl["bounds"]["bounds"].split()[0]) + EXPORT_STATUS_INSET
    right = max(sum(int(v) for v in c["bounds"]["bounds"].split()[0:3:2]) for c in chords)
    return [entry("export status", "Label", {"version": 1, "textStyle": text_style(24, "SemiBold", ACCENT),
                                             "type": "Value", "handleName": handle},
                  "%d %d %d %d" % (x, EXPORT_STATUS_Y, right - x, EXPORT_STATUS_H)),
            caption("export hint", EXPORT_HINT, handle, "%d %d %d 30" % (x, EXPORT_STATUS_Y + EXPORT_STATUS_H, right - x),
                    MUTED, 22, False)]


# The layers' outs are in every build of this tree; only the link baseline's parameter list lacks them, which
# tests/link_null.sh runs this script on, to show that they are all that the skin gained.
OPTIONAL = {"Link", "Export chords"} | {"%s out" % n for n in LAYER_OUTS}


def ui_for(plist, ui_path, tmpdir):
    """ui.json, or a copy of it in tmpdir with the controls of OPTIONAL parameters this build lacks emptied."""
    have = {q["name"] for q in plist}
    ui = json.load(open(ui_path))
    changed = False
    for pg in ui["pages"]:
        for k, ctl in enumerate(pg["controls"]):
            if isinstance(ctl, dict) and ctl.get("param") in OPTIONAL and ctl["param"] not in have:
                pg["controls"][k] = "empty"
                changed = True
    if not changed:
        return ui_path
    path = os.path.join(tmpdir, "ui.json")
    with open(path, "w") as f:
        json.dump(ui, f, indent=2)
    return path


def qlink_rects(page, rects):
    """gen_ui's Q-Link rectangles (one a column), each cut to the rows its column fills in ui.json. ui.json as
    written, not a build's copy (ui_for): a build without an OPTIONAL parameter has the same rectangles."""
    out = []
    for col, r in enumerate(rects):
        x, _, w, _ = r.split()
        rows = [i // 4 for i, c in enumerate(page["controls"]) if i % 4 == col and isinstance(c, dict)]
        top, bottom = QLINK_Y, QLINK_Y + QLINK_H
        if rows:
            top = NEW_ROWS[min(rows)] - QLINK_TOP_GAP
            bottom = NEW_ROWS[max(rows)] + SLOT_H + QLINK_BOTTOM_GAP
        out.append("%s %d %s %d" % (x, top, w, bottom - top))
    return out


def main():
    if not os.path.isfile(PARAMS):
        sys.exit("gen_skin: build the plugin first (no %s)" % PARAMS)
    params = json.load(open(PARAMS))
    plist = params["params"]
    index_of, disp = parameter_maps(plist)
    index_of.update({name: disp[pid] for pid, name in DISPLAY[:4]})   # the status line's own four
    for name, *_ in STATUS:
        if name not in index_of:
            sys.exit("gen_skin: no parameter named %r in params.json" % name)
    for _, pname, _ in SKY_STRIP:
        if pname not in index_of:
            sys.exit("gen_skin: no control named %r in params.json" % pname)

    with tempfile.TemporaryDirectory() as tmp, tempfile.TemporaryDirectory() as uitmp:
        ui_path = ui_for(plist, os.path.join(PLUGIN, "ui.json"), uitmp)
        subprocess.run([sys.executable, GEN_UI, "--params", PARAMS, "--ui", ui_path,
                        "--out", tmp, "--kit-cache", os.path.join(PLUGIN, "build"), "--quiet"], check=True)
        tui = json.load(open(os.path.join(tmp, "TUI.json")))
        pages = {pg["name"]: pg for pg in json.load(open(os.path.join(PLUGIN, "ui.json")))["pages"]}
        for tab in tui["pageData"]["tabs"]:
            comps = tab["componentDefinition"]["componentsData"]
            for c in comps:
                c["bounds"]["bounds"] = move_row(c["bounds"]["bounds"])
            comps.extend(status_line(index_of))
            tab["qlinkBoundsData"] = qlink_rects(pages[tab["tabName"]], tab["qlinkBoundsData"])
        p = lambda n: "Parameter %d" % index_of[n]
        tabs = tui["pageData"]["tabs"]
        names = [t["tabName"] for t in tabs]
        pat = tabs[names.index("PATTERN")]["componentDefinition"]["componentsData"]
        pat[:] = [c for c in pat if not c["componentData"]["name"].startswith("status")] + pattern_steps(p) + status_line(index_of)
        if "d_export" in disp:
            chords = tabs[names.index("CHORDS")]["componentDefinition"]["componentsData"]
            chords.extend(export_status([c for c in chords if not c["componentData"]["name"].startswith("status")],
                                        "Parameter %d" % disp["d_export"]))
        layers = layers_tab(p, tabs[0]["componentDefinition"], index_of)
        layers["componentDefinition"]["componentsData"].extend(status_line(index_of))
        # SKY uses gen_ui's overlays and the choice texts of MAIN's menus, which other pages must still bring.
        pd = tui["pageData"]
        defs = pd["componentDefinitions"]["localComponentDefinitions"]
        missing = set(SKY_OVERLAYS) - {e["key"] for e in defs}
        if missing:
            sys.exit("gen_skin: gen_ui no longer writes %s; SKY's strip needs them" % sorted(missing))
        defs.extend(sky_cell_definitions())
        # A choice's names, for whatever overlay its cell opens: the knob overlay and the data wheel step through them
        # and show the name (no_menu_overlays: no cell opens the menu overlay on the MPC).
        repl = {e["key"] for e in pd["replacementStrings"]}
        for _, pname, _ in SKY_STRIP:
            key = "Parameter %d" % index_of[pname]
            q = next(q for q in plist if q["index"] == index_of[pname])
            if q.get("kind") == "choice" and q.get("choices") and key not in repl:
                pd["replacementStrings"].append({"key": key, "value": q["choices"]})
        tabs[:] = [sky_tab(index_of, disp), tabs[0], layers] + tabs[1:]
        for i, t in enumerate(tabs):
            t["fnKeyIndex"] = i
        png_copy(tmp, "seg2_on.png", "seg2_off.png", "seg4_on.png", "seg4_off.png")
        gen_art.generate(tmp)
        ql_path = os.path.join(tmp, "Q-Links.json")
        ql = json.load(open(ql_path))
        # gen_ui numbered its map by its own tab order (names); renumber it by the final order.
        by_name = {names[e["Tab"] - 1]: e for e in ql["Screen Mode Q-Links"]["map"]}
        blank = {"Q-Link %d" % (i + 1): -1 for i in range(16)}
        m = []
        for i, t in enumerate(tabs):
            if t["tabName"] == "SKY":
                e = sky_qlinks(index_of)
            elif t["tabName"] in by_name:
                e = by_name[t["tabName"]]
            else:
                e = {"Tab": 0, "SubTab": 1, "Bank Direction": "Column", "Q-Links": dict(blank)}
            e["Tab"] = i + 1
            m.append(e)
        ql["Screen Mode Q-Links"]["map"] = m
        # (no one-shot on a Q-Link: a knob turned would fire it again and again as it goes back to Off)
        one_shot = {index_of[n] for n in index_of if ONE_SHOT.match(n) and index_of[n] < disp["d_pad"]}
        for e in m:
            for k, v in e["Q-Links"].items():
                if v in one_shot:
                    e["Q-Links"][k] = -1
        with open(ql_path, "w") as f:
            json.dump(ql, f, indent=4)
        if os.path.isdir(OUT):
            shutil.rmtree(OUT)
        shutil.copytree(tmp, OUT)
        no_menu_overlays(defs)
        with open(os.path.join(OUT, "TUI.json"), "w") as f:
            f.write(restore_overlay_versions(json.dumps(tui, indent=2), os.path.join(tmp, "TUI.json")))
            f.write("\n")
    print("gen_skin: wrote %s (%d pages)" % (OUT, len(tui["pageData"]["tabs"])))

def no_menu_overlays(defs):
    """Open the knob overlay where gen_ui opens the menu overlay. Measured on MPC OS 3.10 and 3.11: a menu overlay
    on a VST2 parameter opens with one blank row, even with replacementStrings for it (Akai's own skins never use
    those; their menus list the entries their native parameters carry). The knob overlay shows the choice's name
    and steps through the choices with the wheel or a drag."""
    n = 0
    for d in defs:
        for a in d["value"].get("actions", []):
            if a.get("handler") == "Show Overlay" and a.get("additionalData", "").endswith("menu overlay"):
                a["additionalData"] = a["additionalData"][:-len("menu overlay")] + "knob overlay"
                n += 1
    if n == 0:
        sys.exit("gen_skin: no control opens the menu overlay any more; remove no_menu_overlays()")


OVERLAY_HEAD = re.compile(r'("type": "(\w+Overlay)",\s*"data": \{\s*)((?:"version": \d+,\s*)+)')


def restore_overlay_versions(text, gen_ui_tui):
    """Put back the duplicate "version" keys of the overlay widgets' data (the widget's own version, then its
    overlay base's), as gen_ui writes them and as Akai's own skins carry them; json.load keeps only the last one.
    The pairs are read from gen_ui's own TUI.json, per overlay type."""
    heads = {}
    for m in OVERLAY_HEAD.finditer(open(gen_ui_tui).read()):
        versions = re.findall(r'"version": (\d+)', m.group(3))
        if heads.setdefault(m.group(2), versions) != versions:
            sys.exit("gen_skin: gen_ui writes two version headers for %s" % m.group(2))

    def fix(m):
        versions = heads.get(m.group(2))
        if versions is None:
            sys.exit("gen_skin: no version header from gen_ui for %s" % m.group(2))
        indent = re.search(r'\n([ ]*)$', m.group(1)).group(1)
        return m.group(1) + "".join('"version": %s,\n%s' % (v, indent) for v in versions)

    out, n = OVERLAY_HEAD.subn(fix, text)
    if n == 0:
        sys.exit("gen_skin: no overlay widget in TUI.json")
    return out


if __name__ == "__main__":
    main()
