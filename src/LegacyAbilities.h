#pragma once
#include <cstdint>

namespace LegacyHeroes {
// Called on the game's thread by the feat-table and new-character hooks.
void InitializeLegacyFeatTables(std::uint8_t* module) noexcept;
// Layout consumed by the native starter inventory loop (24 bytes per item).
struct StarterEquipment {
    std::uint64_t category;
    const char* name;
    std::uint64_t equip;
};
const StarterEquipment* InitializeLegacyStarterSetup(std::uint8_t* module, unsigned player) noexcept;
// Imported English fallback; existing native translations take precedence.
const wchar_t* FindLegacyAbilityText(std::uint8_t* module, const char* key) noexcept;
}
