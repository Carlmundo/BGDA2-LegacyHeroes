#include "PatchEngine.h"
#include "PatchData.generated.h"
#include "LegacyAbilities.h"
#include <tlhelp32.h>
#include <cstring>
#include <limits>

namespace LegacyHeroes {
namespace {
bool Readable(const void* address, std::size_t size) noexcept {
    auto cursor = reinterpret_cast<std::uintptr_t>(address);
    const auto end = cursor + size;
    if (end < cursor) return false;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<void*>(cursor), &info, sizeof(info))) return false;
        if (info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const DWORD access = info.Protect & 0xff;
        if (access != PAGE_READONLY && access != PAGE_READWRITE && access != PAGE_WRITECOPY &&
            access != PAGE_EXECUTE_READ && access != PAGE_EXECUTE_READWRITE && access != PAGE_EXECUTE_WRITECOPY) return false;
        const auto next = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
        if (next <= cursor) return false;
        cursor = next;
    }
    return true;
}
bool Match(const std::uint8_t* module, std::size_t moduleSize, std::uint32_t rva,
           const std::uint8_t* expected, std::size_t size) noexcept {
    return rva <= moduleSize && size <= moduleSize - rva && Readable(module + rva, size) &&
        std::memcmp(module + rva, expected, size) == 0;
}
bool Relative(std::uintptr_t target, std::uintptr_t next, std::int32_t& result) noexcept {
    const auto delta = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(next);
    if (delta < INT32_MIN || delta > INT32_MAX) return false;
    result = static_cast<std::int32_t>(delta);
    return true;
}
template<class T> void Store(std::uint8_t* at, T value) noexcept { std::memcpy(at, &value, sizeof(value)); }
bool WriteBytes(void* address, const void* bytes, std::size_t size) noexcept {
    DWORD oldProtection = 0;
    if (!VirtualProtect(address, size, PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    std::memcpy(address, bytes, size);
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), address, size) != FALSE;
    DWORD ignored = 0;
    const bool restored = VirtualProtect(address, size, oldProtection, &ignored) != FALSE;
    return flushed && restored;
}
}

