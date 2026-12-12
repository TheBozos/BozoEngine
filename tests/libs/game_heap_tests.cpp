// bozo-game-heap-tests: the libc heap's bounds (Libraries::gameHeap, docs/specs/libraries.md section 2.2): from
// SetupHeap's start to EndOfHeap's end, the main thread's stack's bottom (issue #260), not the end of RAM.
#include "bozo/ee/dispatcher.h"
#include "bozo/libs/libraries.h"

#include <cstdio>
#include <stdexcept>
#include <string>

namespace
{
    int g_failures = 0;

    void eq(const char *what, long long got, long long want)
    {
        if (got == want)
            return;
        ++g_failures;
        std::printf("FAIL %s: 0x%llx, expected 0x%llx\n", what, got, want);
    }

    struct TestHost final : bozo::ee::Host
    {
        void libraryCall(bozo::ee::Dispatcher &, R5900Context *, uint32_t) override { throw std::runtime_error("unexpected library"); }
        void vu0Microprogram(bozo::ee::Dispatcher &, R5900Context *, uint32_t) override
        {
            throw std::runtime_error("unexpected microprogram");
        }
        void ioRead(bozo::ee::Dispatcher &, R5900Context *, uint32_t, uint32_t, uint64_t[2]) override { throw std::runtime_error("unexpected IO"); }
        void ioWrite(bozo::ee::Dispatcher &, R5900Context *, uint32_t, uint32_t, const uint64_t[2]) override
        {
            throw std::runtime_error("unexpected IO");
        }
        void fault(bozo::ee::Dispatcher &, R5900Context *, const std::string &why) override { throw std::runtime_error(why); }
    };

    // The main thread's stack as Soulcalibur III sets it up: 128 KB from 0x1fdff00.
    void endsAtTheMainStack()
    {
        TestHost host;
        bozo::ee::Dispatcher d(host);
        d.boot(0x100000, 0x1FFF000);
        d.kernel().threadSetup(0x1FDFF00, 0x20000, 0);
        bozo::libs::Libraries l;
        l.attach(d);
        bozo::libs::Heap &heap = l.gameHeap();
        eq("the heap ends at the main stack's bottom", heap.totalFree(), 0x1FDFF00);
        // A game's probe for the largest block it can get (SC3's at boot): the block stops under the stack.
        const uint32_t largest = heap.largestFree();
        const uint32_t block = heap.allocate(largest);
        eq("the largest block's end", static_cast<long long>(block) + largest, 0x1FDFF00);
        eq("nothing left over the stack", heap.allocate(16), 0);
    }

    // No dispatcher (a library on its own): the end of RAM, as before.
    void endOfRamWithoutAKernel()
    {
        bozo::libs::Libraries l;
        eq("without a kernel, the end of RAM", l.gameHeap().totalFree(), 0x2000000);
    }

    // Before any SetupThread: the end of RAM.
    void endOfRamBeforeSetupThread()
    {
        TestHost host;
        bozo::ee::Dispatcher d(host);
        d.boot(0x100000, 0x1FFF000);
        bozo::libs::Libraries l;
        l.attach(d);
        eq("before SetupThread, the end of RAM", d.heapEnd(), 0x2000000);
    }

    void endOfRamForAStackOutsideRam(uint32_t stack, uint32_t size, const char *what)
    {
        TestHost host;
        bozo::ee::Dispatcher d(host);
        d.boot(0x100000, 0x1FFF000);
        d.kernel().threadSetup(stack, size, 0);
        bozo::libs::Libraries l;
        l.attach(d);
        eq(what, l.gameHeap().totalFree(), 0x2000000);
    }
}

int main()
{
    endsAtTheMainStack();
    endOfRamWithoutAKernel();
    endOfRamBeforeSetupThread();
    endOfRamForAStackOutsideRam(0xFFFFFFFFu, 0, "a stack of -1 without a size, the end of RAM");
    endOfRamForAStackOutsideRam(0x70003000u, 0x1000, "a stack in the scratchpad, the end of RAM");
    if (g_failures)
        return 1;
    std::printf("game heap: all tests passed\n");
    return 0;
}
