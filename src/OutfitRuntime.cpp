#include "OutfitRuntime.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <nlohmann/json.hpp>
#include <xbyak/xbyak.h>

#include "ActorVirtuals.h"
#include "RingAddons.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace RE { class ActorWeightModel; }

namespace
{
    constexpr auto kAmuletSlotMask = static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kAmulet);
    constexpr auto kRingSlotMask = static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kRing);

    struct OutfitPiece
    {
        RE::TESObjectARMO* armor{ nullptr };
        std::optional<RingModel::Finger> finger;  // only for rings; without one the ring uses its usual slot and place

        // The places the piece takes: the body slots, and above them one for each finger.
        std::uint64_t Places() const
        {
            std::uint64_t places = armor->GetSlotMask().underlying();
            if (finger) places = (places & ~std::uint64_t{ kRingSlotMask }) | (std::uint64_t{ 1 } << (32 + static_cast<std::uint32_t>(*finger)));
            return places;
        }
    };

    using Outfit = std::vector<OutfitPiece>;

    // Of several rings on the same finger only the first one is worn.
    void AddPiece(Outfit& outfit, RE::FormID armorId, std::optional<RingModel::Finger> finger)
    {
        auto* armor = RE::TESForm::LookupByID<RE::TESObjectARMO>(armorId);
        if (!armor) return;
        if (!armor->HasPartOf(RE::BGSBipedObjectForm::BipedObjectSlot::kRing)) finger.reset();
        if (finger && std::ranges::contains(outfit, finger, &OutfitPiece::finger)) return;
        outfit.push_back({ armor, finger });
    }

    struct ActorAssignment
    {
        bool enabled{ true };
        std::unordered_map<std::string, Outfit> contexts;
    };

    std::shared_mutex g_assignmentLock;
    bool g_enabled = true;
    std::unordered_map<RE::FormID, ActorAssignment> g_assignments;
    std::unordered_set<RE::FormID> g_refreshIds;
    std::unordered_map<RE::FormID, Outfit> g_previewOutfits;
    SKSE::Trampoline* g_branchTrampoline = nullptr;
    std::unique_ptr<SKSE::Trampoline> g_localTrampoline;

    void ApplyArmorAddon(const RE::TESObjectARMO* armor, RE::TESRace* race, RE::ActorWeightModel* model, bool female)
    {
        using Function = bool (*)(const RE::TESObjectARMO*, RE::TESRace*, RE::ActorWeightModel*, bool);
        static REL::Relocation<Function> function{ RELOCATION_ID(17392, 17792) };
        function(armor, race, model, female);
    }

    void RefreshActorInternal(RE::Actor* actor)
    {
        if (!actor) return;
        auto* process = actor->GetActorRuntimeData().currentProcess;
        if (!process) return;
        using SetFlag = void (*)(RE::AIProcess*, std::uint8_t);
        using Update = void (*)(RE::AIProcess*, RE::Actor*);
        static REL::Relocation<SetFlag> setFlag{ RELOCATION_ID(38867, 39907) };
        static REL::Relocation<Update> update{ RELOCATION_ID(38404, 39395) };
        setFlag(process, 1);
        update(process, actor);
    }

    bool LocationHasKeyword(RE::BGSLocation* location, std::string_view editorId)
    {
        for (auto* current = location; current; current = current->parentLoc) {
            if (current->HasKeywordString(editorId)) return true;
        }
        return false;
    }

    // Beast forms (werewolf, vampire lord) replace the race and have no armor models to show an outfit with.
    bool CanWearOutfit(RE::Actor& actor)
    {
        const auto* race = actor.GetRace();
        return race && race->data.flags.any(RE::RACE_DATA::Flag::kPlayable, RE::RACE_DATA::Flag::kFaceGenHead);
    }

    std::vector<RE::TESObjectARMO*> WornArmor(RE::Actor& actor)
    {
        std::vector<RE::TESObjectARMO*> worn;
        // Runs while the actor is being drawn, so an inventory that does not exist yet must not be created here.
        const auto* changes = actor.GetInventoryChanges(true);
        if (!changes || !changes->entryList) return worn;
        for (auto* entry : *changes->entryList) {
            auto* armor = entry && entry->object ? entry->object->As<RE::TESObjectARMO>() : nullptr;
            if (armor && entry->IsWorn()) worn.push_back(armor);
        }
        return worn;
    }

    using Contexts = decltype(ActorAssignment::contexts);

    const Outfit* FindOutfit(const Contexts& contexts, std::string_view context)
    {
        const auto match = contexts.find(std::string(context));
        return match != contexts.end() && !match->second.empty() ? &match->second : nullptr;
    }

    enum class Weather { kOther, kSnow, kRain };

    // Indoors there is no weather, whatever the sky outside is doing.
    Weather CurrentWeather(const RE::Actor& actor)
    {
        const auto* cell = actor.GetParentCell();
        const auto* sky = RE::Sky::GetSingleton();
        if (!sky || !cell || cell->IsInteriorCell()) return Weather::kOther;
        // Between two weathers of the same kind the precipitation can stop for a moment; that is not a change.
        const auto both = [sky](RE::TESWeather::WeatherDataFlag flag) {
            return sky->currentWeather && sky->lastWeather && sky->currentWeather->data.flags.any(flag) && sky->lastWeather->data.flags.any(flag);
        };
        if (sky->IsSnowing() || both(RE::TESWeather::WeatherDataFlag::kSnow)) return Weather::kSnow;
        if (sky->IsRaining() || both(RE::TESWeather::WeatherDataFlag::kRainy)) return Weather::kRain;
        return Weather::kOther;
    }

    // The keys of one place's outfits. Without one for the current weather, the place's usual outfit is worn.
    struct PlaceContexts
    {
        std::string_view usual;
        std::string_view snow;
        std::string_view rain;

        std::string_view Find(const Contexts& contexts, Weather weather) const
        {
            if (weather == Weather::kSnow && FindOutfit(contexts, snow)) return snow;
            if (weather == Weather::kRain && FindOutfit(contexts, rain)) return rain;
            return FindOutfit(contexts, usual) ? usual : std::string_view{};
        }
    };

    struct KeywordPlace
    {
        const char* keyword;
        PlaceContexts contexts;
    };

    constexpr std::array kKeywordPlaces{
        KeywordPlace{ "LocTypeCity", { "cities", "citiesSnow", "citiesRain" } },
        KeywordPlace{ "LocTypeTown", { "town", "townSnow", "townRain" } },
        KeywordPlace{ "LocTypeDungeon", { "dungeons", "dungeonsSnow", "dungeonsRain" } }
    };
    constexpr PlaceContexts kWorld{ "world", "worldSnow", "worldRain" };

    // The key of the outfit for the actor's current situation; empty when none is assigned for it.
    std::string_view FindActiveContext(RE::Actor& actor, const Contexts& contexts)
    {
        if (ActorVirtuals::IsInCombat(actor) && FindOutfit(contexts, "combat")) return "combat";
        auto* location = actor.GetCurrentLocation();
        const auto weather = CurrentWeather(actor);
        for (const auto& place : kKeywordPlaces) {
            if (!LocationHasKeyword(location, place.keyword)) continue;
            if (const auto context = place.contexts.Find(contexts, weather); !context.empty()) return context;
        }
        return kWorld.Find(contexts, weather);
    }

    // The New Gentleman adds the genitals to the skin, in slot 52. It hides them by equipping an invisible item there
    // while the armor really worn covers them, and it marks every body armor with one of these keywords. All of these
    // stay null without that mod.
    struct GentlemanForms
    {
        RE::TESObjectARMO* cover{ nullptr };
        RE::BGSKeyword* covering{ nullptr };
        RE::BGSKeyword* revealingOnWomen{ nullptr };
        RE::BGSKeyword* revealingOnMen{ nullptr };
        RE::BGSKeyword* gentlewoman{ nullptr };
    } g_gentleman;

    void FindGentlemanForms()
    {
        constexpr std::string_view kFile = "TheNewGentleman.esp";
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data || !data->LookupModByName(kFile)) return;
        GentlemanForms forms;
        forms.cover = data->LookupForm<RE::TESObjectARMO>(0xAFF, kFile);
        forms.covering = data->LookupForm<RE::BGSKeyword>(0xFFD, kFile);
        forms.revealingOnWomen = data->LookupForm<RE::BGSKeyword>(0xFFB, kFile);
        forms.revealingOnMen = data->LookupForm<RE::BGSKeyword>(0xFFC, kFile);
        forms.gentlewoman = data->LookupForm<RE::BGSKeyword>(0xFF8, kFile);
        if (!forms.cover || !forms.covering || !forms.revealingOnWomen || !forms.revealingOnMen || !forms.gentlewoman) {
            SKSE::log::warn("The New Gentleman is there, but not as expected; it may show through outfits");
            return;
        }
        g_gentleman = forms;
        SKSE::log::info("The New Gentleman found; its cover is shown with the outfits that need it");
    }

    // Shows the invisible item with the outfits whose armor covers, by the same rules as The New Gentleman.
    void AddGentlemanCover(RE::Actor& actor, Outfit& outfit)
    {
        if (!g_gentleman.cover || outfit.empty()) return;
        // Under a global outfit the real armor can bring the item along, but the outfit may have replaced what covered.
        std::erase_if(outfit, [](const auto& piece) { return piece.armor == g_gentleman.cover; });

        constexpr auto kSlot = RE::BGSBipedObjectForm::BipedObjectSlot::kModPelvisSecondary;
        const auto* base = actor.GetActorBase();
        const auto* skin = actor.GetSkin();
        if (!base || !skin || !skin->HasPartOf(kSlot)) return;
        const bool female = base->IsFemale();
        if (female && !base->HasKeyword(g_gentleman.gentlewoman)) return;

        bool covered = false;
        for (const auto& piece : outfit) {
            const auto* armor = piece.armor;
            if (armor->HasPartOf(kSlot)) return;
            for (const auto* addon : armor->armorAddons) {
                if (addon && addon->HasPartOf(kSlot)) return;
            }
            covered = covered || armor->HasKeyword(g_gentleman.covering) ||
                armor->HasKeyword(female ? g_gentleman.revealingOnMen : g_gentleman.revealingOnWomen);
        }
        if (covered) outfit.push_back({ g_gentleman.cover, std::nullopt });
    }

    // An empty result leaves the actor's own armor on show.
    Outfit ResolveOutfit(RE::Actor& actor)
    {
        std::shared_lock lock(g_assignmentLock);
        if (const auto preview = g_previewOutfits.find(actor.GetFormID()); preview != g_previewOutfits.end()) return preview->second;
        if (!g_enabled) return {};
        const auto found = g_assignments.find(actor.GetFormID());
        if (found == g_assignments.end() || !found->second.enabled || !CanWearOutfit(actor)) return {};
        const auto& contexts = found->second.contexts;
        const auto* active = FindOutfit(contexts, FindActiveContext(actor, contexts));
        const auto* global = FindOutfit(contexts, "global");
        if (!global) return active ? *active : Outfit{};

        // The global outfit goes over the active one, or over the real armor when there is none, and replaces every
        // piece that shares a place with it.
        Outfit outfit;
        if (active) {
            outfit = *active;
        } else {
            for (auto* armor : WornArmor(actor)) outfit.push_back({ armor, std::nullopt });
        }
        std::erase_if(outfit, [&](const auto& piece) {
            return std::ranges::any_of(*global, [&](const auto& other) {
                return other.armor == piece.armor || (other.Places() & piece.Places()) != 0;
            });
        });
        outfit.insert(outfit.end(), global->begin(), global->end());
        return outfit;
    }

    // The outfit as it is drawn.
    Outfit ResolveVisualArmor(RE::Actor& actor)
    {
        auto outfit = ResolveOutfit(actor);
        AddGentlemanCover(actor, outfit);
        return outfit;
    }

    bool ShouldOverrideSkinning(RE::TESObjectREFR* reference)
    {
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        return actor && !ResolveOutfit(*actor).empty();
    }

    bool IsManaged(RE::Actor* actor)
    {
        if (!actor) return false;
        std::shared_lock lock(g_assignmentLock);
        return g_assignments.contains(actor->GetFormID());
    }

    bool ShouldSuppressVanillaArmor(RE::TESObjectARMO*, RE::TESObjectREFR* reference)
    {
        return ShouldOverrideSkinning(reference);
    }

    std::uint32_t OverrideWornMask(RE::InventoryChanges*, RE::TESObjectREFR* reference)
    {
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        std::uint32_t mask = 0;
        if (!actor) return mask;
        for (const auto& piece : ResolveVisualArmor(*actor)) mask |= piece.armor->GetSlotMask().underlying();
        return mask;
    }

    // Body slots that rings and extra amulets can be drawn in, as their position in the slot mask: the ones least used by armor first,
    // and none of those that hide hair, heads or skin.
    constexpr std::array<std::uint32_t, 14> kSpareSlots{ 28, 29, 27, 25, 23, 24, 26, 18, 19, 17, 15, 14, 16, 30 };

    // The slots that the pieces without a finger are drawn in.
    std::uint32_t TakenSlots(const Outfit& outfit)
    {
        std::uint32_t taken = 0;
        for (const auto& piece : outfit) {
            if (piece.finger) continue;
            taken |= piece.armor->GetSlotMask().underlying();
            for (const auto* addon : piece.armor->armorAddons) {
                if (addon) taken |= addon->GetSlotMask().underlying();
            }
        }
        return taken;
    }

    struct PlacedCopy
    {
        RingAddons::Ring copy;
        std::uint32_t slotIndex;
        bool firstPerson;
    };

    // How a piece is drawn: as it is, or as copies in spare slots. Neither when there is no place for it.
    struct PieceDrawing
    {
        const OutfitPiece* piece;
        bool asIs;
        std::vector<PlacedCopy> copies;
    };

    // Takes the first spare slot that is free. Empty when there is none or the model cannot be adapted.
    std::vector<PlacedCopy> PlaceCopies(const OutfitPiece& piece, const RE::TESRace& race, std::uint32_t& taken)
    {
        std::vector<PlacedCopy> copies;
        for (auto* addon : piece.armor->armorAddons) {
            if (!addon || !addon->IsValidRace(const_cast<RE::TESRace*>(&race))) continue;
            const auto slot = std::ranges::find_if(kSpareSlots, [&](auto index) { return (taken & (1u << index)) == 0; });
            if (slot == kSpareSlots.end()) break;
            const auto copy = RingAddons::Get(*piece.armor, *addon, piece.finger, *slot);
            if (!copy.addon) continue;
            taken |= 1u << *slot;
            copies.push_back({ copy, *slot, piece.finger && addon->HasPartOf(RE::BGSBipedObjectForm::BipedObjectSlot::kRing) });
        }
        return copies;
    }

    // Rings with a finger go to spare slots, and so do all the amulets but the first one, which keeps the usual slot
    // unless other armor has it.
    std::vector<PieceDrawing> PlanDrawing(const Outfit& outfit, const RE::TESRace& race)
    {
        const auto isAmulet = [](const OutfitPiece& piece) { return piece.armor->GetSlotMask().underlying() == kAmuletSlotMask; };
        bool amuletSlotFree = std::ranges::none_of(outfit, [&](const auto& piece) {
            return !isAmulet(piece) && (piece.armor->GetSlotMask().underlying() & kAmuletSlotMask) != 0;
        });
        auto taken = TakenSlots(outfit);
        std::vector<PieceDrawing> drawings;
        drawings.reserve(outfit.size());
        for (const auto& piece : outfit) {
            const bool amulet = isAmulet(piece);
            PieceDrawing drawing{ &piece, !piece.finger && (!amulet || amuletSlotFree), {} };
            if (amulet) amuletSlotFree = false;
            if (!drawing.asIs) {
                drawing.copies = PlaceCopies(piece, race, taken);
                // A ring can still go in its usual slot; an amulet there would take off the first one.
                drawing.asIs = drawing.copies.empty() && piece.finger;
            }
            drawings.push_back(std::move(drawing));
        }
        return drawings;
    }

    void ApplyCopy(const PlacedCopy& placed, RE::TESRace& race, RE::ActorWeightModel* model, bool female)
    {
        // In first person the game only draws the slots that the race lists for it, and the spare ones are not there.
        auto& firstPersonSlots = race.bipedModelData.bipedObjectSlots;
        const auto listed = firstPersonSlots;
        if (placed.firstPerson) firstPersonSlots.set(static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(1u << placed.slotIndex));
        placed.copy.addon->InitWornArmorAddon(placed.copy.armor, reinterpret_cast<RE::BSTSmartPointer<RE::BipedAnim>*>(model), female ? RE::SEX::kFemale : RE::SEX::kMale);
        firstPersonSlots = listed;
    }

    void ApplyVisualArmor(RE::Actor* actor, RE::ActorWeightModel* model)
    {
        if (!actor || !model) return;
        auto* base = actor->GetActorBase();
        if (!base || !base->race) return;
        const auto outfit = ResolveVisualArmor(*actor);
        const auto drawings = PlanDrawing(outfit, *base->race);
        for (const auto& drawing : drawings) {
            if (drawing.asIs && !drawing.piece->finger) ApplyArmorAddon(drawing.piece->armor, base->race, model, base->IsFemale());
        }
        for (const auto& drawing : drawings) {
            if (drawing.asIs && drawing.piece->finger) ApplyArmorAddon(drawing.piece->armor, base->race, model, base->IsFemale());
            for (const auto& copy : drawing.copies) ApplyCopy(copy, *base->race, model, base->IsFemale());
        }
    }

    // When an item is equipped the game looks for conflicts in the drawn armor, which is the outfit here. These two
    // make it look at the armor that is really worn; otherwise pieces of the same slot could be stacked.
    bool ShouldFixEquipConflict(RE::TESForm* item, RE::Actor* actor)
    {
        return item && item->Is(RE::FormType::Armor) && ShouldOverrideSkinning(actor);
    }

    void UnequipConflictingArmor(std::uint32_t slotIndex, RE::Actor* actor)
    {
        auto* equipManager = RE::ActorEquipManager::GetSingleton();
        if (!actor || !equipManager || slotIndex >= 32) return;
        const auto slot = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(1u << slotIndex);
        for (auto* armor : WornArmor(*actor)) {
            if (armor->HasPartOf(slot)) equipManager->UnequipObject(actor, armor, nullptr, 1, nullptr, false, false, true, false, nullptr);
        }
    }

    // The game's own visitor for "which armor skill does this hit train"; it also reads the drawn armor.
    struct WornArmorTypeVisitor
    {
        RE::TESObjectARMO** shield;
        RE::TESObjectARMO** torso;
        std::uint32_t light;
        std::uint32_t heavy;
    };
    static_assert(sizeof(WornArmorTypeVisitor) == 0x18);

    bool CountWornArmorTypes(RE::BipedAnim* biped, WornArmorTypeVisitor* visitor)
    {
        const auto reference = biped ? biped->actorRef.get() : nullptr;
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        if (!actor || !visitor || !ShouldOverrideSkinning(actor)) return false;
        for (const auto* armor : WornArmor(*actor)) {
            if (armor->IsShield()) continue;
            const auto mask = armor->GetSlotMask().underlying();
            const bool coversBody = (mask & static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kBody)) != 0;
            const auto weight = static_cast<std::uint32_t>(std::popcount(mask)) + (coversBody ? 1u : 0u);
            if (armor->IsLightArmor()) visitor->light += weight;
            else if (armor->IsHeavyArmor()) visitor->heavy += weight;
        }
        return true;
    }

    // A wrong address would corrupt game code, so check that a call is there before replacing it.
    bool IsCallSite(std::uintptr_t hook, std::uintptr_t expected, std::string_view name)
    {
        if (*reinterpret_cast<const std::uint8_t*>(hook) != 0xE8) {
            SKSE::log::error("{}: no call at {:X}; hook not installed", name, hook - REL::Module::get().base());
            return false;
        }
        std::int32_t displacement = 0;
        std::memcpy(&displacement, reinterpret_cast<const void*>(hook + 1), sizeof(displacement));
        if (hook + 5 + displacement != expected) {
            SKSE::log::warn("{}: the call at {:X} was already changed, probably by another mod", name, hook - REL::Module::get().base());
        }
        return true;
    }

    // Hook sites, register use and visitor layout: SkyrimOutfitSystemSE (see README, Credits).
    template <bool AE>
    void ApplyWornArmorHooks()
    {
        {
            const auto hook = REL::ID(AE ? 38004 : 36979).address() + 0x97;
            const auto testBodyPart = REL::ID(AE ? 14119 : 14026).address();
            struct Code : Xbyak::CodeGenerator {
                Code(std::uintptr_t hookAddress, std::uintptr_t testAddress) {
                    // rdi: actor, rbx: body slot index, item: second argument of the patched function
                    Xbyak::Label out, noConflict, test, shouldFix, unequip;
                    call(ptr[rip + test]); test_(); jz(noConflict);
                    push(rcx); mov(rcx, ptr[rsp + 0x10 + 0x08 + 0xC8]); mov(rdx, rdi);
                    sub(rsp, 0x28); call(ptr[rip + shouldFix]); add(rsp, 0x28); pop(rcx);
                    test_(); mov(eax, 1); jz(out);
                    mov(ecx, ebx); mov(rdx, rdi); sub(rsp, 0x20); call(ptr[rip + unequip]); add(rsp, 0x20);
                    L(noConflict); xor_(al, al);
                    L(out); jmp(ptr[rip]); dq(hookAddress + 5);
                    L(test); dq(testAddress);
                    L(shouldFix); dq(reinterpret_cast<std::uintptr_t>(&ShouldFixEquipConflict));
                    L(unequip); dq(reinterpret_cast<std::uintptr_t>(&UnequipConflictingArmor));
                }
                void test_() { Xbyak::CodeGenerator::test(al, al); }
            };
            if (IsCallSite(hook, testBodyPart, "Equip conflict fix")) {
                Code code(hook, testBodyPart);
                g_branchTrampoline->write_branch<5>(hook, g_localTrampoline->allocate(code));
                SKSE::log::info("Installed equip conflict fix");
            }
        }
        if constexpr (AE) {
            // The visitor was inlined: shield r13, torso rbx, light r15d, heavy ebp.
            const auto hook = REL::ID(38627).address() + 0x373;
            const auto getBodyArmor = REL::ID(15696).address();
            struct Code : Xbyak::CodeGenerator {
                Code(std::uintptr_t hookAddress, std::uintptr_t vanillaAddress) {
                    Xbyak::Label counted, count, vanilla;
                    push(rcx); sub(rsp, 8); mov(ptr[rsp], r15d); mov(ptr[rsp + 4], ebp); push(rbx); push(r13);
                    mov(rdx, rsp); sub(rsp, 0x20); call(ptr[rip + count]); add(rsp, 0x20);
                    pop(r13); pop(rbx); mov(r15d, ptr[rsp]); mov(ebp, ptr[rsp + 4]); add(rsp, 8); pop(rcx);
                    test(al, al); jnz(counted);
                    call(ptr[rip + vanilla]); jmp(ptr[rip]); dq(hookAddress + 5);
                    // Skip the inlined loop over the drawn armor.
                    L(counted); mov(r12, 0); jmp(ptr[rip]); dq(hookAddress + 0x7B);
                    L(count); dq(reinterpret_cast<std::uintptr_t>(&CountWornArmorTypes));
                    L(vanilla); dq(vanillaAddress);
                }
            };
            if (IsCallSite(hook, getBodyArmor, "Armor skill fix")) {
                Code code(hook, getBodyArmor);
                g_branchTrampoline->write_branch<5>(hook, g_localTrampoline->allocate(code));
                SKSE::log::info("Installed armor skill fix");
            }
        } else {
            const auto hook = REL::ID(37589).address() + 0x52;
            const auto visit = REL::ID(37688).address();
            struct Code : Xbyak::CodeGenerator {
                Code(std::uintptr_t hookAddress, std::uintptr_t vanillaAddress) {
                    Xbyak::Label out, count, vanilla;
                    push(rcx); push(rdx); sub(rsp, 0x20); call(ptr[rip + count]); add(rsp, 0x20); pop(rdx); pop(rcx);
                    test(al, al); jnz(out); call(ptr[rip + vanilla]);
                    L(out); jmp(ptr[rip]); dq(hookAddress + 5);
                    L(count); dq(reinterpret_cast<std::uintptr_t>(&CountWornArmorTypes));
                    L(vanilla); dq(vanillaAddress);
                }
            };
            if (IsCallSite(hook, visit, "Armor skill fix")) {
                Code code(hook, visit);
                g_branchTrampoline->write_branch<5>(hook, g_localTrampoline->allocate(code));
                SKSE::log::info("Installed armor skill fix");
            }
        }
    }

    void LogPlayerLocation(RE::PlayerCharacter& player)
    {
        static const RE::BGSLocation* last = nullptr;
        const auto* location = player.GetCurrentLocation();
        if (std::exchange(last, location) == location) return;
        SKSE::log::info("Player location: {} ({:08X})", location ? location->GetFullName() : "none", location ? location->GetFormID() : 0);
    }

    // Draws again the managed actors whose situation asks for another outfit. It is checked regularly instead of on the
    // game's events: those can arrive before the actor's own state changes, and none is sent when the player leaves combat.
    void RefreshChangedContexts()
    {
        // The context each actor was last drawn for. The values are the literals FindActiveContext returns.
        static std::unordered_map<RE::FormID, std::string_view> drawn;
        std::vector<RE::FormID> changed;
        {
            std::shared_lock lock(g_assignmentLock);
            std::erase_if(drawn, [](const auto& entry) { return !g_assignments.contains(entry.first); });
            for (const auto& [id, assignment] : g_assignments) {
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
                if (!g_enabled || !assignment.enabled || !actor || !actor->Is3DLoaded() || !CanWearOutfit(*actor)) {
                    drawn.erase(id);
                    continue;
                }
                const auto context = FindActiveContext(*actor, assignment.contexts);
                const auto [entry, added] = drawn.try_emplace(id, context);
                if (!added && std::exchange(entry->second, context) == context) continue;
                SKSE::log::info("{} ({:08X}) wears the outfit for: {}", actor->GetName(), id, context.empty() ? "none" : context);
                changed.push_back(id);
            }
        }
        if (changed.empty()) return;
        // Not from inside the player's update, where other actors may be updating too.
        SKSE::GetTaskInterface()->AddTask([changed = std::move(changed)] {
            for (const auto id : changed) OutfitRuntime::RefreshActor(id);
        });
    }

    struct PlayerUpdateHook
    {
        static void Update(RE::PlayerCharacter* player, float delta)
        {
            original(player, delta);
            constexpr float kInterval = 0.25F;
            static float elapsed = 0.0F;
            elapsed += delta;
            if (elapsed < kInterval) return;
            elapsed = 0.0F;
            LogPlayerLocation(*player);
            RefreshChangedContexts();
        }

        static void Install()
        {
            REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_PlayerCharacter[0] };
            original = vtable.write_vfunc(0xAD, Update);
            SKSE::log::info("Installed player update hook");
        }

        static inline REL::Relocation<decltype(Update)> original;
    };

    bool g_canShowOutfits = false;

    template <bool AE>
    bool ApplyEssentialHooks()
    {
        const auto armorHook = REL::ID(AE ? 24736 : 24232).address() + 0x302;
        const auto armorTarget = REL::ID(AE ? 17792 : 17392).address();
        const auto maskHook = REL::ID(AE ? 24724 : 24220).address() + (AE ? 0x80 : 0x7C);
        const auto maskTarget = REL::ID(AE ? 16044 : 15806).address();
        const auto visitHook = REL::ID(AE ? 24725 : 24231).address() + (AE ? 0x1EF : 0x81);
        const auto visitTarget = REL::ID(AE ? 16096 : 15856).address();
        // They only work together, so none is installed unless all three calls are where they are expected.
        const bool found = IsCallSite(armorHook, armorTarget, "Armor hook") & IsCallSite(maskHook, maskTarget, "Worn mask hook") &
            IsCallSite(visitHook, visitTarget, "Worn armor hook");
        if (!found) return false;
        {
            struct Code : Xbyak::CodeGenerator {
                Code(std::uintptr_t hookAddress, std::uintptr_t applyAddress) {
                    Xbyak::Label out, apply, suppress;
                    push(rcx); push(rdx); push(r9); push(r8); mov(rdx, r13); sub(rsp, 0x40);
                    call(ptr[rip + suppress]); add(rsp, 0x40); pop(r8); pop(r9); pop(rdx); pop(rcx);
                    test(al, al); jnz(out); call(ptr[rip + apply]); L(out); jmp(ptr[rip]); dq(hookAddress + 5);
                    L(apply); dq(applyAddress); L(suppress); dq(reinterpret_cast<std::uintptr_t>(&ShouldSuppressVanillaArmor));
                }
            } code(armorHook, armorTarget);
            g_branchTrampoline->write_branch<5>(armorHook, g_localTrampoline->allocate(code));
        }
        {
            struct Code : Xbyak::CodeGenerator {
                Code(std::uintptr_t hookAddress, std::uintptr_t vanillaAddress, bool ae) {
                    Xbyak::Label customPath, out, shouldOverride, vanilla, custom;
                    push(rcx); mov(rcx, ae ? rbx : rsi); sub(rsp, 0x28); call(ptr[rip + shouldOverride]); add(rsp, 0x28); pop(rcx);
                    test(al, al); jnz(customPath); call(ptr[rip + vanilla]); jmp(out);
                    L(customPath); push(rdx); mov(rdx, ae ? rbx : rsi); sub(rsp, 0x28); call(ptr[rip + custom]); add(rsp, 0x28); pop(rdx);
                    L(out); jmp(ptr[rip]); dq(hookAddress + 5);
                    L(shouldOverride); dq(reinterpret_cast<std::uintptr_t>(&ShouldOverrideSkinning));
                    L(vanilla); dq(vanillaAddress); L(custom); dq(reinterpret_cast<std::uintptr_t>(&OverrideWornMask));
                }
            } code(maskHook, maskTarget, AE);
            g_branchTrampoline->write_branch<5>(maskHook, g_localTrampoline->allocate(code));
        }
        {
            struct Code : Xbyak::CodeGenerator {
                Code(std::uintptr_t hookAddress, std::uintptr_t visitAddress, bool ae) {
                    Xbyak::Label out, custom, visit, shouldOverride;
                    call(ptr[rip + visit]); push(rcx); mov(rcx, rbx); sub(rsp, 0x28); call(ptr[rip + shouldOverride]); add(rsp, 0x28); pop(rcx);
                    test(al, al); jz(out); push(rdx); push(rcx); mov(rcx, rbx); mov(rdx, ae ? r15 : rdi); sub(rsp, 0x20);
                    call(ptr[rip + custom]); add(rsp, 0x20); pop(rcx); pop(rdx); L(out); jmp(ptr[rip]); dq(hookAddress + 5);
                    L(custom); dq(reinterpret_cast<std::uintptr_t>(&ApplyVisualArmor)); L(visit); dq(visitAddress);
                    L(shouldOverride); dq(reinterpret_cast<std::uintptr_t>(&ShouldOverrideSkinning));
                }
            } code(visitHook, visitTarget, AE);
            g_branchTrampoline->write_branch<5>(visitHook, g_localTrampoline->allocate(code));
        }
        return true;
    }

    class EventSink final :
        public RE::BSTEventSink<RE::TESCellAttachDetachEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(const RE::TESCellAttachDetachEvent* event, RE::BSTEventSource<RE::TESCellAttachDetachEvent>*) override {
            if (event && event->attached && event->reference) {
                auto* actor = event->reference->As<RE::Actor>();
                if (IsManaged(actor)) RefreshActorInternal(actor);
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    } g_eventSink;
}

