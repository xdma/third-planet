// SPDX-License-Identifier: GPL-3.0-only
// Third Planet: MIDI out per layer, the audio thread's side (docs/v1.1-design.md, section 3).
//
// NACHTFAHRT sends MIDI from its render (amb.c midi(), en_midi_out): channel 1 the Drone, 2 the Sequence, 3 the
// Lead, 4 Sequence 2, plus clock, transport and CC 123. fromEngine() keeps the notes and CC 123 of the layers whose
// out is MIDI or Both and puts them into a lock-free ring; the port's thread (midi_port.h) takes them out and sends
// them to "Third Planet Out". Everything else is dropped: the MPC is the clock.
//
// There is one engine per process (engine.h), so there is one of these per process: `state()`. Only the instance
// that owns the engine calls the audio thread's functions, on its audio thread (and ownerGone() as it goes); the
// port's thread calls take() and reads `allOff` and `active`; requestAllOff() may come from any thread.
//
// No allocation, no locks, no I/O. No dependencies (the null tests compile engine_unit.cpp alone), and nothing here
// has a destructor (the MPC ends its process with the plugin loaded).
#pragma once

#include <atomic>
#include <cstdint>

namespace tp::midiout {

constexpr int kLayers = 4;   // Drone, Sequence, Lead, Sequence 2: MIDI channels 1..4, as the engine sends them
enum Mode : uint8_t { kSound, kMidi, kBoth };   // the parameter's choices, in its order

// One MIDI event as the ring carries it: status | d1 << 8 | d2 << 16.
constexpr uint32_t pack(uint32_t st, uint32_t d1, uint32_t d2) { return (st & 255u) | (d1 & 127u) << 8 | (d2 & 127u) << 16; }
constexpr uint32_t statusOf(uint32_t e) { return e & 255u; }
constexpr uint32_t d1Of(uint32_t e) { return (e >> 8) & 127u; }
constexpr uint32_t d2Of(uint32_t e) { return (e >> 16) & 127u; }

// One producer (the audio thread), one consumer (the port's thread). Full: the push is refused.
template <int N>
class Ring
{
    static_assert(N >= 2 && (N & (N - 1)) == 0, "Ring<N>: N a power of two");
    static_assert(std::atomic<uint32_t>::is_always_lock_free, "Ring: 32-bit atomics must be lock-free");

public:
    bool push(uint32_t e)
    {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        if (h - tail_.load(std::memory_order_acquire) >= (uint32_t)N) return false;
        items_[h & (N - 1)].store(e, std::memory_order_relaxed);
        head_.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(uint32_t& e)
    {
        const uint32_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) return false;
        e = items_[t & (N - 1)].load(std::memory_order_relaxed);
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }
    bool empty() const { return tail_.load(std::memory_order_acquire) == head_.load(std::memory_order_acquire); }

private:
    std::atomic<uint32_t> items_[N] = {};
    std::atomic<uint32_t> head_{0};   // written by the producer
    std::atomic<uint32_t> tail_{0};   // written by the consumer
};

// The feedback guard. The Third Planet track listens to All Ports by default, so the notes it sends come back as
// its own MIDI in. Every event sent is remembered for kEchoFrames; an event coming in that matches one is its echo:
// dropped, and the memory of it with it (so each is dropped once).
// A match is the same kind (note on, note off, CC 123) and the same note. The channel is not required to match: the
// MPC may hand a plugin its track's events on another channel than they came in on (not measured on the device).
// When several remembered events match, one on the event's own channel goes first.
// A note-off is an echo only if a note-on of its note was dropped before it and has had no note-off since
// (echoOns): otherwise a pad the player holds, let go just as a layer lets go of the same note, would never be
// released (with the track on Pads or a keyboard no echo comes back, and the memory matches the player instead).
// What is left: a note the player presses within kEchoFrames of a layer sending the same note is not played.
constexpr int kEchoSlots = 256;
constexpr uint32_t kEchoFrames = 11025;   // 250 ms of audio
enum EchoKind : uint8_t { kEchoNone, kEchoOn, kEchoOff, kEchoCc123 };

struct State
{
    // the audio thread's
    uint8_t mode[kLayers] = {};
    uint8_t on[kLayers][128] = {};   // each note's note-ons sent and not yet let go
    uint16_t held[kLayers] = {};     // ... their sum, a layer
    uint32_t frames = 0;             // the audio's clock (tick())
    struct Echo { uint32_t at; uint8_t kind, channel, note; } echo[kEchoSlots] = {};
    uint32_t echoNext = 0;
    uint32_t echoLast = 0;           // when the last one was remembered
    bool echoAny = false;
    uint8_t echoOns[128] = {};       // note-ons dropped as echoes whose note-off has not come in yet, a note
    uint16_t echoOnsHeld = 0;        // ... their sum

