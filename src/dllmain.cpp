#include "PatchEngine.h"
#include "PatchData.generated.h"
#include "ResourceSetup.h"
#include "LegacyAbilities.h"
#include <bcrypt.h>
#include <array>
#include <cstring>
#include <cwchar>
#include <exception>

namespace {
constexpr wchar_t GameName[] = L"Baldur's Gate - Dark Alliance II.exe";
HMODULE ownModule = nullptr;
class Log {
    HANDLE file_ = INVALID_HANDLE_VALUE;
public:
    Log() {
        std::array<wchar_t, 32768> path{};
        const DWORD length = GetModuleFileNameW(ownModule, path.data(), static_cast<DWORD>(path.size()));
        if (!length || length >= path.size()) return;
        wchar_t* tail = wcsrchr(path.data(), L'\\');
        if (!tail) return;
        if (wcscpy_s(tail + 1, path.size() - static_cast<std::size_t>(tail + 1 - path.data()), L"LegacyHeroes.log")) return;
        file_ = CreateFileW(path.data(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    ~Log() { if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_); }
    void Write(const char* text) const noexcept {
        OutputDebugStringA(text); OutputDebugStringA("\n");
        if (file_ == INVALID_HANDLE_VALUE) return;
        DWORD written = 0;
        WriteFile(file_, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
        WriteFile(file_, "\r\n", 2, &written, nullptr);
        FlushFileBuffers(file_);
    }
};
bool CorrectGameFile(const wchar_t* path) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool success = false;
    std::array<UCHAR, 65536> buffer{};
    std::array<UCHAR, 32> digest{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        success = true;
        DWORD read = 0;
        for (;;) {
            if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) { success = false; break; }
            if (!read) break;
            if (BCryptHashData(hash, buffer.data(), read, 0) < 0) { success = false; break; }
        }
        if (success) success = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0 &&
            std::memcmp(digest.data(), LegacyHeroes::Data::GameHash, digest.size()) == 0;
    }
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return success;
}
DWORD WINAPI ApplySelector(void*) noexcept {
    // The DLL can be inspected or tested in other processes without patching them.
    std::array<wchar_t, 32768> path{};
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return 0;
    const wchar_t* name = wcsrchr(path.data(), L'\\');
    if (!name || _wcsicmp(name + 1, GameName)) return 0;
    // The generated code remains in use until the process exits.
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                          reinterpret_cast<LPCWSTR>(&ApplySelector), &pinned)) return 0;
    Log log;
    log.Write("LegacyHeroes DLL v9: checking this game build.");
    try {
        if (!CorrectGameFile(path.data())) {
            log.Write("Not applied: executable SHA-256 differs from the supported build."); return 0;
        }
        DWORD resourceError = ERROR_SUCCESS;
        const auto resource = LegacyHeroes::EnsureHumanResource(path.data(), resourceError);
        if (resource == LegacyHeroes::HumanResourceResult::Failed) {
            const auto message = "Not applied: could not prepare res\\human.lmp from res\\man.lmp (Win32 error " +
                std::to_string(resourceError) + "). Check the resource files and directory permissions.";
            log.Write(message.c_str()); return 0;
        }
        if (resource == LegacyHeroes::HumanResourceResult::Created)
            log.Write("Created: res\\human.lmp copied from res\\man.lmp.");
        const auto dwarf = LegacyHeroes::RepairDwarfResource(path.data(), resourceError);
        if (dwarf == LegacyHeroes::DwarfResourceResult::Failed) {
            const auto message = "Not applied: could not repair res\\dwarf.lmp (Win32 error " +
                std::to_string(resourceError) + "). Check the resource files, backup and directory permissions.";
            log.Write(message.c_str()); return 0;
        }
        if (dwarf == LegacyHeroes::DwarfResourceResult::Repaired)
            log.Write("Repaired: vanilla res\\dwarf.lmp; original saved as res\\dwarf.lmp.bak.");
        else if (dwarf == LegacyHeroes::DwarfResourceResult::Unrecognized)
            log.Write("Unchanged: res\\dwarf.lmp has an unrecognized hash. The Kromlech resource repair may still be needed.");
        auto* module = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(module + dos->e_lfanew);
        LegacyHeroes::PatchSession session;
        session.module = module; session.moduleSize = nt->OptionalHeader.SizeOfImage;
        if (session.moduleSize < LegacyHeroes::Data::RequiredModuleSize) {
            log.Write("Not applied: module size differs from the supported build."); return 0;
        }
        const ULONGLONG deadline = GetTickCount64() + 45000;
        while (!LegacyHeroes::ExpectedCodePresent(module, session.moduleSize)) {
            if (GetTickCount64() >= deadline) {
                log.Write("Not applied: expected selector code was not available within 45 seconds. Remove any other active selector patch."); return 0;
            }
            Sleep(50);
        }
        std::string error;
        if (!LegacyHeroes::PreparePatch(session, error)) { log.Write(error.c_str()); return 0; }
        bool success = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            // All allocations and thread discovery happen before suspension.
            LegacyHeroes::StoppedThreads threads;
            if (!threads.Collect()) { log.Write("Not applied: could not inspect the game threads."); return 0; }
            if (threads.StopOutsidePatch(session)) {
                success = LegacyHeroes::CommitPatch(session);
                // The native table initializer may already have run before our
                // worker started. Publish the legacy tables while threads are stopped.
                if (success) LegacyHeroes::InitializeLegacyFeatTables(module);
                threads.Resume();
                break;
            }
            Sleep(10);
        }
        if (!success) {
            log.Write(session.retainPayload ? "Patch rollback was incomplete. Close and restart the game." :
                                            "Not applied: could not safely commit the selector patch.");
            return 0;
        }
        log.Write("Applied: Vahn, Adrianna and Kromlech follow the unlocked vanilla heroes. No save unlock flags changed.");
        log.Write("Legacy feat trees restored for supported DA1 abilities. New legacy heroes receive their original starting abilities.");
        log.Write("Remove version.dll while the game is closed to uninstall. Resource files and backups are retained.");
    } catch (const std::exception& error) {
        log.Write(error.what());
    } catch (...) {
        log.Write("Not applied: unexpected startup error.");
    }
    return 0;
}
}
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        ownModule = instance;
        // The worker runs after the loader releases its lock. Never wait here.
        HANDLE worker = CreateThread(nullptr, 0, ApplySelector, nullptr, 0, nullptr);
        if (worker) CloseHandle(worker);
    }
    return TRUE;
}
