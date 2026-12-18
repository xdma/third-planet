// SPDX-License-Identifier: GPL-3.0-only
// MIDI out per layer, without the plugin (src/midi_out.h, src/midi_port.h; docs/v1.1-design.md section 3):
//   1. the filter of the engine's MIDI out: with every layer on Sound nothing passes; a layer on MIDI or Both passes
//      its note-ons, the note-offs of notes that went out and CC 123, on its channel; clock, transport, channels
//      5..16 and every other message are dropped;
//   2. the ring: order kept, a full ring refuses (counted, and every note asked to be let go);
//   3. a layer back on Sound: a note-off for each of its notes still on, then CC 123; the engine's CC 123 the same;
//   4. the feedback guard: a note sent is dropped once when it comes back within 60 ms on its channel with its
//      velocity; not after that, not twice, not on another channel or with another velocity (the player's repeated
//      key), and nothing is dropped with nothing sent; CC 123 never; a note-off is dropped only after its note-on
//      was (with no echo coming back, the player's release of a note a layer also lets go is never lost), and a
//      power-on or the owner's removal forgets the note-ons dropped;
//   5. the port against a fake ALSA sequencer: the client "Third Planet", the port "Out" (read + subscribe read),
//      each event as ALSA's note-on, note-off or controller event with its channel, direct to the subscribers;
//      a busy sequencer (-EAGAIN) loses nothing and keeps the order; a failed send closes the client and a new one
//      comes 2 s later; a request lets go of every note sent and no other; the end sends what is left, lets go and
//      closes; with no libasound the ring is still emptied;
//   5b. the notes on as a receiver has them (on or off; CC 123 lets go of its channel's), so the port lets go of each
//      once and knows when none is left; random engine traffic against a busy and failing sequencer leaves none on;
//   6. the thread: 100 starts and stops while events are pushed, nothing left open; the process's port is made by
//      the first acquire() and ended by the last release(); an Export chords snapshot posted just before the last
//      release() is written as the thread ends.
// Built alone, under ASan and UBSan (tests/all.sh):
//   c++ -std=c++17 -O1 -g -pthread -fsanitize=address,undefined -I plugins/ThirdPlanet/src \
//       plugins/ThirdPlanet/tests/test_midi_port.cpp plugins/ThirdPlanet/src/midi_port.cpp \
//       plugins/ThirdPlanet/src/link_alsa.cpp -o plugins/ThirdPlanet/build/tests/test_midi_port
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include "link_alsa.h"
#include "midi_out.h"
#include "midi_port.h"
#include "progression_file.h"

namespace {

using namespace tp::midiout;
using tp::link::SeqApi;
using tp::link::SeqEvent;

int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); fails++; } } while (0)

std::vector<uint32_t> drain()
{
    std::vector<uint32_t> v;
    uint32_t e;
    while (take(e)) v.push_back(e);
    return v;
}
std::string show(const std::vector<uint32_t>& v)
{
    std::string s;
    char b[32];
    for (uint32_t e : v)
    {
        std::snprintf(b, sizeof b, "%02X %u %u, ", statusOf(e), d1Of(e), d2Of(e));
        s += b;
    }
    return s;
}
using Evs = std::vector<uint32_t>;

