// SPDX-License-Identifier: GPL-3.0-only
// Third Planet: the MIDI out port and its thread (midi_port.h).
#include "midi_port.h"

#include <chrono>
#include <cstring>
#include <new>
#include <system_error>

#include <pthread.h>

#include "progression_file.h"

namespace tp::midiout {

namespace {

using namespace tp::link;

double nowMs()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// The thread's name, for whoever looks at the process (top -H, a debugger, a crash report). 15 characters at most.
void nameThread()
{
#if defined(__APPLE__)
    pthread_setname_np("tp-midi-out");
#elif defined(__linux__)
    pthread_setname_np(pthread_self(), "tp-midi-out");
#endif
}

// The process's one port. Plain pointers and a statically initialised mutex: nothing here has a destructor, so
// nothing is left in the C library's exit list when the MPC unloads the plugin, or ends with it loaded.
pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
Port* gPort = nullptr;
int gUsers = 0;
Port::Loader gLoader = nullptr;   // (tests; nullptr: libasound)

} // namespace

// (a request to let go that was made before this port was: not this port's)
Port::Port(SeqApi api) : api_(api), loaded_(true), allOffSeen_(state().allOff.load(std::memory_order_acquire))
{
    allOffDone.store(allOffSeen_, std::memory_order_relaxed);
}
Port::Port(Loader loader) : loader_(loader), allOffSeen_(state().allOff.load(std::memory_order_acquire))
{
    allOffDone.store(allOffSeen_, std::memory_order_relaxed);
}
Port::~Port()
{
    stop();
    if (h_) closeSeq(0.0);   // (never started, or polled by a test: the client is not left open)
}

void Port::start()
{
    if (thread_.joinable()) return;
    quit_.store(false, std::memory_order_release);
    try
    {
        if (failStart) throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
        thread_ = std::thread([this] { run(); });
    }
    catch (const std::system_error&)
    {
        // (no thread, no port: the plugin plays on; the ring fills, and the audio thread's pushes are refused)
    }
}

void Port::stop()
{
    if (!thread_.joinable()) return;
    quit_.store(true, std::memory_order_release);
    thread_.join();
}

void Port::run()
{
    nameThread();
    while (!quit_.load(std::memory_order_acquire))
    {
        poll(nowMs());
        tp::prog::service();   // (Export chords: this thread always runs, so it writes the file; at once when none waits)
        const bool busy = state().active.load(std::memory_order_acquire) || waiting() || soundingCount_ > 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(busy ? kPollMs : kIdleMs));
    }
    // (a snapshot posted just before the last instance went: written now, not under whatever project comes next; no
    // audio thread posts any more, so this is the last)
    tp::prog::service();
    finish();
}

void Port::poll(double now)
{
    if (!loaded_)
    {
        if (loader_) api_ = loader_();
        loaded_ = true;
    }
    if (api_.ok && !h_ && now >= nextTry_) openSeq(now);

    if (havePending_)
    {
        if (send(pending_, now) == Sent::Busy) return;
        havePending_ = false;
    }
    uint32_t e;
    for (int n = 0; n < kMaxTake && take(e); ++n)
        if (send(e, now) == Sent::Busy)
        {
            pending_ = e;
            havePending_ = true;
            return;
        }
    // (after the ring: a request follows the events that were pushed before it)
    const uint32_t want = state().allOff.load(std::memory_order_acquire);
    if (want != allOffSeen_)
    {
        allOffSeen_ = want;
        allOffDue_ = true;
    }
    if (allOffDue_ && allOff(now)) allOffDue_ = false;
    if (!allOffDue_)
    {
        allOffDone.store(allOffSeen_, std::memory_order_release);
        rounds.store(rounds.load(std::memory_order_relaxed) + 1, std::memory_order_release);
    }
}

void Port::finish(int tries)
{
    allOffDue_ = true;
    for (int i = 0; i < tries; ++i)
    {
        poll(nowMs());
        if (!waiting() && state().ring.empty()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(kPollMs));
    }
    closeSeq(nowMs());
    nextTry_ = -1e18;   // (a start after this opens at once)
    havePending_ = allOffDue_ = false;
}

// The client and its port. Whatever fails, the next try is kRetryMs away.
void Port::openSeq(double now)
{
    nextTry_ = now + kRetryMs;
    void* h = nullptr;
    if (api_.open(&h, "default", kSeqOpenDuplex, 0) < 0 || !h) return;
    h_ = h;
    api_.setName(h_, "Third Planet");
    const bool nonblocking = api_.nonblock(h_, 1) >= 0;   // (or a full sequencer would hold the thread, and the join)
    // READ and SUBS_READ: anyone may subscribe to the port, and the MPC does (it lists it as "Third Planet Out").
    port_ = api_.createPort(h_, "Out", kSeqCapRead | kSeqCapSubsRead, kSeqTypeMidiGeneric | kSeqTypeApplication);
    if (!nonblocking || port_ < 0)
    {
        closeSeq(now);
        return;
    }
    open_.store(true, std::memory_order_release);
}

