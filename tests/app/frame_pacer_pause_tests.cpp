// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// The player's pause (FramePacer::userPause, the window's Pause key): a paced game holds at its frame end, each
// pauseSteps() step lets exactly one frame through (F10's frame advance, a state's two frames), and it goes on when the
// pause is lifted. An unpaced game (a headless run) never holds.
#include "bozo/app/frame_pacer.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace
{
    int g_failures = 0;

    void check(bool ok, const char *what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            ++g_failures;
        }
    }

    void wait(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
}

int main()
{
    using bozo::app::FramePacer;
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> frames{0};
    FramePacer pacer;
    pacer.setCap(1000);
    pacer.setPaced(true);
    std::thread game([&]
                     {
                         while (!stop.load())
                         {
                             pacer.frameEnd();
                             frames.fetch_add(1);
                         }
                     });
    wait(100);
    check(frames.load() > 20, "the game runs before the pause");

    FramePacer::userPause().store(true);
    wait(100); // the frame in flight ends
    const uint64_t held = frames.load();
    wait(200);
    check(frames.load() == held, "a paused game makes no frame");

    FramePacer::pauseSteps().fetch_add(1u);
    wait(150);
    check(frames.load() == held + 1, "one step: one frame");
    FramePacer::pauseSteps().fetch_add(2u);
    wait(150);
    check(frames.load() == held + 3, "two steps: two more frames");
    check(FramePacer::pauseSteps().load() == 0u, "the steps are used up");

    FramePacer::userPause().store(false);
    wait(100);
    check(frames.load() > held + 20, "the game goes on once the pause is lifted");

    // Unpaced (a headless run): the pause does not hold it.
    pacer.setPaced(false);
    FramePacer::userPause().store(true);
    wait(50);
    const uint64_t unpaced = frames.load();
    wait(50);
    check(frames.load() > unpaced, "an unpaced game ignores the pause");
    FramePacer::userPause().store(false);

    stop.store(true);
    game.join();
    if (g_failures == 0)
        std::printf("frame pacer pause: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
