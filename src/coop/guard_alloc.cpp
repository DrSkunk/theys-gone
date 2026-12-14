// Diagnostic build only (COOP_GUARD_ALLOC=1 bash build.sh): every C++ allocation of the plugin ends at a
// page boundary followed by an inaccessible page, and freed blocks are decommitted and kept reserved for a
// while. A write past a block or through a stale pointer then faults at the writer, where the fault log names
// it, instead of corrupting a neighbour that fails much later. Slow and address-hungry; never ship it.
#ifdef COOP_GUARD_ALLOC
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <new>

namespace {
constexpr size_t kPage = 4096;
constexpr size_t kQuarantine = 1 << 17;
void* g_quarantine[kQuarantine];
size_t g_quarantineNext = 0;
SRWLOCK g_quarantineLock = SRWLOCK_INIT;

void* GuardAlloc(size_t size, size_t align) {
    if (align < 16) align = 16;
    size_t body = (size + align - 1) & ~(align - 1);
    if (!body) body = align;
    size_t pages = (body + kPage - 1) / kPage;
    auto base = static_cast<uint8_t*>(VirtualAlloc(nullptr, (pages + 1) * kPage, MEM_RESERVE, PAGE_NOACCESS));
    if (!base || !VirtualAlloc(base, pages * kPage, MEM_COMMIT, PAGE_READWRITE)) throw std::bad_alloc();
    return base + pages * kPage - body;
}

void GuardFree(void* p) {
    if (!p) return;
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(p, &info, sizeof info) || !info.AllocationBase) return;
    VirtualFree(info.AllocationBase, 0, MEM_DECOMMIT);
    AcquireSRWLockExclusive(&g_quarantineLock);
    void* oldest = g_quarantine[g_quarantineNext];
    g_quarantine[g_quarantineNext] = info.AllocationBase;
    g_quarantineNext = (g_quarantineNext + 1) % kQuarantine;
    ReleaseSRWLockExclusive(&g_quarantineLock);
    if (oldest) VirtualFree(oldest, 0, MEM_RELEASE);
}
} // namespace

void* operator new(size_t size) { return GuardAlloc(size, 16); }
void* operator new[](size_t size) { return GuardAlloc(size, 16); }
void* operator new(size_t size, std::align_val_t align) { return GuardAlloc(size, static_cast<size_t>(align)); }
void* operator new[](size_t size, std::align_val_t align) { return GuardAlloc(size, static_cast<size_t>(align)); }
void* operator new(size_t size, const std::nothrow_t&) noexcept {
    try { return GuardAlloc(size, 16); } catch (...) { return nullptr; }
}
void* operator new[](size_t size, const std::nothrow_t&) noexcept {
    try { return GuardAlloc(size, 16); } catch (...) { return nullptr; }
}
void operator delete(void* p) noexcept { GuardFree(p); }
void operator delete[](void* p) noexcept { GuardFree(p); }
void operator delete(void* p, size_t) noexcept { GuardFree(p); }
void operator delete[](void* p, size_t) noexcept { GuardFree(p); }
void operator delete(void* p, std::align_val_t) noexcept { GuardFree(p); }
void operator delete[](void* p, std::align_val_t) noexcept { GuardFree(p); }
void operator delete(void* p, size_t, std::align_val_t) noexcept { GuardFree(p); }
void operator delete[](void* p, size_t, std::align_val_t) noexcept { GuardFree(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { GuardFree(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { GuardFree(p); }
#endif
