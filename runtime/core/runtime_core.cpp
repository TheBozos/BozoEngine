// BozoEngine's runtime core: runtime_api.h on top of guest memory, the function table and the services interface.
// See bozo/runtime.h.
#include "bozo/runtime.h"

#include "bozo/ops_mem.h"
#include "bozo/port.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <stdexcept>
#include <vector>

bool bozo_native_instruction(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t pc)
{
    return rt->port && rt->port->nativeInstruction(rdram, ctx, rt, pc);
}

namespace bozo
{
    GuestMemory::GuestMemory() : flat_(new uint8_t[kFlatBytes]) { std::memset(flat_.get(), 0, kFlatBytes); }

    int64_t GuestMemory::flatOffset(uint32_t address, uint32_t size)
    {
        if (address >= kScratchpadBase && address - kScratchpadBase + uint64_t(size) <= kScratchpadBytes)
            return kFlatScratchpadOffset + (address - kScratchpadBase);
        if (address >= kVu0DataBase && address - kVu0DataBase + uint64_t(size) <= kVu0DataBytes)
            return kFlatVu0Offset + (address - kVu0DataBase);
        const uint32_t phys = physicalAddress(address);
        if (uint64_t(phys) + size <= kRamSize)
            return kFlatRamOffset + phys;
        return -1;
    }

    const BozoResumeEntry *FunctionTable::resumeEntry(uint32_t pc) const
    {
        bool reserved = false;
        const Module *module = moduleAt(pc, reserved);
        const BozoResumeEntry *resume = module ? module->resume : resume_;
        const size_t count = module ? module->resumeCount : resumeCount_;
        if ((!module && reserved) || !count)
            return nullptr;
        const BozoResumeEntry *end = resume + count;
        const BozoResumeEntry *it =
            std::upper_bound(resume, end, pc, [](uint32_t a, const BozoResumeEntry &e) { return a < e.start; });
        if (it == resume)
            return nullptr;
        --it;
        return pc < it->end ? it : nullptr;
    }

    namespace
    {
        // Bumped by every addModule: the lookup caches below are rebuilt when it moves (clearModules and as many modules
        // added again keep the list's storage and size).
        std::atomic<uint64_t> g_moduleGeneration{0};

        // The identity check of a module's fast path, without a library call for the common sizes.
        bool residentMatches(const uint8_t *resident, const std::vector<uint8_t> &identity)
        {
            const size_t n = identity.size();
            if (n % 8)
                return std::memcmp(resident, identity.data(), n) == 0;
            uint64_t differ = 0;
            for (size_t at = 0; at < n; at += 8)
            {
                uint64_t a, b;
                std::memcpy(&a, resident + at, 8);
                std::memcpy(&b, identity.data() + at, 8);
                differ |= a ^ b;
            }
            return differ == 0;
        }
    }

