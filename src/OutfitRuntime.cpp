#include "OutfitRuntime.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <nlohmann/json.hpp>
#include <xbyak/xbyak.h>

#include <charconv>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace RE { class ActorWeightModel; }

namespace
{
    struct ActorAssignment
    {
        bool enabled{ true };
        std::unordered_map<std::string, std::vector<RE::TESObjectARMO*>> contexts;
    };

    std::shared_mutex g_assignmentLock;
    std::unordered_map<RE::FormID, ActorAssignment> g_assignments;
    std::unordered_set<RE::FormID> g_refreshIds;
    std::unordered_map<RE::FormID, std::vector<RE::TESObjectARMO*>> g_previewOutfits;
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

    std::vector<RE::TESObjectARMO*> ResolveVisualArmor(RE::Actor& actor)
    {
        std::shared_lock lock(g_assignmentLock);
        if (const auto preview = g_previewOutfits.find(actor.GetFormID()); preview != g_previewOutfits.end()) return preview->second;
        const auto found = g_assignments.find(actor.GetFormID());
        if (found == g_assignments.end() || !found->second.enabled) return {};
        const auto& contexts = found->second.contexts;
        const auto assigned = [&](std::string_view context) -> const std::vector<RE::TESObjectARMO*>* {
            const auto match = contexts.find(std::string(context));
            return match != contexts.end() && !match->second.empty() ? &match->second : nullptr;
        };
        if (actor.IsInCombat()) if (const auto* result = assigned("combat")) return *result;
        auto* location = actor.GetCurrentLocation();
        if (LocationHasKeyword(location, "LocTypeCity")) if (const auto* result = assigned("cities")) return *result;
        if (LocationHasKeyword(location, "LocTypeTown")) if (const auto* result = assigned("town")) return *result;
        if (LocationHasKeyword(location, "LocTypeDungeon")) if (const auto* result = assigned("dungeons")) return *result;
        if (const auto* result = assigned("world")) return *result;
        return {};
    }

    bool ShouldOverrideSkinning(RE::TESObjectREFR* reference)
    {
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        return actor && !ResolveVisualArmor(*actor).empty();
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
        for (const auto* armor : ResolveVisualArmor(*actor)) {
            if (armor) mask |= static_cast<std::uint32_t>(armor->GetSlotMask());
        }
        return mask;
    }

    void ApplyVisualArmor(RE::Actor* actor, RE::ActorWeightModel* model)
    {
        if (!actor || !model) return;
        auto* base = actor->GetActorBase();
        if (!base || !base->race) return;
        for (const auto* armor : ResolveVisualArmor(*actor)) {
            if (armor) ApplyArmorAddon(armor, base->race, model, base->IsFemale());
        }
    }

