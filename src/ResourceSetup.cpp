#include "ResourceSetup.h"
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {
constexpr char VanillaDwarfHash[] = "0883047efd30f92868f2c69a1b4b9f74258616727150185a14fd2713b5c38e69";
constexpr char FixedDwarfHash[] = "787cf42a45507d2c1f385c4d5330374321333458d4da8ba276a4e4d7d62f2bd7";
constexpr DWORD VanillaDwarfSize = 1068471, FixedDwarfSize = 1384448;
struct File {
    HANDLE handle;
    explicit File(HANDLE value) : handle(value) {}
    ~File() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
};
bool ReadResource(HANDLE file, std::vector<BYTE>& bytes, DWORD& error) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size)) { error = GetLastError(); return false; }
    if (size.QuadPart < 0 || size.QuadPart > FixedDwarfSize) { error = ERROR_FILE_TOO_LARGE; return false; }
    bytes.resize(static_cast<std::size_t>(size.QuadPart));
    DWORD read = 0;
    if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) {
        error = GetLastError(); return false;
    }
    if (read != bytes.size()) { error = ERROR_HANDLE_EOF; return false; }
    return true;
}
bool ResourceHash(const std::vector<BYTE>& bytes, std::string& result, DWORD& error) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::array<BYTE, 32> digest{};
    const bool success = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0 &&
        BCryptHashData(hash, const_cast<BYTE*>(bytes.data()), static_cast<ULONG>(bytes.size()), 0) >= 0 &&
        BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!success) { error = ERROR_GEN_FAILURE; return false; }
    constexpr char hex[] = "0123456789abcdef";
    result.clear(); result.reserve(64);
    for (const auto byte : digest) { result += hex[byte >> 4]; result += hex[byte & 15]; }
    return true;
}
std::uint32_t Read32(const std::vector<BYTE>& bytes, std::size_t at) {
    std::uint32_t result = 0; std::memcpy(&result, bytes.data() + at, 4); return result;
}
void Write32(std::vector<BYTE>& bytes, std::size_t at, std::uint32_t value) {
    std::memcpy(bytes.data() + at, &value, 4);
}
struct Entry { std::string name; std::vector<BYTE> data; };
// Reproduce the earlier repair: retain every entry, then append a degenerate
// hair mesh and the dwarf texture to satisfy the renderer's mandatory lookups.
bool BuildDwarfRepair(const std::vector<BYTE>& source, std::vector<BYTE>& repaired) {
    const auto count = Read32(source, 0);
    if (count > (source.size() - 4) / 64) return false;
    std::vector<Entry> entries;
    std::size_t meshIndex = 0, textureIndex = 0;
    bool meshFound = false, textureFound = false;
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = 4 + i * 64;
        const auto* name = reinterpret_cast<const char*>(source.data() + at);
        const auto* end = static_cast<const char*>(std::memchr(name, 0, 56));
        if (!end) return false;
        const auto offset = Read32(source, at + 56), size = Read32(source, at + 60);
        if (offset > source.size() || size > source.size() - offset) return false;
        entries.push_back({std::string(name, end), {source.begin() + offset, source.begin() + offset + size}});
        if (entries.back().name == "dwarf.vif") { meshIndex = i; meshFound = true; }
        if (entries.back().name == "dwarf.tex") { textureIndex = i; textureFound = true; }
        if (entries.back().name == "hair.vif" || entries.back().name == "hair.tex") return false;
    }
    if (!meshFound || !textureFound) return false;
    auto mesh = entries[meshIndex].data;
    if (mesh.size() < 0x24) return false;
    const auto vertices = Read32(mesh, 0x18), indices = Read32(mesh, 0x1c), vertexCount = Read32(mesh, 0x20);
    if (indices < 0x24 || indices >= vertices || vertices > mesh.size() || (vertices - indices) % 2 ||
        static_cast<std::uint64_t>(vertices) + 4 + static_cast<std::uint64_t>(vertexCount) * 32 != mesh.size()) return false;
    for (std::size_t at = indices; at < vertices; at += 2) {
        std::uint16_t index = 0; std::memcpy(&index, mesh.data() + at, 2);
        if (index >= vertexCount) return false;
    }
    std::fill(mesh.begin(), mesh.begin() + 16, BYTE{0});
    std::fill(mesh.begin() + indices, mesh.begin() + vertices, BYTE{0});
    const auto texture = entries[textureIndex].data;
    entries.push_back({"hair.vif", std::move(mesh)});
    entries.push_back({"hair.tex", texture});
    const auto align = [](std::size_t size) { return (size + 2047) / 2048 * 2048; };
    std::size_t size = align(4 + entries.size() * 64);
    for (const auto& entry : entries) size = align(size + entry.data.size());
    if (size != FixedDwarfSize) return false;
    repaired.assign(size, 0);
    Write32(repaired, 0, static_cast<std::uint32_t>(entries.size()));
    auto offset = align(4 + entries.size() * 64);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i]; const auto at = 4 + i * 64;
        std::memcpy(repaired.data() + at, entry.name.data(), entry.name.size());
        Write32(repaired, at + 56, static_cast<std::uint32_t>(offset));
        Write32(repaired, at + 60, static_cast<std::uint32_t>(entry.data.size()));
        std::memcpy(repaired.data() + offset, entry.data.data(), entry.data.size());
        offset = align(offset + entry.data.size());
    }
    return true;
}
bool WriteNewResource(const std::wstring& path, const std::vector<BYTE>& bytes, DWORD& error) {
    bool success = false;
    {
        File file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file.handle == INVALID_HANDLE_VALUE) { error = GetLastError(); return false; }
        DWORD written = 0;
        if (!WriteFile(file.handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)) error = GetLastError();
        else if (written != bytes.size()) error = ERROR_WRITE_FAULT;
        else if (!FlushFileBuffers(file.handle)) error = GetLastError();
        else success = true;
    }
    if (!success) DeleteFileW(path.c_str());
    return success;
}
}

