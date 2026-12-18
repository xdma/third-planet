// SPDX-License-Identifier: GPL-3.0-only
// Third Planet: the piece's progression as an MPC progression file (MPC OS 3.11, the "chord-progressions"
// format: one JSON object with a name, a root note, a scale, a recording octave and the chords, each a name, a pad
// colour role and its MIDI notes). Pure: fixed buffers, no heap, no I/O, so it can be filled on the audio thread
// and written out by a worker.
#pragma once

#include <cstddef>

namespace tp::prog {

constexpr int kMaxChords = 8;        // the Chords page's slots
constexpr int kMaxNotes = 8;
constexpr int kNameMax = 48;         // incl. NUL
constexpr int kChordNameMax = 16;    // incl. NUL
constexpr int kRecordingOctave = 2;  // the MPC's octave numbering: MIDI 48 is C2
constexpr size_t kJsonMax = 4096;

struct Chord
{
    char name[kChordNameMax];  // the FM-1's name ("Em7", "Csus4"); written as the MPC reads names (see toMpcName)
    int root;                  // its root's pitch class, 0..11
    int numNotes;
    int notes[kMaxNotes];      // semitones above the root, ascending, the first 0
};

struct Progression
{
    char name[kNameMax];       // the name in the MPC's list (and the file's name)
    int key;                   // the piece's root, 0..11
    int mode;                  // the engine's MODE_* (amb.h)
    int numChords;
    Chord chords[kMaxChords];
};

// The MPC's scale name for the engine's mode: Major, Dorian, Phrygian, Lydian, Mixolydian, Natural Minor,
// Pentatonic Major, Pentatonic Minor; "Major" for anything else.
const char* scaleName(int mode);

// A chord name as the MPC parses it: the note (a letter, then # or b), then a suffix of at most six ASCII letters
// and digits. The FM-1's flats and sharps are kept; other characters are dropped. out: kChordNameMax.
void toMpcName(const char* fm1, char* out);

// The file's text, NUL-terminated, in out (kJsonMax). Returns its length, 0 if there is nothing to write (no
// chords) or it does not fit. The chords are voiced from MIDI 48 + their root (octave 2), the first chord's role
// Root, the others Normal.
size_t toJson(const Progression& p, char* out, size_t cap);

} // namespace tp::prog
