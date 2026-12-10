#pragma once
#include <windows.h>

namespace LegacyHeroes {
enum class HumanResourceResult { Existing, Created, Failed };
// Resolve resources beside the game executable, independently of the working directory.
HumanResourceResult EnsureHumanResource(const wchar_t* executablePath, DWORD& error);
enum class DwarfResourceResult { Repaired, AlreadyFixed, Unrecognized, Failed };
// Only the known vanilla archive is repaired; other hashes are never replaced.
DwarfResourceResult RepairDwarfResource(const wchar_t* executablePath, DWORD& error);
}
