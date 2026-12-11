// BozoEngine's runtime core: what recompiled code runs on (guest memory, the function table and overrides, COP0's
// Status) and the interface through which the runtime's services (the kernel, the native libraries, VU0's native
// microprograms, I/O) answer the generated code's requests.
//
// This is the start of phase 2's runtime (docs/PLAN.md). The replay harness (tools/replay, docs/specs/replay.md) is
// its first user: it plugs in services that answer every request from a capture's log. The real runtime will plug in
// the kernel and native libraries behind the same interface.
#pragma once

#include "bozo/runtime_api.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace bozo::port
{
    class Host;
}

namespace bozo
{
    // ---- Guest memory --------------------------------------------------------------------------------------------
    // One host block holding main RAM (32 MB), the scratchpad (16 KB) and VU0's data memory (4 KB), in that order: the
    // "flat space" of docs/specs/capture.md section 3. Every other guest address has no memory behind it (it goes to
    // the services as I/O).
    constexpr uint32_t kFlatRamOffset = 0x0000000u;
    constexpr uint32_t kFlatScratchpadOffset = 0x2000000u;
    constexpr uint32_t kFlatVu0Offset = 0x2004000u;
    constexpr uint32_t kFlatBytes = 0x2005000u;
    constexpr uint32_t kScratchpadBase = 0x70000000u;
    constexpr uint32_t kScratchpadBytes = 0x4000u;
    constexpr uint32_t kVu0DataBase = 0x11004000u; // VU0 data memory as the EE sees it
    constexpr uint32_t kVu0DataBytes = 0x1000u;

    class GuestMemory
    {
    public:
        GuestMemory();
        uint8_t *flat() { return flat_.get(); }
        const uint8_t *flat() const { return flat_.get(); }
        uint8_t *ram() { return flat_.get() + kFlatRamOffset; }
        uint8_t *scratchpad() { return flat_.get() + kFlatScratchpadOffset; }
        uint8_t *vu0Data() { return flat_.get() + kFlatVu0Offset; }

        // The flat offset of a guest address with `size` bytes of memory behind it, or -1 (I/O, nothing there).
        // RAM through KSEG0/KSEG1 and the EE's uncached views; the scratchpad; VU0 data memory.
        static int64_t flatOffset(uint32_t address, uint32_t size);
        uint8_t *hostPointer(uint32_t address, uint32_t size)
        {
            const int64_t o = flatOffset(address, size);
            return o < 0 ? nullptr : flat_.get() + o;
        }

    private:
        std::unique_ptr<uint8_t[]> flat_;
    };

    // ---- Functions -------------------------------------------------------------------------------------------------
    // The generated function table (every guest function and extra entry by address, sorted) and the overrides: guest
    // addresses bound to native functions (the port's replacements and the native library calls, abi.md section 5).
    // Overrides are looked up first. Before an override runs, ctx->pc holds the address it was reached at.
    class FunctionTable
    {
    public:
        void setGenerated(const BozoFunctionEntry *table, size_t count)
        {
            table_ = table;
            count_ = count;
            forgetCalls();
        }
        RecompiledFunction generated(uint32_t address) const; // nullptr if none
        // The resume table (every function's range and the entry running it from ctx->pc).
        void setResume(const BozoResumeEntry *table, size_t count)
        {
            resume_ = table;
            resumeCount_ = count;
        }
        const BozoResumeEntry *resumeEntry(uint32_t pc) const; // the function holding pc, nullptr if none
        void setOverride(uint32_t address, RecompiledFunction fn);
        RecompiledFunction override(uint32_t address) const; // nullptr if none
        // An indirect call's target: its override if it has one (`isOverride`), else its generated function; nullptr if
        // neither. The same answer as override() then generated(), kept in a small cache (a function pointer called
        // again and again would otherwise search both tables each time); never cached inside the modules' span.
        RecompiledFunction callTarget(uint32_t address, bool &isOverride) const;
        void clearOverrides()
        {
            overrides_.clear();
            forgetCalls();
        }
        size_t overrideCount() const { return overrides_.size(); }
        // Statically compiled images sharing a guest address range. A module is callable only while the
        // resident identity bytes match. The resident storage and generated tables outlive this table. Modules may
        // overlap (a game loads one into another's span, over its tail): where two match, the one starting higher wins,
        // its header being inside the other's span means it was loaded over that part.
        // This selects native code; it never loads or interprets guest instructions.
        void addModule(uint32_t start, uint32_t end, const uint8_t *resident,
                       std::vector<uint8_t> identity, const BozoFunctionEntry *functions, size_t count,
                       const BozoResumeEntry *resume, size_t resumeCount);
        void clearModules()
        {
            forgetCalls();
            modules_.clear();
            modulesLow_ = ~0u;
            modulesHigh_ = 0;
            lastModule_ = nullptr;
        }