void filter()
{
    std::printf("1. the filter\n");
    resetForTest();
    // every layer on Sound: nothing, whatever the engine sends
    for (uint32_t ch = 0; ch < 16; ++ch)
    {
        fromEngine(0x90 | ch, 60, 100), fromEngine(0x80 | ch, 60, 0), fromEngine(0xB0 | ch, 123, 0);
        fromEngine(0xB0 | ch, 7, 100), fromEngine(0xE0 | ch, 0, 64);
    }
    for (uint32_t st : {0xF8u, 0xFAu, 0xFBu, 0xFCu, 0xFEu, 0xF0u}) fromEngine(st, 0, 0);
    Evs got = drain();
    CHECK(got.empty(), "every layer on Sound: %zu events pushed (%s)", got.size(), show(got).c_str());
    CHECK(!anyMidi() && !state().active.load(), "every layer on Sound, but anyMidi");
    CHECK(!isEcho(0x90, 60, 100), "nothing sent, yet a note is taken for an echo");

    // each layer alone on MIDI, then on Both: only its channel
    for (int mode : {kMidi, kBoth})
        for (int l = 0; l < kLayers; ++l)
        {
            resetForTest();
            setMode(l, mode);
            CHECK(anyMidi() && state().active.load(), "layer %d on %d: not active", l, mode);
            for (uint32_t ch = 0; ch < 16; ++ch) fromEngine(0x90 | ch, 60 + ch, 70 + ch);
            for (uint32_t st : {0xF8u, 0xFAu, 0xFBu, 0xFCu}) fromEngine(st, 0, 0);
            for (uint32_t ch = 0; ch < 16; ++ch) fromEngine(0xB0 | ch, 7, 100), fromEngine(0xE0 | ch, 0, 64), fromEngine(0xC0 | ch, 3, 0);
            for (uint32_t ch = 0; ch < 16; ++ch) fromEngine(0x80 | ch, 60 + ch, 0);
            got = drain();
            const Evs want = {pack(0x90 | l, 60 + l, 70 + l), pack(0x80 | l, 60 + l, 0)};
            CHECK(got == want, "layer %d on %d: got %s", l, mode, show(got).c_str());
        }

    // a note-on with velocity 0 is a note-off; the off of a note that never went out is dropped
    resetForTest();
    setMode(2, kMidi);
    fromEngine(0x82, 50, 0);                           // never on
    fromEngine(0x92, 50, 90), fromEngine(0x92, 50, 0); // on, off as a note-on of velocity 0
    fromEngine(0x82, 50, 0);                           // off again: nothing
    got = drain();
    CHECK((got == Evs{pack(0x92, 50, 90), pack(0x82, 50, 0)}), "velocity 0 and stray offs: got %s", show(got).c_str());

    // a note that began while the layer was on Sound: its off is not sent after the layer goes to MIDI
    resetForTest();
    fromEngine(0x91, 40, 100);
    setMode(1, kMidi);
    fromEngine(0x81, 40, 0);
    fromEngine(0x91, 41, 100);
    got = drain();
    CHECK((got == Evs{pack(0x91, 41, 100)}), "a note from before MIDI: got %s", show(got).c_str());

    // the same note on twice (two voices): two offs pass, a third does not
    resetForTest();
    setMode(1, kBoth);
    fromEngine(0x91, 40, 100), fromEngine(0x91, 40, 90), fromEngine(0x81, 40, 0), fromEngine(0x81, 40, 0), fromEngine(0x81, 40, 0);
    got = drain();
    // (a retrigger: a receiver lets go at the first note-off, so the note goes off and on again, and off only with the
    // engine's last note-off)
    CHECK((got == Evs{pack(0x91, 40, 100), pack(0x81, 40, 0), pack(0x91, 40, 90), pack(0x81, 40, 0)}),
          "a note twice: %s", show(got).c_str());
    fromEngine(0x91, 41, 100), fromEngine(0x91, 41, 90), fromEngine(0x91, 41, 80);
    fromEngine(0x81, 41, 0), fromEngine(0x81, 41, 0);
    got = drain();
    CHECK((got == Evs{pack(0x91, 41, 100), pack(0x81, 41, 0), pack(0x91, 41, 90), pack(0x81, 41, 0), pack(0x91, 41, 80)}),
          "a note three times, two let go: %s", show(got).c_str());
    CHECK(state().on[1][41] == 1, "the engine's count of the note: %d, not 1", state().on[1][41]);
    fromEngine(0x81, 41, 0);
    got = drain();
    CHECK((got == Evs{pack(0x81, 41, 0)}), "the engine's last note-off: %s", show(got).c_str());
    // a retriggered note let go by a mode change: one note-off, as a receiver has it on once
    fromEngine(0x91, 42, 100), fromEngine(0x91, 42, 90);
    drain();
    setMode(1, kSound);
    got = drain();
    CHECK((got == Evs{pack(0x81, 42, 0), pack(0xB1, 123, 0)}), "a retriggered note back on Sound: %s", show(got).c_str());
}

void ring()
{
    std::printf("2. the ring\n");
    resetForTest();
    setMode(0, kMidi);
    for (uint32_t i = 0; i < 1000; ++i) fromEngine(i & 1 ? 0x80 : 0x90, i / 2 % 128, i & 1 ? 0 : 1 + i % 127);
    Evs got = drain();
    bool order = got.size() == 1000;
    for (uint32_t i = 0; order && i < 1000; ++i) order = got[i] == pack(i & 1 ? 0x80 : 0x90, i / 2 % 128, i & 1 ? 0 : 1 + i % 127);
    CHECK(order, "1000 events: %zu taken, or out of order", got.size());
    CHECK(state().dropped.load() == 0 && state().allOff.load() == 0, "drops with room in the ring");

    for (uint32_t i = 0; i < 1024 + 10; ++i) fromEngine(i & 1 ? 0x80 : 0x90, 1, 100);
    CHECK(state().dropped.load() == 10, "a full ring: %u dropped, not 10", state().dropped.load());
    CHECK(state().allOff.load() == 10, "a full ring: %u requests to let go", state().allOff.load());
    got = drain();
    CHECK(got.size() == 1024, "a full ring held %zu", got.size());
    fromEngine(0x90, 2, 100);
    got = drain();
    CHECK(got.size() == 1, "after the overflow the ring takes again: %zu", got.size());

    // two threads: every event arrives, in order
    resetForTest();
    setMode(0, kMidi);
    std::vector<uint32_t> seen;
    std::atomic<bool> done{false};
    std::thread consumer([&] {
        uint32_t e;
        while (!done.load() || !state().ring.empty())
            if (take(e)) seen.push_back(e);
    });
    const uint32_t kN = 200000;
    uint32_t pushed = 0;
    for (uint32_t i = 0; i < kN; ++i)
    {
        const uint32_t e = pack(0x90, i & 127, 1 + (i >> 7) % 127);
        while (!state().ring.push(e)) std::this_thread::yield();
        ++pushed;
    }
    done.store(true);
    consumer.join();
    bool ok = seen.size() == pushed;
    for (uint32_t i = 0; ok && i < kN; ++i) ok = seen[i] == pack(0x90, i & 127, 1 + (i >> 7) % 127);
    CHECK(ok, "two threads: %zu of %u, or out of order", seen.size(), pushed);
}