void OutfitRuntime::InstallHooks()
{
    SKSE::AllocTrampoline(256, true);
    g_branchTrampoline = &SKSE::GetTrampoline();
    g_localTrampoline = std::make_unique<SKSE::Trampoline>("SkyrimOutfitSystemRemake.local");
    g_localTrampoline->create(64 * 1024);
    if (!(REL::Module::IsAE() ? ApplyEssentialHooks<true>() : ApplyEssentialHooks<false>())) {
        SKSE::log::critical("Outfits will not be shown: another mod probably changed the same part of the game (Dynamic Armor Variants "
            "does), or this version of the game is not supported");
        return;
    }
    g_canShowOutfits = true;
    SKSE::log::info("Installed visual outfit ArmorAddon hooks");
    if (REL::Module::IsAE()) ApplyWornArmorHooks<true>(); else ApplyWornArmorHooks<false>();
    PlayerUpdateHook::Install();
    RingAddons::InstallHooks();
}

bool OutfitRuntime::CanShowOutfits() { return g_canShowOutfits; }

void OutfitRuntime::InitializeEvents()
{
    FindGentlemanForms();
    auto* source = RE::ScriptEventSourceHolder::GetSingleton();
    if (!source) return;
    source->AddEventSink<RE::TESCellAttachDetachEvent>(&g_eventSink);
}