PatchSession::~PatchSession() {
    // Successful patches remain valid for the process lifetime.
    if (payload && !applied && !retainPayload) VirtualFree(payload, 0, MEM_RELEASE);
}
bool ExpectedCodePresent(const std::uint8_t* module, std::size_t size) noexcept {
    for (const auto& patch : Data::Patches)
        if (!Match(module, size, patch.rva, patch.expected, patch.size)) return false;
    for (const auto& redirect : Data::Redirects)
        if (!Match(module, size, redirect.rva, redirect.expected, 4)) return false;
    return true;
}
bool PreparePatch(PatchSession& session, std::string& error) {
    if (!session.module || session.moduleSize < Data::RequiredModuleSize || session.payload) {
        error = "Invalid module or patch already prepared."; return false;
    }
    if (!ExpectedCodePresent(session.module, session.moduleSize)) {
        error = "Original selector code does not match. Another patch may already be active."; return false;
    }
    const auto moduleBase = reinterpret_cast<std::uintptr_t>(session.module);
    SYSTEM_INFO system{}; GetSystemInfo(&system);
    const auto maximum = reinterpret_cast<std::uintptr_t>(system.lpMaximumApplicationAddress);
    for (std::uintptr_t distance = 0x10000000; distance <= 0x70000000; distance += 0x1000000) {
        if (moduleBase > maximum - distance - sizeof(Data::Image)) break;
        session.payload = static_cast<std::uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(moduleBase + distance),
            sizeof(Data::Image), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (session.payload) break;
    }
    if (!session.payload) { error = "Cannot allocate memory within relative-jump range."; return false; }
    const auto payloadBase = reinterpret_cast<std::uintptr_t>(session.payload);
    std::memcpy(session.payload, Data::Image, sizeof(Data::Image));
    for (const auto& relocation : Data::Relocations) {
        if (relocation.kind == Data::RelocationKind::PatchRelative32) continue;
        if (relocation.kind == Data::RelocationKind::Module64) Store(session.payload + relocation.at, moduleBase + relocation.target);
        else if (relocation.kind == Data::RelocationKind::Payload64) Store(session.payload + relocation.at, payloadBase + relocation.target);
        else if (relocation.kind == Data::RelocationKind::Native64) {
            std::uintptr_t target = 0;
            if (relocation.target == 0) target = reinterpret_cast<std::uintptr_t>(&InitializeLegacyFeatTables);
            else if (relocation.target == 1) target = reinterpret_cast<std::uintptr_t>(&InitializeLegacyStarterSetup);
            else if (relocation.target == 2) target = reinterpret_cast<std::uintptr_t>(&FindLegacyAbilityText);
            else { error = "Unrecognized native ability hook."; return false; }
            Store(session.payload + relocation.at, target);
        }
        else {
            std::int32_t value = 0;
            if (!Relative(moduleBase + relocation.target, payloadBase + relocation.at + 4, value)) {
                error = "Payload continuation is out of range."; return false;
            }
            Store(session.payload + relocation.at, value);
        }
    }
    std::memcpy(session.payload + Data::MarkerOffset, Data::Marker, sizeof(Data::Marker));
    session.changes.reserve(std::size(Data::Redirects) + std::size(Data::Patches));
    for (const auto& redirect : Data::Redirects) {
        Change change{}; change.rva = redirect.rva; change.size = 4;
        std::memcpy(change.original.data(), redirect.expected, 4);
        std::int32_t value = 0;
        if (!Relative(payloadBase + redirect.offset, moduleBase + redirect.end, value)) {
            error = "Menu redirect is out of range."; return false;
        }
        Store(change.replacement.data(), value); session.changes.push_back(change);
    }
    for (const auto& patch : Data::Patches) {
        Change change{}; change.rva = patch.rva; change.size = patch.size;
        std::memcpy(change.original.data(), patch.expected, patch.size);
        std::memcpy(change.replacement.data(), patch.replacement, patch.size);
        for (const auto& relocation : Data::Relocations) {
            if (relocation.kind != Data::RelocationKind::PatchRelative32 || relocation.at < patch.rva ||
                relocation.at + 4 > patch.rva + patch.size) continue;
            std::int32_t value = 0;
            if (!Relative(payloadBase + relocation.target, moduleBase + relocation.at + 4, value)) {
                error = "Selector jump is out of range."; return false;
            }
            Store(change.replacement.data() + relocation.at - patch.rva, value);
        }
        session.changes.push_back(change);
    }
    // Menu records must stay writable. Only the separate code page is executable.
    DWORD ignored = 0;
    if (!VirtualProtect(session.payload + 0x1000, 0x1000, PAGE_EXECUTE_READ, &ignored) ||
        !FlushInstructionCache(GetCurrentProcess(), session.payload + 0x1000, 0x1000)) {
        error = "Cannot protect the selector code page."; return false;
    }
    return true;
}
bool RestorePatch(PatchSession& session) noexcept {
    bool restored = true;
    for (auto it = session.changes.rbegin(); it != session.changes.rend(); ++it)
        if (!WriteBytes(session.module + it->rva, it->original.data(), it->size)) restored = false;
    if (restored) session.applied = false;
    else session.retainPayload = true;
    return restored;
}
bool CommitPatch(PatchSession& session) noexcept {
    if (!session.payload || session.applied || !ExpectedCodePresent(session.module, session.moduleSize)) return false;
    std::size_t attempted = 0;
    for (const auto& change : session.changes) {
        ++attempted;
        if (WriteBytes(session.module + change.rva, change.replacement.data(), change.size)) continue;
        bool restored = true;
        while (attempted) {
            const auto& previous = session.changes[--attempted];
            if (!WriteBytes(session.module + previous.rva, previous.original.data(), previous.size)) restored = false;
        }
        session.retainPayload = !restored;
        return false;
    }
    session.applied = true;
    return true;
}

StoppedThreads::~StoppedThreads() {
    Resume();
    for (const auto& thread : threads_) CloseHandle(thread.handle);
}
bool StoppedThreads::Collect() {
    const DWORD ownThread = GetCurrentThreadId(), ownProcess = GetCurrentProcessId();
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    THREADENTRY32 entry{}; entry.dwSize = sizeof(entry);
    bool success = Thread32First(snapshot, &entry) != FALSE;
    if (success) do {
        if (entry.th32OwnerProcessID != ownProcess || entry.th32ThreadID == ownThread) continue;
        const HANDLE handle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                                        FALSE, entry.th32ThreadID);
        if (handle) threads_.push_back({handle, false});
        else if (GetLastError() != ERROR_INVALID_PARAMETER) { success = false; break; }
    } while (Thread32Next(snapshot, &entry));
    CloseHandle(snapshot);
    return success;
}
bool StoppedThreads::StopOutsidePatch(const PatchSession& session) noexcept {
    for (auto& thread : threads_) {
        if (SuspendThread(thread.handle) == DWORD(-1)) {
            DWORD exitCode = STILL_ACTIVE;
            if (GetExitCodeThread(thread.handle, &exitCode) && exitCode != STILL_ACTIVE) continue;
            Resume(); return false;
        }
        thread.suspended = true;
    }
    for (const auto& thread : threads_) {
        if (!thread.suspended) continue;
        CONTEXT context{}; context.ContextFlags = CONTEXT_CONTROL;
        if (!GetThreadContext(thread.handle, &context)) { Resume(); return false; }
        for (const auto& change : session.changes) {
            const auto start = reinterpret_cast<std::uintptr_t>(session.module) + change.rva;
            // RIP may point anywhere in an instruction containing a redirected displacement.
            if (context.Rip >= start - 15 && context.Rip < start + change.size) { Resume(); return false; }
        }
    }
    return true;
}
void StoppedThreads::Resume() noexcept {
    for (auto& thread : threads_) if (thread.suspended) {
        ResumeThread(thread.handle); thread.suspended = false;
    }
}
}
