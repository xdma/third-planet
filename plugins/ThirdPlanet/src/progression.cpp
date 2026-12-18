// SPDX-License-Identifier: GPL-3.0-only
// Third Planet: the piece's progression as an MPC progression file (progression.h).
#include "progression.h"

#include <cstdio>
#include <cstring>

extern "C" {
#include "nachtfahrt/dsp/amb.h"
}

namespace tp::prog {

namespace {

const char* const kNotes[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

bool isAlnum(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

// Appends to out (cap incl. NUL); false once it no longer fits.
struct Out
{
    char* p;
    size_t cap, n;
    bool ok;
    void add(const char* s)
    {
        const size_t k = std::strlen(s);
        if (!ok || n + k + 1 > cap) { ok = false; return; }
        std::memcpy(p + n, s, k);
        n += k;
        p[n] = 0;
    }
    void str(const char* s)   // a JSON string of printable ASCII (the names are; anything else is dropped)
    {
        add("\"");
        char one[3] = {0, 0, 0};
        for (; *s; ++s)
        {
            const char c = *s;
            if (c < 0x20 || c > 0x7E) continue;
            if (c == '"' || c == '\\') { one[0] = '\\', one[1] = c; }
            else { one[0] = c, one[1] = 0; }
            add(one);
        }
        add("\"");
    }
    void num(int v)
    {
        char b[16];
        std::snprintf(b, sizeof b, "%d", v);
        add(b);
    }
};

} // namespace

const char* scaleName(int mode)
{
    switch (mode)
    {
    case MODE_IONIAN: return "Major";
    case MODE_DORIAN: return "Dorian";
    case MODE_PHRYGIAN: return "Phrygian";
    case MODE_LYDIAN: return "Lydian";
    case MODE_MIXOLYDIAN: return "Mixolydian";
    case MODE_AEOLIAN: return "Natural Minor";
    case MODE_PENT_MAJ: return "Pentatonic Major";
    case MODE_PENT_MIN: return "Pentatonic Minor";
    default: return "Major";
    }
}

void toMpcName(const char* fm1, char* out)
{
    int n = 0;
    const char* s = fm1 ? fm1 : "";
    if (*s >= 'A' && *s <= 'G')
    {
        out[n++] = *s++;
        if (*s == '#' || *s == 'b') out[n++] = *s++;
    }
    else
    {
        out[0] = 0;
        return;
    }
    // (the suffix: letters and digits only, at most six, and never starting with b, B or #, which the MPC would
    // read as part of the note: none of the FM-1's suffixes does)
    int k = 0;
    for (; *s && *s != '/' && k < 6; ++s)
        if (isAlnum(*s)) out[n++] = *s, ++k;
    out[n] = 0;
}

size_t toJson(const Progression& p, char* out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (p.numChords <= 0) return 0;
    Out o{out, cap, 0, true};
    o.add("{\n    \"progression\": {\n        \"name\": ");
    o.str(p.name);
    o.add(",\n        \"rootNote\": ");
    o.str(kNotes[((p.key % 12) + 12) % 12]);
    o.add(",\n        \"scale\": ");
    o.str(scaleName(p.mode));
    o.add(",\n        \"recordingOctave\": ");
    o.num(kRecordingOctave);
    o.add(",\n        \"chords\": [\n");
    const int count = p.numChords < kMaxChords ? p.numChords : kMaxChords;
    for (int i = 0; i < count; ++i)
    {
        const Chord& c = p.chords[i];
        char name[kChordNameMax];
        toMpcName(c.name, name);
        if (!name[0]) std::snprintf(name, sizeof name, "%s", kNotes[((c.root % 12) + 12) % 12]);
        o.add("            { \"name\": ");
        o.str(name);
        o.add(", \"role\": ");
        o.str(i == 0 ? "Root" : "Normal");
        o.add(", \"notes\": [");
        const int base = 12 * (kRecordingOctave + 2) + ((c.root % 12) + 12) % 12;   // octave 2: MIDI 48
        int last = -1;
        bool first = true;
        for (int k = 0; k < c.numNotes && k < kMaxNotes; ++k)
        {
            int note = base + c.notes[k];
            while (note <= last) note += 12;   // (ascending, no duplicates)
            if (note > 127) break;
            last = note;
            if (!first) o.add(", ");
            first = false;
            o.num(note);
        }
        if (first) o.num(base);   // (a chord with no notes: its root)
        o.add(i + 1 < count ? "] },\n" : "] }\n");
    }
    o.add("        ]\n    }\n}\n");
    return o.ok ? o.n : (out[0] = 0, 0);
}

} // namespace tp::prog