    // shared
    Ring<1024> ring;
    std::atomic<uint32_t> allOff{0};    // counts requests: the port lets go of every note it has sent
    std::atomic<uint32_t> dropped{0};   // events the ring refused (the port's thread is not taking them)
    std::atomic<bool> active{false};    // a layer's out is MIDI or Both: the port's thread wakes every millisecond
};

inline State& state()
{
    static State s;   // (constant-initialised and trivially destructible: no guard, no destructor)
    return s;
}

// Any thread: the port lets go of every note it has sent (the engine's owner goes away, the ring overflowed).
inline void requestAllOff() { state().allOff.fetch_add(1, std::memory_order_release); }

namespace detail {

inline void remember(State& s, uint8_t kind, uint32_t channel, uint32_t note)
{
    State::Echo& e = s.echo[s.echoNext++ % kEchoSlots];
    e.at = s.frames;
    e.kind = kind;
    e.channel = (uint8_t)channel;
    e.note = (uint8_t)note;
    s.echoLast = s.frames;
    s.echoAny = true;
}

inline void send(State& s, uint32_t st, uint32_t d1, uint32_t d2)
{
    if (!s.ring.push(pack(st, d1, d2)))
    {   // (the port's thread has stopped taking: what it has sent is let go when it runs again)
        s.dropped.store(s.dropped.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        requestAllOff();
        return;
    }
    const uint32_t type = st & 0xF0u;
    remember(s, type == 0x90u ? kEchoOn : type == 0x80u ? kEchoOff : kEchoCc123, st & 15u, d1);
}

} // namespace detail

// ---- the audio thread ----

inline bool anyMidi()
{
    const State& s = state();
    for (int l = 0; l < kLayers; ++l)
        if (s.mode[l] != kSound) return true;
    return false;
}

// A layer's notes still on let go: a note-off each. Then CC 123, if the layer's out is MIDI or Both (or was, with
// notes on).
inline void flush(int layer)
{
    State& s = state();
    if (layer < 0 || layer >= kLayers) return;
    const bool any = s.held[layer] != 0;
    if (any)
        for (uint32_t n = 0; n < 128; ++n)
            if (s.on[layer][n])
            {
                s.on[layer][n] = 0;
                detail::send(s, 0x80u | (uint32_t)layer, n, 0);
            }
    s.held[layer] = 0;
    if (any || s.mode[layer] != kSound) detail::send(s, 0xB0u | (uint32_t)layer, 123, 0);
}
inline void flushAll()
{
    for (int l = 0; l < kLayers; ++l) flush(l);
}

// A layer's out. Back to Sound: its notes are let go first (the engine's own note-offs come later, and are for a
// layer that no longer sends).
inline void setMode(int layer, int mode)
{
    State& s = state();
    if (layer < 0 || layer >= kLayers) return;
    const uint8_t m = mode == kMidi ? kMidi : mode == kBoth ? kBoth : kSound;
    if (m == s.mode[layer]) return;
    if (m == kSound) flush(layer);
    s.mode[layer] = m;
    s.active.store(anyMidi(), std::memory_order_release);
}

// The engine's owner goes away (its destructor: not the audio thread, but no audio thread runs the engine then, and
// the next owner takes it only afterwards). Every layer back on Sound with no note on, for whoever owns the engine
// next; what was sent is let go by the port's thread.
inline void ownerGone()
{
    State& s = state();
    for (int l = 0; l < kLayers; ++l)
    {
        s.mode[l] = kSound;
        s.held[l] = 0;
        for (uint8_t& n : s.on[l]) n = 0;
    }
    s.active.store(false, std::memory_order_release);
    requestAllOff();
}

// What the engine sends (en_midi_out). Kept: a note-on of a layer whose out is MIDI or Both; the note-off of a note
// that went out; CC 123 (the engine's all-notes-off: a stop, MIDI off) as flush(). Dropped: clock and transport,
// channels 5..16 (the engine's CC 123 on channel 10 too), everything of a layer on Sound, any other message.
inline void fromEngine(uint32_t st, uint32_t d1, uint32_t d2)
{
    State& s = state();
    const uint32_t type = st & 0xF0u, ch = st & 15u;
    if (st >= 0xF0u || ch >= (uint32_t)kLayers || d1 > 127u) return;
    if (type == 0x90u && (d2 & 127u) != 0)
    {
        if (s.mode[ch] == kSound) return;
        if (s.on[ch][d1] < 255) ++s.on[ch][d1], ++s.held[ch];
        detail::send(s, st, d1, d2);
    }
    else if (type == 0x80u || type == 0x90u)
    {
        if (!s.on[ch][d1]) return;   // (never sent: the layer was on Sound when the note began)
        --s.on[ch][d1], --s.held[ch];
        detail::send(s, 0x80u | ch, d1, 0);
    }
    else if (type == 0xB0u && d1 == 123)
        flush((int)ch);
}

// The audio's clock, a block at a time (the feedback guard's time).
inline void tick(int numFrames)
{
    State& s = state();
    s.frames += (uint32_t)numFrames;
    if (s.echoAny && s.frames - s.echoLast > kEchoFrames) s.echoAny = false;   // (nothing left to match: no search)
}

// An event of the MIDI in: true if it is the echo of one sent in the last kEchoFrames (see above), which is then
// forgotten. With nothing sent lately this is one test.
inline bool isEcho(uint32_t st, uint32_t d1, uint32_t d2)
{
    State& s = state();
    if (!s.echoAny && s.echoOnsHeld == 0) return false;
    const uint32_t type = st & 0xF0u, ch = st & 15u;
    const uint8_t kind = type == 0x90u && d2 != 0 ? kEchoOn
                       : type == 0x80u || type == 0x90u ? kEchoOff
                       : type == 0xB0u && d1 == 123 ? kEchoCc123 : kEchoNone;
    if (kind == kEchoNone || d1 > 127u) return false;
    if (kind == kEchoOff)
    {   // (only the note-off of a dropped note-on can be an echo; it uses that note-on up, echo or not)
        if (s.echoOns[d1] == 0) return false;
        --s.echoOns[d1], --s.echoOnsHeld;
    }
    if (!s.echoAny) return false;
    int found = -1;
    for (int k = 0; k < kEchoSlots; ++k)   // the oldest first
    {
        const int i = (int)((s.echoNext + (uint32_t)k) % kEchoSlots);
        const State::Echo& e = s.echo[i];
        if (e.kind != kind || s.frames - e.at > kEchoFrames) continue;
        if (kind != kEchoCc123 && e.note != d1) continue;
        if (e.channel == ch) { found = i; break; }
        if (found < 0) found = i;
    }
    if (found < 0) return false;
    s.echo[found].kind = kEchoNone;
    if (kind == kEchoOn && s.echoOns[d1] < 255) ++s.echoOns[d1], ++s.echoOnsHeld;
    return true;
}

// ---- the port's thread ----

inline bool take(uint32_t& event) { return state().ring.pop(event); }

// ---- tests ----

// Everything back to its first state. Only with no port thread running and no audio.
inline void resetForTest()
{
    State& s = state();
    uint32_t e;
    while (s.ring.pop(e)) {}
    for (int l = 0; l < kLayers; ++l)
    {
        s.mode[l] = kSound;
        s.held[l] = 0;
        for (uint8_t& n : s.on[l]) n = 0;
    }
    for (State::Echo& x : s.echo) x = State::Echo{};
    for (uint8_t& n : s.echoOns) n = 0;
    s.echoOnsHeld = 0;
    s.frames = s.echoNext = s.echoLast = 0;
    s.echoAny = false;
    s.allOff.store(0);
    s.dropped.store(0);
    s.active.store(false);
}

} // namespace tp::midiout
