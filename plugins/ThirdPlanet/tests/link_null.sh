#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# The default-path proof: with Link Off and every layer's out on Sound (the defaults), Third Planet is the link
# baseline exactly. (First written for Harmony Link; re-baselined for 1.1's MIDI out per layer, see "Since 1.1".)
#
# tests/link_null.cpp (this tree's file, unchanged) plays one deterministic 90 s script into the plugin through its
# VST entry and records the audio, the saved project, the host notifications and the final parameter values, over
# the base's parameters. The parameters added since are left out by their ids, exactly these: "link" (inserted
# after Sync, TP_LINK=1 only) and "drone_out", "seq_out", "lead_out", "seq2_out" (appended after the base's last
# control, Accent 16, in every build). The script never writes them. It is built three ways:
#   (a) the link baseline at d31f2a8 (git archive): tp-screen, the Sync start on the bar line (T-1745) and Sync
#       across a loop jump (T-1757);
#   (b) this tree with TP_LINK=0 (compiled out);
#   (c) this tree with TP_LINK=1 (compiled in, Link Off).
# The base already has T-1745, so there is no exception for plays mid-bar (some of the script's plays are):
#   - (a) = (b) byte for byte: audio, saved project, notifications and final values;
#   - (a) = (c) byte for byte too, since 1.1: audio, saved project, notifications and final values. (Until then the
#     controls' notifications could come some blocks apart: the plugin's mirror walk, ThirdPlanet.cpp mirror(), steps
#     through the controls by a growing stride from where it last sent, and an inserted control shifted it. The walk
#     now goes over the base's controls only. The per-section report of (a) against (c) is kept: it says where a
#     difference lies, and its largest shift must read 0 blocks);
#   - (a) run twice gives the same bytes (the harness is deterministic);
#   - no build notifies the host about a parameter outside the base's (with Link Off and the outs on Sound, Link
#     and the outs stay silent);
#   - the real plugin built three ways (SDK build.py, native): params.json (b) = (a) plus exactly the four outs
#     (choices Sound, MIDI, Both; default Sound), right after the base's last control (Accent 16), so no control of
#     the base moves (Third Planet 1.0 is public: the MPC keeps automation and Q-Link assignments by index), and
#     (c) = (b) plus exactly the parameter "Link", right after "Sync"; every other parameter identical (its index
#     higher by the ones added before it);
#   - gen_skin.py run on (b)'s params.json, in a copy of the project, writes the skins/ it writes on the base's
#     params.json plus the outs' controls and nothing else (see below), and the committed skins/ is that skin.
#
# Since 1.1 (MIDI out per layer), what changed in this proof and why:
#   - the saved project is compared without the four outs' entries (by id, as "link" always was): the base cannot
#     have them. Everything else in it, the FM-1's project blob included (where the engine's own MIDI switch,
#     P_MIDI, is saved: on, the FM-1's default, as in the base; with every layer on Sound the plugin leaves it as
#     it is), is compared byte for byte as before;
#   - params.json (b) can no longer equal (a): it is (a) plus the four outs, checked parameter by parameter;
#   - the skin on (b) can no longer equal the skin on the base's parameters byte for byte: the outs have controls
#     (and, until they were appended at the review of 1.1, the parameters after Pad base moved up by four). The
#     check is now: the same image files; and TUI.json
#     and Q-Links.json equal once (b)'s parameter numbers are put back into the base's and everything bound to an
#     out is taken away (the outs' controls on PLAY, DRONE, LEAD and SEQ 2, their words and MIDI signals on LAYERS,
#     their menu texts, their Q-Links); the widget definitions are compared as a set (the generator lists them in
#     the order the pages first use them, and the three-way switch is now first used on PLAY). The base's
#     parameters go through this tree's gen_skin.py, which leaves an absent out's slot empty (OPTIONAL there).
# Since 1.1 (Export chords), two more parameters, both appended: the control "Export chords" (id export_chords, last
# of the controls) and the display parameter "Export status" (d_export, last of all). Each is left out the same way:
#   - the harness counts export_chords as added (by id, as the outs) and d_export as a display past the base's (by
#     its name); the saved project is compared without both entries (by id); nothing is exported, so neither may
#     ever be notified (d_export is never sent while it is 0, its rest);
#   - params.json (b) is (a) plus the outs, plus Export chords right before the first display parameter (Pad), plus
#     Export status at the end, each checked field by field;
#   - the skin: what is bound to Export chords or Export status (its button and the status under it, on CHORDS) is
#     taken away like an out's controls, and the parameters renumbered past both.
# Nothing else is relaxed: audio, notifications and final values are compared exactly as before.
# (No self-test that the proof can see Link on: Link does nothing yet. The later tasks add one.)
# The plugin's own build/ is left with the default build (Link compiled out, = (b)), rebuilt last; the committed skins/ is
# never touched.
#   plugins/ThirdPlanet/tests/link_null.sh   (from the repository root; about 15 s)
set -u
cd "$(dirname "$0")/../../.." || exit 1
ROOT=$PWD
T=plugins/ThirdPlanet
B=$T/build/lnull
BASE_REV=d31f2a8
FW=deps/mpc-plugin-sdk/framework
SDK_BUILD=deps/mpc-plugin-sdk/tools/build.py
BT=$B/base/$T   # the base project, extracted
SECONDS=0
status=0
fail() { echo "FAIL: $*"; status=1; }

