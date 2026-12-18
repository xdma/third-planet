// SPDX-License-Identifier: GPL-3.0-only
// Third Planet: the MIDI out port and its thread (docs/v1.1-design.md, section 3).
//
// An ALSA sequencer client "Third Planet" with one port "Out", readable and open to subscription: the MPC
// subscribes to it within a second and lists it as "Third Planet Out" among its MIDI inputs and in every track's
// Input Port list (measured on MPC OS 3.11). The thread takes the audio thread's events out of the ring
// (midi_out.h) every millisecond and sends each one to the port's subscribers, with its channel.
//
// One per process, like the engine: acquire() makes it for the first plugin instance, release() ends it with the
// last, whatever the parameters say, so a project's tracks always find the port. It keeps track of the notes it has
// sent, and lets them go when it is asked to (midiout::requestAllOff) and when it ends.
//
// Without libasound (the Mac, the host simulator) there is no port: the thread only empties the ring.
// Harmony Link (link_worker.h, TP_LINK) keeps its own client and ports.
#pragma once

#include <atomic>
#include <cstdint>
#include <thread>

#include "link_alsa.h"
#include "midi_out.h"

namespace tp::midiout {

class Port
{
public:
    using Loader = tp::link::SeqApi (*)();
    explicit Port(tp::link::SeqApi api);   // (tests: a fake sequencer)
    explicit Port(Loader loader);          // the API loaded by the thread itself, at its first round
    ~Port();                               // stop()
    Port(const Port&) = delete;
    Port& operator=(const Port&) = delete;

    void start();   // the thread; if it cannot be made the plugin plays on without the port
    void stop();    // finish(), and the thread joined

    // One round, at time `nowMs` (the thread's loop; tests call it directly, with no thread): the client and its
    // port opened if they are not (tried again every kRetryMs), the ring's events sent in order, then every note
    // let go if that was asked for. An event the sequencer cannot take now (-EAGAIN) is kept and sent first in the
    // next round. A send that fails closes the client; a new one follows.
    void poll(double nowMs);
    // The end: what the ring still holds sent, every note let go, the client closed. Up to `tries` rounds if the
    // sequencer is busy.
    void finish(int tries = 50);

    bool isOpen() const { return open_.load(std::memory_order_acquire); }
    int soundingForTest() const { return soundingCount_; }   // (tests, with no thread: the notes on at the receiver)
    std::atomic<uint32_t> sent{0};         // events the sequencer took
    std::atomic<uint32_t> rounds{0};       // rounds that ended with nothing waiting
    std::atomic<uint32_t> allOffDone{0};   // the requests to let go answered so far (midiout::State::allOff's count)
    std::atomic<uint32_t> sendErrors{0};   // sends that failed (not busy)
    bool failStart = false;                // (tests: start() finds no thread to be had)

    static constexpr int kPollMs = 1;      // a layer's out is MIDI or Both, or something waits
    static constexpr int kIdleMs = 20;     // every layer on Sound
    static constexpr int kRetryMs = 2000;  // between tries to open the client
    static constexpr int kMaxTake = 4096;  // ring events a round takes at most

private:
    enum class Sent { Ok, Busy };
    void run();
    void openSeq(double nowMs);
    void closeSeq(double nowMs);
    Sent send(uint32_t event, double nowMs);
    bool allOff(double nowMs);   // false: busy, the rest in the next round
    bool waiting() const { return havePending_ || allOffDue_; }

    tp::link::SeqApi api_{};
    Loader loader_ = nullptr;
    bool loaded_ = false;
    void* h_ = nullptr;
    int port_ = -1;
    double nextTry_ = -1e18;
    uint32_t allOffSeen_ = 0;
    uint32_t pending_ = 0;
    bool havePending_ = false;
    bool allOffDue_ = false;
    uint8_t sounding_[kLayers][128] = {};   // the notes on as a receiver has them: 1 after a note-on, 0 after its note-off
    int soundingCount_ = 0;                 // ... or CC 123 on its channel; their sum
    std::atomic<bool> open_{false};
    std::atomic<bool> quit_{false};
    std::thread thread_;
};

// The process's port: made and started by the first acquire(), ended (finish(), joined) by the release() that
// matches it. Called from the plugin's constructor and destructor; never from the audio thread.
void acquire();
void release();
int users();   // (tests)
void setLoaderForTest(Port::Loader loader);   // (tests: the sequencer the next first acquire() opens; nullptr: ALSA)
// (tests) The process's port has nothing left to do: the ring is empty and every request to let go is answered.
// `rounds`: the port's count of finished rounds; two more than at a push means it has been sent. `port`: there is one.
bool caughtUpForTest(uint32_t* rounds, bool* port);

} // namespace tp::midiout
