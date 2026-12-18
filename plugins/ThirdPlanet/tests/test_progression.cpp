// SPDX-License-Identifier: GPL-3.0-only
// The MPC progression file Third Planet writes (src/progression.h):
//   1. the engine's modes map onto the MPC's scale names (an unknown name would silently be Major);
//   2. chord names are cut the way the MPC parses them (note, then at most six letters and digits);
//   3. the JSON has the five fields, the first chord Root and the rest Normal, notes ascending from octave 2;
//   4. nothing is written for no chords, and a buffer too small gives 0 and an empty string;
//   5. the writer (progression_file.h), in a folder of its own: "MPC Documents/Progressions/Third Planet/" made,
//      "TP <Piece> <n>.progression" with n counting up and the name inside equal to the file's, nothing left as .tmp;
//      a second press while one waits is ignored; no MPC Documents, no chords and an unwritable folder each say so;
//      every result fits the MPC's 31 bytes; the internal drive found in a mount table (/media's drives skipped, an
//      escaped space in a mount point read). (Set TP_KEEP=<dir> to keep the first file written there, for a schema
//      check.)
//   c++ -std=c++17 -O2 -pthread -I plugins/ThirdPlanet/src plugins/ThirdPlanet/tests/test_progression.cpp \
//       plugins/ThirdPlanet/src/progression.cpp plugins/ThirdPlanet/src/progression_file.cpp \
//       -o plugins/ThirdPlanet/build/tests/test_progression
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

#include "progression.h"
#include "progression_file.h"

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

std::string slurp(const std::string& path)
{
    std::ifstream f(path);
    std::stringstream b;
    b << f.rdbuf();
    return b.str();
}
bool there(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}
std::string result()
{
    char t[tp::prog::kResultMax];
    tp::prog::resultText(t);
    return t;
}

// The writer, in a folder of its own.
void writer(const tp::prog::Progression& p)
{
    using namespace tp::prog;
    const char* tmp = std::getenv("TMPDIR");
    std::string root = std::string(tmp && *tmp ? tmp : "/tmp") + "/tp_progXXXXXX";
    if (!::mkdtemp(&root[0])) { CHECK(false, "mkdtemp"); return; }
    const std::string docs = root + "/MPC Documents", dir = docs + "/Progressions/Third Planet";

    setDocumentsDir(docs.c_str());   // (not there yet)
    uint32_t serial = resultSerial();
    CHECK(serial == 0 && result().empty(), "no result before the first");
    service();
    CHECK(resultSerial() == serial, "nothing posted, nothing done");
    CHECK(post(p), "post");
    CHECK(!post(p), "a second press while one waits is ignored");
    service();
    CHECK(resultSerial() == ++serial && result() == "Export failed: no MPC Documents", "%s", result().c_str());

    ::mkdir(docs.c_str(), 0755);
    for (int n = 1; n <= 3; ++n)
    {
        CHECK(post(p), "post %d", n);
        service();
        const std::string name = "TP Phaedra " + std::to_string(n), file = dir + "/" + name + ".progression";
        CHECK(resultSerial() == ++serial && result() == "Saved " + name, "%d: %s", n, result().c_str());
        CHECK(there(file) && !there(file + ".tmp"), "%s", file.c_str());
        const std::string j = slurp(file);
        CHECK(j.find("\"name\": \"" + name + "\"") != std::string::npos, "the name inside is the file's: %s", j.c_str());
        CHECK(j.find("\"role\": \"Root\"") != std::string::npos && j.back() == '\n', "the whole file");
        if (n == 1 && std::getenv("TP_KEEP"))
            std::ofstream(std::string(std::getenv("TP_KEEP")) + "/" + name + ".progression") << j;
    }
    ::unlink((dir + "/TP Phaedra 2.progression").c_str());   // (a gap: the first free number)
    CHECK(post(p), "post");
    service();
    CHECK(result() == "Saved TP Phaedra 2", "%s", result().c_str());
    CHECK(post(p), "post");
    service();
    CHECK(result() == "Saved TP Phaedra 4", "%s", result().c_str());

    Progression none = p;
    none.numChords = 0;
    CHECK(post(none), "post");
    service();
    CHECK(result() == "Export failed: no chords", "%s", result().c_str());

    if (::geteuid() != 0)   // (root writes anyway)
    {
        ::chmod(dir.c_str(), 0555);
        CHECK(post(p), "post");
        service();
        CHECK(result() == "Export failed: could not write", "%s", result().c_str());
        ::chmod(dir.c_str(), 0755);
    }

    Progression longest = p;   // (the longest name a result can carry: cut, still NUL-terminated, within 31 bytes)
    std::snprintf(longest.name, sizeof longest.name, "TP %s", "A Name Far Too Long For The Screen");
    CHECK(post(longest), "post");
    service();
    CHECK(result().size() <= (size_t)kResultMax - 1 && result().rfind("Saved TP A Name", 0) == 0, "%s", result().c_str());
    setDocumentsDir(nullptr);

    // The mount table: a USB drive under /media (skipped, though it has the folder), then the internal drive, whose
    // mount point has a space (\040 in the table).
    const std::string usb = root + "/media/usb", nvme = root + "/my nvme";
    std::string mk = "mkdir -p '" + usb + "/MPC Documents' '" + nvme + "/MPC Documents'";
    CHECK(std::system(mk.c_str()) == 0, "mkdir");
    const std::string mounts = root + "/mounts";
    std::ofstream(mounts) << "/dev/root / ext4 rw 0 0\n/dev/sda1 /media/usb vfat rw 0 0\n"
                          << "/dev/nvme0n1p1 " << root << "/my\\040nvme ext4 rw 0 0\n";
    setMountsFile(mounts.c_str());
    CHECK(post(p), "post");
    service();
    CHECK(result() == "Saved TP Phaedra 1" && there(nvme + "/MPC Documents/Progressions/Third Planet/TP Phaedra 1.progression"),
          "the internal drive: %s", result().c_str());
    std::ofstream(mounts) << "/dev/sda1 /media/usb vfat rw 0 0\n";
    CHECK(post(p), "post");
    service();
    CHECK(result() == "Export failed: no MPC Documents", "only a USB drive: %s", result().c_str());
    setMountsFile(nullptr);

    std::string rm = "rm -rf '" + root + "'";
    CHECK(std::system(rm.c_str()) == 0, "clean up");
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

    std::snprintf(p.name, sizeof p.name, "TP Phaedra");   // (as the plugin posts it: the writer adds the number)
    writer(p);

    if (fails) { std::printf("%d failures\n", fails); return 1; }
    std::printf("test_progression: all passed\n");
    return 0;
}