rm -rf "$B" && mkdir -p "$B/base" || exit 1
git archive "$BASE_REV" "$T" | tar -x -C "$B/base" || { echo "cannot extract $BASE_REV"; exit 1; }

# ---- the harness, three ways ----
harness() {   # name src [defines...]
    local name=$1 src=$2 link=
    shift 2
    [ -f "$src/link_codec.cpp" ] && link="$src/link_codec.cpp $src/link_capture.cpp"   # (not in the base; #if TP_LINK inside)
    [ -f "$src/link_worker.cpp" ] && link="$link $src/link_alsa.cpp $src/link_worker.cpp"
    [ -f "$src/midi_port.cpp" ] && link="$link $src/midi_port.cpp"   # (the MIDI out port: not in the base)
    [ -f "$src/progression_file.cpp" ] && link="$link $src/progression.cpp $src/progression_file.cpp"   # (Export chords: 1.1)
    c++ -std=c++17 -O2 "$@" -I"$src" -I"$FW" -o "$B/$name" "$T/tests/link_null.cpp" \
        "$src/app_unit.cpp" "$src/engine_unit.cpp" "$src/power.cpp" "$src/sky.cpp" $link
}
harness a "$BT/src" & pa=$!
harness b "$T/src" -DTP_LINK=0 & pb=$!
harness c "$T/src" -DTP_LINK=1 & pc=$!
wait $pa || { echo "the base harness (a) does not build"; exit 1; }
wait $pb || { echo "the harness with TP_LINK=0 (b) does not build"; exit 1; }
wait $pc || { echo "the harness with TP_LINK=1 (c) does not build"; exit 1; }

run() {   # name out
    "$B/$1" "$B/$2.bin" > "$B/$2.txt" 2> "$B/$2.err" || { cat "$B/$2.err"; echo "harness $1 failed"; exit 1; }
}
run a a; run a a2; run b b; run c c
echo "(a) $(grep '^facts' "$B/a.txt" | cut -d' ' -f2-)"
OUTS="drone_out seq_out lead_out seq2_out"
ADDED="$OUTS export_chords"   # (and d_export, a display parameter: not on the harness's "added" line, which lists controls)
[ "$(sed -n 's/^added *//p' "$B/a.txt")" = "" ] || fail "(a), the base, has parameters this proof counts as added: $(grep '^added' "$B/a.txt")"
[ "$(sed -n 's/^added *//p' "$B/b.txt")" = "$ADDED" ] || fail "(b) should add exactly '$ADDED': $(grep '^added' "$B/b.txt")"
[ "$(sed -n 's/^added *//p' "$B/c.txt")" = "link $ADDED" ] || fail "(c) should add exactly 'link $ADDED' (TP_LINK=1 did not compile Link in?): $(grep '^added' "$B/c.txt")"
grep -q '^midbar frame=-1 ' "$B/a.txt" && fail "the script has no play mid-bar: T-1745 is not exercised"

