#include "PatchEngine.h"
#include "LegacyAbilities.h"
#include "LegacyAbilityText.generated.h"
#include "PatchData.generated.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

void Require(bool condition, const char* description);
std::string ReadFixture(const std::filesystem::path& path);

namespace {
constexpr std::size_t ImageSize = 0x98f000, TableRva = 0x4704c0, TableSize = 0x3408;
constexpr std::size_t PlayerRva = 0x5c6da0, PlayerSize = 0x6348;
template<class T> T Read(const void* at) { T value{}; std::memcpy(&value, at, sizeof(value)); return value; }
template<class T> void Store(void* at, T value) { std::memcpy(at, &value, sizeof(value)); }
struct EquippedItem { std::size_t offset; unsigned equip, extra; bool alternate; };
struct InventoryProbe {
    std::uint8_t* module = nullptr;
    std::array<std::vector<EquippedItem>, 2> equipped;
} inventoryProbe;
int AddInventory(unsigned player, const std::uint8_t* item) {
    Require(player < 2, "starter inventory targets a valid player");
    const auto id = Read<int>(item);
    Require(id >= 0 && id < 83, "native parser recognizes starter item");
    const auto category = inventoryProbe.module[0x43a70d + id * 0x38];
    Require(category < 3, "starter item has a valid inventory category");
    auto* inventory = inventoryProbe.module + PlayerRva + player * PlayerSize + 0x188 + category * 0x608;
    const auto index = Read<int>(inventory + 0x600);
    Require(index >= 0 && index < 64, "starter inventory has room");
    std::memcpy(inventory + index * 24, item, 24);
    Store(inventory + 0x600, index + 1);
    return index;
}
void RecordEquip(unsigned player, const std::uint8_t* item, unsigned equip, unsigned extra, bool alternate) {
    Require(player < 2, "starter equipment targets a valid player");
    const auto* data = inventoryProbe.module + PlayerRva + player * PlayerSize;
    Require(item >= data + 0x188 && item < data + 0x1398, "equip receives an item in this player's inventory");
    inventoryProbe.equipped[player].push_back({static_cast<std::size_t>(item - data), equip, extra, alternate});
}
void EquipInventory(unsigned player, const std::uint8_t* item, unsigned equip, unsigned extra) {
    RecordEquip(player, item, equip, extra, false);
}
void EquipAlternate(unsigned player, const std::uint8_t* item, unsigned equip, unsigned extra) {
    RecordEquip(player, item, equip, extra, true);
}
const char* NativeFindChar(const char* value, int character) { return std::strchr(value, character); }
float NativePower(float base, float exponent) noexcept { return std::pow(base, exponent); }
std::uint32_t TextBucket(const char* key) {
    const auto shift = [](std::uint32_t value, unsigned bits) {
        return (value >> bits) | ((value & 0x80000000u) ? (~0u << (32 - bits)) : 0);
    };
    std::uint32_t hash = 0;
    for (const char* at = key; *at; ++at) { hash = (hash + static_cast<unsigned char>(*at)) * 0x401u; hash ^= shift(hash, 6); }
    hash *= 9; return (hash ^ shift(hash, 11)) & 0xfff;
}
std::vector<std::uint8_t> TextRecord(const char* key, const wchar_t* value) {
    const auto valueAt = (std::strlen(key) + 2) & ~std::size_t{1};
    std::vector<std::uint8_t> bytes(valueAt + (std::wcslen(value) + 1) * sizeof(wchar_t));
    std::memcpy(bytes.data(), key, std::strlen(key) + 1);
    std::memcpy(bytes.data() + valueAt, value, (std::wcslen(value) + 1) * sizeof(wchar_t));
    return bytes;
}
struct GameImage {
    std::uint8_t* bytes = nullptr;
    explicit GameImage(const wchar_t* path) {
        const auto dump = ReadFixture(path);
        Require(dump.size() == ImageSize, "supported offline game image size");
        bytes = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, dump.size(), MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
        Require(bytes != nullptr, "allocate offline game image");
        std::memcpy(bytes, dump.data(), dump.size());
        inventoryProbe.module = bytes;
        // Run native feat setup, starter inventory traversal and item parsing.
        // Rebase the static names retained in the captured process image.
        const auto rebase = [&](std::size_t at) {
            const auto pointer = Read<std::uintptr_t>(bytes + at);
            constexpr std::uintptr_t capturedBase = 0x7ff622cf0000;
            if (pointer >= capturedBase && pointer < capturedBase + ImageSize)
                Store(bytes + at, reinterpret_cast<std::uintptr_t>(bytes) + pointer - capturedBase);
        };
        for (std::size_t at = 0x43a6f0; at < 0x43a6f0 + 83 * 0x38; at += 0x38) rebase(at);
        for (std::size_t at = 0x3c2690; at < 0x3c2750; at += 8) rebase(at);
        for (std::size_t at = 0x44e000; at < 0x44f000; at += 8) rebase(at);
        Store(bytes + 0x3609b8, reinterpret_cast<std::uintptr_t>(&NativeFindChar));
        Store(bytes + 0x360ce8, reinterpret_cast<std::uintptr_t>(&_stricmp));
        Store(bytes + 0x360ad8, reinterpret_cast<std::uintptr_t>(&std::atoi));
        Jump(0x289bd0, reinterpret_cast<std::uintptr_t>(&std::memset));
        Jump(0x35a0b8, reinterpret_cast<std::uintptr_t>(&NativePower));
        // Insertion and equipping require live actor/UI state. Record their
        // exact native arguments and store parsed descriptors in real slots.
        Jump(0x149ca0, reinterpret_cast<std::uintptr_t>(&AddInventory));
        Jump(0x14ae10, reinterpret_cast<std::uintptr_t>(&EquipInventory));
        Jump(0x14c120, reinterpret_cast<std::uintptr_t>(&EquipAlternate));
        FlushInstructionCache(GetCurrentProcess(), bytes, dump.size());
    }
    ~GameImage() { if (bytes) VirtualFree(bytes, 0, MEM_RELEASE); }
    void Jump(std::size_t at, std::uintptr_t target) {
        const std::uint8_t jump[] = {0xff, 0x25, 0, 0, 0, 0};
        std::memcpy(bytes + at, jump, sizeof(jump));
        std::memcpy(bytes + at + sizeof(jump), &target, sizeof(target));
    }
    void InitializeTables() { reinterpret_cast<void(*)()>(bytes + 0x1ad3d0)(); }
    const wchar_t* Text(const char* key) const {
        return reinterpret_cast<const wchar_t*(*)(const char*)>(bytes + 0x1df500)(key);
    }
    void CacheText(const char* key, const std::vector<std::uint8_t>& record) {
        auto* cache = reinterpret_cast<const void**>(bytes + 0x6903e0);
        auto bucket = TextBucket(key);
        while (cache[bucket]) bucket = (bucket + 1) & 0xfff;
        cache[bucket] = record.data();
    }
    void InitializePlayers(unsigned first, unsigned second) {
        inventoryProbe.module = bytes;
        for (auto& equipped : inventoryProbe.equipped) equipped.clear();
        // Item parsing rolls weapon condition; use the same seed before and
        // after patching so vanilla descriptor comparisons are meaningful.
        Store<std::uint32_t>(bytes + 0x45ef6c, 0x12345678);
        std::memset(bytes + PlayerRva, 0, 2 * PlayerSize);
        Store(bytes + 0x4337e4, 2);
        const unsigned heroes[] = {first, second};
        for (unsigned player = 0; player < 2; ++player) {
            auto* data = bytes + PlayerRva + player * PlayerSize;
            Store(data + 0x4c, heroes[player]); Store(data + 0x50, heroes[player]);
            for (unsigned slot = 0; slot < 24; ++slot) Store<std::uint16_t>(data + 0x5840 + slot * 0x58, 0xffff);
        }
        reinterpret_cast<void(*)(int)>(bytes + 0x1b5690)(-1);
    }
};
bool HasAbility(const std::uint8_t* player, unsigned id) {
    return (Read<std::uint32_t>(player + 0x178 + (id / 32) * 4) & (1u << (id % 32))) != 0;
}
void CheckLegacyEquipment(const GameImage& image, unsigned player) {
    const auto* data = image.bytes + PlayerRva + player * PlayerSize;
    Require(Read<int>(data + 0x788) == 1 && Read<int>(data + 0xd90) == 2 && Read<int>(data + 0x1398) == 0,
        "legacy heroes receive exactly a dagger, boots and gloves, without body Clothes or extra supplies");
    Require(Read<int>(data + 0x188) == 2 && data[0x198] == 0,
        "native parser creates the lowest-quality dagger, replacing Dorn's axe and sword");
    const std::size_t offsets[] = {0x790, 0x7a8, 0x188};
    const int ids[] = {23, 24, 2};
    const auto& equipped = inventoryProbe.equipped[player];
    Require(equipped.size() == 3, "only boots, gloves and the dagger are equipped");
    for (unsigned i = 0; i < 3; ++i) {
        Require(Read<int>(data + offsets[i]) == ids[i], "correct item in each native inventory slot");
        Require(equipped[i].offset == offsets[i] && equipped[i].equip == 1 && equipped[i].extra == 0 &&
            !equipped[i].alternate, "native setup equips this player's actual item through the normal equipment path");
    }
}
struct InventorySnapshot {
    std::array<std::uint8_t, 0x139c - 0x188> bytes;
    std::vector<EquippedItem> equipped;
};
InventorySnapshot CaptureInventory(const GameImage& image, unsigned player) {
    InventorySnapshot result{};
    std::memcpy(result.bytes.data(), image.bytes + PlayerRva + player * PlayerSize + 0x188, result.bytes.size());
    result.equipped = inventoryProbe.equipped[player];
    return result;
}
void CheckInventoryUnchanged(const GameImage& image, unsigned player, const InventorySnapshot& before) {
    const auto after = CaptureInventory(image, player);
    Require(before.bytes == after.bytes, "vanilla starter inventory descriptors and counts unchanged");
    Require(before.equipped.size() == after.equipped.size(), "vanilla equipped-item count unchanged");
    for (std::size_t i = 0; i < before.equipped.size(); ++i) {
        const auto& a = before.equipped[i]; const auto& b = after.equipped[i];
        Require(a.offset == b.offset && a.equip == b.equip && a.extra == b.extra && a.alternate == b.alternate,
            "vanilla equipment paths and inventory slots unchanged");
    }
}
struct CarouselProbe {
    unsigned formats = 0, labels = 0, assets = 0;
    std::array<wchar_t, 64> lastLabel{};
} carouselProbe;
std::uint64_t CarouselAsset() noexcept { ++carouselProbe.assets; return 0; }
int CarouselWidth() noexcept { return 640; }
int CarouselFormat(char* output, const char*, const char* name) noexcept {
    ++carouselProbe.formats;
    return std::snprintf(output, 512, "%s", name);
}
void RecordCarouselLabel(const wchar_t* label) noexcept {
    ++carouselProbe.labels;
    wcsncpy_s(carouselProbe.lastLabel.data(), carouselProbe.lastLabel.size(), label, _TRUNCATE);
}
void TestEmptySpellCarousel(const wchar_t* path) {
    using namespace LegacyHeroes;
    GameImage image(path);
    std::memset(image.bytes + 0x6903e0, 0, 4096 * sizeof(void*));
    PatchSession session; session.module = image.bytes; session.moduleSize = ImageSize;
    std::string error;
    Require(PreparePatch(session, error), error.c_str());
    Require(CommitPatch(session), "install empty-carousel guard in offline game");
    image.InitializeTables();
    for (const auto at : {0x152e50, 0x20bbc0, 0x210d80})
        image.Jump(at, reinterpret_cast<std::uintptr_t>(&CarouselAsset));
    image.Jump(0x213930, reinterpret_cast<std::uintptr_t>(&CarouselWidth));
    image.Jump(0x257b0, reinterpret_cast<std::uintptr_t>(&CarouselFormat));
    // Observe the real native label lookup, then exit through the renderer's
    // epilogue before drawing icons or touching unavailable graphics assets.
    auto* probe = image.bytes + 0x980100;
    const std::uint8_t prefix[] = {0x48,0x89,0xc1,0x48,0xb8};
    std::memcpy(probe, prefix, sizeof(prefix));
    Store(probe + 5, reinterpret_cast<std::uintptr_t>(&RecordCarouselLabel));
    probe[13] = 0xff; probe[14] = 0xd0; probe[15] = 0xe9;
    Store(probe + 16, static_cast<std::int32_t>((image.bytes + 0x146db0) - (probe + 20)));
    image.Jump(0x14510f, reinterpret_cast<std::uintptr_t>(probe));
    FlushInstructionCache(GetCurrentProcess(), image.bytes, ImageSize);
    const auto render = reinterpret_cast<void(*)(unsigned)>(image.bytes + 0x144ac0);
    const auto initializeScroll = [&](unsigned player, int direction) {
        auto* data = image.bytes + PlayerRva + player * PlayerSize;
        // Slot -1 overlaps equipment metadata. Its nonzero byte is what the
        // old renderer incorrectly treats as an enabled empty-named spell.
        data[0x57ec] = 1;
        Store(data + 0x61c8, direction);
        Store(data + 0x61d0, 1.0f - Read<float>(image.bytes + 0x3e14e0));
        Store(data + 0x61d4, 0);
        data[0x61db] = 0;
        Store(data + 0x61dc, 1.0f); Store(data + 0x61e0, 4);
        Store(image.bytes + 0x8ee5d8 + player * 4, 128);
        Store(image.bytes + 0x8ee5e0 + player * 4, 35);
        carouselProbe = {};
    };
    const auto guard = std::find_if(session.changes.begin(), session.changes.end(), [](const Change& change) {
        return change.rva == 0x144d66;
    });
    Require(guard != session.changes.end(), "empty carousel patch is part of checked plan");
    // Reproduce the reported bug with only this guard disabled.
    std::memcpy(image.bytes + guard->rva, guard->original.data(), guard->size);
    image.InitializePlayers(0, 2); initializeScroll(0, -1); render(0);
    Require(carouselProbe.labels == 1 && !std::wcscmp(carouselProbe.lastLabel.data(), L"NF:_name"),
        "unpatched empty list reproduces NF:_name from inventory slot -1");
    std::memcpy(image.bytes + guard->rva, guard->replacement.data(), guard->size);
    FlushInstructionCache(GetCurrentProcess(), image.bytes, ImageSize);
    for (const unsigned hero : {0u, 2u}) for (unsigned player = 0; player < 2; ++player) {
        for (const int direction : {-1, 1}) {
            image.InitializePlayers(hero, hero); initializeScroll(player, direction);
            auto* data = image.bytes + PlayerRva + player * PlayerSize;
            data[0x61db] = 0xff; // Also repair an already-wrapped UI selection.
            const std::vector<std::uint8_t> abilities(data + 0xe4, data + 0x188);
            render(player); render(player);
            Require(!carouselProbe.formats && !carouselProbe.labels && !carouselProbe.assets,
                "empty Up/Down does not format names, render spells or play UI audio");
            Require(data[0x61db] == 0 && Read<int>(data + 0x61c8) == 0 && Read<float>(data + 0x61dc) == 0 &&
                    Read<int>(data + 0x61e0) == -1 && Read<int>(image.bytes + 0x8ee5d8 + player * 4) == 0,
                "empty spell scrolling clears selection, pending input and animation");
            Require(!std::memcmp(abilities.data(), data + 0xe4, abilities.size()), "empty scroll preserves passive ranks and unlocks");
        }
    }
    // A character with an active ability still reaches the normal renderer.
    image.InitializePlayers(1, 1); initializeScroll(0, 0);
    image.bytes[PlayerRva + 0x5844] = 1;
    render(0);
    Require(carouselProbe.formats == 1 && carouselProbe.labels == 1 &&
            std::wcscmp(carouselProbe.lastLabel.data(), L"NF:_name"), "nonempty spell carousel retains native behavior");
    Require(RestorePatch(session), "restore offline carousel code");
    std::cout << "Empty spell carousel: reproduced NF:_name; both directions/players, passive ranks, UI reset and nonempty rendering passed.\n";
}
void CheckLegacy(const GameImage& image, unsigned player, unsigned hero) {
    const auto* data = image.bytes + PlayerRva + player * PlayerSize;
    const auto* table = image.bytes + TableRva + hero * TableSize;
    for (std::size_t i = 0; i < 128; ++i) {
        const auto* entry = table + i * 0x68;
        if (!std::strcmp(reinterpret_cast<const char*>(entry), "END")) break;
        const auto id = Read<std::uint64_t>(entry + 0x48);
        Require(id != 45, "legacy feat tree has no Barbarian Rage");
        const bool starter = hero == 0 ? (id == 0 || id == 1) : id == (hero == 1 ? 9u : 3u);
        const unsigned expected = id == 99 ? 3 : (starter ? 1 : 0);
        Require(data[0xe4 + i] == expected, "exact original starting ranks and armor compatibility");
    }
    Require(!HasAbility(data, 45) && !HasAbility(data, 53), "Rage and Sprint are not starting grants");
    Require(!HasAbility(data, 98) && !HasAbility(data, 96), "weapon focus skills start unlearned");
    Require(HasAbility(data, hero == 0 ? 1 : (hero == 1 ? 9 : 3)), "original starter ability unlocked");
    if (hero == 0) Require(HasAbility(data, 0), "Targeting ID zero unlocked without terminating a starter list");
    if (hero == 1) {
        Require(Read<std::uint16_t>(data + 0x5840) == 0, "Burning Hands native active-spell type installed");
        Require(Read<std::uint64_t>(data + 0x5868) == 9, "Burning Hands native descriptor installed");
    }
}
std::size_t FindFeatRow(const std::uint8_t* table, unsigned id) {
    for (std::size_t row = 0; row < 128; ++row) {
        const auto* entry = table + row * 0x68;
        if (!std::strcmp(reinterpret_cast<const char*>(entry), "END")) break;
        if (Read<std::uint64_t>(entry + 0x48) == id) return row;
    }
    Require(false, "requested feat exists in this hero's tree");
    return 0;
}
void TestSharedDa2Skills(GameImage& image) {
    constexpr std::size_t oldArmorRows[] = {19, 16, 17};
    const auto rankOf = reinterpret_cast<int(*)(int, unsigned)>(image.bytes + 0x1bc390);
    const auto upgradeCost = reinterpret_cast<int(*)(int, int)>(image.bytes + 0x1df260);
    const auto unlock = reinterpret_cast<void(*)(std::uint64_t, unsigned)>(image.bytes + 0x1d92c0);
    for (unsigned hero = 0; hero < 3; ++hero) {
        image.InitializePlayers(hero, 8); // Allessia has all four shared feats.
        CheckLegacy(image, 0, hero);
        const auto* table = image.bytes + TableRva + hero * TableSize;
        const auto* vanilla = image.bytes + TableRva + 8 * TableSize;
        Require(FindFeatRow(table, 99) == oldArmorRows[hero], "existing Armor Proficiency saved-row index retained");
        for (const unsigned id : {99u, 98u, 96u, 53u}) {
            const auto row = FindFeatRow(table, id), nativeRow = FindFeatRow(vanilla, id);
            const auto* entry = table + row * 0x68;
            const auto* original = vanilla + nativeRow * 0x68;
            Require(!std::strcmp(reinterpret_cast<const char*>(entry), reinterpret_cast<const char*>(original)) &&
                !std::strcmp(reinterpret_cast<const char*>(entry + 0x20), reinterpret_cast<const char*>(original + 0x20)) &&
                entry[0x40] == original[0x40] && entry[0x41] == original[0x41] && entry[0x42] == original[0x42],
                "shared feat names, availability, rank limits and base costs match vanilla DA2");
            auto* rank = image.bytes + PlayerRva + 0xe4 + row;
            auto* nativeRank = image.bytes + PlayerRva + PlayerSize + 0xe4 + nativeRow;
            const auto savedRank = *rank, savedNativeRank = *nativeRank;
            for (unsigned level = 0; level < entry[0x41]; ++level) {
                *rank = *nativeRank = static_cast<std::uint8_t>(level);
                Require(rankOf(0, id) == static_cast<int>(level) &&
                    upgradeCost(0, static_cast<int>(row)) == upgradeCost(1, static_cast<int>(nativeRow)),
                    "legacy shared feat ranks and every upgrade cost match native DA2 behavior");
            }
            *rank = savedRank; *nativeRank = savedNativeRank;
            if (id != 99) {
                Require(*rank == 0, "new shared skill is learnable without a starting rank");
                *rank = 1; unlock(id, 0);
                // Weapon focus is read directly from passive ranks; it does
                // not install an active descriptor or require an unlock bit.
                Require(rankOf(0, id) == 1, "new shared skill retains its rank through native ability setup");
            }
            if (id == 53) {
                bool sprintFound = false;
                for (unsigned slot = 0; slot < 24; ++slot)
                    if (Read<std::uint16_t>(image.bytes + PlayerRva + 0x5840 + slot * 0x58) != 0xffff &&
                        Read<std::uint64_t>(image.bytes + PlayerRva + 0x5868 + slot * 0x58) == 53) sprintFound = true;
                Require(HasAbility(image.bytes + PlayerRva, 53) && sprintFound,
                    "learning Sprint creates its native active descriptor alongside existing spells");
            }
        }
    }
    std::cout << "Shared DA2 skills: vanilla definitions and upgrade costs, all three heroes, unlearned starters, native unlocks and saved-row compatibility passed.\n";
}
}
void TestHeroSetup(const wchar_t* path) {
    using namespace LegacyHeroes;
    GameImage image(path);
    Require(ExpectedCodePresent(image.bytes, ImageSize), "offline image matches selector and ability hook preconditions");
    // Supply a small valid localization cache instead of stale heap pointers
    // contained in the captured process image.
    std::memset(image.bytes + 0x6903e0, 0, 4096 * sizeof(void*));
    const auto nativeText = TextRecord("NativeTestKey", L"Native translation retained");
    image.CacheText("NativeTestKey", nativeText);
    Require(!std::wcscmp(image.Text("NativeTestKey"), L"Native translation retained"), "native localization cache baseline");
    const std::wstring missingText = image.Text("NativeMissingKey");
    image.InitializeTables();
    for (unsigned hero = 0; hero < 3; ++hero)
        Require(!std::strcmp(reinterpret_cast<const char*>(image.bytes + TableRva + hero * TableSize), "END"),
            "unmodified game leaves legacy feat tables empty");
    const auto* vanilla = image.bytes + TableRva + 3 * TableSize;
    const std::vector<std::uint8_t> originalVanilla(vanilla, vanilla + 7 * TableSize);
    std::array<std::array<InventorySnapshot, 2>, 7> originalInventories{};
    for (unsigned hero = 3; hero < 10; ++hero) {
        image.InitializePlayers(hero, hero);
        for (unsigned player = 0; player < 2; ++player)
            originalInventories[hero - 3][player] = CaptureInventory(image, player);
    }
    image.InitializePlayers(4, 4);
    std::array<std::uint8_t, 128> originalDornRanks{};
    std::memcpy(originalDornRanks.data(), image.bytes + PlayerRva + 0xe4, originalDornRanks.size());
    PatchSession session; session.module = image.bytes; session.moduleSize = ImageSize;
    std::string error;
    Require(PreparePatch(session, error), error.c_str());
    Require(CommitPatch(session), "commit selector and ability hooks to offline image");
    for (const auto& entry : Data::LegacyTranslations)
        Require(!std::wcscmp(image.Text(entry.key), entry.value), "original DA1 ability text returned by native lookup hook");
    Require(!std::wcscmp(image.Text("NativeTestKey"), L"Native translation retained") &&
            image.Text("NativeMissingKey") == missingText, "cached and missing vanilla text behavior unchanged");
    const auto localizedBall = TextRecord("balllightning_name", L"Existing localized spell name");
    image.CacheText("balllightning_name", localizedBall);
    Require(!std::wcscmp(image.Text("balllightning_name"), L"Existing localized spell name"),
        "existing native localization takes precedence over imported English fallback");
    // Match startup when the native initializer has already completed.
    InitializeLegacyFeatTables(image.bytes);
    image.InitializePlayers(0, 1); CheckLegacy(image, 0, 0); CheckLegacy(image, 1, 1);
    image.InitializeTables();
    Require(!std::memcmp(vanilla, originalVanilla.data(), originalVanilla.size()), "all seven vanilla feat trees unchanged");
    for (unsigned first = 0; first <= 4; ++first) {
        if (first == 3) continue;
        for (unsigned second = 0; second <= 4; ++second) {
            if (second == 3) continue;
            image.InitializePlayers(first, second);
            const unsigned heroes[] = {first, second};
            for (unsigned player = 0; player < 2; ++player) {
                if (heroes[player] < 3) {
                    CheckLegacy(image, player, heroes[player]);
                    CheckLegacyEquipment(image, player);
                }
                else Require(!std::memcmp(originalDornRanks.data(), image.bytes + PlayerRva + player * PlayerSize + 0xe4,
                    originalDornRanks.size()), "Dorn starter ranks unchanged for either player");
            }
        }
    }
    for (unsigned hero = 3; hero < 10; ++hero) {
        image.InitializePlayers(hero, hero);
        for (unsigned player = 0; player < 2; ++player)
            CheckInventoryUnchanged(image, player, originalInventories[hero - 3][player]);
    }
    // Verify every restored active feat can create its retained native spell
    // descriptor. This checks unlocking, not casting or asset rendering.
    const unsigned active[] = {2,31,29,9,8,10,11,13,33,38,14,15,35,34,4,5,6,37,36,39,53};
    auto* player = image.bytes + PlayerRva;
    for (const auto id : active) {
        std::memset(player + 0x178, 0, 16);
        for (unsigned slot = 0; slot < 24; ++slot) Store<std::uint16_t>(player + 0x5840 + slot * 0x58, 0xffff);
        reinterpret_cast<void(*)(std::uint64_t, unsigned)>(image.bytes + 0x1d92c0)(id, 0);
        Require(HasAbility(player, id) && Read<std::uint64_t>(player + 0x5868) == id,
            "restored active ability creates its native descriptor");
    }
    for (const unsigned hero : {1u, 2u}) {
        image.InitializePlayers(hero, 4);
        const auto wanted = hero == 1 ? 34u : 26u;
        const auto* table = image.bytes + TableRva + hero * TableSize;
        std::size_t row = 0;
        while (row < 128 && Read<std::uint64_t>(table + row * 0x68 + 0x48) != wanted) ++row;
        Require(row < 128, "restored spell or passive exists in the right hero tree");
        constexpr int ballCosts[] = {16,17,19,21,25}, swordCosts[] = {2,4,6,8,10};
        for (int rank = 0; rank < 5; ++rank) {
            player[0xe4 + row] = static_cast<std::uint8_t>(rank);
            const auto level = reinterpret_cast<int(*)(int, unsigned)>(image.bytes + 0x1bc390)(0, wanted);
            const auto cost = reinterpret_cast<int(*)(int, int)>(image.bytes + 0x1df260)(0, static_cast<int>(row));
            Require(level == rank && cost == (hero == 1 ? ballCosts[rank] : swordCosts[rank]),
                "native rank lookup and all upgrade costs match restored DA1 ability");
        }
    }
    TestSharedDa2Skills(image);
    Require(RestorePatch(session), "restore offline game code");
    image.InitializeTables();
    Require(!std::strcmp(reinterpret_cast<const char*>(image.bytes + TableRva), "END"), "restored initializer removes injected trees");
    std::cout << "Native hero setup: starters, clothing/dagger parsing and equipment slots, 16 co-op combinations, all seven vanilla inventories, 21 active descriptors, imported text, upgrades and rollback passed.\n";
    TestEmptySpellCarousel(path);
}