void modeChange()
{
    std::printf("3. back to Sound, and the engine's CC 123\n");
    resetForTest();
    setMode(0, kMidi), setMode(1, kBoth);
    fromEngine(0x90, 48, 70), fromEngine(0x90, 52, 70), fromEngine(0x90, 55, 70);
    fromEngine(0x91, 72, 100);
    drain();
    setMode(0, kSound);
    Evs got = drain();
    CHECK((got == Evs{pack(0x80, 48, 0), pack(0x80, 52, 0), pack(0x80, 55, 0), pack(0xB0, 123, 0)}),
          "the Drone back on Sound: got %s", show(got).c_str());
    CHECK(anyMidi(), "the Sequence is still on Both");
    fromEngine(0x80, 48, 0), fromEngine(0x80, 52, 0);   // the engine's own offs, later: the layer no longer sends
    fromEngine(0x90, 60, 70);
    fromEngine(0xB0, 123, 0);                           // ... nor its CC 123
    got = drain();
    CHECK(got.empty(), "the Drone on Sound still sends: %s", show(got).c_str());
    setMode(0, kSound);
    CHECK(drain().empty(), "Sound set again sends something");

    // MIDI to Both and back: nothing is let go (the notes still go out)
    setMode(1, kMidi);
    got = drain();
    CHECK(got.empty(), "Both to MIDI: got %s", show(got).c_str());

    // the engine's CC 123 (a stop, its MIDI switch off): the notes let go, then CC 123
    fromEngine(0xB1, 123, 0);
    got = drain();
    CHECK((got == Evs{pack(0x81, 72, 0), pack(0xB1, 123, 0)}), "the engine's CC 123: got %s", show(got).c_str());
    fromEngine(0x81, 72, 0);
    CHECK(drain().empty(), "a note let go by CC 123 is let go again");
    fromEngine(0xB9, 123, 0), fromEngine(0xB0, 123, 0), fromEngine(0xB2, 123, 0), fromEngine(0xB3, 123, 0);
    got = drain();
    CHECK(got.empty(), "CC 123 on channel 10 or a layer on Sound: got %s", show(got).c_str());

    // flushAll (a power-on): every layer's notes
    setMode(2, kMidi), setMode(3, kMidi);
    fromEngine(0x92, 64, 90), fromEngine(0x93, 36, 110);
    drain();
    flushAll();
    got = drain();
    CHECK((got == Evs{pack(0xB1, 123, 0), pack(0x82, 64, 0), pack(0xB2, 123, 0), pack(0x83, 36, 0), pack(0xB3, 123, 0)}),
          "flushAll: got %s", show(got).c_str());
    setMode(1, kSound), setMode(2, kSound), setMode(3, kSound);
    CHECK(!anyMidi() && !state().active.load(), "every layer back on Sound, but anyMidi");
}

