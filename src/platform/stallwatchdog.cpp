/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "stallwatchdog.h"

#include <QDebug>

#include <tuple>

#if !defined(Q_OS_WIN) && !defined(Q_OS_WASM)
#include "src/platform/stacktrace.h"

#include <array>
#include <atomic>
#include <cerrno>
#include <csignal> // IWYU pragma: keep, sigaction()
#include <pthread.h>
#endif

namespace {
#if !defined(Q_OS_WIN) && !defined(Q_OS_WASM)
// Ignored by default and unused by qTox and Qt, so a stray one does no harm.
constexpr int stackSignal = SIGURG;

struct CapturedFrame
{
    Stacktrace::Frame frame;
    char function[256]; // frame.function doesn't outlive the handler.
};

enum class Capture
{
    Idle,
    Wanted,
    Running,
    Done,
};

std::atomic<Capture> g_capture{Capture::Idle};
std::array<CapturedFrame, 64> g_frames;
size_t g_frameCount = 0;
pthread_t g_watched;

// Runs on the stalled thread: no heap, only copies into the frames above. We
// look up the names here, because the dynamic linker's lock lets the thread
// that holds it in again, but would block the watchdog while we're in dlopen().
// NOLINTNEXTLINE(misc-const-correctness): sigaction() wants a non-const context.
void captureStack(int signum, siginfo_t* info, void* context)
{
    std::ignore = signum;
    std::ignore = info;
    Capture expected = Capture::Wanted;
    if (!g_capture.compare_exchange_strong(expected, Capture::Running)) {
        return;
    }

    const int savedErrno = errno;
    g_frameCount = 0;
    Stacktrace::processInterrupted(context, [](const Stacktrace::Frame& frame) {
        if (g_frameCount < g_frames.size()) {
            CapturedFrame& captured = g_frames[g_frameCount++];
            captured.frame = frame;
            qstrncpy(captured.function, frame.function != nullptr ? frame.function : "<unknown>",
                     sizeof(captured.function));
        }
    });
    errno = savedErrno;
    g_capture = Capture::Done;
}

/** Prepares requestStack() for the calling thread. Returns false if we can't get its stack. */
bool watchStack()
{
    // The unwinder loads what it needs on first use: here, not in the handler.
    bool supported = false;
    Stacktrace::process([&supported](const Stacktrace::Frame& frame) {
        std::ignore = frame;
        supported = true;
    });

    g_watched = pthread_self();
    struct sigaction action = {};
    sigemptyset(&action.sa_mask);
    action.sa_sigaction = captureStack;
    // Restart the system calls it interrupts in the stalled thread.
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    return supported && ::sigaction(stackSignal, &action, nullptr) == 0;
}

/** Fills g_frames with the watched thread's stack. Returns false if it didn't answer. */
bool requestStack()
{
    // The handler may still be writing the frames of a request we gave up on.
    if (g_capture == Capture::Running) {
        return false;
    }
    g_capture = Capture::Wanted;
    pthread_kill(g_watched, stackSignal);
    for (int i = 0; i < 100 && g_capture != Capture::Done; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    Capture expected = Capture::Wanted;
    g_capture.compare_exchange_strong(expected, Capture::Idle);
    return g_capture == Capture::Done;
}

void logStall(std::chrono::milliseconds stall, bool canCapture)
{
    // Before we log, because the stalled thread may hold the log's lock.
    const bool captured = canCapture && requestStack();
    qWarning().nospace() << "Event loop stalled for " << stall.count() << " ms"
                         << (captured ? ", in:" : " (no stack)");
    for (size_t i = 0; captured && i < g_frameCount; ++i) {
        Stacktrace::Frame frame = g_frames[i].frame;
        frame.function = g_frames[i].function;
        qWarning() << frame;
    }
}
#else
bool watchStack()
{
    return false;
}

void logStall(std::chrono::milliseconds stall, bool canCapture)
{
    std::ignore = canCapture;
    qWarning().nospace() << "Event loop stalled for " << stall.count() << " ms (no stack)";
}
#endif
} // namespace

StallWatchdog::StallWatchdog(std::chrono::milliseconds stall)
    : watcher{[this, stall, canCapture = watchStack()] { watch(stall, canCapture); }}
{
}

StallWatchdog::~StallWatchdog()
{
    stopping.release();
    answered.release(); // The event loop won't answer any more.
    watcher.join();
}

void StallWatchdog::watch(std::chrono::milliseconds stall, bool canCapture)
{
    using Clock = std::chrono::steady_clock;

    while (!stopping.try_acquire_for(stall / 5)) {
        const auto asked = Clock::now();
        QMetaObject::invokeMethod(&watched, [this] { answered.release(); }, Qt::QueuedConnection);
        if (answered.try_acquire_for(stall)) {
            continue;
        }

        logStall(stall, canCapture);
        answered.acquire();
        const auto stalled =
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - asked);
        qWarning().nospace() << "Event loop ran again after " << stalled.count() << " ms";
    }
}
