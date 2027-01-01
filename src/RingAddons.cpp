#include "RingAddons.h"

#include <SKSE/SKSE.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    constexpr std::string_view kModelFolder = "SkyrimOutfitSystemRemake\\Rings\\";
    constexpr std::uint32_t kMaxModelSize = 64 * 1024 * 1024;

    using Key = std::tuple<const RE::TESObjectARMO*, const RE::TESObjectARMA*, std::optional<RingModel::Finger>, std::uint32_t>;

    // The game only finds the models that were there when it started, so each new one borrows the name of a file that
    // comes with this mod (see CMakeLists.txt) and is opened in its place.
    constexpr std::size_t kPlaceholders = 200;

    struct Placeholder
    {
        std::array<std::string, 2> files;  // for the lightest and the heaviest body
        bool logged{ false };
    };

    std::mutex g_placeholderLock;
    std::vector<Placeholder> g_placeholders;

    std::mutex g_lock;
    std::map<std::tuple<std::string, std::optional<RingModel::Finger>, std::uint32_t>, std::string> g_models;
    std::map<Key, RingAddons::Ring> g_rings;

    std::filesystem::path MeshesFolder()
    {
        wchar_t path[MAX_PATH]{};
        ::GetModuleFileNameW(nullptr, path, MAX_PATH);
        return std::filesystem::path(path).parent_path() / "Data" / "meshes";
    }

    std::string LowerPath(std::string_view text)
    {
        std::string path(text);
        std::ranges::transform(path, path.begin(), [](char character) {
            if (character == '/') return '\\';
            return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
        });
        if (path.starts_with("meshes\\")) path.erase(0, 7);
        return path;
    }

    // From an archive or a loose file, whichever the game would use.
    std::optional<std::vector<std::uint8_t>> ReadModel(const std::string& model)
    {
        RE::BSResourceNiBinaryStream stream("meshes\\" + model);
        if (!stream.good()) return std::nullopt;
        // Byte by byte up to the end (the stream has a buffer): the size it reports can be that of the compressed data.
        std::vector<std::uint8_t> data;
        std::uint8_t byte = 0;
        while (data.size() < kMaxModelSize && stream.get(byte)) data.push_back(byte);
        if (data.empty()) return std::nullopt;
        return data;
    }

    bool WriteModel(const std::string& model, const std::vector<std::uint8_t>& data)
    {
        const auto file = MeshesFolder() / model;
        if (std::ifstream existing(file, std::ios::binary); existing) {
            const std::vector<std::uint8_t> current((std::istreambuf_iterator<char>(existing)), {});
            if (current == data) return true;
        }
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        std::ofstream stream(file, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        stream.close();
        if (!stream) SKSE::log::error("Could not write the ring model {}", model);
        return static_cast<bool>(stream);
    }

    bool PrepareModel(const std::string& source, const std::string& target, std::optional<RingModel::Finger> finger, std::uint32_t slotIndex)
    {
        auto data = ReadModel(source);
        if (!data) {
            SKSE::log::warn("Could not read the model {}", source);
            return false;
        }
        const auto result = RingModel::Adapt(*data, finger, static_cast<std::uint16_t>(30 + slotIndex));
        if (result == RingModel::Result::kUnsupported) {
            SKSE::log::warn("The model {} cannot be adapted", source);
            return false;
        }
        if (!WriteModel(target, *data)) return false;
        if (!finger) {
            SKSE::log::info("Amulet model {} prepared for slot {}", source, 30 + slotIndex);
            return true;
        }
        SKSE::log::info("Ring model {} prepared for {}{}", source, RingModel::FingerKey(*finger),
            result == RingModel::Result::kKept ? "; it is not made for a single finger, so it stays where it was" : "");
        return true;
    }

    // The path to give the game for the model of that finger, whose file is written when needed.
    std::optional<std::string> ModelFor(const char* original, std::optional<RingModel::Finger> finger, std::uint32_t slotIndex)
    {
        const auto source = LowerPath(original);
        const std::tuple key{ source, finger, slotIndex };
        if (const auto known = g_models.find(key); known != g_models.end()) return known->second;
        std::uint64_t hash = 14695981039346656037ULL;  // FNV-1a
        for (const auto character : source) hash = (hash ^ static_cast<std::uint8_t>(character)) * 1099511628211ULL;
        const auto stem = std::format("{:016x}_{}_{}", hash, finger ? RingModel::FingerKey(*finger) : "neck", 30 + slotIndex);
        const auto prepare = [&](const std::string& model, const std::string& file) {
            return PrepareModel(model, std::string(kModelFolder) + file, finger, slotIndex);
        };

        // Models that follow the body weight come in pairs, _0 and _1, and the game finds one from the other's name.
        Placeholder placeholder;
        const bool light = source.ends_with("_0.nif");
        if (light || source.ends_with("_1.nif")) {
            const std::size_t own = light ? 0 : 1;
            placeholder.files[own] = stem + (light ? "_0.nif" : "_1.nif");
            if (!prepare(source, placeholder.files[own])) return std::nullopt;
            const auto other = source.substr(0, source.size() - 6) + (light ? "_1.nif" : "_0.nif");
            const auto otherFile = stem + (light ? "_1.nif" : "_0.nif");
            placeholder.files[1 - own] = ReadModel(other) && prepare(other, otherFile) ? otherFile : placeholder.files[own];
        } else {
            placeholder.files.fill(stem + ".nif");
            if (!prepare(source, placeholder.files[0])) return std::nullopt;
        }

        std::scoped_lock lock(g_placeholderLock);
        if (g_placeholders.size() >= kPlaceholders) {
            SKSE::log::warn("Too many ring models in one session; restart the game to show more");
            return std::nullopt;
        }
        auto path = std::format("{}ring{:03}_{}.nif", kModelFolder, g_placeholders.size(), light ? 0 : 1);
        g_placeholders.push_back(std::move(placeholder));
        g_models.emplace(key, path);
        return path;
    }

    // The file to open instead of a placeholder, in the same folder; empty for any other file.
    std::string Redirect(const char* folder, const char* name)
    {
        // Every loose file the game opens comes through here, so the cheap checks go first.
        if (!folder || !name || std::strlen(name) != std::strlen("ring000_0.nif")) return {};
        const auto lower = LowerPath(name);
        if (!lower.starts_with("ring") || (lower.substr(7) != "_0.nif" && lower.substr(7) != "_1.nif")) return {};
        std::size_t index = 0;
        for (const auto digit : lower.substr(4, 3)) {
            if (digit < '0' || digit > '9') return {};
            index = index * 10 + static_cast<std::size_t>(digit - '0');
        }
        if (!LowerPath(folder).ends_with("\\skyrimoutfitsystemremake\\rings\\")) return {};

        std::scoped_lock lock(g_placeholderLock);
        if (index >= g_placeholders.size()) return {};
        auto& placeholder = g_placeholders[index];
        const auto& file = placeholder.files[lower[8] == '1' ? 1 : 0];
        if (!std::exchange(placeholder.logged, true)) SKSE::log::info("The game opens {} as {}", file, name);
        return file;
    }

    std::mutex g_streamLock;

    // The index of files that the game makes when it starts holds a stream for each loose file, which is opened or
    // copied when the file is needed. It opens the folder and the name that it holds, and reads the size then.
    void RedirectStream(const RE::BSResource::Stream* stream)
    {
        // Where the names are, from the part of the object that the functions receive: since 1.6 they are before it.
        const std::ptrdiff_t folderOffset = REL::Module::IsAE() ? -0x20 : 0x18;
        const auto address = reinterpret_cast<std::uintptr_t>(stream);
        const auto& folder = *reinterpret_cast<const RE::BSFixedString*>(address + folderOffset);
        auto& name = *reinterpret_cast<RE::BSFixedString*>(address + folderOffset + sizeof(RE::BSFixedString));
        std::scoped_lock lock(g_streamLock);
        if (const auto target = Redirect(folder.c_str(), name.c_str()); !target.empty()) name = target;
    }

    // One of the functions of the streams of loose files that use their names.
    template <std::size_t Index, class Result, class... Args>
    struct LooseStreamHook
    {
        static Result Call(RE::BSResource::Stream* stream, Args... args)
        {
            RedirectStream(stream);
            return original(stream, args...);
        }

        static void Install()
        {
            const auto& tables = RE::VTABLE_BSResource____LooseFileStream;
            REL::Relocation<std::uintptr_t> vtable{ REL::Module::IsAE() ? tables[1] : tables[0] };
            original = vtable.write_vfunc(Index, Call);
        }

        static inline REL::Relocation<decltype(Call)> original;
    };

    // In first person the game only draws the slots that the race lists for it, and the spare slots that the rings use
    // are not there. It asks for each slot with an item, first to attach the model and then to make its parts visible;
    // say yes for those with a ring.
    bool IsRingInFirstPerson(std::uint32_t slot)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || slot >= 32) return false;
        const auto& biped = player->GetBiped1(true);
        const auto* model = biped ? biped->objects[slot].part : nullptr;
        const auto* path = model ? model->model.c_str() : nullptr;
        return path && ::_strnicmp(path, kModelFolder.data(), kModelFolder.size()) == 0;
    }

    template <int Id>  // only to keep the original of each call
    struct FirstPersonSlotHook
    {
        static bool Call(const RE::BGSBipedObjectForm* raceSlots, std::uint32_t slot)
        {
            return original(raceSlots, slot) || IsRingInFirstPerson(slot);
        }

        static inline REL::Relocation<decltype(Call)> original;
    };

    // The only call in the function that asks whether a list of slots has one; 0 if there is not exactly one.
    std::uintptr_t FindSlotTest(std::uintptr_t function, std::size_t length)
    {
        const auto testSlot = RELOCATION_ID(14026, 14119).address();
        std::uintptr_t found = 0;
        for (auto at = function; at < function + length; ++at) {
            if (*reinterpret_cast<const std::uint8_t*>(at) != 0xE8) continue;
            std::int32_t displacement = 0;
            std::memcpy(&displacement, reinterpret_cast<const void*>(at + 1), sizeof(displacement));
            if (at + 5 + displacement != testSlot) continue;
            if (found) return 0;
            found = at;
        }
        return found;
    }

    void InstallFirstPersonHooks()
    {
        // The lengths are a little less than those of the shortest version of each function.
        const auto attach = FindSlotTest(RELOCATION_ID(15501, 15678).address(), 0xF00);
        const auto show = FindSlotTest(RELOCATION_ID(15538, 15715).address(), 0x2B0);
        if (!attach || !show) {
            SKSE::log::warn("The first person slot checks were not found; rings on chosen fingers will not show in first person");
            return;
        }
        auto& trampoline = SKSE::GetTrampoline();
        FirstPersonSlotHook<0>::original = trampoline.write_call<5>(attach, FirstPersonSlotHook<0>::Call);
        FirstPersonSlotHook<1>::original = trampoline.write_call<5>(show, FirstPersonSlotHook<1>::Call);
        SKSE::log::info("Installed first person ring hooks");
    }

    // A plain copy that the game's form list does not know: it must not end up in a save. What the original owns is
    // shared, which is safe because neither is ever destroyed, except for the members that are made again after this.
    template <class Form>
    Form* CopyForm(const Form& source, std::uint32_t slotIndex)
    {
        auto* memory = ::operator new(sizeof(Form), std::align_val_t{ 16 });
        std::memcpy(memory, static_cast<const void*>(&source), sizeof(Form));
        auto* copy = static_cast<Form*>(memory);
        copy->bipedModelData.bipedObjectSlots = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(1u << slotIndex);
        return copy;
    }

    RE::TESObjectARMA* CopyAddon(const RE::TESObjectARMA& source, std::optional<RingModel::Finger> finger, std::uint32_t slotIndex)
    {
        const auto models = [](auto& addon) {
            return std::array{ &addon.bipedModels[0], &addon.bipedModels[1], &addon.bipedModel1stPersons[0], &addon.bipedModel1stPersons[1] };
        };
        std::array<std::string, 4> paths;
        const auto originals = models(source);
        bool any = false;
        for (std::size_t index = 0; index < originals.size(); ++index) {
            const auto* original = originals[index]->model.c_str();
            if (!original || !*original) continue;
            auto path = ModelFor(original, finger, slotIndex);
            if (!path) return nullptr;
            paths[index] = std::move(*path);
            any = true;
        }
        if (!any) return nullptr;

        auto* addon = CopyForm(source, slotIndex);
        ::new (static_cast<void*>(&addon->additionalRaces)) RE::BSTArray<RE::TESRace*>();
        for (auto* race : source.additionalRaces) addon->additionalRaces.push_back(race);
        const auto copies = models(*addon);
        for (std::size_t index = 0; index < copies.size(); ++index) {
            ::new (static_cast<void*>(&copies[index]->model)) RE::BSFixedString(paths[index].c_str());
        }
        return addon;
    }

    RE::TESObjectARMO* CopyArmor(const RE::TESObjectARMO& source, RE::TESObjectARMA* addon, std::uint32_t slotIndex)
    {
        auto* armor = CopyForm(source, slotIndex);
        ::new (static_cast<void*>(&armor->armorAddons)) RE::BSTArray<RE::TESObjectARMA*>();
        armor->armorAddons.push_back(addon);
        // Other mods add keywords while the game runs, which frees the original list.
        armor->keywords = source.numKeywords ? new RE::BGSKeyword*[source.numKeywords] : nullptr;
        std::copy_n(source.keywords, source.numKeywords, armor->keywords);
        return armor;
    }
}

void RingAddons::InstallHooks()
{
    using namespace RE;
    LooseStreamHook<0x1, BSResource::ErrorCode>::Install();                                                // DoOpen
    LooseStreamHook<0x5, void, BSTSmartPointer<BSResource::Stream>&>::Install();                           // DoClone
    LooseStreamHook<0xB, BSResource::ErrorCode, BSTSmartPointer<BSResource::AsyncStream>&>::Install();  // DoCreateAsync
    SKSE::log::info("Installed ring model hooks");
    InstallFirstPersonHooks();
}

RingAddons::Ring RingAddons::Get(const RE::TESObjectARMO& armor, const RE::TESObjectARMA& addon, std::optional<RingModel::Finger> finger, std::uint32_t slotIndex)
{
    std::scoped_lock lock(g_lock);
    const auto [entry, added] = g_rings.try_emplace(Key{ &armor, &addon, finger, slotIndex });
    if (added) {
        if (auto* copy = CopyAddon(addon, finger, slotIndex)) entry->second = { CopyArmor(armor, copy, slotIndex), copy };
    }
    return entry->second;
}
