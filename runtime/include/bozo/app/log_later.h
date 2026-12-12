// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Bozos (boubou666 and Arzaroth). MIT licence (see LICENSE at the repository root).
//
// A line for the log written later, by a thread of its own: for a thread whose time counts (a game's). stderr goes to
// a pipe a reader thread empties (startLogging); a write to it waits whenever that pipe is busy, and under Wine such a
// write from the game's thread took up to about 17 ms now and then (Soulcalibur III: a frame of ~34 ms every 2 s while
// its measures wrote, gone once its lines were queued). Here the caller only formats and queues; the writer thread
// writes to stderr, the log as before, in order. flushLog (app.h) waits for the queue to empty.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace bozo::app
{
    namespace detail
    {
        struct LaterLog
        {
            std::mutex mutex;
            std::condition_variable queued, written;
            std::deque<std::string> lines;
            bool started = false, writing = false;
        };
        // Never destroyed: the writer thread may outlive static destruction at exit.
        inline LaterLog &laterLog()
        {
            static LaterLog *log = new LaterLog;
            return *log;
        }
    }

    inline void logLaterText(std::string text)
    {
        detail::LaterLog &log = detail::laterLog();
        std::lock_guard<std::mutex> lock(log.mutex);
        if (!log.started)
        {
            log.started = true;
            std::thread([&log] {
                std::unique_lock<std::mutex> lock(log.mutex);
                for (;;)
                {
                    log.queued.wait(lock, [&log] { return !log.lines.empty(); });
                    std::string text;
                    while (!log.lines.empty())
                    {
                        text += log.lines.front();
                        log.lines.pop_front();
                    }
                    log.writing = true;
                    lock.unlock();
                    std::fwrite(text.data(), 1, text.size(), stderr);
                    std::fflush(stderr);
                    lock.lock();
                    log.writing = false;
                    log.written.notify_all();
                }
            }).detach();
        }
        log.lines.push_back(std::move(text));
        log.queued.notify_one();
    }

    // printf's format; a line of up to 1 KB (longer is cut).
    inline void logLater(const char *format, ...) __attribute__((format(printf, 1, 2)));
    inline void logLater(const char *format, ...)
    {
        char line[1024];
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(line, sizeof line, format, args);
        va_end(args);
        if (n > 0)
            logLaterText(std::string(line, static_cast<size_t>(n) < sizeof line ? static_cast<size_t>(n) : sizeof line - 1u));
    }

    // Waits until the queued lines are written (at most `limit`).
    inline void flushLogLater(std::chrono::milliseconds limit)
    {
        detail::LaterLog &log = detail::laterLog();
        std::unique_lock<std::mutex> lock(log.mutex);
        log.written.wait_for(lock, limit, [&log] { return log.lines.empty() && !log.writing; });
    }

    // flushLogLater for a crash handler: gives up at once when the queue's lock is taken (by the crashed thread, maybe).
    inline void tryFlushLogLater(std::chrono::milliseconds limit)
    {
        detail::LaterLog &log = detail::laterLog();
        std::unique_lock<std::mutex> lock(log.mutex, std::try_to_lock);
        if (lock.owns_lock())
            log.written.wait_for(lock, limit, [&log] { return log.lines.empty() && !log.writing; });
    }
}