// The client goes, and its port and subscriptions with it: nothing sounds through it any more.
void Port::closeSeq(double now)
{
    (void)now;
    if (h_) api_.close(h_);
    h_ = nullptr;
    port_ = -1;
    std::memset(sounding_, 0, sizeof sounding_);
    soundingCount_ = 0;
    open_.store(false, std::memory_order_release);
}

// One event, direct to the port's subscribers. With no client it goes nowhere (and counts as taken).
Port::Sent Port::send(uint32_t e, double now)
{
    if (!h_) return Sent::Ok;
    const uint32_t st = statusOf(e), type = st & 0xF0u, ch = st & 15u, d1 = d1Of(e), d2 = d2Of(e);
    SeqEvent ev;
    std::memset(&ev, 0, sizeof ev);
    ev.queue = kSeqQueueDirect;
    ev.source.port = (unsigned char)port_;
    ev.dest.client = kSeqAddrSubscribers;
    ev.dest.port = kSeqAddrUnknown;
    if (type == 0x90u || type == 0x80u)
    {
        ev.type = type == 0x90u ? kSeqEvNoteOn : kSeqEvNoteOff;
        ev.data.note.channel = (unsigned char)ch;
        ev.data.note.note = (unsigned char)d1;
        ev.data.note.velocity = (unsigned char)d2;
    }
    else if (type == 0xB0u)
    {
        ev.type = kSeqEvController;
        ev.data.control.channel = (unsigned char)ch;
        ev.data.control.param = d1;
        ev.data.control.value = (int)d2;
    }
    else
        return Sent::Ok;   // (nothing else is ever pushed)
    const int r = api_.outputDirect(h_, &ev);
    if (r == -kSeqEAgain) return Sent::Busy;
    if (r < 0)
    {
        sendErrors.store(sendErrors.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        closeSeq(now);
        nextTry_ = now + kRetryMs;
        return Sent::Ok;   // (lost with the client)
    }
    sent.store(sent.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    if (ch < (uint32_t)kLayers)
    {   // (as a receiver sees it: a note is on or off; CC 123 lets go of the channel's)
        if (type == 0x90u && d2 != 0)
        {
            if (!sounding_[ch][d1]) sounding_[ch][d1] = 1, ++soundingCount_;
        }
        else if (type == 0x80u || type == 0x90u)
        {
            if (sounding_[ch][d1]) sounding_[ch][d1] = 0, --soundingCount_;
        }
        else if (d1 == 123)
            for (uint8_t& n : sounding_[ch])
                if (n) n = 0, --soundingCount_;
    }
    return Sent::Ok;
}

// Every note this port has sent and not let go: a note-off each.
bool Port::allOff(double now)
{
    for (uint32_t ch = 0; ch < (uint32_t)kLayers && soundingCount_ > 0; ++ch)
        for (uint32_t n = 0; n < 128 && soundingCount_ > 0; ++n)
            if (sounding_[ch][n])
            {
                if (!h_) return true;   // (the client went, in send())
                if (send(pack(0x80u | ch, n, 0), now) == Sent::Busy) return false;
            }
    return true;
}

void acquire()
{
    pthread_mutex_lock(&gLock);
    if (gUsers++ == 0)
    {
        gPort = new (std::nothrow) Port(gLoader ? gLoader : &tp::link::loadAlsa);
        if (gPort) gPort->start();
    }
    pthread_mutex_unlock(&gLock);
}

void release()
{
    pthread_mutex_lock(&gLock);
    if (gUsers > 0 && --gUsers == 0)
    {
        delete gPort;   // (finish(): the notes let go, the client closed; the thread joined)
        gPort = nullptr;
    }
    pthread_mutex_unlock(&gLock);
}

void setLoaderForTest(Port::Loader loader)
{
    pthread_mutex_lock(&gLock);
    gLoader = loader;
    pthread_mutex_unlock(&gLock);
}

bool caughtUpForTest(uint32_t* rounds, bool* port)
{
    pthread_mutex_lock(&gLock);
    bool done = true;
    *rounds = 0;
    *port = gPort != nullptr;
    if (gPort)
    {
        *rounds = gPort->rounds.load(std::memory_order_acquire);
        done = state().ring.empty() && gPort->allOffDone.load(std::memory_order_acquire) == state().allOff.load(std::memory_order_acquire);
    }
    pthread_mutex_unlock(&gLock);
    return done;
}

int users()
{
    pthread_mutex_lock(&gLock);
    const int n = gUsers;
    pthread_mutex_unlock(&gLock);
    return n;
}

} // namespace tp::midiout
