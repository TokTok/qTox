/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include <chrono>
#include <thread>

namespace {
/** Stalls the thread that loads this library, while it holds the dynamic linker's lock. */
struct SlowToLoad
{
    SlowToLoad()
    {
        std::this_thread::sleep_for(std::chrono::seconds(2));
    }
};

const SlowToLoad slowToLoad;
} // namespace
