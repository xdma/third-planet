// SPDX-License-Identifier: GPL-3.0-only
// The MPC progression file Third Planet writes (src/progression.h):
//   1. the engine's modes map onto the MPC's scale names (an unknown name would silently be Major);
//   2. chord names are cut the way the MPC parses them (note, then at most six letters and digits);
//   3. the JSON has the five fields, the first chord Root and the rest Normal, notes ascending from octave 2;
//   4. nothing is written for no chords, and a buffer too small gives 0 and an empty string.
//   c++ -std=c++17 -O2 -I plugins/ThirdPlanet/src plugins/ThirdPlanet/tests/test_progression.cpp \
//       plugins/ThirdPlanet/src/progression.cpp -o plugins/ThirdPlanet/build/tests/test_progression
#include <cstdio>
#include <cstring>
#include <string>

#include "progression.h"

extern "C" {
#include "nachtfahrt/dsp/amb.h"
}

namespace {

int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); fails++; } } while (0)

std::string name(const char* fm1)
{
    char b[tp::prog::kChordNameMax];
    tp::prog::toMpcName(fm1, b);
    return b;
}

} // namespace

int main()
{
    using namespace tp::prog;
    CHECK(std::strcmp(scaleName(MODE_IONIAN), "Major") == 0, "Ionian");
    CHECK(std::strcmp(scaleName(MODE_AEOLIAN), "Natural Minor") == 0, "Aeolian");
    CHECK(std::strcmp(scaleName(MODE_MIXOLYDIAN), "Mixolydian") == 0, "Mixolydian");
    CHECK(std::strcmp(scaleName(MODE_PENT_MIN), "Pentatonic Minor") == 0, "Pent min");
    CHECK(std::strcmp(scaleName(99), "Major") == 0, "unknown");

    CHECK(name("Em7") == "Em7", "%s", name("Em7").c_str());
    CHECK(name("BbM7") == "BbM7", "%s", name("BbM7").c_str());
    CHECK(name("C#m7b5") == "C#m7b5", "%s", name("C#m7b5").c_str());
    CHECK(name("C7sus4") == "C7sus4", "%s", name("C7sus4").c_str());
    CHECK(name("Cmaj7sus4") == "Cmaj7su", "cut to six: %s", name("Cmaj7sus4").c_str());
    CHECK(name("Dm(add9)") == "Dmadd9", "punctuation dropped: %s", name("Dm(add9)").c_str());
    CHECK(name("Am/C") == "Am", "%s", name("Am/C").c_str());
    CHECK(name("") == "", "empty");
    CHECK(name("?") == "", "not a note");

    Progression p{};
    std::snprintf(p.name, sizeof p.name, "TP Phaedra 1");
    p.key = 2, p.mode = MODE_AEOLIAN, p.numChords = 2;
    p.chords[0] = {"Dm7", 2, 4, {0, 7, 10, 15}};
    p.chords[1] = {"BbM7", 10, 4, {0, 7, 11, 16}};
    char out[kJsonMax];
    const size_t n = toJson(p, out, sizeof out);
    const std::string j(out);
    CHECK(n == j.size() && n > 0, "length");
    CHECK(j.find("\"name\": \"TP Phaedra 1\"") != std::string::npos, "name: %s", out);
    CHECK(j.find("\"rootNote\": \"D\"") != std::string::npos, "root");
    CHECK(j.find("\"scale\": \"Natural Minor\"") != std::string::npos, "scale");
    CHECK(j.find("\"recordingOctave\": 2") != std::string::npos, "octave");
    CHECK(j.find("{ \"name\": \"Dm7\", \"role\": \"Root\", \"notes\": [50, 57, 60, 65] }") != std::string::npos,
          "chord 1: %s", out);
    CHECK(j.find("{ \"name\": \"BbM7\", \"role\": \"Normal\", \"notes\": [58, 65, 69, 74] }") != std::string::npos,
          "chord 2: %s", out);

    Progression none{};
    CHECK(toJson(none, out, sizeof out) == 0 && out[0] == 0, "no chords, no file");
    char small[64];
    CHECK(toJson(p, small, sizeof small) == 0 && small[0] == 0, "too small");

    if (fails) { std::printf("%d failures\n", fails); return 1; }
    std::printf("test_progression: all passed\n");
    return 0;
}