namespace LegacyHeroes {
HumanResourceResult EnsureHumanResource(const wchar_t* executablePath, DWORD& error) {
    error = ERROR_SUCCESS;
    std::wstring directory = executablePath;
    const auto separator = directory.find_last_of(L"\\/");
    if (separator == std::wstring::npos) {
        error = ERROR_INVALID_PARAMETER;
        return HumanResourceResult::Failed;
    }
    directory.resize(separator + 1);
    const auto source = directory + L"res\\man.lmp";
    const auto destination = directory + L"res\\human.lmp";
    const DWORD attributes = GetFileAttributesW(destination.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) return HumanResourceResult::Existing;
        error = ERROR_DIRECTORY;
        return HumanResourceResult::Failed;
    }
    error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND) return HumanResourceResult::Failed;
    // Never replace a resource supplied by the user, including one created concurrently.
    if (CopyFileW(source.c_str(), destination.c_str(), TRUE)) {
        error = ERROR_SUCCESS;
        return HumanResourceResult::Created;
    }
    error = GetLastError();
    if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) {
        const DWORD currentAttributes = GetFileAttributesW(destination.c_str());
        if (currentAttributes != INVALID_FILE_ATTRIBUTES && !(currentAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            error = ERROR_SUCCESS;
            return HumanResourceResult::Existing;
        }
    }
    return HumanResourceResult::Failed;
}
DwarfResourceResult RepairDwarfResource(const wchar_t* executablePath, DWORD& error) {
    error = ERROR_SUCCESS;
    std::wstring directory = executablePath;
    const auto separator = directory.find_last_of(L"\\/");
    if (separator == std::wstring::npos) { error = ERROR_INVALID_PARAMETER; return DwarfResourceResult::Failed; }
    directory.resize(separator + 1);
    const auto path = directory + L"res\\dwarf.lmp";
    // Deny content writes while hashing, preparing the backup and replacing.
    File original(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (original.handle == INVALID_HANDLE_VALUE) { error = GetLastError(); return DwarfResourceResult::Failed; }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(original.handle, &size)) { error = GetLastError(); return DwarfResourceResult::Failed; }
    if (size.QuadPart != VanillaDwarfSize && size.QuadPart != FixedDwarfSize) return DwarfResourceResult::Unrecognized;
    std::vector<BYTE> source;
    std::string digest;
    if (!ReadResource(original.handle, source, error) || !ResourceHash(source, digest, error)) return DwarfResourceResult::Failed;
    if (digest == FixedDwarfHash) return DwarfResourceResult::AlreadyFixed;
    if (digest != VanillaDwarfHash) return DwarfResourceResult::Unrecognized;
    std::vector<BYTE> repaired;
    if (!BuildDwarfRepair(source, repaired)) { error = ERROR_INVALID_DATA; return DwarfResourceResult::Failed; }
    if (!ResourceHash(repaired, digest, error)) return DwarfResourceResult::Failed;
    if (digest != FixedDwarfHash) { error = ERROR_INVALID_DATA; return DwarfResourceResult::Failed; }
    const auto backup = path + L".bak";
    if (!WriteNewResource(backup, source, error)) {
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return DwarfResourceResult::Failed;
        File existing(CreateFileW(backup.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
        if (existing.handle == INVALID_HANDLE_VALUE) { error = GetLastError(); return DwarfResourceResult::Failed; }
        std::vector<BYTE> saved;
        if (!ReadResource(existing.handle, saved, error)) return DwarfResourceResult::Failed;
        if (saved != source) { error = ERROR_FILE_EXISTS; return DwarfResourceResult::Failed; }
    }
    const auto temporary = path + L".legacyheroes.tmp";
    if (!WriteNewResource(temporary, repaired, error)) return DwarfResourceResult::Failed;
    struct Cleanup {
        const std::wstring& path;
        ~Cleanup() { DeleteFileW(path.c_str()); }
    } cleanup{temporary};
    if (!ReplaceFileW(path.c_str(), temporary.c_str(), nullptr, 0, nullptr, nullptr)) {
        error = GetLastError(); return DwarfResourceResult::Failed;
    }
    error = ERROR_SUCCESS;
    return DwarfResourceResult::Repaired;
}
}