    RecompiledFunction FunctionTable::generated(uint32_t address) const
    {
        // Every indirect call asks this. The answers found, by address (direct-mapped), each with the module it came from.
        // A hit asks again which module is resident there: below the module's inner limit (no module loaded over it there)
        // its identity alone says, elsewhere the module lookup; outside every module's span the main table answers. A
        // module replaced in memory is never called from here; the cache is reset when the tables change.
        struct Entry
        {
            uint32_t address = 0;
            const Module *module = nullptr;
            RecompiledFunction function = nullptr;
            bool shared = false; // at or above the module's inner limit: another module may be resident over it
        };
        struct Cache
        {
            const FunctionTable *table = nullptr;
            const Module *data = nullptr;
            size_t size = 0;
            const BozoFunctionEntry *main = nullptr;
            size_t mainCount = 0;
            uint64_t generation = 0;
            std::array<Entry, 2048> entries{};
        };
        thread_local Cache cache;
        const uint64_t generation = g_moduleGeneration.load(std::memory_order_relaxed);
        if (cache.table != this || cache.data != modules_.data() || cache.size != modules_.size() || cache.main != table_ ||
            cache.mainCount != count_ || cache.generation != generation)
        {
            cache.generation = generation;
            cache.table = this;
            cache.data = modules_.data();
            cache.size = modules_.size();
            cache.main = table_;
            cache.mainCount = count_;
            cache.entries.fill({});
        }
        Entry &slot = cache.entries[(address >> 2) & (cache.entries.size() - 1)];
        if (slot.function && slot.address == address)
        {
            if (!slot.module)
                return slot.function;
            if (!slot.shared)
            {
                if (residentMatches(slot.module->resident, slot.module->identity))
                    return slot.function;
            }
            else
            {
                bool reserved = false;
                if (moduleAt(address, reserved) == slot.module)
                    return slot.function;
            }
        }

        bool reserved = false;
        const Module *module = moduleAt(address, reserved);
        const BozoFunctionEntry *table = module ? module->functions : table_;
        const size_t count = module ? module->count : count_;
        if ((!module && reserved) || !count)
            return nullptr;
        const BozoFunctionEntry *end = table + count;
        const BozoFunctionEntry *it =
            std::lower_bound(table, end, address, [](const BozoFunctionEntry &e, uint32_t a) { return e.address < a; });
        RecompiledFunction function = it != end && it->address == address ? it->function : nullptr;
        if (function && (module || !reserved))
            slot = {address, module, function, module && address >= module->inner};
        return function;
    }

    void FunctionTable::addModule(uint32_t start, uint32_t end, const uint8_t *resident,
                                 std::vector<uint8_t> identity, const BozoFunctionEntry *functions, size_t count,
                                 const BozoResumeEntry *resume, size_t resumeCount)
    {
        if (start >= end || !resident || identity.empty() || identity.size() > uint64_t(end) - start ||
            (count && !functions) || (resumeCount && !resume))
            throw std::invalid_argument("invalid native module registration");
        uint32_t inner = end;
        for (Module &other : modules_)
        {
            if (other.start > start && other.start < end)
                inner = std::min(inner, other.start);
            if (start > other.start && start < other.end)
                other.inner = std::min(other.inner, start);
        }
        modules_.push_back({start, end, inner, resident, std::move(identity), functions, count, resume, resumeCount});
        g_moduleGeneration.fetch_add(1, std::memory_order_relaxed);
        modulesLow_ = std::min(modulesLow_, start);
        modulesHigh_ = std::max(modulesHigh_, end);
        lastModule_ = nullptr; // the vector may have moved
        forgetCalls();
    }

    const FunctionTable::Module *FunctionTable::moduleAt(uint32_t address, bool &reserved) const
    {
        if (address < modulesLow_ || address >= modulesHigh_)
            return nullptr;
        // The modules' spans cut into segments at every start and end: each segment has the same modules over it, kept
        // highest start first (the module loaded over another's tail wins where both are resident). A lookup finds its
        // segment and asks only those modules (a game's overlays loaded over a resident module's tail are few at any
        // address; asking every module, each time the last ones found did not hold the address, cost ~7% of a frame).
        // Kept here, so the header's layout stays; rebuilt when the module list changes.
        struct Index
        {
            const FunctionTable *table = nullptr;
            const Module *data = nullptr;
            size_t size = 0;
            uint64_t generation = 0;
            std::vector<uint32_t> bounds;          // segment i is [bounds[i], bounds[i + 1])
            std::vector<uint32_t> first;           // its modules are order[first[i]] .. order[first[i + 1] - 1]
            std::vector<const Module *> order;
        };
        thread_local Index index;
        const uint64_t generation = g_moduleGeneration.load(std::memory_order_relaxed);
        if (index.table != this || index.data != modules_.data() || index.size != modules_.size() ||
            index.generation != generation)
        {
            index = Index{this, modules_.data(), modules_.size(), generation, {}, {}, {}};
            for (const Module &module : modules_)
            {
                index.bounds.push_back(module.start);
                index.bounds.push_back(module.end);
            }
            std::sort(index.bounds.begin(), index.bounds.end());
            index.bounds.erase(std::unique(index.bounds.begin(), index.bounds.end()), index.bounds.end());
            for (size_t i = 0; i + 1 < index.bounds.size(); ++i)
            {
                index.first.push_back(uint32_t(index.order.size()));
                const size_t from = index.order.size();
                for (const Module &module : modules_)
                    if (module.start <= index.bounds[i] && module.end > index.bounds[i])
                        index.order.push_back(&module);
                std::stable_sort(index.order.begin() + from, index.order.end(),
                                 [](const Module *a, const Module *b) { return a->start > b->start; });
            }
            index.first.push_back(uint32_t(index.order.size()));
        }
        const size_t segment =
            size_t(std::upper_bound(index.bounds.begin(), index.bounds.end(), address) - index.bounds.begin()) - 1;
        const Module *active = nullptr;
        for (uint32_t k = index.first[segment]; k < index.first[segment + 1]; ++k)
        {
            const Module *module = index.order[k];
            reserved = true;
            if (active && module->start != active->start)
                break;
            if (!residentMatches(module->resident, module->identity))
                continue;
            // Two resident modules loaded at one address: their identities cannot both hold.
            if (active)
                throw std::runtime_error("ambiguous native module identity");
            active = module;
        }
        if (active)
            lastModule_ = active;
        return active;
    }

