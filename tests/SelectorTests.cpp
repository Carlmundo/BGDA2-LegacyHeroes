#include "PatchEngine.h"
#include "PatchData.generated.h"
#include "ResourceSetup.h"
#include <array>
#include <cstring>
#include <cwchar>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

void TestHeroSetup(const wchar_t* path);

void Require(bool condition, const char* description) {
    if (!condition) throw std::runtime_error(description);
}
template<class T> T Read(const std::uint8_t* at) { T value{}; std::memcpy(&value, at, sizeof(value)); return value; }
struct ResourceFixture {
    std::filesystem::path directory;
    ResourceFixture() {
        wchar_t temp[MAX_PATH]{}, name[MAX_PATH]{};
        const DWORD length = GetTempPathW(MAX_PATH, temp);
        Require(length && length < MAX_PATH, "resource test temp path");
        Require(GetTempFileNameW(temp, L"LH", 0, name) != 0, "unique resource test path");
        directory = name;
        Require(DeleteFileW(name) != 0 && CreateDirectoryW(name, nullptr) != 0, "resource test directory");
    }
    ~ResourceFixture() { std::error_code ignored; std::filesystem::remove_all(directory, ignored); }
};
std::string ReadFixture(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.good(), "open resource fixture");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void WriteFixture(const std::filesystem::path& path, const std::string& contents) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    Require(file.good(), "write resource fixture");
}
void TestResourceSetup() {
    using namespace LegacyHeroes;
    namespace fs = std::filesystem;
    ResourceFixture fixture;
    const auto resources = fixture.directory / L"res";
    fs::create_directory(resources);
    const auto executable = (fixture.directory / L"game.exe").wstring();
    const auto source = resources / L"man.lmp";
    const auto destination = resources / L"human.lmp";
    DWORD error = ERROR_SUCCESS;
    Require(EnsureHumanResource(executable.c_str(), error) == HumanResourceResult::Failed &&
            error == ERROR_FILE_NOT_FOUND && !fs::exists(destination), "missing source reported without creating human.lmp");
    const std::string original("man\0resource\xff", 13);
    {
        std::ofstream file(source, std::ios::binary);
        file.write(original.data(), static_cast<std::streamsize>(original.size()));
        Require(file.good(), "write source resource fixture");
    }
    Require(EnsureHumanResource(executable.c_str(), error) == HumanResourceResult::Created &&
            error == ERROR_SUCCESS, "missing human.lmp created beside executable");
    {
        std::ifstream file(destination, std::ios::binary);
        const std::string contents{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        Require(contents == original, "copied resource bytes match source");
    }
    {
        std::ofstream file(destination, std::ios::binary | std::ios::trunc);
        file << "custom human resource";
        Require(file.good(), "write existing resource fixture");
    }
    fs::remove(source);
    Require(EnsureHumanResource(executable.c_str(), error) == HumanResourceResult::Existing &&
            error == ERROR_SUCCESS, "existing human.lmp needs no source");
    {
        std::ifstream file(destination, std::ios::binary);
        const std::string contents{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        Require(contents == "custom human resource", "existing human.lmp preserved");
    }
    fs::remove(destination);
    fs::create_directory(destination);
    Require(EnsureHumanResource(executable.c_str(), error) == HumanResourceResult::Failed &&
            error == ERROR_DIRECTORY, "directory named human.lmp rejected");
    std::cout << "Resource setup: missing source, binary copy, existing resource preservation and invalid destination passed.\n";
}
void TestDwarfRepair(const wchar_t* vanillaPath, const wchar_t* fixedPath) {
    using namespace LegacyHeroes;
    namespace fs = std::filesystem;
    const auto vanilla = ReadFixture(vanillaPath), fixed = ReadFixture(fixedPath);
    ResourceFixture fixture;
    const auto resources = fixture.directory / L"res";
    fs::create_directory(resources);
    const auto executable = (fixture.directory / L"game.exe").wstring();
    const auto dwarf = resources / L"dwarf.lmp";
    const auto backup = resources / L"dwarf.lmp.bak";
    const auto temporary = resources / L"dwarf.lmp.legacyheroes.tmp";
    DWORD error = ERROR_SUCCESS;
    Require(RepairDwarfResource(executable.c_str(), error) == DwarfResourceResult::Failed &&
            error == ERROR_FILE_NOT_FOUND, "missing dwarf reported");
    WriteFixture(dwarf, "custom dwarf");
    Require(RepairDwarfResource(executable.c_str(), error) == DwarfResourceResult::Unrecognized &&
            ReadFixture(dwarf) == "custom dwarf" && !fs::exists(backup), "unknown dwarf preserved");
    auto modified = vanilla; modified.back() ^= 1;
    WriteFixture(dwarf, modified);
    Require(RepairDwarfResource(executable.c_str(), error) == DwarfResourceResult::Unrecognized &&
            ReadFixture(dwarf) == modified && !fs::exists(backup), "same-size non-vanilla hash preserved");
    WriteFixture(dwarf, vanilla);
    HANDLE lock = CreateFileW(dwarf.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Require(lock != INVALID_HANDLE_VALUE, "lock dwarf fixture against replacement");
    const auto lockedResult = RepairDwarfResource(executable.c_str(), error);
    CloseHandle(lock);
    Require(lockedResult == DwarfResourceResult::Failed && error != ERROR_SUCCESS &&
            ReadFixture(dwarf) == vanilla && !fs::exists(temporary), "replacement failure preserves vanilla and cleans temporary file");
    Require(RepairDwarfResource(executable.c_str(), error) == DwarfResourceResult::Repaired && error == ERROR_SUCCESS,
            "known vanilla dwarf repaired");
    Require(ReadFixture(dwarf) == fixed, "repair exactly matches earlier fixed archive");
    Require(ReadFixture(backup) == vanilla, "backup exactly matches original archive");
    const auto timestamp = fs::last_write_time(dwarf);
    Require(RepairDwarfResource(executable.c_str(), error) == DwarfResourceResult::AlreadyFixed && error == ERROR_SUCCESS &&
            fs::last_write_time(dwarf) == timestamp && !fs::exists(temporary), "already-fixed dwarf left untouched");
    WriteFixture(dwarf, vanilla); WriteFixture(backup, "custom backup");
    Require(RepairDwarfResource(executable.c_str(), error) == DwarfResourceResult::Failed && error == ERROR_FILE_EXISTS &&
            ReadFixture(dwarf) == vanilla && ReadFixture(backup) == "custom backup", "conflicting backup preserved and repair rejected");
    WriteFixture(backup, vanilla); WriteFixture(temporary, "existing temporary file");
    Require(RepairDwarfResource(executable.c_str(), error) == DwarfResourceResult::Failed &&
            (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) && ReadFixture(dwarf) == vanilla &&
            ReadFixture(temporary) == "existing temporary file", "existing temporary file never overwritten");
    std::cout << "Dwarf repair: exact vanilla-to-fixed result, backup, hash guard, repeat startup and failure preservation passed.\n";
}
void TestEngine() {
    using namespace LegacyHeroes;
    const auto size = Data::RequiredModuleSize;
    auto* module = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(module != nullptr, "allocate synthetic module");
    {
        for (const auto& patch : Data::Patches) std::memcpy(module + patch.rva, patch.expected, patch.size);
        for (const auto& redirect : Data::Redirects) std::memcpy(module + redirect.rva, redirect.expected, 4);
        Require(ExpectedCodePresent(module, size), "original code accepted");
        const auto firstRva = Data::Patches[0].rva;
        module[firstRva] ^= 1;
        PatchSession rejected; rejected.module = module; rejected.moduleSize = size;
        std::string error;
        Require(!PreparePatch(rejected, error) && rejected.payload == nullptr, "altered code rejected without changes");
        module[firstRva] ^= 1;
        PatchSession session; session.module = module; session.moduleSize = size;
        Require(PreparePatch(session, error), error.c_str());
        const auto base = reinterpret_cast<std::uintptr_t>(module);
        const auto payload = reinterpret_cast<std::uintptr_t>(session.payload);
        for (const auto& relocation : Data::Relocations) {
            if (relocation.kind == Data::RelocationKind::Module64)
                Require(Read<std::uintptr_t>(session.payload + relocation.at) == base + relocation.target, "module address relocation");
            else if (relocation.kind == Data::RelocationKind::Payload64)
                Require(Read<std::uintptr_t>(session.payload + relocation.at) == payload + relocation.target, "payload address relocation");
            else if (relocation.kind == Data::RelocationKind::ModuleRelative32)
                Require(payload + relocation.at + 4 + Read<std::int32_t>(session.payload + relocation.at) == base + relocation.target, "return jump relocation");
        }
        for (const auto& menu : Data::Menus) {
            Require(menu.rows == menu.vanillaCount + 3, "three extra rows per unlock variant");
            for (std::uint32_t hero = 0; hero < 3; ++hero) {
                const auto row = menu.vanillaCount + hero;
                Require(session.payload[menu.idsAt + row] == hero, "legacy hero ID mapping");
                Require(session.payload[menu.inverseAt + hero] == row, "legacy hero inverse mapping");
                const auto* label = reinterpret_cast<const char*>(Read<std::uintptr_t>(session.payload + menu.namesAt + row * 8));
                const char* names[] = {"Vahn", "Adrianna", "Kromlech"};
                Require(std::strcmp(label, names[hero]) == 0, "legacy display name mapping");
            }
            Require(Read<std::uint64_t>(session.payload + menu.at + menu.rows * 24) == 0, "menu terminator");
        }
        // Recheck at commit time, not only during preparation.
        module[firstRva] ^= 1;
        Require(!CommitPatch(session), "late modification rejected");
        module[firstRva] ^= 1;
        Require(CommitPatch(session), "commit synthetic selector");
        for (const auto& change : session.changes)
            Require(std::memcmp(module + change.rva, change.replacement.data(), change.size) == 0, "committed bytes match plan");
        for (const auto& relocation : Data::Relocations) if (relocation.kind == Data::RelocationKind::PatchRelative32)
            Require(base + relocation.at + 4 + Read<std::int32_t>(module + relocation.at) == payload + relocation.target, "entry jump relocation");
        Require(RestorePatch(session) && ExpectedCodePresent(module, size), "restore original selector bytes");
    }
    VirtualFree(module, 0, MEM_RELEASE);
    std::cout << "Patch engine: version checks, relocation, three unlock variants, commit and restore passed.\n";
}
template<class T> T Export(HMODULE module, const char* name) {
    const auto address = GetProcAddress(module, name);
    Require(address != nullptr, name);
    // Windows GetProcAddress supplies the entry point with the documented ABI.
    T result{}; static_assert(sizeof(result) == sizeof(address));
    std::memcpy(&result, &address, sizeof(result)); return result;
}
void TestProxy(const wchar_t* dllPath, const wchar_t* dataFile) {
    HMODULE proxy = LoadLibraryExW(dllPath, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    Require(proxy != nullptr, "load built proxy DLL");
    wchar_t systemPath[MAX_PATH]{};
    Require(GetSystemDirectoryW(systemPath, MAX_PATH) != 0, "system directory");
    Require(wcscat_s(systemPath, L"\\version.dll") == 0, "system version path");
    HMODULE real = LoadLibraryExW(systemPath, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Require(real != nullptr, "load real version DLL");
    const char* exports[] = {"GetFileVersionInfoA", "GetFileVersionInfoByHandle", "GetFileVersionInfoExA", "GetFileVersionInfoExW",
        "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeExA", "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW",
        "GetFileVersionInfoW", "VerFindFileA", "VerFindFileW", "VerInstallFileA", "VerInstallFileW", "VerLanguageNameA",
        "VerLanguageNameW", "VerQueryValueA", "VerQueryValueW"};
    for (WORD i = 0; i < std::size(exports); ++i)
        Require(GetProcAddress(proxy, exports[i]) == GetProcAddress(proxy, MAKEINTRESOURCEA(i + 1)), "export names and ordinals");
    const auto proxySize = Export<decltype(&GetFileVersionInfoSizeW)>(proxy, "GetFileVersionInfoSizeW");
    const auto realSize = Export<decltype(&GetFileVersionInfoSizeW)>(real, "GetFileVersionInfoSizeW");
    DWORD ignored1 = 0, ignored2 = 0;
    DWORD bytes = realSize(dataFile, &ignored1);
    Require(proxySize(dataFile, &ignored2) == bytes, "version size forwarding for supplied file");
    std::wstring versionFile = dataFile;
    if (!bytes) {
        wchar_t directory[MAX_PATH]{};
        Require(GetSystemDirectoryW(directory, MAX_PATH) != 0, "fallback system directory");
        versionFile = directory; versionFile += L"\\kernel32.dll";
        dataFile = versionFile.c_str();
        bytes = realSize(dataFile, &ignored1);
        Require(bytes != 0 && proxySize(dataFile, &ignored2) == bytes, "version size forwarding for system resource");
    }
    std::vector<std::uint8_t> a(bytes), b(bytes);
    const auto proxyInfo = Export<decltype(&GetFileVersionInfoExW)>(proxy, "GetFileVersionInfoExW");
    const auto realInfo = Export<decltype(&GetFileVersionInfoExW)>(real, "GetFileVersionInfoExW");
    Require(proxyInfo(FILE_VER_GET_NEUTRAL, dataFile, 0, bytes, a.data()) &&
            realInfo(FILE_VER_GET_NEUTRAL, dataFile, 0, bytes, b.data()), "five-argument forwarding");
    const auto proxyQuery = Export<decltype(&VerQueryValueW)>(proxy, "VerQueryValueW");
    const auto realQuery = Export<decltype(&VerQueryValueW)>(real, "VerQueryValueW");
    void* av = nullptr; void* bv = nullptr; UINT al = 0, bl = 0;
    Require(proxyQuery(a.data(), L"\\", &av, &al) && realQuery(b.data(), L"\\", &bv, &bl), "query forwarding");
    Require(al == bl && std::memcmp(av, bv, al) == 0, "forwarded version data matches Windows");
    char ansiPath[32768]{};
    Require(WideCharToMultiByte(CP_ACP, 0, dataFile, -1, ansiPath, static_cast<int>(std::size(ansiPath)), nullptr, nullptr) != 0, "ANSI path");
    const auto ansiSize = Export<decltype(&GetFileVersionInfoSizeA)>(proxy, "GetFileVersionInfoSizeA");
    const auto ansiInfo = Export<decltype(&GetFileVersionInfoA)>(proxy, "GetFileVersionInfoA");
    const auto ansiQuery = Export<decltype(&VerQueryValueA)>(proxy, "VerQueryValueA");
    const DWORD ansiBytes = ansiSize(ansiPath, &ignored1);
    std::vector<std::uint8_t> ansiData(ansiBytes);
    Require(ansiBytes && ansiInfo(ansiPath, 0, ansiBytes, ansiData.data()) && ansiQuery(ansiData.data(), "\\", &av, &al),
            "all three game-imported ANSI exports forward");
    std::cout << "Version proxy: 17 exports and ordinals, game imports and Windows version data passed.\n";
    // Process exit releases these modules after the harmless host-check worker.
}
int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 3 && std::wcscmp(argv[1], L"--hero-setup") == 0) {
            TestEngine(); TestHeroSetup(argv[2]); return 0;
        }
        if (argc == 4 && std::wcscmp(argv[1], L"--resources") == 0) {
            TestResourceSetup(); TestDwarfRepair(argv[2], argv[3]); return 0;
        }
        Require(argc == 3, "Usage: SelectorTests.exe <DLL> <EXE>, --hero-setup <supported game memory dump>, or --resources <vanilla dwarf.lmp> <fixed dwarf.lmp>");
        TestResourceSetup(); TestEngine(); TestProxy(argv[1], argv[2]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << " (Win32 " << GetLastError() << ")\n"; return 1;
    }
}
