#include <windows.h>
#include <array>

extern "C" {
FARPROC g_versionExports[17]{};
}
namespace {
INIT_ONCE once = INIT_ONCE_STATIC_INIT;
BOOL CALLBACK LoadRealVersion(PINIT_ONCE, PVOID, PVOID*) {
    // An absolute system path avoids loading this proxy recursively.
    std::array<wchar_t, MAX_PATH + 32> path{};
    const UINT length = GetSystemDirectoryW(path.data(), MAX_PATH);
    if (!length || length >= MAX_PATH) return FALSE;
    constexpr wchar_t suffix[] = L"\\version.dll";
    for (std::size_t i = 0; i < std::size(suffix); ++i) path[length + i] = suffix[i];
    HMODULE real = LoadLibraryExW(path.data(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!real) return FALSE;
    constexpr const char* names[] = {
        "GetFileVersionInfoA", "GetFileVersionInfoByHandle", "GetFileVersionInfoExA", "GetFileVersionInfoExW",
        "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeExA", "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW",
        "GetFileVersionInfoW", "VerFindFileA", "VerFindFileW", "VerInstallFileA", "VerInstallFileW",
        "VerLanguageNameA", "VerLanguageNameW", "VerQueryValueA", "VerQueryValueW"
    };
    for (std::size_t i = 0; i < std::size(names); ++i) {
        g_versionExports[i] = GetProcAddress(real, names[i]);
        if (!g_versionExports[i]) return FALSE;
    }
    // Keep the real DLL loaded for the lifetime of this proxy.
    return TRUE;
}
}
extern "C" void InitializeVersionProxy() noexcept {
    if (!InitOnceExecuteOnce(&once, LoadRealVersion, nullptr, nullptr)) {
        OutputDebugStringW(L"LegacyHeroes: unable to load the real Windows version.dll.\n");
        TerminateProcess(GetCurrentProcess(), ERROR_DLL_INIT_FAILED);
    }
}