    void FunctionTable::setOverride(uint32_t address, RecompiledFunction fn)
    {
        auto it = std::lower_bound(overrides_.begin(), overrides_.end(), address,
                                   [](const BozoFunctionEntry &e, uint32_t a) { return e.address < a; });
        if (it != overrides_.end() && it->address == address)
            it->function = fn;
        else
            overrides_.insert(it, BozoFunctionEntry{address, fn});
        forgetCalls();
    }

    RecompiledFunction FunctionTable::callTarget(uint32_t address, bool &isOverride) const
    {
        const bool cacheable = address < modulesLow_ || address >= modulesHigh_; // a module's code may change
        CachedCall *slot = nullptr;
        if (cacheable)
        {
            if (!calls_)
                calls_.reset(new CachedCall[kCallCache]);
            slot = &calls_[(address >> 2u) & (kCallCache - 1u)];
            if (slot->tag == address + 1u)
            {
                isOverride = slot->isOverride;
                return slot->function;
            }
        }
        RecompiledFunction fn = override(address);
        isOverride = fn != nullptr;
        if (!fn)
            fn = generated(address);
        if (slot && fn)
            *slot = CachedCall{address + 1u, isOverride, fn};
        return fn;
    }

    RecompiledFunction FunctionTable::override(uint32_t address) const
    {
        auto it = std::lower_bound(overrides_.begin(), overrides_.end(), address,
                                   [](const BozoFunctionEntry &e, uint32_t a) { return e.address < a; });
        return it != overrides_.end() && it->address == address ? it->function : nullptr;
    }
}

using bozo::GuestMemory;

void bozo_call_indirect(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t target)
{
    bool isOverride = false;
    RecompiledFunction fn = rt->functions.callTarget(target, isOverride);
    if (fn && isOverride)
    {
        RecompiledFunction o = fn;
        ctx->pc = target;
        o(rdram, ctx, rt);
        // It returned to its caller (what a tail call's caller returns to), unless a stop was deferred inside a native
        // out-call: the context's pc then says where the thread goes on, and the callers return up to the out-call.
        if (!rt->stopDeferred)
            ctx->pc = ctx->r[31].uw[0];
        return;
    }
    if (fn)
    {
        fn(rdram, ctx, rt);
        return;
    }
    rt->services->unknownTarget(rdram, ctx, rt, target);
}

void bozo_tail_call(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t target)
{
    rt->tailCall = true;
    bozo_call_indirect(rdram, ctx, rt, target);
    rt->tailCall = false;
}

