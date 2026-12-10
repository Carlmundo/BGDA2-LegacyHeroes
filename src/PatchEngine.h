#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace LegacyHeroes {
struct Change {
    std::uint32_t rva = 0;
    std::size_t size = 0;
    std::array<std::uint8_t, 16> original{}, replacement{};
};
struct PatchSession {
    std::uint8_t* module = nullptr;
    std::size_t moduleSize = 0;
    std::uint8_t* payload = nullptr;
    std::vector<Change> changes;
    bool applied = false;
    bool retainPayload = false;
    ~PatchSession();
    PatchSession() = default;
    PatchSession(const PatchSession&) = delete;
    PatchSession& operator=(const PatchSession&) = delete;
};
bool ExpectedCodePresent(const std::uint8_t* module, std::size_t size) noexcept;
bool PreparePatch(PatchSession& session, std::string& error);
// Caller must stop other threads before either operation on a live game.
bool CommitPatch(PatchSession& session) noexcept;
bool RestorePatch(PatchSession& session) noexcept;

class StoppedThreads {
    struct Thread { HANDLE handle; bool suspended; };
    std::vector<Thread> threads_;
public:
    ~StoppedThreads();
    bool Collect();
    bool StopOutsidePatch(const PatchSession& session) noexcept;
    void Resume() noexcept;
};
}
