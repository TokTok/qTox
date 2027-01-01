/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QObject>

#include <chrono>
#include <semaphore>
#include <thread>

/**
 * @brief Logs when the thread that created it stops running its event loop.
 *
 * Silent while the event loop runs. When it hasn't run for the given time, logs
 * a warning with the thread's stack, then a line when it runs again.
 */
class StallWatchdog
{
public:
    explicit StallWatchdog(std::chrono::milliseconds stall);
    ~StallWatchdog();

private:
    void watch(std::chrono::milliseconds stall, bool canCapture);

    // Lives in the watched thread, so what we invoke on it runs in its event loop.
    QObject watched;
    std::counting_semaphore<> answered{0};
    std::binary_semaphore stopping{0};
    std::thread watcher;
};
