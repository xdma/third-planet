// SPDX-License-Identifier: GPL-3.0-only
// MIDI out per layer, through the plugin (docs/v1.1-design.md section 3). The process's port is given a fake ALSA
// sequencer that records what goes out on "Third Planet Out"; the plugin and the port's own thread do the rest:
//   1. every layer on Sound (the default): nothing is sent, the engine's MIDI switch (P_MIDI) is left as the project
//      has it (on, the FM-1's default), every layer's voice is at 1 exactly; the port is there all the same;
//   2. the outs change where a layer sounds and nothing else: with every layer on Both the audio is the audio of
//      Sound, bit for bit; with every layer on MIDI the notes sent are those of Both, and the sequences' hits, the
//      chord and the Lead's degree are the same block for block; only notes and CC 123 go out, on channels 1..4;
//   3. one layer on MIDI: only its channel sends, only its voice is silent, P_MIDI is on even if the project had it
//      off; back on Sound every note it had on is let go and nothing more is sent;
//   4. Play off lets go of every note; a muted layer lets go of its notes and sends no more;
//   5. a project load (a power-on of the engine) lets go of every note before the new ones;
//   6. the engine's owner removed with another instance left, and the last instance removed: every note let go;
//   7. the feedback guard: everything sent, fed back as the track's MIDI in, changes neither the audio nor the Pad
//      text; a note of the player's is played; with nothing fed back (the track on Pads), a pad let go just as a
//      layer lets go of the same note is released, and plays again; with project loads while echoes come back, the
//      same;
//   8. the player's own notes, nothing fed back: a key repeated every 60..400 ms on Keys Lead with the Lead on MIDI
//      or Both, and random pads with the layers sending, are all played; the host's CC 123 is never an echo;
//   9. a receiver that lets go at the first note-off has on exactly the notes the engine holds, over 90 s of every
//      layer on MIDI (retriggered notes included), and the port's thread is idle again once they are back on Sound.
//   c++ -std=c++17 -O2 -I plugins/ThirdPlanet/src -I deps/mpc-plugin-sdk/framework \
//       plugins/ThirdPlanet/tests/test_midi_out.cpp plugins/ThirdPlanet/src/app_unit.cpp \
//       plugins/ThirdPlanet/src/engine_unit.cpp plugins/ThirdPlanet/src/power.cpp plugins/ThirdPlanet/src/sky.cpp \
//       plugins/ThirdPlanet/src/link_alsa.cpp plugins/ThirdPlanet/src/midi_port.cpp [the link's four with TP_LINK=1] \
//       -o plugins/ThirdPlanet/build/tests/test_midi_out
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ThirdPlanet.cpp"

namespace {

using namespace tp::midiout;
using tp::link::SeqApi;
using tp::link::SeqEvent;

int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); fails++; } } while (0)

// ---- the fake sequencer: what goes out on the port, as status | d1 << 8 | d2 << 16 ----
struct Fake
{
    std::mutex m;
    std::vector<uint32_t> sent;
    std::atomic<int> opens{0}, closes{0};
    std::string name, port;
} fake;
int fOpen(void** h, const char*, int, int) { fake.opens++; *h = &fake; return 0; }
int fClose(void*) { fake.closes++; return 0; }
int fSetName(void*, const char* n) { std::lock_guard<std::mutex> l(fake.m); fake.name = n; return 0; }
int fCreatePort(void*, const char* n, unsigned, unsigned) { std::lock_guard<std::mutex> l(fake.m); fake.port = n; return 0; }
int fOutputDirect(void*, void* evp)
{
    using namespace tp::link;
    SeqEvent e;
    std::memcpy(&e, evp, sizeof e);
    uint32_t w = 0;
    if (e.type == kSeqEvNoteOn) w = pack(0x90 | e.data.note.channel, e.data.note.note, e.data.note.velocity);
    else if (e.type == kSeqEvNoteOff) w = pack(0x80 | e.data.note.channel, e.data.note.note, 0);
    else if (e.type == kSeqEvController) w = pack(0xB0 | e.data.control.channel, e.data.control.param, (uint32_t)e.data.control.value);
    else w = 0xFFu;   // (anything else: never)
    std::lock_guard<std::mutex> l(fake.m);
    fake.sent.push_back(w);
    return 0;
}
int fNonblock(void*, int) { return 0; }
int fConnect(void*, int, int, int) { return 0; }
int fInput(void*, void**) { return -tp::link::kSeqEAgain; }
int fFind(const char*) { return -1; }
SeqApi loadFake()
{
    SeqApi a;
    a.ok = true;
    a.open = fOpen, a.close = fClose, a.setName = fSetName, a.createPort = fCreatePort, a.outputDirect = fOutputDirect;
    a.connectTo = fConnect, a.connectFrom = fConnect, a.nonblock = fNonblock, a.input = fInput, a.findClient = fFind;
    return a;
}