    template <bool AE>
    void ApplyEssentialHooks()
    {
        {
            const auto hook = REL::ID(AE ? 24736 : 24232).address() + 0x302;
            const auto applyArmor = REL::ID(AE ? 17792 : 17392).address();
            struct Code : Xbyak::CodeGenerator {
                Code(std::uintptr_t hookAddress, std::uintptr_t applyAddress) {
                    Xbyak::Label out, apply, suppress;
                    push(rcx); push(rdx); push(r9); push(r8); mov(rdx, r13); sub(rsp, 0x40);
                    call(ptr[rip + suppress]); add(rsp, 0x40); pop(r8); pop(r9); pop(rdx); pop(rcx);
                    test(al, al); jnz(out); call(ptr[rip + apply]); L(out); jmp(ptr[rip]); dq(hookAddress + 5);
                    L(apply); dq(applyAddress); L(suppress); dq(reinterpret_cast<std::uintptr_t>(&ShouldSuppressVanillaArmor));
                }
            } code(hook, applyArmor);
            g_branchTrampoline->write_branch<5>(hook, g_localTrampoline->allocate(code));
        }
        {
            const auto hook = REL::ID(AE ? 24724 : 24220).address() + (AE ? 0x80 : 0x7C);
            const auto vanillaMask = REL::ID(AE ? 16044 : 15806).address();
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
            } code(hook, vanillaMask, AE);
            g_branchTrampoline->write_branch<5>(hook, g_localTrampoline->allocate(code));
        }
        {
            const auto hook = REL::ID(AE ? 24725 : 24231).address() + (AE ? 0x1EF : 0x81);
            const auto visitWorn = REL::ID(AE ? 16096 : 15856).address();
            struct Code : Xbyak::CodeGenerator {
                Code(std::uintptr_t hookAddress, std::uintptr_t visitAddress, bool ae) {
                    Xbyak::Label out, custom, visit, shouldOverride;
                    call(ptr[rip + visit]); push(rcx); mov(rcx, rbx); sub(rsp, 0x28); call(ptr[rip + shouldOverride]); add(rsp, 0x28); pop(rcx);
                    test(al, al); jz(out); push(rdx); push(rcx); mov(rcx, rbx); mov(rdx, ae ? r15 : rdi); sub(rsp, 0x20);
                    call(ptr[rip + custom]); add(rsp, 0x20); pop(rcx); pop(rdx); L(out); jmp(ptr[rip]); dq(hookAddress + 5);
                    L(custom); dq(reinterpret_cast<std::uintptr_t>(&ApplyVisualArmor)); L(visit); dq(visitAddress);
                    L(shouldOverride); dq(reinterpret_cast<std::uintptr_t>(&ShouldOverrideSkinning));
                }
            } code(hook, visitWorn, AE);
            g_branchTrampoline->write_branch<5>(hook, g_localTrampoline->allocate(code));
        }
    }

    class EventSink final :
        public RE::BSTEventSink<RE::TESCombatEvent>,
        public RE::BSTEventSink<RE::TESActorLocationChangeEvent>,
        public RE::BSTEventSink<RE::TESCellAttachDetachEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(const RE::TESCombatEvent* event, RE::BSTEventSource<RE::TESCombatEvent>*) override {
            if (event) {
                if (auto* actor = event->actor ? event->actor->As<RE::Actor>() : nullptr; IsManaged(actor)) RefreshActorInternal(actor);
                if (auto* actor = event->targetActor ? event->targetActor->As<RE::Actor>() : nullptr; IsManaged(actor)) RefreshActorInternal(actor);
            }
            return RE::BSEventNotifyControl::kContinue;
        }
        RE::BSEventNotifyControl ProcessEvent(const RE::TESActorLocationChangeEvent* event, RE::BSTEventSource<RE::TESActorLocationChangeEvent>*) override {
            if (event && event->actor) {
                auto* actor = event->actor->As<RE::Actor>();
                if (actor == RE::PlayerCharacter::GetSingleton()) OutfitRuntime::RefreshAll(); else if (IsManaged(actor)) RefreshActorInternal(actor);
            }
            return RE::BSEventNotifyControl::kContinue;
        }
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
    if (REL::Module::IsAE()) ApplyEssentialHooks<true>(); else ApplyEssentialHooks<false>();
    SKSE::log::info("Installed visual outfit ArmorAddon hooks");
}

void OutfitRuntime::InitializeEvents()
{
    auto* source = RE::ScriptEventSourceHolder::GetSingleton();
    if (!source) return;
    source->AddEventSink<RE::TESCombatEvent>(&g_eventSink);
    source->AddEventSink<RE::TESActorLocationChangeEvent>(&g_eventSink);
    source->AddEventSink<RE::TESCellAttachDetachEvent>(&g_eventSink);
}

void OutfitRuntime::Configure(const nlohmann::json& data)
{
    std::unordered_map<std::string, std::vector<RE::TESObjectARMO*>> outfits;
    for (const auto& outfit : data.value("outfits", nlohmann::json::array())) {
        const auto outfitName = outfit.value("name", "");
        for (const auto& variant : outfit.value("variants", nlohmann::json::array())) {
            std::vector<RE::TESObjectARMO*> armor;
            for (const auto& item : variant.value("items", nlohmann::json::array())) {
                const auto text = item.value("formId", "");
                RE::FormID id = 0;
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), id, 16);
                if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size()) {
                    if (auto* form = RE::TESForm::LookupByID<RE::TESObjectARMO>(id)) armor.push_back(form);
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
        for (const auto context : { "world", "town", "cities", "dungeons", "combat" }) {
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

void OutfitRuntime::SetPreviewOutfit(RE::FormID actorId, const std::vector<RE::FormID>& armorIds)
{
    std::vector<RE::TESObjectARMO*> armor;
    armor.reserve(armorIds.size());
    for (const auto id : armorIds) {
        if (auto* form = RE::TESForm::LookupByID<RE::TESObjectARMO>(id)) armor.push_back(form);
    }
    std::unique_lock lock(g_assignmentLock);
    if (armor.empty()) g_previewOutfits.erase(actorId); else g_previewOutfits[actorId] = std::move(armor);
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
