// SPDX-License-Identifier: GPL-3.0-only
// Third Planet: Export chords, the file written off the audio thread (progression_file.h).
#include "progression_file.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <sys/stat.h>

namespace tp::prog {

namespace {

// The mailbox: one snapshot. kIdle -> (audio thread) kFilling -> kPosted -> (writer) kWriting -> kIdle.
enum : int { kIdle, kFilling, kPosted, kWriting };
std::atomic<int> gState{kIdle};
Progression gBox;

// The result: its text under a sequence count (odd while it is written; a reader retries if it moved), and a serial.
constexpr int kResultWords = kResultMax / 4;
std::atomic<uint32_t> gResultSeq{0};
std::atomic<uint32_t> gResultText[kResultWords];
std::atomic<uint32_t> gSerial{0};

// (tests) the documents folder instead of /proc/mounts'
constexpr int kPathMax = 512;
char gOverride[kPathMax];
std::atomic<bool> gHaveOverride{false};
char gMounts[kPathMax];
std::atomic<bool> gHaveMounts{false};

char gJson[kJsonMax];   // (the writer's: only service() uses it, on one thread at a time)

void publish(const char* text)
{
    uint32_t w[kResultWords] = {};
    std::memcpy(w, text, strnlen(text, kResultMax - 1));
    const uint32_t s0 = gResultSeq.load();
    gResultSeq.store(s0 + 1);
    for (int i = 0; i < kResultWords; ++i) gResultText[i].store(w[i]);
    gResultSeq.store(s0 + 2);
    gSerial.fetch_add(1);
}

bool isDir(const char* path)
{
    struct stat st;
    return ::stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

// A /proc/mounts field with its octal escapes (a space is \040) undone, into out (kPathMax).
void unescape(const char* s, size_t n, char* out)
{
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < (size_t)kPathMax; ++i)
    {
        if (s[i] == '\\' && i + 3 < n && s[i + 1] >= '0' && s[i + 1] <= '3' && s[i + 2] >= '0' && s[i + 2] <= '7' &&
            s[i + 3] >= '0' && s[i + 3] <= '7')
        {
            out[o++] = (char)((s[i + 1] - '0') * 64 + (s[i + 2] - '0') * 8 + (s[i + 3] - '0'));
            i += 3;
        }
        else
            out[o++] = s[i];
    }
    out[o] = 0;
}

// The internal "MPC Documents" into out (kPathMax): the override, or the first mount point not under /media that
// has one. False: none.
bool documentsDir(char* out)
{
    if (gHaveOverride.load(std::memory_order_acquire))
    {
        std::snprintf(out, kPathMax, "%s", gOverride);
        return isDir(out);
    }
    FILE* f = std::fopen(gHaveMounts.load(std::memory_order_acquire) ? gMounts : "/proc/mounts", "r");
    if (!f) return false;
    char line[1024], mount[kPathMax];
    bool found = false;
    while (!found && std::fgets(line, sizeof line, f))
    {
        const char* a = std::strchr(line, ' ');   // (device, mount point, type, ...)
        if (!a) continue;
        ++a;
        const char* b = std::strchr(a, ' ');
        if (!b) continue;
        unescape(a, (size_t)(b - a), mount);
        if (std::strncmp(mount, "/media", 6) == 0 && (mount[6] == 0 || mount[6] == '/')) continue;   // (USB, SD)
        const int n = std::snprintf(out, kPathMax, "%s%sMPC Documents", mount,
                                    mount[0] && mount[std::strlen(mount) - 1] == '/' ? "" : "/");
        found = n > 0 && n < kPathMax && isDir(out);
    }
    std::fclose(f);
    return found;
}

// mkdir -p of dir's parts after its first `from` characters (which exist).
bool makeDirs(char* dir, size_t from)
{
    for (size_t i = from + 1;; ++i)
    {
        const char c = dir[i];
        if (c != '/' && c != 0) continue;
        dir[i] = 0;
        const bool ok = ::mkdir(dir, 0755) == 0 || errno == EEXIST;
        dir[i] = c;
        if (!ok) return false;
        if (c == 0) return isDir(dir);
    }
}

bool exists(const char* path)
{
    struct stat st;
    return ::stat(path, &st) == 0;
}

// Writes p; the result's text into msg (kResultMax).
void write(Progression& p, char* msg)
{
    char dir[kPathMax], path[kPathMax], tmp[kPathMax + 8];
    if (p.numChords <= 0)
    {
        std::snprintf(msg, kResultMax, "Export failed: no chords");
        return;
    }
    if (!documentsDir(dir))
    {
        std::snprintf(msg, kResultMax, "Export failed: no MPC Documents");
        return;
    }
    const size_t docs = std::strlen(dir);
    if (std::snprintf(dir + docs, kPathMax - docs, "/Progressions/Third Planet") >= (int)(kPathMax - docs) ||
        !makeDirs(dir, docs))
    {
        std::snprintf(msg, kResultMax, "Export failed: could not write");
        return;
    }
    char base[kNameMax];
    std::snprintf(base, sizeof base, "%s", p.name);
    for (int n = 1; n <= 9999; ++n)
    {
        std::snprintf(p.name, sizeof p.name, "%s %d", base, n);
        if (std::snprintf(path, sizeof path, "%s/%s.progression", dir, p.name) >= (int)sizeof path) break;
        if (exists(path)) continue;
        const size_t len = toJson(p, gJson, sizeof gJson);
        std::snprintf(tmp, sizeof tmp, "%s.tmp", path);
        FILE* f = len > 0 ? std::fopen(tmp, "wb") : nullptr;
        bool ok = f != nullptr;
        if (f)
        {
            ok = std::fwrite(gJson, 1, len, f) == len;
            ok = std::fclose(f) == 0 && ok;   // (no fsync: this thread sends MIDI out too, and must not wait on the disk)
        }
        if (ok && std::rename(tmp, path) == 0)
        {
            std::snprintf(msg, kResultMax, "Saved %s", p.name);
            return;
        }
        if (f) std::remove(tmp);
        break;
    }
    std::snprintf(msg, kResultMax, "Export failed: could not write");
}

} // namespace

bool post(const Progression& p)
{
    int idle = kIdle;
    if (!gState.compare_exchange_strong(idle, kFilling, std::memory_order_acq_rel)) return false;
    gBox = p;
    gState.store(kPosted, std::memory_order_release);
    return true;
}

void service()
{
    int posted = kPosted;
    if (gState.load(std::memory_order_acquire) != kPosted ||
        !gState.compare_exchange_strong(posted, kWriting, std::memory_order_acq_rel))
        return;
    char msg[kResultMax];
    write(gBox, msg);
    publish(msg);
    gState.store(kIdle, std::memory_order_release);
}

uint32_t resultSerial() { return gSerial.load(std::memory_order_acquire); }

void resultText(char* out)
{
    out[0] = 0;
    for (int tries = 0; tries < 8; ++tries)
    {
        const uint32_t s0 = gResultSeq.load();
        if (s0 & 1u) continue;
        uint32_t w[kResultWords];
        for (int i = 0; i < kResultWords; ++i) w[i] = gResultText[i].load();
        if (gResultSeq.load() != s0) continue;
        std::memcpy(out, w, sizeof w);
        out[kResultMax - 1] = 0;
        return;
    }
}

void setDocumentsDir(const char* dir)
{
    if (!dir)
    {
        gHaveOverride.store(false, std::memory_order_release);
        return;
    }
    std::snprintf(gOverride, sizeof gOverride, "%s", dir);
    gHaveOverride.store(true, std::memory_order_release);
}

void setMountsFile(const char* path)
{
    if (!path)
    {
        gHaveMounts.store(false, std::memory_order_release);
        return;
    }
    std::snprintf(gMounts, sizeof gMounts, "%s", path);
    gHaveMounts.store(true, std::memory_order_release);
}

} // namespace tp::prog
