// SPDX-License-Identifier: GPL-3.0-only
// Third Planet: Export chords, the piece's progression written to the MPC as a progression file (progression.h).
//
// The audio thread posts a snapshot (post); the MIDI out port's thread, which always runs, writes it (service):
//   <MPC Documents>/Progressions/Third Planet/TP <Piece> <n>.progression
// n the first number from 1 whose file is not there yet, so nothing is overwritten; the progression's name in the
// file is the file's name ("TP <Piece> <n>": the MPC keys its list by name). The internal drive's "MPC Documents"
// is found in /proc/mounts: the first mount point not under /media that has it (on the MPC: /nvme). Written to a
// .tmp beside it, then renamed. What happened is a short text with a serial that moves on (resultSerial,
// resultText), for the CHORDS page.
//
// The state is plain arrays and atomics, nothing with a destructor (tests/no_atexit.sh: the MPC ends its process
// with the plugin loaded).
#pragma once

#include <cstdint>

#include "progression.h"

namespace tp::prog {

constexpr int kResultMax = 32;   // incl. NUL: the MPC's label shows 31 bytes

// Audio thread: the snapshot to write. False (and nothing happens) while the one before is still waiting or being
// written. No allocation, no locks, no I/O.
bool post(const Progression& p);

// Any other thread, often (the MIDI out port's, each round): writes a posted snapshot, else returns at once.
void service();

// The results: a serial that moves on with each (0 before the first), and the latest one's text ("" before it).
// resultText may run on any thread; out: kResultMax.
uint32_t resultSerial();
void resultText(char* out);

// (tests) The "MPC Documents" folder to use instead of the one /proc/mounts names; nullptr: /proc/mounts again.
void setDocumentsDir(const char* dir);
// (tests) The mount table to read instead of /proc/mounts; nullptr: /proc/mounts again.
void setMountsFile(const char* path);

} // namespace tp::prog
