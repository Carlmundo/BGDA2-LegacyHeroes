#include "LegacyAbilities.h"
#include "LegacyAbilityText.generated.h"
#include <cstddef>
#include <cstring>
#include <iterator>

namespace LegacyHeroes {
namespace {
constexpr std::size_t TableRva = 0x4704c0, TableSize = 0x3408, EntrySize = 0x68;
constexpr std::size_t PlayerRva = 0x5c6da0, PlayerSize = 0x6348;
static_assert(sizeof(StarterEquipment) == 24);
// Retain DA1's cloth boots/gloves; omit body Clothes at the user's request.
// Include Alyth's opening-quest dagger for immediate use in DA2. Its lowest
// weapon quality is named "shoddy" in the sequel, rather than DA1's "rusty".
constexpr StarterEquipment Equipment[] = {
    {1, "clothesboots", 0},
    {1, "clothesgloves", 0},
    {0, "dagger+shoddy", 0},
    {0, nullptr, 0},
};
struct Feat { std::uint64_t id; const char* name; const char* description; std::uint8_t ranks, cost; };
std::uint32_t ArithmeticShift(std::uint32_t value, unsigned bits) noexcept {
    return (value >> bits) | ((value & 0x80000000u) ? (~0u << (32 - bits)) : 0);
}
bool HasNativeTranslation(const std::uint8_t* module, const char* key) noexcept {
    // Match the native lookup's signed 32-bit hash and linear probing exactly.
    std::uint32_t hash = 0;
    for (const char* at = key; *at; ++at) {
        hash = (hash + static_cast<unsigned char>(*at)) * 0x401u;
        hash ^= ArithmeticShift(hash, 6);
    }
    hash *= 9; hash ^= ArithmeticShift(hash, 11);
    const auto* cache = reinterpret_cast<const char* const*>(module + 0x6903e0);
    for (unsigned probe = 0; probe < 4096; ++probe) {
        const auto* entry = cache[(hash + probe) & 0xfff];
        if (!entry) return false;
        if (!std::strcmp(entry, key)) return true;
    }
    return false;
}
// These are DA1's available feats and initial costs, using the sequel's retained
// IDs and native cost/effect functions. Sword and Fist and Ball Lightning use
// imported DA1 text. Arcane Quiver is omitted because DA2 has unlimited ammo.
constexpr Feat Vahn[] = {
    {1,"AB_AccuracyName","AB_AccuracyDesc",1,1},
    {21,"AB_CombRefName","AB_CombRefDesc",5,2},
    {22,"AB_DethBloName","AB_DethBloDesc",5,1},
    {23,"AB_DefMislName","AB_DefMislDesc",5,1},
    {16,"AB_DodgeName","AB_DodgeDesc",5,1},
    {24,"AB_EnchArrwName","AB_EnchArrwDesc",5,1},
    {17,"AB_EndurnceName","AB_EndurnceDesc",5,2},
    {5,"AB_ExploArwName","AB_ExploArwDesc",5,5},
    {4,"AB_FlmArrwName","AB_FlmArrwDesc",5,2},
    {6,"AB_HailArrwName","AB_HailArrwDesc",5,5},
    {37,"AB_IceArrwName","AB_IceArrwDesc",5,5},
    {25,"AB_ImpovCriName","AB_ImpovCriDesc",5,1},
    {3,"AB_IntesForName","AB_IntesForDesc",5,1},
    {20,"AB_MedName","AB_MedDesc",5,1},
    {39,"AB_RepulseName","AB_RepulseDesc",5,5},
    {36,"AB_ShckArrwName","AB_ShckArrwDesc",5,10},
    {0,"Targetting","TargettingDesc",1,1},
    {18,"AB_ToughName","AB_ToughDesc",5,1},
    {19,"AB_WillName","AB_WillDesc",5,1},
};
constexpr Feat Adrianna[] = {
    {1,"AB_AccuracyName","AB_AccuracyDesc",1,1},
    {34,"balllightning_name","balllightning_desc",5,16},
    {9,"AB_BurnHandName","AB_BurnHandDesc",5,1},
    {11,"AB_FireBallName","AB_FireBallDesc",5,8},
    {14,"AB_FireShldName","AB_FireShldDesc",5,18},
    {3,"AB_IntesForName","AB_IntesForDesc",5,1},
    {33,"AB_LightBltName","AB_LightBltDesc",2,12},
    {8,"AB_MagMislName","AB_MagMislDesc",1,1},
    {20,"AB_MedName","AB_MedDesc",5,1},
    {10,"AB_AcidArrwName","AB_AcidArrwDesc",5,4},
    {15,"AB_MetrSwrmName","AB_MetrSwrmDesc",1,22},
    {35,"AB_MordSwrdName","AB_MordSwrdDesc",5,12},
    {38,"AB_IcySphreName","AB_IcySphreDesc",5,14},
    {13,"AB_SnoBlndName","AB_SnoBlndDesc",5,10},
    {0,"Targetting","TargettingDesc",1,1},
    {19,"AB_WillName","AB_WillDesc",5,1},
};
constexpr Feat Kromlech[] = {
    {1,"AB_AccuracyName","AB_AccuracyDesc",1,1},
    {2,"AB_BullRushName","AB_BullRushDesc",5,3},
    {31,"AB_ClanFistName","AB_ClanFistDesc",1,10},
    {21,"AB_CombRefName","AB_CombRefDesc",5,2},
    {22,"AB_DethBloName","AB_DethBloDesc",5,1},
    {16,"AB_DodgeName","AB_DodgeDesc",5,1},
    {17,"AB_EndurnceName","AB_EndurnceDesc",5,2},
    {27,"AB_ImpovBlkName","AB_ImpovBlkDesc",1,5},
    {25,"AB_ImpovCriName","AB_ImpovCriDesc",5,1},
    {3,"AB_IntesForName","AB_IntesForDesc",5,1},
    {20,"AB_MedName","AB_MedDesc",5,1},
    {28,"AB_ShieldExName","AB_ShieldExDesc",5,2},
    {26,"CloseQuarters","CloseQuartersDesc",5,2},
    {0,"Targetting","TargettingDesc",1,1},
    {18,"AB_ToughName","AB_ToughDesc",5,1},
    {29,"AB_WirlAttkName","AB_WirlAttkDesc",1,9},
    {19,"AB_WillName","AB_WillDesc",5,1},
};
// Keep Armor Proficiency in its existing row, then append the newly requested
// DA2 skills. Existing saved ranks retain their row indices.
constexpr Feat SharedDa2[] = {
    {99,"AB_ArmorProName","AB_ArmorProDesc",3,2},
    {98,"AB_HndWpnExName","AB_HndWpnExDesc",3,2},
    {96,"AB_PoleExName","AB_PoleExDesc",3,2},
    {53,"AB_SprintName","AB_SprintDesc",5,1},
};
void SetEntry(std::uint8_t* entry, const Feat& feat) noexcept {
    std::memset(entry, 0, EntrySize);
    std::memcpy(entry, feat.name, std::strlen(feat.name) + 1);
    std::memcpy(entry + 0x20, feat.description, std::strlen(feat.description) + 1);
    entry[0x41] = feat.ranks; entry[0x42] = feat.cost;
    std::memcpy(entry + 0x48, &feat.id, sizeof(feat.id));
}
template<std::size_t N> void SetTable(std::uint8_t* table, const Feat (&feats)[N]) noexcept {
    std::memset(table, 0, TableSize);
    for (std::size_t i = 0; i < N; ++i) SetEntry(table + i * EntrySize, feats[i]);
    for (std::size_t i = 0; i < std::size(SharedDa2); ++i)
        SetEntry(table + (N + i) * EntrySize, SharedDa2[i]);
    auto* end = table + (N + std::size(SharedDa2)) * EntrySize;
    std::memcpy(end, "END", 4); end[0x40] = 0xff; end[0x41] = 1;
}
void Grant(std::uint8_t* module, std::uint8_t* playerData, unsigned player, std::uint64_t id, std::uint8_t rank) noexcept {
    std::uint32_t hero = 0; std::memcpy(&hero, playerData + 0x50, sizeof(hero));
    const auto* table = module + TableRva + hero * TableSize;
    for (std::size_t i = 0; i < 128; ++i) {
        const auto* entry = table + i * EntrySize;
        if (!std::strcmp(reinterpret_cast<const char*>(entry), "END")) return;
        std::uint64_t candidate = 0; std::memcpy(&candidate, entry + 0x48, sizeof(candidate));
        if (candidate != id) continue;
        playerData[0xe4 + i] = rank;
        reinterpret_cast<void(*)(std::uint64_t, unsigned)>(module + 0x1d92c0)(id, player);
        return;
    }
}
}
void InitializeLegacyFeatTables(std::uint8_t* module) noexcept {
    SetTable(module + TableRva, Vahn);
    SetTable(module + TableRva + TableSize, Adrianna);
    SetTable(module + TableRva + 2 * TableSize, Kromlech);
}
const StarterEquipment* InitializeLegacyStarterSetup(std::uint8_t* module, unsigned player) noexcept {
    if (!module || player >= 2) return nullptr;
    auto* data = module + PlayerRva + player * PlayerSize;
    std::uint32_t hero = 0; std::memcpy(&hero, data + 0x50, sizeof(hero));
    if (hero > 2) return nullptr;
    InitializeLegacyFeatTables(module);
    if (hero == 0) { Grant(module, data, player, 1, 1); Grant(module, data, player, 0, 1); }
    else Grant(module, data, player, hero == 1 ? 9 : 3, 1);
    Grant(module, data, player, 99, 3);
    return Equipment;
}
const wchar_t* FindLegacyAbilityText(std::uint8_t* module, const char* key) noexcept {
    if (!module || !key) return nullptr;
    for (const auto& translation : Data::LegacyTranslations)
        if (!std::strcmp(key, translation.key))
            return HasNativeTranslation(module, key) ? nullptr : translation.value;
    return nullptr;
}
}