using Evs = std::vector<uint32_t>;
Evs takeNow()
{
    std::lock_guard<std::mutex> l(fake.m);
    Evs v;
    v.swap(fake.sent);
    return v;
}
// Everything sent so far: the port's thread has emptied the ring, answered every request to let go, and finished
// two rounds since this was called (so the last event pushed before the call is out). With no port (the last
// instance gone) there is nothing to wait for: its end sent everything.
Evs wire()
{
    uint32_t r0 = 0, r = 0;
    bool port = false;
    caughtUpForTest(&r0, &port);
    for (int i = 0; i < 20000; ++i)
    {
        if (caughtUpForTest(&r, &port) && (!port || r - r0 >= 2)) break;
        std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
    return takeNow();
}

int idx(const char* id)
{
    for (int i = 0; i < tp::kNumControls; ++i)
        if (!std::strcmp(tp::kParams[i].id, id)) return i;
    std::printf("no parameter %s\n", id);
    std::exit(2);
}
const char* const kOutIds[kLayers] = {"drone_out", "seq_out", "lead_out", "seq2_out"};

struct Ev { int status, d1, d2; };
constexpr int kBlock = 128;

// One block; `in`: the MIDI in at its start (64 events at most). The audio is appended to `audio` if given.
void block(ThirdPlanet& p, const std::vector<Ev>& in = {}, std::vector<float>* audio = nullptr)
{
    float l[kBlock], r[kBlock];
    float* outs[2] = {l, r};
    if (!in.empty())
    {
        static uint8_t storage[sizeof(VstEvents) + 64 * sizeof(VstEvent*)];
        static VstMidiEvent me[64];
        VstEvents* ve = reinterpret_cast<VstEvents*>(storage);
        ve->numEvents = 0;
        for (const Ev& e : in)
        {
            if (ve->numEvents >= 64) break;
            VstMidiEvent& m = me[ve->numEvents];
            std::memset(&m, 0, sizeof m);
            m.type = kVstMidiType, m.byteSize = sizeof m;
            m.midiData[0] = (char)e.status, m.midiData[1] = (char)e.d1, m.midiData[2] = (char)e.d2;
            ve->events[ve->numEvents++] = reinterpret_cast<VstEvent*>(&m);
        }
        p.internalAddMidi(ve);
    }
    p.internalProcess(nullptr, outs, kBlock);
    if (audio)
    {
        audio->insert(audio->end(), l, l + kBlock);
        audio->insert(audio->end(), r, r + kBlock);
    }
}
// The player's part in every run here: a Lead pad (Pad base 36, degrees 1..8 in turn) held for 0.6 s every 2 s, so
// the Lead has notes from the start (by itself it comes in late). By the run's own block count.
std::vector<Ev> hand(long k)
{
    const long period = 2 * 44100 / kBlock, at = k % period;
    const int note = 36 + (int)(k / period % 8);
    if (at == 100) return {{0x90, note, 100}};
    if (at == 300) return {{0x80, note, 0}};
    return {};
}
void run(ThirdPlanet& p, double seconds, std::vector<float>* audio = nullptr, bool withHand = true)
{
    for (long k = 0; k * kBlock < (long)(seconds * 44100.0); ++k) block(p, withHand ? hand(k) : std::vector<Ev>{}, audio);
}

std::unique_ptr<ThirdPlanet> make()
{
    auto p = std::make_unique<ThirdPlanet>();
    p->internalSetSampleRate(44100.0);
    p->internalSetBlockSize(kBlock);
    p->internalResume();
    return p;
}
void setOuts(ThirdPlanet& p, int mode)
{
    for (const char* id : kOutIds) p.set(idx(id), (float)mode);
}

// The notes on after `evs`, by channel << 8 | note, starting from `on`. A note-off of a note that is not on, a
// message that is neither a note nor CC 123, or a channel past 4: counted in `bad`.
using Held = std::map<int, int>;
int follow(const Evs& evs, Held& on)
{
    int bad = 0;
    for (uint32_t e : evs)
    {
        const uint32_t st = statusOf(e), type = st & 0xF0u, ch = st & 15u;
        const int key = (int)(ch << 8 | d1Of(e));
        if (ch >= (uint32_t)kLayers) ++bad;
        else if (type == 0x90u && d2Of(e) > 0) on[key]++;
        else if (type == 0x80u)
        {
            if (on[key] > 0) { if (--on[key] == 0) on.erase(key); }
            else { on.erase(key); ++bad; }
        }
        else if (!(type == 0xB0u && d1Of(e) == 123)) ++bad;
    }
    return bad;
}
int count(const Evs& evs, uint32_t type, int ch = -1)
{
    int n = 0;
    for (uint32_t e : evs)
        if ((statusOf(e) & 0xF0u) == type && (ch < 0 || (int)(statusOf(e) & 15u) == ch)) ++n;
    return n;
}
int heldOn(const Held& on, int ch = -1)
{
    int n = 0;
    for (const auto& kv : on)
        if (ch < 0 || (kv.first >> 8) == ch) n += kv.second;
    return n;
}

void allSound()
{
    std::printf("1. every layer on Sound\n");
    auto p = make();
    run(*p, 20.0);
    Evs got = wire();
    CHECK(got.empty(), "%zu events sent with every layer on Sound", got.size());
    CHECK(tp::app::par(P_MIDI) == 1, "the engine's MIDI switch is not as the FM-1 has it (on)");
    tp::app::setMidiOut(false);   // (a project that has it off: left off)
    run(*p, 5.0);
    CHECK(tp::app::par(P_MIDI) == 0 && wire().empty(), "every layer on Sound: the engine's MIDI switch was touched");
    for (int l = 0; l < kLayers; ++l)
        CHECK(p->getInt(idx(kOutIds[l])) == kSound && tp_layer_gain[l] == 1.0f, "layer %d: out %d, voice %g", l,
              p->getInt(idx(kOutIds[l])), (double)tp_layer_gain[l]);
    CHECK(fake.opens.load() == 1 && fake.closes.load() == 0 && fake.name == "Third Planet" && fake.port == "Out",
          "the port: client '%s', port '%s', %d opens, %d closes", fake.name.c_str(), fake.port.c_str(), fake.opens.load(),
          fake.closes.load());
    std::string s;
    CHECK(p->formatValue(idx("seq_out"), 1.0f, s) == false || s == "MIDI", "Seq out 1 reads '%s'", s.c_str());
    CHECK(p->param(idx("seq_out")).kind == mpc::Param::Kind::Choice, "Seq out is not a choice");
    p.reset();
    got = wire();
    CHECK(got.empty() && fake.closes.load() == 1, "the last instance gone: %zu events, %d closes", got.size(), fake.closes.load());
}

struct Trace
{
    std::vector<float> audio;
    std::vector<uint32_t> hits0, hits1;
    std::vector<int> chord, lead;
    Evs wire;
    std::vector<uint8_t> project;
};
Trace play(int mode, double seconds)
{
    Trace t;
    auto p = make();
    setOuts(*p, mode);
    for (long k = 0; k * kBlock < (long)(seconds * 44100.0); ++k)
    {
        block(*p, hand(k), &t.audio);
        t.hits0.push_back(tp::app::seqHits(0)), t.hits1.push_back(tp::app::seqHits(1));
        t.chord.push_back(tp::app::chordCode()), t.lead.push_back(tp::app::leadDegree());
    }
    t.project.resize(tp::app::kStoreMax);
    t.project.resize((size_t)tp::app::snapshot(t.project.data(), tp::app::kStoreMax));
    t.wire = wire();
    p.reset();
    Evs end = wire();   // (the last instance gone: the notes let go)
    t.wire.insert(t.wire.end(), end.begin(), end.end());
    return t;
}

void sameMusic()
{
    std::printf("2. the outs change only where a layer sounds\n");
    const double kSecs = 60.0;
    const Trace s = play(kSound, kSecs), b = play(kBoth, kSecs), m = play(kMidi, kSecs);
    CHECK(s.wire.empty(), "Sound sent %zu events", s.wire.size());
    CHECK(s.audio == b.audio, "Both does not sound as Sound does");
    CHECK(m.audio != s.audio, "MIDI sounds as Sound does: the layers' voices are not silent");
    CHECK(s.hits0 == m.hits0 && s.hits1 == m.hits1 && s.hits0 == b.hits0 && s.hits1 == b.hits1, "the sequences' hits differ");
    CHECK(s.chord == m.chord && s.chord == b.chord, "the chords differ");
    CHECK(s.lead == m.lead && s.lead == b.lead, "the Lead's degrees differ");
    CHECK(b.project == m.project, "the saved project differs between Both and MIDI");
    CHECK(b.wire == m.wire, "Both sent %zu events, MIDI %zu, or others", b.wire.size(), m.wire.size());
    Held on;
    const int bad = follow(m.wire, on);
    CHECK(bad == 0, "%d events that are no note or CC 123 of channels 1..4, or note-offs of notes not on", bad);
    CHECK(on.empty(), "%d notes left on at the end", heldOn(on));
    for (int ch = 0; ch < kLayers; ++ch)
    {
        const int n = count(m.wire, 0x90u, ch);
        std::printf("   channel %d: %d notes\n", ch + 1, n);
        CHECK(n > 0, "no note on channel %d in %g s", ch + 1, kSecs);
    }
    CHECK(s.hits0.back() > 0, "the Sequence never played");
    // the voices: silent on MIDI means the dry layers are gone, not the whole instrument
    double es = 0.0, em = 0.0;
    for (float x : s.audio) es += (double)x * x;
    for (float x : m.audio) em += (double)x * x;
    std::printf("   energy: Sound %.3f, MIDI %.3f\n", es, em);
    CHECK(em < es * 0.5, "on MIDI the instrument is hardly quieter (%.3f of %.3f)", em, es);
}

void oneLayer()
{
    std::printf("3. one layer on MIDI, and back\n");
    for (int l = 0; l < kLayers; ++l)
    {
        auto p = make();
        run(*p, 2.0);
        if (l & 1) tp::app::setMidiOut(false);   // (a project that has the engine's MIDI switch off)
        p->set(idx(kOutIds[l]), (float)kMidi);
        block(*p);
        CHECK(tp::app::par(P_MIDI) == 1, "layer %d on MIDI: the engine's MIDI switch is off", l);
        CHECK(tp_layer_gain[l] < 1.0f && tp_layer_gain[l] > 0.0f, "layer %d: its voice jumps (%g after a block)", l, (double)tp_layer_gain[l]);
        run(*p, 45.0);
        for (int k = 0; k < kLayers; ++k)
            CHECK(tp_layer_gain[k] == (k == l ? 0.0f : 1.0f), "layer %d on MIDI: layer %d's voice is %g", l, k, (double)tp_layer_gain[k]);
        Evs got = wire();
        Held on;
        CHECK(follow(got, on) == 0, "layer %d on MIDI: events that should not be", l);
        CHECK(count(got, 0x90u, l) > 0 && count(got, 0x90u) == count(got, 0x90u, l), "layer %d on MIDI: %d notes, %d of its own",
              l, count(got, 0x90u), count(got, 0x90u, l));
        // back on Sound: the notes it had on are let go (now, not when the engine ends them), then nothing
        p->set(idx(kOutIds[l]), (float)kSound);
        block(*p);
        got = wire();
        const int bad = follow(got, on);
        CHECK(bad == 0 && on.empty(), "layer %d back on Sound: %d notes left on (%d bad events)", l, heldOn(on), bad);
        CHECK(!got.empty() && got.back() == pack(0xB0u | (uint32_t)l, 123, 0), "layer %d back on Sound: no CC 123 last", l);
        CHECK(count(got, 0x90u) == 0, "layer %d back on Sound: a note-on with it", l);
        run(*p, 10.0);
        got = wire();
        CHECK(got.empty(), "layer %d back on Sound: %zu events afterwards", l, got.size());
        CHECK(tp::app::par(P_MIDI) == 1, "layer %d back on Sound: the engine's MIDI switch was turned off", l);
        CHECK(tp_layer_gain[l] == 1.0f, "layer %d back on Sound: its voice is %g", l, (double)tp_layer_gain[l]);
    }
}

void stopAndMute()
{
    std::printf("4. Play off, and a mute\n");
    auto p = make();
    setOuts(*p, kMidi);
    run(*p, 30.0);
    Held on;
    Evs got = wire();
    CHECK(follow(got, on) == 0, "events that should not be");
    CHECK(!on.empty(), "no note on after 30 s (the test needs one)");
    p->set(idx("play"), 0.0f);
    run(*p, 1.0, nullptr, false);
    got = wire();
    CHECK(follow(got, on) == 0 && on.empty(), "Play off: %d notes left on", heldOn(on));
    run(*p, 5.0, nullptr, false);
    got = wire();
    CHECK(count(got, 0x90u) == 0, "resting, yet %d notes", count(got, 0x90u));
    run(*p, 4.0);   // (a Lead pad plays at rest too, as a key does on the FM-1: its note out and let go)
    got = wire();
    CHECK(follow(got, on) == 0 && on.empty() && count(got, 0x90u, 2) == 2 && count(got, 0x90u) == 2,
          "resting, the hand's two Lead notes: %d notes sent, %d left on", count(got, 0x90u), heldOn(on));
    p->set(idx("play"), 1.0f);
    run(*p, 20.0);
    got = wire();
    CHECK(follow(got, on) == 0 && count(got, 0x90u) > 0, "Play on again: %d notes", count(got, 0x90u));

    // a mute: the layer's notes let go, and no more of them (the Drone and the Sequence)
    for (int l : {0, 1})
    {
        p->set(idx(l == 0 ? "mute_drone" : "mute_seq"), 1.0f);
        run(*p, 3.0);
        got = wire();
        CHECK(follow(got, on) == 0 && heldOn(on, l) == 0, "layer %d muted: %d of its notes left on", l, heldOn(on, l));
        run(*p, 10.0);
        got = wire();
        CHECK(follow(got, on) == 0 && count(got, 0x90u, l) == 0, "layer %d muted: %d notes sent", l, count(got, 0x90u, l));
    }
}

void load()
{
    std::printf("5. a project load\n");
    auto p = make();
    setOuts(*p, kMidi);
    run(*p, 30.0);
    Held on;
    Evs got = wire();
    follow(got, on);
    const int before = heldOn(on);
    CHECK(before > 0, "no note on after 30 s (the test needs one)");
    const std::vector<uint8_t> state = p->internalSaveState();
    CHECK(p->internalLoadState(state.data(), state.size()), "state did not load");
    block(*p);
    got = wire();
    // every note that was on is let go before any new one begins
    Held was = on;
    size_t k = 0;
    for (; k < got.size() && !was.empty(); ++k)
    {
        CHECK((statusOf(got[k]) & 0xF0u) != 0x90u, "a note-on before the old notes are let go (event %zu)", k);
        if ((statusOf(got[k]) & 0xF0u) == 0x90u) break;
        follow(Evs{got[k]}, was);
    }
    CHECK(was.empty(), "a load: %d of %d notes not let go", heldOn(was), before);
    CHECK(follow(got, on) == 0, "a load: events that should not be");
    for (int l = 0; l < kLayers; ++l)
        CHECK(p->getInt(idx(kOutIds[l])) == kMidi && tp_layer_gain[l] == 0.0f, "a load: layer %d's out %d, voice %g", l,
              p->getInt(idx(kOutIds[l])), (double)tp_layer_gain[l]);
    CHECK(tp::app::par(P_MIDI) == 1, "a load: the engine's MIDI switch is off");
    run(*p, 20.0);
    got = wire();
    CHECK(follow(got, on) == 0 && count(got, 0x90u) > 0, "after the load: %d notes", count(got, 0x90u));
}

void removal()
{
    std::printf("6. instances removed\n");
    auto a = make();
    setOuts(*a, kMidi);
    run(*a, 30.0);
    auto b = make();   // (a second instance: silent, the engine is a's)
    block(*b);
    Held on;
    Evs got = wire();
    follow(got, on);
    CHECK(!on.empty(), "no note on after 30 s (the test needs one)");
    const int closes = fake.closes.load();
    a.reset();
    got = wire();
    CHECK(follow(got, on) == 0 && on.empty(), "the owner removed: %d notes left on", heldOn(on));
    CHECK(fake.closes.load() == closes, "the port went with the owner; another instance is left");
    // the other instance takes the engine over: its own outs (Sound), nothing sent
    run(*b, 10.0);
    got = wire();
    CHECK(count(got, 0x90u) == 0, "the next owner, on Sound, sent %d notes", count(got, 0x90u));
    setOuts(*b, kBoth);
    run(*b, 30.0);
    got = wire();
    on.clear();
    follow(got, on);
    CHECK(!on.empty(), "the next owner on Both: no note on after 30 s");
    b.reset();   // the last one
    got = wire();
    CHECK(follow(got, on) == 0 && on.empty(), "the last instance removed: %d notes left on", heldOn(on));
    CHECK(fake.closes.load() == closes + 1 && fake.opens.load() == fake.closes.load(), "the port outlives the last instance");
}

// `secs` of play with every layer on Both and Keys as given; with `feedback`, everything the port sent comes back
// as MIDI in, a block or two later (the track on All Ports). Returns the audio; `pad`: whether the Pad text moved.
// `loads`: a project load (the state just saved) every 7 s, so echoes are on their way at a power-on.
std::vector<float> echoRun(int keys, bool feedback, double secs, bool* pad, size_t* fed, bool loads = false)
{
    std::vector<float> audio;
    auto p = make();
    setOuts(*p, kBoth);
    p->set(idx("keymode"), (float)keys);
    *pad = false;
    *fed = 0;
    std::vector<Ev> in;
    for (long k = 0; k * kBlock < (long)(secs * 44100.0); ++k)
    {
        if (loads && k > 0 && k % (7 * 44100 / kBlock) == 0)
        {
            const std::vector<uint8_t> st = p->internalSaveState();
            CHECK(p->internalLoadState(st.data(), st.size()), "state did not load");
        }
        block(*p, in, &audio);   // (no hand here: the Pad text must stay as it is)
        in.clear();
        if (p->getInt(kDispPad) != 0) *pad = true;
        if (!feedback) continue;
        // (the port's thread takes the ring every millisecond: what it has sent by now comes back in the next block)
        for (int i = 0; i < 200 && !state().ring.empty(); ++i) std::this_thread::sleep_for(std::chrono::microseconds(200));
        for (uint32_t e : takeNow()) in.push_back(Ev{(int)statusOf(e), (int)d1Of(e), (int)d2Of(e)});
        *fed += in.size();
    }
    if (feedback)
    {   // a note of the player's, not one sent: played
        block(*p, {{0x90, 101, 100}});
        CHECK(p->getInt(kDispPad) == 102, "a note of the player's is not played (Pad %d)", p->getInt(kDispPad));
        block(*p, {{0x80, 101, 0}});
    }
    p.reset();
    wire();
    return audio;
}

void feedback()
{
    std::printf("7. the feedback guard\n");
    for (int keys : {0, 1})   // Pads (the echoes would hold effects and moves), Lead (they would play the Lead)
    {
        bool pad0 = false, pad1 = false;
        size_t fed0 = 0, fed1 = 0;
        const std::vector<float> plain = echoRun(keys, false, 40.0, &pad0, &fed0);
        const std::vector<float> echoed = echoRun(keys, true, 40.0, &pad1, &fed1);
        std::printf("   Keys %d: %zu events fed back\n", keys, fed1);
        CHECK(fed1 > 50, "Keys %d: only %zu events came back (the test needs them)", keys, fed1);
        CHECK(!pad0 && !pad1, "Keys %d: the Pad text moved (%d without feedback, %d with)", keys, (int)pad0, (int)pad1);
        CHECK(plain == echoed, "Keys %d: the instrument plays its own notes back", keys);
    }
    {   // project loads while the echoes come back: what was sent before a load is still not played after it
        bool pad0 = false, pad1 = false;
        size_t fed0 = 0, fed1 = 0;
        const std::vector<float> plain = echoRun(1, false, 30.0, &pad0, &fed0, true);
        const std::vector<float> echoed = echoRun(1, true, 30.0, &pad1, &fed1, true);
        CHECK(fed1 > 50, "with loads: only %zu events came back", fed1);
        CHECK(!pad0 && !pad1, "with loads: the Pad text moved (%d without feedback, %d with)", (int)pad0, (int)pad1);
        CHECK(plain == echoed, "with loads: the instrument plays its own notes back");
    }
    // the guard is what does it: the same note, channel and velocity past the window (60 ms) is the player's
    auto p = make();
    setOuts(*p, kBoth);
    p->set(idx("keymode"), 1.0f);
    Evs got;
    for (int i = 0; i < 2000 && count(got, 0x90u) == 0; ++i)
    {
        block(*p);
        const Evs more = wire();
        got.insert(got.end(), more.begin(), more.end());
    }
    uint32_t note = 0, st = 0, vel = 0;
    for (uint32_t e : got)
        if ((statusOf(e) & 0xF0u) == 0x90u) note = d1Of(e), st = statusOf(e), vel = d2Of(e);
    CHECK(note != 0, "no note sent");
    run(*p, 0.07, nullptr, false);
    block(*p, {{(int)st, (int)note, (int)vel}});
    CHECK(p->getInt(kDispPad) == (int)note + 1, "a note sent 70 ms ago is still taken for an echo (Pad %d)", p->getInt(kDispPad));
    p.reset();
    wire();

    // No echo comes back (the track's Input Port on Pads): the player holds the effect pad on note 60 while a layer
    // plays note 60 too, and lets go just after the layer does. The pad must be released, and act again.
    // (The layer's notes are put in here by hand, as the engine would send them: the Lead on Both is silent this early.)
    auto q = make();
    q->set(idx("lead_out"), (float)kBoth);
    run(*q, 1.0, nullptr, false);
    const int fx = 60 - 36 - 16;   // (Pad base 36: the effects from 52)
    fromEngine(0x92, 60, 90);
    run(*q, 0.3, nullptr, false);
    block(*q, {{0x90, 60, 100}});
    CHECK(tp::app::effectsHeld() == 1u << fx, "the pad on note 60 does not hold its effect (effects %#x)", tp::app::effectsHeld());
    fromEngine(0x82, 60, 0);
    block(*q, {{0x80, 60, 0}});
    CHECK(tp::app::effectsHeld() == 0, "the pad let go with the layer's note stays held (effects %#x)", tp::app::effectsHeld());
    run(*q, 0.3, nullptr, false);
    block(*q, {{0x90, 60, 100}});
    CHECK(tp::app::effectsHeld() == 1u << fx, "the pad does not act again (effects %#x)", tp::app::effectsHeld());
    block(*q, {{0x80, 60, 0}});
    CHECK(tp::app::effectsHeld() == 0, "the pad's second release (effects %#x)", tp::app::effectsHeld());
}

// The player's own notes, nothing fed back: the guard must not take them for echoes. (Until 1.1's review it matched on
// the note alone for 250 ms: on Keys Lead, with the Lead on MIDI or Both, a key pressed again within 250 ms was
// dropped every second time, because the Lead had just sent that note; on Pads, 4-7 % of presses were lost.)
void playersNotes()
{
    std::printf("8. the player's notes are never taken for echoes\n");
    for (int outMode : {kMidi, kBoth})
        for (int gapMs : {60, 120, 200, 400})
        {
            auto p = make();
            p->set(idx("keymode"), 1.0f);
            p->set(idx("lead_out"), (float)outMode);
            run(*p, 3.0, nullptr, false);
            wire();
            const int gap = gapMs * 44100 / 1000 / kBlock;
            int presses = 0, dropped = 0;
            for (int k = 0; k < 40 * gap; ++k)
            {
                std::vector<Ev> in;
                if (k % gap == 0) in.push_back({0x90, 60, 100}), ++presses;
                if (k % gap == gap / 2) in.push_back({0x80, 60, 0});
                const int e0 = state().echoOnsHeld;
                block(*p, in);
                if (state().echoOnsHeld > e0) ++dropped;
                if (k % gap == 0 && p->getInt(kDispPad) != 61) ++dropped;
            }
            const Evs got = wire();
            CHECK(dropped == 0, "Keys Lead, Lead out %d, the same key every %d ms: %d of %d presses dropped", outMode,
                  gapMs, dropped, presses);
            CHECK(count(got, 0x90u, 2) >= presses, "Keys Lead, Lead out %d, every %d ms: %d presses, the Lead sent %d",
                  outMode, gapMs, presses, count(got, 0x90u, 2));
            p.reset();
            wire();
        }
    // Pads: random presses over the three banks, a press every 250 ms, with one layer and with every layer sending
    for (int which = 0; which < 2; ++which)
    {
        auto p = make();
        if (which == 0) p->set(idx("seq_out"), (float)kMidi);
        else setOuts(*p, kBoth);
        run(*p, 20.0, nullptr, false);
        wire();
        unsigned seed = 12345;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
        const int base = p->getInt(idx("pad_base"));
        int presses = 0, dropped = 0, held = -1;
        for (long k = 0; k * kBlock < 120L * 44100; ++k)
        {
            std::vector<Ev> in;
            if (k % 86 == 0) held = base + (int)(rnd() % 40), in.push_back({0x90, held, 100}), ++presses;
            if (k % 86 == 30 && held >= 0) in.push_back({0x80, held, 0});
            const int e0 = state().echoOnsHeld;
            block(*p, in);
            if (state().echoOnsHeld > e0) ++dropped;
        }
        const Evs got = wire();
        CHECK(count(got, 0x90u) > 100, "Pads, %s: only %d notes sent (the test needs them)", which ? "every out Both" : "Seq out MIDI",
              count(got, 0x90u));
        CHECK(dropped == 0, "Pads, %s: %d of %d presses dropped as echoes", which ? "every out Both" : "Seq out MIDI", dropped, presses);
        p.reset();
        wire();
    }
    // the host's all-notes-off just after a layer's own CC 123 (Play off) still lets go of the pads held
    auto p = make();
    setOuts(*p, kMidi);
    run(*p, 5.0, nullptr, false);
    const int fx = 60 - 36 - 16;   // (Pad base 36: the effects from 52)
    block(*p, {{0x90, 60, 100}});
    CHECK(tp::app::effectsHeld() == 1u << fx, "the pad on note 60 does not hold its effect (effects %#x)", tp::app::effectsHeld());
    p->set(idx("play"), 0.0f);
    block(*p);
    block(*p, {{0xB0, 123, 0}});
    CHECK(tp::app::effectsHeld() == 0, "the host's CC 123 after the layers' own is taken for an echo (effects %#x)",
          tp::app::effectsHeld());
    p.reset();
    wire();
}

// What a receiver hears: it lets go of a note at its first note-off (it does not count). 90 s of the default piece with
// every layer on MIDI: once a second, with the port caught up, the notes on at the receiver are exactly the notes the
// engine holds (a sequence retriggers notes still on: they must go off and on again, and off only with the engine's
// last note-off), and no note-on comes for a note the receiver has on. Then, every layer back on Sound, the port's
// thread goes back to its idle rate. (Until 1.1's review the engine's note-offs went out one for one, cutting a
// retriggered note short at the receiver; and the port counted note-ons, so it could wait forever for a note-off.)
void receiver()
{
    std::printf("9. what a receiver hears\n");
    auto p = make();
    setOuts(*p, kMidi);
    std::map<int, bool> on;   // channel << 8 | note: on at the receiver
    int mismatches = 0, onOn = 0, maxCount = 0;
    const long perSecond = 44100 / kBlock;
    for (long k = 0; k * kBlock < 90L * 44100; ++k)
    {
        block(*p);
        for (int l = 0; l < kLayers; ++l)
            for (int n = 0; n < 128; ++n) maxCount = std::max(maxCount, (int)state().on[l][n]);
        if (k % perSecond != perSecond - 1) continue;
        for (uint32_t e : wire())
        {
            const uint32_t st = statusOf(e), type = st & 0xF0u, ch = st & 15u;
            const int key = (int)(ch << 8 | d1Of(e));
            if (type == 0x90u && d2Of(e) > 0)
            {
                if (on[key]) ++onOn;
                on[key] = true;
            }
            else if (type == 0x80u) on[key] = false;
            else if (type == 0xB0u && d1Of(e) == 123)
                for (auto& kv : on)
                    if ((kv.first >> 8) == (int)ch) kv.second = false;
        }
        for (int l = 0; l < kLayers; ++l)
            for (int n = 0; n < 128; ++n)
                if (on[l << 8 | n] != (state().on[l][n] > 0))
                {
                    if (++mismatches <= 5)
                        std::printf("   at %ld s: channel %d note %d: the engine holds it %d times, the receiver has it %s\n",
                                    k / perSecond + 1, l + 1, n, state().on[l][n], on[l << 8 | n] ? "on" : "off");
                }
    }
    std::printf("   the engine held a note up to %d times at once\n", maxCount);
    CHECK(maxCount > 1, "no note was retriggered while on (the test needs one)");
    CHECK(mismatches == 0, "%d times the receiver's notes were not the engine's", mismatches);
    CHECK(onOn == 0, "%d note-ons for a note the receiver had on", onOn);

    setOuts(*p, kSound);
    run(*p, 0.5, nullptr, false);
    wire();
    uint32_t r0 = 0, r1 = 0;
    bool port = false;
    caughtUpForTest(&r0, &port);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    caughtUpForTest(&r1, &port);
    CHECK(r1 - r0 < 100, "every layer back on Sound: %u rounds in 500 ms (idle: about %d)", r1 - r0, 500 / Port::kIdleMs);
    p.reset();
    wire();
}

} // namespace

int main()
{
    setLoaderForTest(&loadFake);
    allSound();
    sameMusic();
    oneLayer();
    stopAndMute();
    load();
    removal();
    feedback();
    playersNotes();
    receiver();
    CHECK(tp::midiout::users() == 0 && fake.opens.load() == fake.closes.load(), "%d users, %d opens, %d closes at the end",
          tp::midiout::users(), fake.opens.load(), fake.closes.load());
    CHECK(state().dropped.load() == 0, "%u events dropped at the ring", state().dropped.load());
    std::printf(fails ? "FAILED (%d)\n" : "test_midi_out: all passed\n", fails);
    return fails ? 1 : 0;
}