void echo()
{
    std::printf("4. the feedback guard\n");
    resetForTest();
    CHECK(!isEcho(0x90, 60, 100) && !isEcho(0xB0, 123, 0), "nothing sent: an echo");
    setMode(2, kBoth);
    fromEngine(0x92, 60, 90);
    tick(256);
    CHECK(!isEcho(0x92, 61, 90), "another note is taken for the echo");
    CHECK(!isEcho(0x82, 60, 0), "the note's off is taken for the echo of its on");
    CHECK(!isEcho(0x92, 60, 100), "the note with another velocity is taken for the echo");
    CHECK(!isEcho(0x90, 60, 90) && !isEcho(0x9A, 60, 90), "the note on another channel is taken for the echo");
    CHECK(isEcho(0x92, 60, 90), "the note's echo is not recognised");
    CHECK(!isEcho(0x92, 60, 90), "the echo is dropped twice");
    fromEngine(0x82, 60, 0);
    tick(256);
    CHECK(!isEcho(0x80, 60, 0), "the off's echo is taken on another channel");
    CHECK(isEcho(0x92, 60, 0), "the off's echo, as a note-on of velocity 0, is not recognised");
    fromEngine(0x92, 61, 90);
    CHECK(isEcho(0x92, 61, 90), "the echo of a note-on");
    fromEngine(0x82, 61, 0);
    CHECK(isEcho(0x82, 61, 64), "the off's echo with a release velocity is not recognised");

    // the player's own repeated key (Keys: Lead, the Lead on MIDI or Both sends the note the player plays): the Lead
    // sends on its channel with its velocity, the player's notes come on theirs: never an echo
    for (int i = 0; i < 10; ++i)
    {
        CHECK(!isEcho(0x90, 64, 100), "press %d of the player's repeated key is taken for an echo", i);
        fromEngine(0x92, 64, 90);
        tick(256);
        CHECK(!isEcho(0x80, 64, 0), "release %d of the player's repeated key is taken for an echo", i);
        fromEngine(0x82, 64, 0);
        tick(256);
    }
    tick(kEchoFrames + 1);

    // the window: kEchoFrames (60 ms); within, an echo; after, a note of the player's
    fromEngine(0x92, 64, 90);
    tick((int)kEchoFrames);
    CHECK(isEcho(0x92, 64, 90), "an echo after kEchoFrames exactly is not recognised");
    fromEngine(0x92, 65, 90);
    tick((int)kEchoFrames + 1);
    CHECK(!isEcho(0x92, 65, 90), "a note kEchoFrames and a sample later is taken for an echo");
    CHECK(kEchoFrames * 1000 / 44100 == 60, "the window is %u ms, not 60", kEchoFrames * 1000 / 44100);
    while (isEcho(0x82, 64, 0) || isEcho(0x82, 65, 0)) {}

    // the same note from two layers: an echo each, on its own channel, not three
    setMode(1, kBoth);
    fromEngine(0x91, 70, 100), fromEngine(0x92, 70, 90);
    CHECK(isEcho(0x92, 70, 90) && isEcho(0x91, 70, 100) && !isEcho(0x91, 70, 100) && !isEcho(0x92, 70, 90),
          "two notes sent: not exactly two echoes");

    // CC 123 is never an echo (the host's all-notes-off must never be lost; letting go twice does nothing); the
    // note-offs sent with it are
    fromEngine(0xB2, 123, 0);
    CHECK(!isEcho(0xB2, 123, 0) && !isEcho(0xB0, 123, 0), "CC 123 is taken for an echo");
    CHECK(isEcho(0x82, 70, 0), "the note-off sent with CC 123 is not remembered");
    CHECK(!isEcho(0xB0, 120, 0) && !isEcho(0xB0, 7, 0) && !isEcho(0xE0, 0, 64), "another message is taken for an echo");
    // channels 5..16: nothing is sent there
    fromEngine(0x91, 72, 100);
    CHECK(!isEcho(0x95, 72, 100) && !isEcho(0x9F, 72, 100), "a note on channel 6 or 16 is taken for an echo");
    CHECK(isEcho(0x91, 72, 100), "the Sequence's echo");

    // what a layer on Sound does not send is not remembered
    setMode(1, kSound), setMode(2, kSound);
    while (isEcho(0x81, 70, 0) || isEcho(0x81, 72, 0)) {}
    tick(20000);
    fromEngine(0x91, 80, 100);
    CHECK(!isEcho(0x91, 80, 100), "a note not sent is taken for an echo");

    // no echo comes back (the track on Pads or a keyboard): the memory must not eat the player's releases
    resetForTest();
    setMode(1, kBoth);
    fromEngine(0x91, 50, 100);
    tick(256);
    fromEngine(0x81, 50, 0);   // the layer lets go of 50 just as the player lets go of a pad on 50, pressed long ago
    CHECK(!isEcho(0x81, 50, 0), "the player's release is taken for the echo of the layer's note-off: the pad would stay held");
    CHECK(!isEcho(0x91, 50, 0), "... as a note-on of velocity 0 too");
    tick(20000);
    // what is left: a press on the channel, note and velocity a layer sent within kEchoFrames is dropped; its release
    // then counts for it, dropped or not, and the next press and release are the player's again
    fromEngine(0x91, 50, 100);
    CHECK(isEcho(0x91, 50, 100), "a press of the note just sent is played (the guard would let an echo through)");
    tick(20000);
    CHECK(!isEcho(0x81, 50, 0), "the release of a dropped press, long after: dropped with nothing sent lately");
    fromEngine(0x81, 50, 0);
    CHECK(!isEcho(0x81, 50, 0), "a release with no dropped press before it is taken for an echo");
    fromEngine(0x91, 51, 100);
    CHECK(isEcho(0x91, 51, 100), "the echo of a note-on");
    fromEngine(0x81, 51, 0);
    CHECK(!isEcho(0x80, 51, 0), "a release on another channel uses up the dropped note-on's");
    CHECK(isEcho(0x81, 51, 0) && !isEcho(0x81, 51, 0), "after a dropped note-on, its note-off's echo: not dropped exactly once");
    // a note a layer holds long (the Drone), echoes coming back: the player taps the same note meanwhile
    setMode(0, kBoth);
    fromEngine(0x90, 48, 70);
    CHECK(isEcho(0x90, 48, 70), "the Drone's echo");
    tick(88200);
    CHECK(!isEcho(0x90, 48, 100) && !isEcho(0x80, 48, 0), "the player's tap of a note the Drone holds is not played whole");
    tick(88200);
    fromEngine(0x80, 48, 0);
    CHECK(!isEcho(0x80, 48, 0), "(the Drone's own note-off comes back to a note no one holds: let through, it does nothing)");
    CHECK(state().echoOnsHeld == 0, "%d dropped note-ons still wait for their note-offs", (int)state().echoOnsHeld);

    // a power-on (a project load) and the owner's removal forget the dropped note-ons: a note-off coming in after it
    // is the player's; what was sent just before is still taken for its echo (it may be on its way)
    for (int how = 0; how < 2; ++how)
    {
        setMode(0, kBoth);
        fromEngine(0x90, 52, 70);
        CHECK(isEcho(0x90, 52, 70) && state().echoOnsHeld == 1, "(%d) the Drone's echo", how);
        fromEngine(0x90, 53, 70);
        if (how == 0) powerOn();
        else ownerGone();
        CHECK(state().echoOnsHeld == 0, "(%d) the dropped note-ons are not forgotten", how);
        CHECK(!isEcho(0x80, 52, 0), "(%d) a release after a power-on is taken for an echo", how);
        CHECK(isEcho(0x90, 53, 70), "(%d) the echo of a note sent just before is played", how);
        // (the power-on's own note-off is remembered; the owner's removal sends none, the port lets go unremembered)
        CHECK(isEcho(0x80, 53, 0) == (how == 0), "(%d) the echo of the note-off let go with it", how);
        drain();
        tick(20000);
    }
    setMode(0, kSound), setMode(1, kSound);
    drain();
    tick(20000);

    // more than the memory holds: the newest kEchoSlots are remembered
    for (int l = 0; l < kLayers; ++l) setMode(l, kMidi);
    for (int i = 0; i < kEchoSlots + 20; ++i) fromEngine(0x90u | (uint32_t)(i / 128), (uint32_t)(i % 128), 70);
    drain();
    int n = 0;
    for (int i = 0; i < kEchoSlots + 20; ++i) n += isEcho(0x90u | (uint32_t)(i / 128), (uint32_t)(i % 128), 70) ? 1 : 0;
    CHECK(n == kEchoSlots, "%d echoes recognised of %d remembered", n, kEchoSlots);
    for (int l = 0; l < kLayers; ++l) setMode(l, kSound);
    drain();
}

// ---- the fake sequencer (SeqApi has no context pointer: one global, under a mutex) ----
struct Fake
{
    std::mutex m;
    std::vector<SeqEvent> sent;
    std::string name, portName;
    unsigned caps = 0, type = 0;
    std::atomic<int> opens{0}, closes{0};   // (read while the port's thread runs)
    int mode = 0;
    int busy = 0;        // the next `busy` sends return -EAGAIN
    int fail = 0;        // not 0: the next send returns it, once
    bool open = false, nonblocking = false;
    int sendsWhileClosed = 0;
    void reset()
    {
        std::lock_guard<std::mutex> l(m);
        sent.clear(), name.clear(), portName.clear();
        caps = type = 0, opens = 0, closes = 0, mode = busy = fail = sendsWhileClosed = 0, open = nonblocking = false;
    }
    std::vector<SeqEvent> taken()
    {
        std::lock_guard<std::mutex> l(m);
        std::vector<SeqEvent> v;
        v.swap(sent);
        return v;
    }
} fake;

