// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// The sampling profiler (bozo/app/profiler.h): a registered thread spinning in a known function is sampled, and the
// profile names that function first; a thread that ended keeps its samples until the next start; a report is written.
// Linux: a thread that registers with SIGPROF blocked (as SDL's threads start) is sampled too, at the others' rate, and
// a thread waiting on a condition variable is named by its wait (futex), not "[libc.so.6]", with or without a timeout
// (a timed wait the signal ends with EINTR, its call number no longer in the registers).
#include "bozo/app/profiler.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

#if defined(__linux__)
#include <csignal>
#include <pthread.h>
#endif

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

    std::atomic<bool> g_stop{false};
    volatile unsigned long long g_sink = 1;

    const bozo::app::profiler::Thread *find(const bozo::app::profiler::Profile &p, const char *name)
    {
        for (const auto &thread : p.threads)
            if (thread.name == name)
                return &thread;
        return nullptr;
    }
} // namespace

// Not inlined, external: the program's symbol table names it.
extern "C" __attribute__((noinline)) void bozo_profiler_test_spin()
{
    while (!g_stop.load(std::memory_order_relaxed))
        for (int i = 0; i < 1000; ++i)
            g_sink = g_sink * 6364136223846793005ull + 1442695040888963407ull;
}

int main()
{
    namespace profiler = bozo::app::profiler;
    if (!profiler::available())
    {
        std::printf("profiler not available here: skipped\n");
        return 0;
    }
    std::atomic<int> ready{0};
    int threads = 0;
    std::thread spinner([&] {
        profiler::registerThread("spinner");
        ++ready;
        bozo_profiler_test_spin();
        profiler::unregisterThread();
    });
    ++threads;
#if defined(__linux__)
    // A thread made as SDL_CreateThread makes them: SIGPROF blocked before it registers.
    std::thread blocked([&] {
        sigset_t set;
        sigemptyset(&set);
        sigaddset(&set, SIGPROF);
        pthread_sigmask(SIG_BLOCK, &set, nullptr);
        profiler::registerThread("blocked");
        ++ready;
        bozo_profiler_test_spin();
        profiler::unregisterThread();
    });
    ++threads;
    // A thread waiting on a condition variable the whole time (in the kernel's futex call).
    std::mutex waitMutex;
    std::condition_variable waitCondition;
    bool wake = false;
    std::thread waiter([&] {
        profiler::registerThread("waiter");
        std::unique_lock lock(waitMutex);
        ++ready;
        waitCondition.wait(lock, [&] { return wake; });
        profiler::unregisterThread();
    });
    ++threads;
    std::thread timed([&] {
        profiler::registerThread("timed");
        std::unique_lock lock(waitMutex);
        ++ready;
        while (!wake)
            waitCondition.wait_for(lock, std::chrono::milliseconds(50));
        profiler::unregisterThread();
    });
    ++threads;
#endif
    while (ready < threads)
        std::this_thread::yield();
    profiler::start();
    check(profiler::running(), "running after start");
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    profiler::stop();
    check(!profiler::running(), "stopped after stop");
    g_stop = true;
    spinner.join();
#if defined(__linux__)
    blocked.join();
    {
        std::lock_guard lock(waitMutex);
        wake = true;
    }
    waitCondition.notify_all();
    waiter.join();
    timed.join();
#endif

    const profiler::Profile p = profiler::profile(10);
    check(p.seconds > 0.3, "seconds sampled");
    const profiler::Thread *t = find(p, "spinner");
    check(t != nullptr, "the spinner's thread in the profile (its samples kept after it ended)");
    if (t)
    {
        std::printf("spinner: %llu samples, top %s\n", static_cast<unsigned long long>(t->samples),
                    t->functions.empty() ? "(none)" : t->functions.front().name.c_str());
        check(t->samples >= 50, "at least 50 samples in 400 ms");
        check(!t->functions.empty() && t->functions.front().name == "bozo_profiler_test_spin", "the spinning function first");
        check(!t->functions.empty() && t->functions.front().samples * 10 >= t->samples * 8, "most samples in it");
    }
#if defined(__linux__)
    // Compared with the spinner's count, not a fixed one: a busy machine makes every thread's lower alike.
    const uint64_t enough = t ? t->samples / 2 : 0;
    const profiler::Thread *b = find(p, "blocked");
    check(b != nullptr, "the thread that started with SIGPROF blocked in the profile");
    if (b)
    {
        std::printf("blocked: %llu samples, top %s\n", static_cast<unsigned long long>(b->samples),
                    b->functions.empty() ? "(none)" : b->functions.front().name.c_str());
        check(b->samples > 0 && b->samples >= enough, "it is sampled as often as the others");
        check(!b->functions.empty() && b->functions.front().name == "bozo_profiler_test_spin", "in its function");
    }
    const profiler::Thread *w = find(p, "waiter");
    check(w != nullptr, "the waiting thread in the profile");
    if (w)
    {
        std::printf("waiter: %llu samples, top %s\n", static_cast<unsigned long long>(w->samples),
                    w->functions.empty() ? "(none)" : w->functions.front().name.c_str());
        check(w->samples > 0 && w->samples >= enough, "a waiting thread is sampled too");
        check(!w->functions.empty() && w->functions.front().name.find("in the kernel, futex") != std::string::npos,
              "its wait named by the kernel call (futex), not as an unnamed library frame");
    }
    const profiler::Thread *tw = find(p, "timed");
    check(tw != nullptr, "the thread in timed waits in the profile");
    if (tw)
    {
        std::printf("timed: %llu samples, top %s\n", static_cast<unsigned long long>(tw->samples),
                    tw->functions.empty() ? "(none)" : tw->functions.front().name.c_str());
        check(!tw->functions.empty() && tw->functions.front().name.find("in the kernel, futex") != std::string::npos,
              "a timed wait named by its call too");
        uint64_t unnamed = 0;
        for (const auto &f : tw->functions)
            if (f.name.rfind("[", 0) == 0)
                unnamed += f.samples;
        check(unnamed * 10 <= tw->samples, "at most a tenth of its samples unnamed");
    }
#endif

    const std::string path = (std::filesystem::temp_directory_path() / "bozo_profiler_test" / "report.txt").string();
    check(profiler::writeReport(path), "report written");
    std::ifstream in(path);
    const std::string report((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    check(report.find("bozo_profiler_test_spin") != std::string::npos, "report names the function");
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(path).parent_path(), ec);

    if (g_failures)
        return 1;
    std::printf("profiler tests passed\n");
    return 0;
}