void bozo_yield(uint8_t *rdram, R5900Context *ctx, Runtime *rt) { rt->services->yield(rdram, ctx, rt); }
void bozo_leave(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t pc) { rt->services->leaveAt(rdram, ctx, rt, pc); }
bool bozo_jump(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t target)
{
    return rt->services->jump(rdram, ctx, rt, target);
}
void bozo_resume_failed(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t pc)
{
    rt->services->resumeFailed(rdram, ctx, rt, pc);
}

void bozo_syscall(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t code) { rt->services->syscall(rdram, ctx, rt, code); }
void bozo_break(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t code) { rt->services->breakpoint(rdram, ctx, rt, code); }
void bozo_trap(uint8_t *rdram, R5900Context *ctx, Runtime *rt) { rt->services->trap(rdram, ctx, rt); }
void bozo_unimplemented(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t word)
{
    rt->services->unimplemented(rdram, ctx, rt, word);
}

uint32_t bozo_cop0_read(R5900Context *ctx, Runtime *rt, uint32_t reg)
{
    if (reg == bozo::kCop0Status)
        return rt->cop0Status;
    return rt->services->cop0Read(ctx, rt, reg);
}
void bozo_cop0_write(R5900Context *ctx, Runtime *rt, uint32_t reg, uint32_t value)
{
    if (reg == bozo::kCop0Status)
        rt->cop0Status = value;
    else
        rt->services->cop0Write(ctx, rt, reg, value);
}
void bozo_set_interrupts(uint8_t *rdram, R5900Context *ctx, Runtime *rt, bool enabled)
{
    rt->cop0Status = enabled ? (rt->cop0Status | bozo::kStatusEIE) : (rt->cop0Status & ~bozo::kStatusEIE);
    rt->services->interruptsChanged(rdram, ctx, rt, enabled);
}
bool bozo_cop0_condition(R5900Context *ctx, Runtime *rt) { return rt->services->cop0Condition(ctx, rt); }
void bozo_eret(uint8_t *rdram, R5900Context *ctx, Runtime *rt) { rt->services->eret(rdram, ctx, rt); }

uint8_t *bozo_vu0_memory(Runtime *rt) { return rt->memory.vu0Data(); }
void bozo_vu0_callms(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t address)
{
    rt->services->vu0CallMicroprogram(rdram, ctx, rt, address);
}
uint32_t bozo_vu0_control_read(R5900Context *ctx, Runtime *rt, uint32_t reg) { return rt->services->vu0ControlRead(ctx, rt, reg); }
void bozo_vu0_control_write(R5900Context *ctx, Runtime *rt, uint32_t reg, uint32_t value)
{
    rt->services->vu0ControlWrite(ctx, rt, reg, value);
}

uint8_t *bozo_memory_slow(uint8_t *, Runtime *rt, uint32_t address, uint32_t size, bool)
{
    return rt->memory.hostPointer(address, size);
}
uint64_t bozo_io_read(R5900Context *ctx, Runtime *rt, uint32_t address, uint32_t size)
{
    uint64_t v[2] = {0, 0};
    rt->services->ioRead(ctx, rt, address, size, v);
    return v[0];
}
namespace bozo::port
{
    namespace
    {
        std::atomic<StorePatch> g_storePatch{nullptr};
    }
    void setStorePatch(StorePatch patch) { g_storePatch.store(patch, std::memory_order_release); }
    StorePatch storePatch() { return g_storePatch.load(std::memory_order_acquire); }
}

void bozo_io_write(R5900Context *ctx, Runtime *rt, uint32_t address, uint32_t size, uint64_t value)
{
    const uint64_t v[2] = {value, 0};
    rt->services->ioWrite(ctx, rt, address, size, v);
}
void bozo_io_read128(R5900Context *ctx, Runtime *rt, uint32_t address, uint64_t out[2])
{
    rt->services->ioRead(ctx, rt, address, 16, out);
}
void bozo_io_write128(R5900Context *ctx, Runtime *rt, uint32_t address, const uint64_t value[2])
{
    rt->services->ioWrite(ctx, rt, address, 16, value);
}