int fOpen(void** h, const char*, int mode, int)
{
    std::lock_guard<std::mutex> l(fake.m);
    fake.opens++, fake.open = true, fake.mode = mode;
    *h = &fake;
    return 0;
}
int fClose(void*)
{
    std::lock_guard<std::mutex> l(fake.m);
    fake.closes++, fake.open = false;
    return 0;
}
int fSetName(void*, const char* n)
{
    std::lock_guard<std::mutex> l(fake.m);
    fake.name = n;
    return 0;
}
int fCreatePort(void*, const char* n, unsigned caps, unsigned type)
{
    std::lock_guard<std::mutex> l(fake.m);
    fake.portName = n, fake.caps = caps, fake.type = type;
    return 3;
}
int fOutputDirect(void*, void* evp)
{
    std::lock_guard<std::mutex> l(fake.m);
    if (!fake.open) { fake.sendsWhileClosed++; return -9; }
    if (fake.busy > 0) { fake.busy--; return -tp::link::kSeqEAgain; }
    if (fake.fail) { const int r = fake.fail; fake.fail = 0; return r; }
    SeqEvent ev;
    std::memcpy(&ev, evp, sizeof ev);
    fake.sent.push_back(ev);
    return 0;
}
int fNonblock(void*, int on)
{
    std::lock_guard<std::mutex> l(fake.m);
    fake.nonblocking = on != 0;
    return 0;
}
int fConnect(void*, int, int, int) { return 0; }
int fInput(void*, void**) { return -tp::link::kSeqEAgain; }
int fFind(const char*) { return -1; }
SeqApi fakeApi()
{
    SeqApi a;
    a.ok = true;
    a.open = fOpen, a.close = fClose, a.setName = fSetName, a.createPort = fCreatePort, a.outputDirect = fOutputDirect;
    a.connectTo = fConnect, a.connectFrom = fConnect, a.nonblock = fNonblock, a.input = fInput, a.findClient = fFind;
    return a;
}
SeqApi noAlsa() { return SeqApi{}; }

// An event as the fake took it, back as status | d1 << 8 | d2 << 16; 0 for anything not as it must be.
uint32_t wire(const SeqEvent& e)
{
    using namespace tp::link;
    if (e.queue != kSeqQueueDirect || e.dest.client != kSeqAddrSubscribers || e.dest.port != kSeqAddrUnknown ||
        e.source.port != 3 || e.flags != 0)
        return 0;
    if (e.type == kSeqEvNoteOn) return pack(0x90 | e.data.note.channel, e.data.note.note, e.data.note.velocity);
    if (e.type == kSeqEvNoteOff) return pack(0x80 | e.data.note.channel, e.data.note.note, e.data.note.velocity);
    if (e.type == kSeqEvController)
        return pack(0xB0 | e.data.control.channel, e.data.control.param, (uint32_t)e.data.control.value);
    return 0;
}
Evs wires()
{
    Evs v;
    for (const SeqEvent& e : fake.taken()) v.push_back(wire(e));
    return v;
}