    private:
        const BozoFunctionEntry *table_ = nullptr;
        size_t count_ = 0;
        const BozoResumeEntry *resume_ = nullptr;
        size_t resumeCount_ = 0;
        std::vector<BozoFunctionEntry> overrides_; // sorted by address
        struct Module
        {
            uint32_t start, end;
            uint32_t inner; // the lowest other module's start inside (start, end), else end: the fast path's limit
            const uint8_t *resident;
            std::vector<uint8_t> identity;
            const BozoFunctionEntry *functions;
            size_t count;
            const BozoResumeEntry *resume;
            size_t resumeCount;
        };
        std::vector<Module> modules_;
        // Lookups are made on every call: the span all modules cover (outside it, no module is asked) and the module found
        // last (asked first: a module's code calls into itself far more than elsewhere).
        uint32_t modulesLow_ = ~0u, modulesHigh_ = 0;
        mutable const Module *lastModule_ = nullptr;
        const Module *moduleAt(uint32_t address, bool &reserved) const;
        struct CachedCall
        {
            uint32_t tag = 0; // the address + 1 (0: empty)
            bool isOverride = false;
            RecompiledFunction function = nullptr;
        };
        static constexpr uint32_t kCallCache = 4096u;
        mutable std::unique_ptr<CachedCall[]> calls_;
        void forgetCalls() { calls_.reset(); }
    };

    // ---- Services --------------------------------------------------------------------------------------------------
    // What the runtime core passes on. Every request recompiled code makes outside memory and the function table.
    class RuntimeServices
    {
    public:
        virtual ~RuntimeServices() = default;
        // A transfer to an address with neither an override nor generated code.
        virtual void unknownTarget(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t target) = 0;
        virtual void yield(uint8_t *rdram, R5900Context *ctx, Runtime *rt) = 0;
        // Guest code leaves for the runtime at `pc` (bozo_leave).
        virtual void leaveAt(uint8_t *, R5900Context *ctx, Runtime *, uint32_t pc) { ctx->pc = pc; }
        // A jump through a register (bozo_jump): true to take it over (and not return), false to let the code jump.
        virtual bool jump(uint8_t *, R5900Context *, Runtime *, uint32_t) { return false; }
        // A resume entry asked for a pc that is not one of its function's labels (a resume point the analysis missed).
        virtual void resumeFailed(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t pc) { unknownTarget(rdram, ctx, rt, pc); }
        virtual void syscall(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t code) = 0;
        virtual void breakpoint(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t code) = 0;
        virtual void trap(uint8_t *rdram, R5900Context *ctx, Runtime *rt) = 0;
        virtual void unimplemented(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t word) = 0;
        virtual void eret(uint8_t *rdram, R5900Context *ctx, Runtime *rt) = 0;
        // COP0 registers other than Status (12), which the core holds.
        virtual uint32_t cop0Read(R5900Context *ctx, Runtime *rt, uint32_t reg) = 0;
        virtual void cop0Write(R5900Context *ctx, Runtime *rt, uint32_t reg, uint32_t value) = 0;
        virtual bool cop0Condition(R5900Context *ctx, Runtime *rt) = 0;
        // ei / di, after the core changed Status.EIE: the scheduler's chance to run pending interrupt handlers.
        virtual void interruptsChanged(uint8_t *, R5900Context *, Runtime *, bool) {}
        virtual void vu0CallMicroprogram(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t address) = 0;
        virtual uint32_t vu0ControlRead(R5900Context *ctx, Runtime *rt, uint32_t reg) = 0;
        virtual void vu0ControlWrite(R5900Context *ctx, Runtime *rt, uint32_t reg, uint32_t value) = 0;
        // Loads and stores to addresses with no memory behind them (size 1, 2, 4, 8 or 16; value[0] is the low half).
        virtual void ioRead(R5900Context *ctx, Runtime *rt, uint32_t address, uint32_t size, uint64_t value[2]) = 0;
        virtual void ioWrite(R5900Context *ctx, Runtime *rt, uint32_t address, uint32_t size, const uint64_t value[2]) = 0;
    };

    constexpr uint32_t kCop0Status = 12;
    constexpr uint32_t kCop0Epc = 14;
    constexpr uint32_t kCop0ErrorEpc = 30;
    // Register 25 is three registers: the instruction's low bits select PCCR (0), PCR0 (1) or PCR1 (3). The recompiler
    // passes them above the register number; every other register passes its number alone.
    constexpr uint32_t kCop0Perf = 25;
    constexpr uint32_t kCop0PerfSelectShift = 8;
    constexpr uint32_t kCop0Pccr = kCop0Perf;
    constexpr uint32_t kCop0Pcr0 = kCop0Perf | (1u << kCop0PerfSelectShift);
    constexpr uint32_t kCop0Pcr1 = kCop0Perf | (3u << kCop0PerfSelectShift);
    constexpr uint32_t kPccrCountEnable = 1u << 31;
    constexpr uint32_t kStatusEXL = 1u << 1;
    constexpr uint32_t kStatusERL = 1u << 2;
    constexpr uint32_t kStatusEIE = 1u << 16; // the EE's master interrupt enable (ei sets it, di clears it)
}

// The runtime recompiled code receives as `rt` (opaque to it).
struct Runtime
{
    bozo::GuestMemory memory;
    bozo::FunctionTable functions;
    bozo::RuntimeServices *services = nullptr;
    uint32_t cop0Status = 0;
    bool tailCall = false; // the out-call being made was reached by a jump, not a call (bozo_tail_call)
    // A stop deferred inside a native out-call (ee::Dispatcher::leave): the context's pc is where the thread goes on,
    // and the calls between return up to the out-call without setting it to their return address.
    bool stopDeferred = false;
    // The port host behind the port's overrides (bozo/port.h); null without a port.
    bozo::port::Host *port = nullptr;
};