# the first difference between two outputs, by section (the sizes come from the harness's own report)
explain() {   # ref other label
    python3 -I - "$B/$1" "$B/$2" "$3" <<'EOF'
import struct, sys
ra, rb, label = sys.argv[1], sys.argv[2], sys.argv[3]
def sections(stem):
    for line in open(stem + ".txt"):
        if line.startswith("sections "):
            return {k: int(v) for k, v in (w.split("=") for w in line.split()[1:])}
A, Bs = sections(ra), sections(rb)
a, b = open(ra + ".bin", "rb").read(), open(rb + ".bin", "rb").read()
blocks = list(struct.unpack("<%dI" % (len(open(ra + ".bin.blocks", "rb").read()) // 4), open(ra + ".bin.blocks", "rb").read()))
for k in ("audio", "state", "notify", "values"):
    if A[k] != Bs[k]:
        print("  %s: the %s section is %d bytes in the reference, %d here" % (label, k, A[k], Bs[k]))
i = next((j for j in range(min(len(a), len(b))) if a[j] != b[j]), None)
if i is None:
    print("  %s: identical up to the shorter file (%d vs %d bytes)" % (label, len(a), len(b)))
    sys.exit(0)
bounds = [("audio", 0, A["audio"]), ("state", A["audio"], A["audio"] + A["state"]),
          ("notifications", A["audio"] + A["state"], A["audio"] + A["state"] + A["notify"]),
          ("values", A["audio"] + A["state"] + A["notify"], len(a))]
sec, lo = next((n, s) for n, s, e in bounds if s <= i < e)
off = i - lo
msg = "  %s: first difference at byte %d, in %s (offset %d)" % (label, i, sec, off)
if sec == "audio":
    frame, ch = off // 8, "LR"[(off // 4) % 2]
    blk, acc = 0, 0
    while blk < len(blocks) and acc + blocks[blk] <= frame:
        acc += blocks[blk]; blk += 1
    va = struct.unpack_from("<f", a, lo + off // 4 * 4)[0]; vb = struct.unpack_from("<f", b, lo + off // 4 * 4)[0]
    msg += ": frame %d (%.3f s), channel %s, block %d; %r vs %r" % (frame, frame / 44100.0, ch, blk, va, vb)
elif sec == "state":
    which = "the mid-run save" if off < A["state_mid"] else "the final save"
    o = off if off < A["state_mid"] else off - A["state_mid"]
    base = lo if off < A["state_mid"] else lo + A["state_mid"]
    if o < 12:
        msg += ": %s, its header" % which
    else:
        p, k = base + 12, 0
        n = struct.unpack_from("<I", a, base + 8)[0]
        while k < n and p + 1 + a[p] + 8 <= base + o:
            p += 1 + a[p] + 8; k += 1
        if k < n:
            msg += ": %s, parameter %d (%s)" % (which, k, a[p + 1:p + 1 + a[p]].decode())
        else:
            msg += ": %s, the extra (TP1) blob at byte %d of it" % (which, base + o - p - 4)
elif sec == "notifications":
    r = off // 12
    da = struct.unpack_from("<iif", a, lo + r * 12) if lo + r * 12 + 12 <= len(a) else None
    db = struct.unpack_from("<iif", b, lo + r * 12) if lo + r * 12 + 12 <= len(b) else None
    msg += ": notification %d, (block, index, value) %r vs %r" % (r, da, db)
else:
    k = off // 4
    msg += ": getParameter(%d) %r vs %r" % (k, struct.unpack_from("<f", a, lo + k * 4)[0],
                                            struct.unpack_from("<f", b, lo + k * 4)[0] if lo + k * 4 + 4 <= len(b) else None)
print(msg)
EOF
}
same() {   # ref other label
    if cmp -s "$B/$1.bin" "$B/$2.bin"; then echo "$3: identical ($(wc -c < "$B/$1.bin" | tr -d ' ') bytes)"
    else fail "$3: DIFFER"; cmp "$B/$1.bin" "$B/$2.bin" | head -1; explain "$1" "$2" "$3"; fi
}
same a a2 "(a) twice"
same a b "(a) base vs (b) TP_LINK=0"
same a c "(a) base vs (c) TP_LINK=1, Link Off, whole"
# (a) vs (c): audio, saved project and final values byte for byte; notifications as described at the top
python3 -I - "$B/a" "$B/c" <<'PYEOF' || status=1
import struct, sys
from collections import defaultdict
ra, rc = sys.argv[1], sys.argv[2]
def load(stem):
    txt = open(stem + ".txt").read().splitlines()
    S = next({k: int(v) for k, v in (w.split("=") for w in l.split()[1:])} for l in txt if l.startswith("sections "))
    nc = next(int(l.split()[1]) for l in txt if l.startswith("base_controls "))
    d = open(stem + ".bin", "rb").read()
    a, st = S["audio"], S["audio"] + S["state"]
    nt = st + S["notify"]
    notes = [struct.unpack_from("<iif", d, st + 12 * r) for r in range(S["notify"] // 12)]
    return nc, d[:a], d[a:st], notes, d[nt:]
NA, aa, sa, na, va = load(ra)
NC, ac, sc, nc, vc = load(rc)
ok = True
for label, x, y in (("controls (base count)", NA, NC), ("audio", aa, ac), ("saved project", sa, sc), ("final values", va, vc)):
    if x != y:
        print("FAIL: (a) base vs (c) TP_LINK=1, Link Off: the %s differ" % label); ok = False
if ok: print("(a) base vs (c) TP_LINK=1, Link Off: audio, saved project, final values identical (%d bytes)" % (len(aa) + len(sa) + len(va)))
da, dc = [n for n in na if n[1] >= NA], [n for n in nc if n[1] >= NA]
if da != dc:
    k = next((j for j in range(min(len(da), len(dc))) if da[j] != dc[j]), min(len(da), len(dc)))
    print("FAIL: (a) vs (c): display notification %d differs: %r vs %r" % (k, da[k] if k < len(da) else None, dc[k] if k < len(dc) else None)); ok = False
else: print("(a) vs (c): display notifications identical (%d)" % len(da))
def per(l):
    m = defaultdict(list)
    for b, i, v in l:
        if i < NA: m[i].append((b, v))
    return m
pa, pc = per(na), per(nc)
bad = [i for i in sorted(set(pa) | set(pc)) if [v for _, v in pa.get(i, [])] != [v for _, v in pc.get(i, [])]]
if bad:
    print("FAIL: (a) vs (c): control %d's notified values differ: %r vs %r" % (bad[0], pa.get(bad[0]), pc.get(bad[0]))); ok = False
else:
    n = sum(len(v) for v in pa.values())
    lag = max([abs(x[0] - y[0]) for i in pa for x, y in zip(pa[i], pc[i])] or [0])
    print("(a) vs (c): control notifications: the same values in the same order for every control (%d), "
          "%d blocks apart at most" % (n, lag))
    if lag != 0:
        print("FAIL: (a) vs (c): a control's notification comes in another block (the mirror walk, see the top)"); ok = False
sys.exit(0 if ok else 1)
PYEOF
for r in a b c; do
    f=$(sed -n 's/^filtered_notifications=//p' "$B/$r.err")
    [ "$f" = 0 ] || fail "($r) notified the host $f times about Link, an out or parameters past the base's"
done

# ---- params.json, the real plugin three ways ----
build() {   # project out.json [build.py args...]
    local proj=$1 out=$2
    shift 2
    python3 "$SDK_BUILD" "$proj" --target native "$@" > "$out.log" 2>&1 && cp "$proj/build/params.json" "$out" \
        || { fail "build.py $proj $*: see $out.log"; tail -5 "$out.log"; }
}
build "$BT" "$B/params_a.json"
build "$T" "$B/params_b.json" --define TP_LINK=0

# ---- skins from (b): gen_skin.py in a copy of the project (it writes beside its own tools/) ----
S=$B/skin/$T
mkdir -p "$S/build" "$B/skin/deps"
cp -R "$T/tools" "$T/ui.json" "$T/plugin.json" "$S/"
ln -s "$ROOT/deps/mpc-plugin-sdk" "$B/skin/deps/mpc-plugin-sdk"
if [ -f "$B/params_a.json" ] && [ -f "$B/params_b.json" ]; then
    # (The base's parameters through this tree's generator: the SDK's gen_ui.py moves on (1.2 drew bigger buttons
    # and lighter text), so the base's own committed skins/ is no longer the reference; its parameters are.)
    cp "$B/params_a.json" "$S/build/params.json"
    if python3 "$S/tools/gen_skin.py" > "$B/gen_skin_a.log" 2>&1; then
        mv "$S/skins" "$B/skins_a"
        cp "$B/params_b.json" "$S/build/params.json"
        if python3 "$S/tools/gen_skin.py" > "$B/gen_skin.log" 2>&1; then
            python3 -I - "$B/skins_a" "$S/skins" "$B/params_a.json" "$B/params_b.json" <<'SKINEOF' || status=1
import filecmp, json, os, re, sys
da, db, pa, pb = sys.argv[1:5]
A, Bp = (json.load(open(p))["params"] for p in (pa, pb))
OUTS = ["Drone out", "Seq out", "Lead out", "Seq 2 out"]
EXPORT = ["Export chords", "Export status"]   # (1.1: appended, the control last of the controls, the display last of all)
outs = sorted(p["index"] for p in Bp if p["name"] in OUTS)
exports = sorted(p["index"] for p in Bp if p["name"] in EXPORT)
ok = True
def fail(msg):
    global ok
    print("FAIL: skins: " + msg); ok = False
if len(outs) != 4:
    fail("(b) has %d of the four outs" % len(outs)); sys.exit(1)
if len(exports) != 2:
    fail("(b) has %d of Export chords and Export status" % len(exports)); sys.exit(1)
added = sorted(outs + exports)
def base(i):   # (b)'s parameter number in the base's, None for an added one (an out, Export chords or its status)
    return None if i in added else i - sum(1 for o in added if o < i)
for q in Bp:   # the renumbering is the parameter lists' own: every other parameter of (b) is the base's, by name
    k = base(q["index"])
    if k is not None and (k >= len(A) or A[k]["name"] != q["name"]):
        fail("(b)'s parameter %d (%s) is not the base's %s" % (q["index"], q["name"], k)); sys.exit(1)
OUT = "Parameter OUT"
def text(s):
    return re.sub(r"Parameter (\d+)\b", lambda m: OUT if base(int(m.group(1))) is None else "Parameter %d" % base(int(m.group(1))), s)
def walk(x):
    if isinstance(x, str): return text(x)
    if isinstance(x, list): return [walk(v) for v in x]
    if isinstance(x, dict): return {k: walk(v) for k, v in x.items()}
    return x
def bound(x):   # anything in it bound to an out
    return OUT in json.dumps(x)
# the image files: the same set, the same bytes
fa, fb = (sorted(f for f in os.listdir(d) if not f.endswith(".json")) for d in (da, db))
if fa != fb: fail("the image files differ: %s" % sorted(set(fa) ^ set(fb)))
for f in fa:
    if f in fb and not filecmp.cmp(os.path.join(da, f), os.path.join(db, f), shallow=False): fail("%s differs" % f)
if sorted(f for f in os.listdir(da) if f.endswith(".json")) != sorted(f for f in os.listdir(db) if f.endswith(".json")):
    fail("the JSON files differ")
# TUI.json: (b) in the base's numbers, without what is bound to an out
ta, tb = json.load(open(os.path.join(da, "TUI.json"))), walk(json.load(open(os.path.join(db, "TUI.json"))))
if bound(ta): fail("the base's skin has something bound to an out")
pd = tb["pageData"]
for t in (ta, tb):   # (the widget definitions come in the order the pages first use them: radio3 now on PLAY, before CHORDS)
    defs = t["pageData"]["componentDefinitions"]["localComponentDefinitions"]
    if len({e["key"] for e in defs}) != len(defs): fail("a widget is defined twice")
    defs.sort(key=lambda e: e["key"])
n = len(pd["replacementStrings"])
pd["replacementStrings"] = [e for e in pd["replacementStrings"] if not bound(e)]
gone = n - len(pd["replacementStrings"])
where = {}
for tab in pd["tabs"]:
    cs = tab["componentDefinition"]["componentsData"]
    keep = [c for c in cs if not bound(c)]
    if len(keep) != len(cs): where[tab["tabName"]] = len(cs) - len(keep)
    tab["componentDefinition"]["componentsData"] = keep
if bound(tb): fail("something bound to an out is left in (b)'s TUI.json outside the tabs' components and the menu texts")
if sorted(where) != ["CHORDS", "DRONE", "LAYERS", "LEAD", "PLAY", "SEQ 2"]:
    fail("the added parameters have controls on %s" % sorted(where))
if ta != tb:
    names = [t["tabName"] for t in ta["pageData"]["tabs"]]
    diff = [n for n, x, y in zip(names, ta["pageData"]["tabs"], tb["pageData"]["tabs"]) if x != y]
    fail("TUI.json differs beyond the outs' controls (tabs %s)" % (diff or "the same; elsewhere"))
# Q-Links.json: an out's Q-Link is a free one in the base
qa, qb = json.load(open(os.path.join(da, "Q-Links.json"))), json.load(open(os.path.join(db, "Q-Links.json")))
ql = 0
for e in qb["Screen Mode Q-Links"]["map"]:
    for k, v in e["Q-Links"].items():
        if v in added: ql += 1
        e["Q-Links"][k] = -1 if v < 0 or v in added else base(v)
if qa != qb: fail("Q-Links.json differs beyond the outs' Q-Links")
if ok:
    print("skins: gen_skin.py on (b) = on the base's parameters + the outs' and Export chords' controls (%s; %d menu texts, %d Q-Links), "
          "parameters renumbered" % (", ".join("%s %d" % (k, where[k]) for k in sorted(where)), gone, ql))
sys.exit(0 if ok else 1)
SKINEOF
            if diff -r "$T/skins" "$S/skins" > "$B/skins_committed.diff"; then echo "skins: the committed skins/ = gen_skin.py on (b)"
            else fail "skins: the committed skins/ is stale (rerun tools/build_variant.sh off):"; head -20 "$B/skins_committed.diff"; fi
        else fail "gen_skin.py on (b) failed: see $B/gen_skin.log"; tail -5 "$B/gen_skin.log"; fi
    else fail "gen_skin.py on (a)'s parameters failed: see $B/gen_skin_a.log"; tail -5 "$B/gen_skin_a.log"; fi
fi

build "$T" "$B/params_c.json" --define TP_LINK=1
build "$T" "$B/params_d.json"   # (last: this tree's build/ is left with the default build, Link compiled out)
if [ -f "$B/params_b.json" ] && [ -f "$B/params_d.json" ]; then
    cmp -s "$B/params_b.json" "$B/params_d.json" && echo "params.json: the default build = (b), TP_LINK=0" \
        || fail "params.json: the default build differs from (b), TP_LINK=0"
fi

if [ -f "$B/params_a.json" ] && [ -f "$B/params_b.json" ] && [ -f "$B/params_c.json" ]; then
    python3 -I - "$B/params_a.json" "$B/params_b.json" "$B/params_c.json" <<'EOF' || status=1
import json, sys
a, b, c = (json.load(open(p)) for p in sys.argv[1:4])
ok = True
def diff(x, y, label):
    """x, y: params.json dicts; the first difference, or None."""
    for k in sorted(set(x) | set(y)):
        if k != "params" and x.get(k) != y.get(k):
            return "%r is %r in (a), %r here" % (k, x.get(k), y.get(k))
    px, py = x["params"], y["params"]
    if len(px) != len(py):
        return "%d parameters in (a), %d here" % (len(px), len(py))
    for i, (p, q) in enumerate(zip(px, py)):
        if p != q:
            fields = [f for f in sorted(set(p) | set(q)) if p.get(f) != q.get(f)]
            return "parameter %d (%s) differs in %s: (a) %s, here %s" % (
                i, p.get("name"), ", ".join(fields), {f: p.get(f) for f in fields}, {f: q.get(f) for f in fields})
    return None
def without(x, k):
    """x without its parameter k, the later ones' indices one lower."""
    return dict(x, params=[dict(p, index=p["index"] - 1) if i > k and isinstance(p.get("index"), int) else p
                           for i, p in enumerate(x["params"]) if i != k])
# (b) = (a) + the four outs, appended after the base's last control (so no control of the base moves), right before
# Export chords
OUTS = ["Drone out", "Seq out", "Lead out", "Seq 2 out"]
names = [p.get("name") for p in b["params"]]
an = [p.get("name") for p in a["params"]]
k = an.index("Pad") if "Pad" in an else -1   # (the base's controls: all before its first display parameter, Pad)
if k < 1 or an[k - 1] != "Accent 16" or names[:k] != an[:k] or names[k:k + 4] != OUTS or \
        names[k + 4:k + 5] != ["Export chords"] or any(names.count(n) != 1 for n in OUTS):
    print("FAIL: params.json (b): the four outs are not exactly once each, in order, after the base's controls (to "
          "Accent 16, unmoved) and right before Export chords: %r" % names[max(k - 1, 0):k + 5]); ok = False
else:
    want = {"label": "", "display": "Sound", "default": 0.0, "automatable": True, "kind": "choice", "choices": ["Sound", "MIDI", "Both"]}
    for j, n in enumerate(OUTS):
        p = b["params"][k + j]
        got = {f: p.get(f) for f in want}
        if got != want or p.get("index") != k + j:
            print("FAIL: params.json (b): %s is %r at index %r" % (n, got, p.get("index"))); ok = False
    rest = b
    for _ in OUTS: rest = without(rest, k)
    # (1.1) Export chords: the last control (right before Pad, the first display parameter), and Export status: the
    # last parameter of all
    names = [p.get("name") for p in rest["params"]]
    e = names.index("Pad") - 1 if "Pad" in names else -1
    if e < 0 or names[e] != "Export chords" or names.count("Export chords") != 1 or names[-1] != "Export status" or \
            names.count("Export status") != 1:
        print("FAIL: params.json (b): Export chords is not the last control, or Export status not the last parameter: %r, %r"
              % (names[max(e, 0)], names[-1])); ok = False
    else:
        want = {"Export chords": {"label": "", "display": "Off", "default": 0.0, "automatable": False, "kind": "bool",
                                  "choices": ["Off", "On"]},
                "Export status": {"label": "", "display": " ", "default": 0.0, "automatable": False, "kind": "float",
                                  "choices": []}}
        for j in (e, len(names) - 1):
            p = rest["params"][j]
            got = {f: p.get(f) for f in want[p["name"]]}
            if got != want[p["name"]]:
                print("FAIL: params.json (b): %s is %r" % (p["name"], got)); ok = False
        rest = without(without(rest, len(names) - 1), e)
    # (1.1) the plugin's version number: 1100 here, 1000 in the base
    if rest.get("version") != 1100:
        print("FAIL: params.json (b): version is %r, not 1100" % rest.get("version")); ok = False
    rest = dict(rest, version=a.get("version"))
    d = diff(a, rest, "(b)")
    if d: print("FAIL: params.json (b) without the outs and Export chords vs (a): " + d); ok = False
    elif ok: print("params.json (b) = (a) + %s at %d..%d (after Accent 16), + Export chords (last control) and Export status "
                   "(last): %d + 6 parameters" % (", ".join(OUTS), k, k + 3, len(a["params"])))
a = b   # (c) against (b): Link is all that TP_LINK=1 adds
names = [p.get("name") for p in c["params"]]
if names.count("Link") != 1:
    print("FAIL: params.json (c) has %d parameters named Link, not exactly 1 (%d parameters, (b) %d)" % (
        names.count("Link"), len(names), len(a["params"]))); ok = False
else:
    k = names.index("Link")
    if k == 0 or names[k - 1] != "Sync":
        print("FAIL: params.json (c): Link is parameter %d, after %r, not right after Sync" % (k, names[k - 1] if k else None)); ok = False
    if c["params"][k].get("index") != k:
        print("FAIL: params.json (c): Link's index is %r, not %d" % (c["params"][k].get("index"), k)); ok = False
    d = diff(a, without(c, k), "(c)")
    if d: print("FAIL: params.json (c) without Link vs (b): " + d); ok = False
    elif ok:
        print("params.json (c) = (b) + Link at %d (after Sync): %r" % (k, {f: v for f, v in c["params"][k].items() if f != "index"}))
sys.exit(0 if ok else 1)
EOF
fi

echo "($SECONDS s)"
if [ $status -eq 0 ]; then echo "LINK NULL PASSED"; else echo "LINK NULL FAILED"; fi
exit $status