void port()
{
    using namespace tp::link;
    std::printf("5. the port\n");
    resetForTest();
    fake.reset();
    {
        // a request made before the port was is not the port's: its first notes are not let go at once
        requestAllOff();
        setMode(0, kMidi);
        fromEngine(0x90, 40, 70);
        Port early(fakeApi());
        early.poll(0.0);
        Evs first = wires();
        CHECK((first == Evs{pack(0x90, 40, 70)}), "a port's first note: %s", show(first).c_str());
        early.finish();
        wires();
        fake.reset();
        resetForTest();
    }
    {
        Port p(fakeApi());
        p.poll(0.0);
        CHECK(p.isOpen() && fake.opens.load() == 1 && fake.name == "Third Planet" && fake.portName == "Out",
              "the client '%s', the port '%s', %d opens", fake.name.c_str(), fake.portName.c_str(), fake.opens.load());
        CHECK(fake.caps == (unsigned)(kSeqCapRead | kSeqCapSubsRead), "the port's capabilities are %#x", fake.caps);
        CHECK(fake.type == (unsigned)(kSeqTypeMidiGeneric | kSeqTypeApplication), "the port's type is %#x", fake.type);
        CHECK(fake.nonblocking && fake.mode == kSeqOpenDuplex, "the client blocks, or its mode is %d", fake.mode);
        CHECK(wires().empty(), "an open port sends by itself");

        // the events, as ALSA's
        setMode(0, kMidi), setMode(1, kBoth), setMode(2, kMidi), setMode(3, kMidi);
        fromEngine(0x90, 48, 70), fromEngine(0x91, 72, 127), fromEngine(0x92, 60, 90), fromEngine(0x93, 36, 1);
        fromEngine(0x81, 72, 0);
        p.poll(1.0);
        Evs got = wires();
        CHECK((got == Evs{pack(0x90, 48, 70), pack(0x91, 72, 127), pack(0x92, 60, 90), pack(0x93, 36, 1), pack(0x81, 72, 0)}),
              "the events on the wire: %s", show(got).c_str());
        CHECK(p.sent.load() == 5, "%u sent", p.sent.load());

        // busy: nothing lost, the order kept
        fromEngine(0x91, 73, 100), fromEngine(0x91, 74, 100), fromEngine(0x91, 75, 100);
        { std::lock_guard<std::mutex> l(fake.m); fake.busy = 2; }
        p.poll(2.0);
        CHECK(wires().empty(), "a busy sequencer took something");
        p.poll(3.0);
        CHECK(wires().empty(), "a busy sequencer took something (2)");
        p.poll(4.0);
        got = wires();
        CHECK((got == Evs{pack(0x91, 73, 100), pack(0x91, 74, 100), pack(0x91, 75, 100)}), "after busy: %s", show(got).c_str());

        // a request: every note sent and not let go, no other (72 was let go)
        requestAllOff();
        p.poll(5.0);
        got = wires();
        CHECK((got == Evs{pack(0x80, 48, 0), pack(0x81, 73, 0), pack(0x81, 74, 0), pack(0x81, 75, 0), pack(0x82, 60, 0), pack(0x83, 36, 0)}),
              "let go on request: %s", show(got).c_str());
        p.poll(6.0);
        CHECK(wires().empty(), "let go twice");
        // ... busy in the middle of it: the rest in the next round
        fromEngine(0x91, 80, 100), fromEngine(0x91, 81, 100);
        p.poll(7.0);
        wires();
        requestAllOff();
        { std::lock_guard<std::mutex> l(fake.m); fake.busy = 1; }
        p.poll(8.0);
        p.poll(9.0);
        got = wires();
        CHECK((got == Evs{pack(0x81, 80, 0), pack(0x81, 81, 0)}), "let go through a busy sequencer: %s", show(got).c_str());

        // a send fails: the client closed, a new one 2 s later; what was pushed meanwhile is gone
        fromEngine(0x91, 82, 100);
        { std::lock_guard<std::mutex> l(fake.m); fake.fail = -19; }
        p.poll(10.0);
        CHECK(!p.isOpen() && fake.closes.load() == 1 && p.sendErrors.load() == 1, "a failed send: open %d, closes %d, errors %u",
              (int)p.isOpen(), fake.closes.load(), p.sendErrors.load());
        fromEngine(0x91, 83, 100);
        p.poll(1000.0);
        CHECK(!p.isOpen() && fake.opens.load() == 1, "a new client before 2 s");
        p.poll(2010.0);
        CHECK(p.isOpen() && fake.opens.load() == 2, "no new client after 2 s (opens %d)", fake.opens.load());
        CHECK(wires().empty() && fake.sendsWhileClosed == 0, "sent with no client");

        // the end: what the ring holds, then every note let go, then closed
        fromEngine(0x91, 84, 100), fromEngine(0x92, 61, 90);
        p.finish();
        got = wires();
        CHECK((got == Evs{pack(0x91, 84, 100), pack(0x92, 61, 90), pack(0x81, 84, 0), pack(0x82, 61, 0)}), "the end: %s", show(got).c_str());
        CHECK(!p.isOpen() && fake.closes.load() == 2, "the end leaves the client open");
    }
    CHECK(fake.opens.load() == fake.closes.load(), "%d opens, %d closes", fake.opens.load(), fake.closes.load());

    // a port never finished closes its client when it goes
    fake.reset();
    {
        Port p(fakeApi());
        p.poll(0.0);
    }
    CHECK(fake.opens.load() == 1 && fake.closes.load() == 1, "a port dropped: %d opens, %d closes", fake.opens.load(), fake.closes.load());

    // no libasound: the ring is emptied, nothing else
    fake.reset();
    resetForTest();
    setMode(0, kMidi);
    {
        Port p(noAlsa());
        for (uint32_t i = 0; i < 2000; ++i)
        {
            fromEngine(0x90, i % 128, 70);
            if (i % 100 == 99) p.poll((double)i);
        }
        requestAllOff();
        p.poll(3000.0);
        p.finish();
        CHECK(!p.isOpen() && state().ring.empty() && state().dropped.load() == 0, "no libasound: the ring is not emptied");
    }
    CHECK(fake.opens.load() == 0, "no libasound, yet a client was opened");

    // the notes on as a receiver has them: one note-on and the note is on, however many came; one note-off or CC 123
    // on its channel and it is off. (Counted, a doubled note-on left the port waiting for a note-off that never came:
    // it never let go of the note, and its thread never went idle again.)
    fake.reset();
    resetForTest();
    {
        Port p(fakeApi());
        p.poll(0.0);
        for (uint32_t e : {pack(0x90, 60, 70), pack(0x90, 60, 70), pack(0x80, 60, 0)}) state().ring.push(e);
        p.poll(1.0);
        CHECK(p.soundingForTest() == 0, "on, on, off: %d notes on at the receiver", p.soundingForTest());
        for (uint32_t e : {pack(0x91, 61, 70), pack(0x91, 62, 70), pack(0x92, 61, 70), pack(0xB1, 123, 0)}) state().ring.push(e);
        p.poll(2.0);
        CHECK(p.soundingForTest() == 1, "CC 123 on channel 2: %d notes on, not 1 (the Lead's)", p.soundingForTest());
        wires();
        requestAllOff();
        p.poll(3.0);
        Evs got = wires();
        CHECK((got == Evs{pack(0x82, 61, 0)}), "let go after CC 123: %s", show(got).c_str());
        for (uint32_t e : {pack(0x93, 40, 70), pack(0x93, 40, 90)}) state().ring.push(e);
        requestAllOff();
        p.poll(4.0);
        got = wires();
        CHECK((got == Evs{pack(0x93, 40, 70), pack(0x93, 40, 90), pack(0x83, 40, 0)}), "a doubled note let go once: %s", show(got).c_str());
        CHECK(p.soundingForTest() == 0, "%d notes on after letting go", p.soundingForTest());
        p.finish();
        CHECK(wires().empty(), "the end lets go of notes no longer on");
    }
}