void OutfitRuntime::Configure(const nlohmann::json& data)
{
    std::unordered_map<std::string, Outfit> outfits;
    for (const auto& outfit : data.value("outfits", nlohmann::json::array())) {
        const auto outfitName = outfit.value("name", "");
        for (const auto& variant : outfit.value("variants", nlohmann::json::array())) {
            Outfit armor;
            for (const auto& item : variant.value("items", nlohmann::json::array())) {
                if (item.value("hidden", false)) continue;
                const auto text = item.value("formId", "");
                RE::FormID id = 0;
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), id, 16);
                if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size()) {
                    AddPiece(armor, id, RingModel::FingerFromKey(item.value("finger", "")));
                }
            }
            outfits[outfitName + '\x1F' + variant.value("name", "Default")] = std::move(armor);
        }
    }

    std::unordered_map<RE::FormID, ActorAssignment> assignments;
    for (const auto& npc : data.value("managedNpcs", nlohmann::json::array())) {
        const auto text = npc.value("formId", "");
        RE::FormID id = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), id, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) continue;
        ActorAssignment assignment;
        assignment.enabled = npc.value("enabled", true);
        for (const auto context : OutfitRuntime::kAssignmentKeys) {
            const auto value = npc.value(context, nlohmann::json::object());
            if (!value.is_object()) continue;
            const auto match = outfits.find(value.value("outfit", "") + '\x1F' + value.value("variant", ""));
            if (match != outfits.end()) assignment.contexts.emplace(context, match->second);
        }
        assignments.emplace(id, std::move(assignment));
    }
    std::unique_lock lock(g_assignmentLock);
    for (const auto& [id, assignment] : g_assignments) g_refreshIds.insert(id);
    for (const auto& [id, assignment] : assignments) g_refreshIds.insert(id);
    g_assignments = std::move(assignments);
    g_enabled = data.value("enabled", true);
}

