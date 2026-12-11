// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// Measures a port's settings window may turn on and off while the game runs (a Debug tab, for instance): each is -1
// until the window sets it, the environment's variable then deciding as before (read once); 0 off, 1 on. Off, a
// measure costs the test of its flag (an atomic load a frame).
#pragma once

#include <atomic>

namespace bozo::app::debug
{
    inline std::atomic<int> frameStats{-1}; // PS2X_FRAME_STATS: the frame pacer's [frame] lines
    inline std::atomic<int> audioStats{-1}; // AudioOptions::stats: the sound queue's [audio] lines

    // The flag's choice, or the environment's (`fromEnvironment`, read once by the caller) when unset.
    inline bool on(const std::atomic<int> &flag, bool fromEnvironment)
    {
        const int value = flag.load(std::memory_order_relaxed);
        return value < 0 ? fromEnvironment : value != 0;
    }
}