// Random traffic from the engine, with mode changes, CC 123, flushes and ring overflows, against a sequencer that is
// busy at times and fails now and then: once the engine has let go of everything and every layer is back on Sound,
// the receiver has no note on, and the port knows it (so its thread goes idle). (Review probe, fixed seeds.)
namespace fz {
std::mt19937 rng;
int busyPct = 0, errPct = 0;
std::map<int, int> held;   // the receiver: channel << 8 | note, on or off; CC 123 lets go of the channel's
int fOpen(void** h, const char*, int, int) { static int x; *h = &x; return 0; }
int fClose(void*) { held.clear(); return 0; }   // (the client gone: its port's notes with it)
int fSetName(void*, const char*) { return 0; }
int fCreatePort(void*, const char*, unsigned, unsigned) { return 0; }
int fNonblock(void*, int) { return 0; }
int fConnect(void*, int, int, int) { return 0; }
int fInput(void*, void**) { return -tp::link::kSeqEAgain; }
int fFind(const char*) { return -1; }
int fOut(void*, void* evp)
{
    using namespace tp::link;
    if ((int)(rng() % 100) < busyPct) return -kSeqEAgain;
    if ((int)(rng() % 10000) < errPct) return -19;
    SeqEvent e;
    std::memcpy(&e, evp, sizeof e);
    if (e.type == kSeqEvNoteOn) held[e.data.note.channel << 8 | e.data.note.note] = 1;
    else if (e.type == kSeqEvNoteOff) held.erase(e.data.note.channel << 8 | e.data.note.note);
    else if (e.type == kSeqEvController && e.data.control.param == 123)
        for (auto it = held.begin(); it != held.end();) it = (it->first >> 8) == e.data.control.channel ? held.erase(it) : std::next(it);
    return 0;
}
} // namespace fz

void fuzz()
{
    std::printf("5b. the receiver's notes, and random traffic against a flaky sequencer\n");
    using namespace fz;
    SeqApi a;
    a.ok = true;
    a.open = fz::fOpen, a.close = fz::fClose, a.setName = fz::fSetName, a.createPort = fz::fCreatePort;
    a.outputDirect = fz::fOut, a.connectTo = fz::fConnect, a.connectFrom = fz::fConnect, a.nonblock = fz::fNonblock;
    a.input = fz::fInput, a.findClient = fz::fFind;
    int bad = 0;
    for (int seed = 0; seed < 150; ++seed)
    {
        rng.seed((unsigned)seed);
        resetForTest();
        held.clear();
        busyPct = seed % 3 == 0 ? 0 : (int)(rng() % 60);
        errPct = seed % 5 == 4 ? (int)(rng() % 30) : 0;
        Port port(a);
        double now = 0;
        std::map<int, int> eng;   // the engine's own count of each note it has on
        for (int step = 0; step < 4000; ++step)
        {
            const int r = (int)(rng() % 100);
            if (r < 45)
            {
                const int ch = (int)(rng() % 4), n = 40 + (int)(rng() % 12);
                fromEngine(0x90u | (uint32_t)ch, (uint32_t)n, 1 + rng() % 127);
                eng[ch << 8 | n]++;
            }
            else if (r < 85)
            {
                if (!eng.empty())
                {
                    auto it = eng.begin();
                    std::advance(it, rng() % eng.size());
                    fromEngine(0x80u | (uint32_t)(it->first >> 8), (uint32_t)(it->first & 127), 0);
                    if (--it->second == 0) eng.erase(it);
                }
            }
            else if (r < 90) setMode((int)(rng() % 4), (int)(rng() % 3));
            else if (r < 92)
            {
                const int ch = (int)(rng() % 4);
                fromEngine(0xB0u | (uint32_t)ch, 123, 0);
                for (auto it = eng.begin(); it != eng.end();) it = (it->first >> 8) == ch ? eng.erase(it) : std::next(it);
            }
            else if (r < 93)
            {
                flushAll();
                eng.clear();
            }
            tick(64);
            if (rng() % 1000 < 3)   // (the port stalls long enough for the ring to overflow)
                for (int k = 0; k < 3000; ++k)
                {
                    const uint32_t ch = rng() % 4, n = 40 + rng() % 12;
                    fromEngine(0x90u | ch, n, 100), fromEngine(0x80u | ch, n, 0);
                }
            if (rng() % 3) port.poll(now += 1);
        }
        for (auto& kv : eng)
            for (int i = 0; i < kv.second; ++i) fromEngine(0x80u | (uint32_t)(kv.first >> 8), (uint32_t)(kv.first & 127), 0);
        for (int l = 0; l < kLayers; ++l) setMode(l, kSound);
        busyPct = errPct = 0;
        for (int k = 0; k < 20; ++k) port.poll(now += 1);
        if (!held.empty() || port.soundingForTest() != 0)
        {
            if (++bad <= 5)
                std::printf("   seed %d: %zu notes on at the receiver, %d by the port's count, after everything was let go\n", seed,
                            held.size(), port.soundingForTest());
        }
        port.finish();
    }
    CHECK(bad == 0, "%d of 150 runs left notes on (at the receiver or in the port's count)", bad);
    resetForTest();
}

SeqApi loadFake() { return fakeApi(); }