void OutfitRuntime::RefreshAll()
{
    std::vector<RE::FormID> ids;
    {
        std::shared_lock lock(g_assignmentLock);
        ids.reserve(g_refreshIds.size());
        for (const auto id : g_refreshIds) ids.push_back(id);
    }
    for (const auto id : ids) {
        auto* form = RE::TESForm::LookupByID(id);
        if (auto* actor = form ? form->As<RE::Actor>() : nullptr) RefreshActorInternal(actor);
    }
}

void OutfitRuntime::SetPreviewOutfit(RE::FormID actorId, const std::vector<PreviewItem>& items)
{
    Outfit armor;
    armor.reserve(items.size());
    for (const auto& item : items) AddPiece(armor, item.armorId, item.finger);
    std::unique_lock lock(g_assignmentLock);
    if (armor.empty()) g_previewOutfits.erase(actorId); else g_previewOutfits[actorId] = std::move(armor);
}

std::vector<std::uint32_t> OutfitRuntime::DrawnSlots(const std::vector<PreviewItem>& items, const RE::TESRace& race)
{
    Outfit outfit;
    for (const auto& item : items) AddPiece(outfit, item.armorId, item.finger);
    std::unordered_map<RE::FormID, std::uint32_t> slots;
    for (const auto& drawing : PlanDrawing(outfit, race)) {
        auto& mask = slots[drawing.piece->armor->GetFormID()];
        if (drawing.asIs) mask = drawing.piece->armor->GetSlotMask().underlying();
        for (const auto& copy : drawing.copies) mask |= 1u << copy.slotIndex;
    }
    std::vector<std::uint32_t> result;
    for (const auto& item : items) {
        const auto found = slots.find(item.armorId);
        result.push_back(found != slots.end() ? found->second : 0);
    }
    return result;
}

void OutfitRuntime::ClearPreviewOutfit(RE::FormID actorId)
{
    std::unique_lock lock(g_assignmentLock);
    g_previewOutfits.erase(actorId);
}

void OutfitRuntime::RefreshActor(RE::FormID actorId)
{
    auto* form = RE::TESForm::LookupByID(actorId);
    RefreshActorInternal(form ? form->As<RE::Actor>() : nullptr);
}