void threads()
{
    std::printf("6. the thread\n");
    using clock = std::chrono::steady_clock;
    resetForTest();
    fake.reset();
    setMode(1, kMidi);
    const auto t0 = clock::now();
    uint32_t pushed = 0;
    for (int k = 0; k < 100; ++k)
    {
        Port p(&loadFake);
        p.start();
        p.start();   // (twice: one thread)
        for (int i = 0; i < 50; ++i) fromEngine(i & 1 ? 0x81 : 0x91, 60 + (uint32_t)(i / 2) % 12, 100), ++pushed;
        if (k % 10 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(3));
        p.stop();
        p.stop();
    }
    const double secs = std::chrono::duration<double>(clock::now() - t0).count();
    CHECK(secs < 20.0, "100 starts and stops took %.1f s", secs);
    CHECK(fake.opens.load() == fake.closes.load() && fake.opens.load() == 100, "%d opens, %d closes", fake.opens.load(), fake.closes.load());
    CHECK(state().ring.empty() && state().dropped.load() == 0, "events left in the ring, or dropped (%u)", state().dropped.load());
    // every note on the wire is let go: each stop() ends with the notes off
    int on[128] = {};
    size_t count = 0;
    for (const SeqEvent& e : fake.taken())
    {
        const uint32_t w = wire(e);
        ++count;
        if ((statusOf(w) & 0xF0) == 0x90) on[d1Of(w)]++;
        else if ((statusOf(w) & 0xF0) == 0x80 && on[d1Of(w)] > 0) on[d1Of(w)]--;
    }
    int left = 0;
    for (int n : on) left += n;
    CHECK(count >= pushed && left == 0, "%zu events on the wire of %u pushed, %d notes left on", count, pushed, left);

    // a thread that cannot be made: no hang, and the port goes quietly
    {
        Port p(&loadFake);
        p.failStart = true;
        p.start();
        p.stop();
    }

    // the process's port: the first acquire() makes it, the last release() ends it
    fake.reset();
    resetForTest();
    setLoaderForTest(&loadFake);
    CHECK(users() == 0, "%d users at the start", users());
    acquire();
    acquire();
    setMode(2, kMidi);
    fromEngine(0x92, 67, 90);
    for (int i = 0; i < 2000 && (fake.opens.load() == 0 || !state().ring.empty()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(fake.opens.load() == 1 && users() == 2, "two users: %d clients", fake.opens.load());
    release();
    CHECK(fake.closes.load() == 0 && users() == 1, "the port ended with a user left");
    release();
    CHECK(fake.closes.load() == 1 && users() == 0, "the last release left the port (closes %d)", fake.closes.load());
    Evs got = wires();
    CHECK((got == Evs{pack(0x92, 67, 90), pack(0x82, 67, 0)}), "the process's port: %s", show(got).c_str());
    release();   // (one too many: nothing)
    CHECK(users() == 0, "a release too many counts");
    acquire();
    for (int i = 0; i < 2000 && fake.opens.load() < 2; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(fake.opens.load() == 2, "a new first user: no new port");
    release();
    CHECK(fake.opens.load() == fake.closes.load(), "%d opens, %d closes", fake.opens.load(), fake.closes.load());

    // idle again once no note is on: a note sent twice and let go once, then a channel let go by CC 123, with every
    // layer on Sound; the thread must go back to a round every kIdleMs (counted, the port kept a note forever)
    fake.reset();
    resetForTest();
    acquire();
    for (int i = 0; i < 2000 && fake.opens.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    for (uint32_t e : {pack(0x90, 60, 70), pack(0x90, 60, 70), pack(0x80, 60, 0), pack(0x91, 62, 70), pack(0x91, 62, 70),
                       pack(0xB1, 123, 0)})
        state().ring.push(e);
    uint32_t r0 = 0, r1 = 0;
    bool have = false;
    for (int i = 0; i < 2000 && !caughtUpForTest(&r0, &have); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    caughtUpForTest(&r0, &have);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    caughtUpForTest(&r1, &have);
    CHECK(r1 - r0 < 100, "%u rounds in 500 ms with no note on (idle: about %d)", r1 - r0, 500 / Port::kIdleMs);
    release();
    wires();

    // Export chords pressed just before the last instance goes: the port's thread writes the file as it ends
    {
        const char* tmp = std::getenv("TMPDIR");
        std::string root = std::string(tmp && *tmp ? tmp : "/tmp") + "/tp_portXXXXXX";
        CHECK(::mkdtemp(&root[0]) != nullptr, "mkdtemp");
        const std::string docs = root + "/MPC Documents";
        ::mkdir(docs.c_str(), 0755);
        tp::prog::setDocumentsDir(docs.c_str());
        tp::prog::Progression pr{};
        std::snprintf(pr.name, sizeof pr.name, "TP Test");
        pr.key = 0, pr.mode = 0, pr.numChords = 1;
        pr.chords[0] = {"C", 0, 3, {0, 4, 7}};
        const uint32_t serial = tp::prog::resultSerial();
        acquire();
        std::this_thread::sleep_for(std::chrono::milliseconds(60));   // (the thread asleep between its idle rounds)
        CHECK(tp::prog::post(pr), "post");
        release();
        char text[tp::prog::kResultMax];
        tp::prog::resultText(text);
        CHECK(tp::prog::resultSerial() == serial + 1 && std::strncmp(text, "Saved ", 6) == 0,
              "a snapshot posted as the last instance goes is not written (serial %u, was %u: '%s')",
              tp::prog::resultSerial(), serial, text);
        tp::prog::setDocumentsDir(nullptr);
        std::system(("rm -rf '" + root + "'").c_str());
    }
    setLoaderForTest(nullptr);
}

} // namespace

int main()
{
    filter();
    ring();
    modeChange();
    echo();
    port();
    fuzz();
    threads();
    std::printf(fails ? "FAILED (%d)\n" : "test_midi_port: all passed\n", fails);
    return fails ? 1 : 0;
}
