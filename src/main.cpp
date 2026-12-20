#include <SKSE/SKSE.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESFile.h>
#include <RE/T/TESNPC.h>
#include <RE/T/TESObjectARMO.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/A/ActorEquipManager.h>
#include <MagelightUI_Mod.h>
#include <Phantasm_API.h>
#include <nlohmann/json.hpp>

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <charconv>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
    MAGELIGHT_API::MagelightMod g_magelight;
    MAGELIGHT_API::ViewId g_wardrobeView = 0;
    std::string g_pluginsJson = "[]";
    const PHANTASM_API::Interface1* g_phantasm = nullptr;
    PHANTASM_API::ClientId g_phantasmClient = 0;
    PHANTASM_API::ViewId g_previewView = 0;
    RE::ActorHandle g_previewActor;
    std::vector<RE::FormID> g_previewEquipment;
    std::vector<RE::FormID> g_appliedPreviewEquipment;
    nlohmann::json g_outfits = { { "outfits", nlohmann::json::array() }, { "hoverPreview", false } };

    constexpr std::string_view kPluginFile = "SkyrimOutfitSystemRemake.esp";
    constexpr RE::FormID kPreviewActorLocalId = 0x00000D62;

    std::filesystem::path OutfitFile()
    {
        wchar_t path[MAX_PATH]{};
        ::GetModuleFileNameW(nullptr, path, MAX_PATH);
        return std::filesystem::path(path).parent_path() / "Data" / "SKSE" / "Plugins" /
            "SkyrimOutfitSystemRemake" / "outfits.json";
    }

    struct PluginInfo
    {
        std::string name;
        std::string type;
        std::string loadOrder;
        std::size_t armorCount{ 0 };
    };

    struct ArmorInfo
    {
        std::string name;
        std::string plugin;
        std::string formId;
        std::string slot;
        std::string type;
        float weight;
    };

    struct ArmorRequest
    {
        MAGELIGHT_API::ViewId view;
        std::string plugin;
    };

    std::string JsonEscape(std::string_view value)
    {
        std::string escaped;
        escaped.reserve(value.size());
        for (const char character : value) {
            switch (character) {
            case '\\': escaped += "\\\\"; break;
            case '"': escaped += "\\\""; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped += character; break;
            }
        }
        return escaped;
    }

    void SendPreviewState(std::string_view state, std::string_view imageUrl = {}, std::string_view reason = {})
    {
        if (!g_wardrobeView || !g_magelight.v4()) return;
        std::string json = "{\"state\":\"" + std::string(state) + "\"";
        if (!imageUrl.empty()) json += ",\"imageUrl\":\"" + JsonEscape(imageUrl) + "\"";
        if (!reason.empty()) json += ",\"reason\":\"" + JsonEscape(reason) + "\"";
        json += '}';
        g_magelight.v4()->InteropCall(g_wardrobeView, "preview:state", json.c_str());
    }

    float ReadJsonNumber(const char* argument, const char* key)
    {
        if (!argument) return 0.0F;
        const std::string needle = std::string("\"") + key + "\"";
        const char* position = std::strstr(argument, needle.c_str());
        if (!position) return 0.0F;
        position = std::strchr(position + needle.size(), ':');
        if (!position) return 0.0F;
        char* end = nullptr;
        const float value = std::strtof(position + 1, &end);
        return end == position + 1 || !std::isfinite(value) ? 0.0F : value;
    }

    std::vector<RE::FormID> ReadPreviewItems(const char* argument)
    {
        std::vector<RE::FormID> items;
        if (!argument) return items;
        const char* position = std::strstr(argument, "\"items\"");
        position = position ? std::strchr(position, '[') : nullptr;
        if (!position) return items;

        while ((position = std::strchr(position, '"')) != nullptr) {
            const char* begin = ++position;
            const char* end = std::strchr(begin, '"');
            if (!end) break;
            std::uint32_t formId = 0;
            const auto result = std::from_chars(begin, end, formId, 16);
            if (result.ec == std::errc{} && result.ptr == end &&
                std::find(items.begin(), items.end(), formId) == items.end()) {
                items.push_back(formId);
            }
            position = end + 1;
        }
        return items;
    }

    void OnPhantasmEvent(const PHANTASM_API::Event* event, void*)
    {
        if (!event || event->size < offsetof(PHANTASM_API::Event, key) || event->view != g_previewView) return;
        switch (event->kind) {
        case PHANTASM_API::EventKind::Shown:
            SendPreviewState("shown", event->imageUrl ? event->imageUrl : "");
            break;
        case PHANTASM_API::EventKind::Waiting:
            SendPreviewState("waiting", {}, event->reason ? event->reason : "busy");
            break;
        case PHANTASM_API::EventKind::Ended:
            g_previewView = 0;
            SendPreviewState("ended", {}, event->reason ? event->reason : "unavailable");
            break;
        default:
            break;
        }
    }

    void InitializePhantasm()
    {
        const auto module = ::GetModuleHandleW(L"Phantasm.dll");
        const auto requestApi = module ? reinterpret_cast<PHANTASM_API::RequestPluginAPIFn>(
            ::GetProcAddress(module, "RequestPluginAPI")) : nullptr;
        const auto* api = requestApi ? static_cast<const PHANTASM_API::Interface1*>(requestApi(PHANTASM_API::kInterface1)) : nullptr;
        constexpr std::size_t requiredSize = offsetof(PHANTASM_API::Interface1, SetHint) +
            sizeof(decltype(PHANTASM_API::Interface1::SetHint));
        if (!api || api->size < requiredSize) {
            SKSE::log::info("Phantasm is unavailable; the wardrobe preview is disabled");
            return;
        }

        PHANTASM_API::ClientId client = 0;
        const auto result = api->RegisterClient("sosremake", &OnPhantasmEvent, nullptr, &client);
        if (result != PHANTASM_API::Result::Ok) {
            SKSE::log::warn("Phantasm refused the wardrobe client ({})", static_cast<int>(result));
            return;
        }
        g_phantasm = api;
        g_phantasmClient = client;
        SKSE::log::info("Phantasm {} is available for wardrobe previews", api->pluginVersion);
    }

    RE::Actor* PreviewActor()
    {
        if (const auto actor = g_previewActor.get(); actor) return actor.get();

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* base = data ? data->LookupForm<RE::TESNPC>(kPreviewActorLocalId, kPluginFile) : nullptr;
        if (!player || !data || !base || !player->GetParentCell()) return nullptr;

        // The renderer reads this reference directly. Put it outside the playable area so it never appears in-world.
        auto location = player->GetPosition();
        location.z -= 100000.0F;
        const auto handle = data->CreateReferenceAtLocation(base, location, player->GetAngle(), player->GetParentCell(),
            player->GetWorldspace(), nullptr, nullptr, RE::ObjectRefHandle(), false, true);
        auto reference = handle.get();
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        if (!actor) {
            SKSE::log::warn("Could not create the DummyOutfit preview actor");
            return nullptr;
        }
        actor->EnableAI(false);
        actor->SetCollision(false);
        actor->SetActivationBlocked(true);
        g_previewActor = actor->CreateRefHandle();
        SKSE::log::info("Created DummyOutfit preview actor {:08X}", actor->GetFormID());
        return actor;
    }

    void RefreshPreviewModel(void*)
    {
        if (!g_phantasm || !g_previewView) return;
        if (const auto* actor = PreviewActor()) {
            g_phantasm->RebuildActor3D(actor->GetFormID(), "sosremake");
            g_phantasm->Refresh(g_previewView);
        }
    }

    void ApplyPreviewEquipment()
    {
        if (!g_previewView) return;
        auto* actor = PreviewActor();
        auto* equipManager = RE::ActorEquipManager::GetSingleton();
        if (!actor || !equipManager) return;

        for (const auto formId : g_appliedPreviewEquipment) {
            if (auto* armor = RE::TESForm::LookupByID<RE::TESObjectARMO>(formId)) {
                equipManager->UnequipObject(actor, armor, nullptr, 1, nullptr, false, true, false, true);
                actor->RemoveItem(armor, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
            }
        }

        std::vector<RE::FormID> equipped;
        for (const auto formId : g_previewEquipment) {
            auto* armor = RE::TESForm::LookupByID<RE::TESObjectARMO>(formId);
            if (!armor) continue;
            actor->AddObjectToContainer(armor, nullptr, 1, nullptr);
            equipManager->EquipObject(actor, armor, nullptr, 1, nullptr, false, true, false, true);
            equipped.push_back(formId);
        }
        g_appliedPreviewEquipment = std::move(equipped);
        // EquipObject updates the dummy over the current game frame. Recollect it on the next task,
        // otherwise a transient hover can refresh Phantasm with the previous equipment.
        if (g_magelight.v4()->PostGameTask(&RefreshPreviewModel, nullptr) != MAGELIGHT_API::Result::Ok) {
            RefreshPreviewModel(nullptr);
        }
    }

    void OnPreviewOpen(MAGELIGHT_API::ViewId, const char*, void*)
    {
        if (g_previewView) return;
        if (!g_phantasm) {
            SendPreviewState("unavailable", {}, "phantasm-not-installed");
            return;
        }
        const auto* actor = PreviewActor();
        if (!actor) {
            SendPreviewState("unavailable", {}, "preview-actor-unavailable");
            SKSE::log::warn("Preview actor {}:{:08X} is unavailable", kPluginFile, kPreviewActorLocalId);
            return;
        }
        PHANTASM_API::ViewId view = 0;
        const auto result = g_phantasm->OpenView(g_phantasmClient, "wardrobe", actor->GetFormID(), 512, 768,
            PHANTASM_API::Framing::Figure, &view);
        if (result != PHANTASM_API::Result::Ok) {
            SendPreviewState("unavailable", {}, "open-refused");
            SKSE::log::warn("Phantasm refused the player preview ({})", static_cast<int>(result));
            return;
        }
        g_previewView = view;
        // The off-scene preview actor has no reliable live animation pose after equipment changes.
        g_phantasm->SetHint(view, "pose", "classic");
        g_phantasm->SetHint(view, "lighting", "studio");
        g_phantasm->SetHint(view, "floor", "off");
        g_phantasm->SetHint(view, "backdrop", "transparent");
        ApplyPreviewEquipment();
        SendPreviewState("opening");
    }

    void ClosePreview()
    {
        if (g_phantasm && g_previewView) g_phantasm->CloseView(g_previewView);
        g_previewView = 0;
        SendPreviewState("idle");
    }

    void OnPreviewClose(MAGELIGHT_API::ViewId, const char*, void*)
    {
        ClosePreview();
    }

    void OnWardrobeClose(MAGELIGHT_API::ViewId, const char*, void*)
    {
        ClosePreview();
        if (g_wardrobeView && g_magelight.v4()) {
            auto* ui = g_magelight.v4();
            if (ui->GetUIModeOwner() == g_magelight.id()) ui->ReleaseUIMode(g_magelight.id());
            ui->ShowView(g_wardrobeView, false);
        }
    }

    void OnWardrobeHidden(MAGELIGHT_API::ViewId)
    {
        ClosePreview();
    }

    void OnPreviewOrbit(MAGELIGHT_API::ViewId, const char* argument, void*)
    {
        if (!g_phantasm || !g_previewView) return;
        g_phantasm->Orbit(g_previewView, ReadJsonNumber(argument, "dx"), ReadJsonNumber(argument, "dy"));
    }

    void OnPreviewSetItems(MAGELIGHT_API::ViewId, const char* argument, void*)
    {
        g_previewEquipment = ReadPreviewItems(argument);
        ApplyPreviewEquipment();
    }

    std::string HexIndex(std::uint32_t value, int width)
    {
        std::ostringstream stream;
        stream << std::uppercase << std::hex << std::setfill('0') << std::setw(width) << value;
        return stream.str();
    }

    PluginInfo DescribePlugin(const RE::TESFile& file)
    {
        PluginInfo plugin;
        plugin.name = file.GetFilename();
        if (file.IsLight()) {
            plugin.type = "ESL";
            plugin.loadOrder = "FE:" + HexIndex(file.GetSmallFileCompileIndex(), 3);
        } else {
            const auto extension = std::filesystem::path(plugin.name).extension().string();
            plugin.type = _stricmp(extension.c_str(), ".esm") == 0 ? "ESM" : "ESP";
            plugin.loadOrder = HexIndex(file.GetCompileIndex(), 2);
        }
        return plugin;
    }

    std::string SerializePlugins(const std::vector<PluginInfo>& plugins)
    {
        std::string json = "[";
        for (std::size_t index = 0; index < plugins.size(); ++index) {
            if (index != 0) json += ',';
            const auto& plugin = plugins[index];
            json += "{\"name\":\"" + JsonEscape(plugin.name) +
                "\",\"type\":\"" + plugin.type +
                "\",\"loadOrder\":\"" + plugin.loadOrder +
                "\",\"armorCount\":" + std::to_string(plugin.armorCount) + "}";
        }
        json += ']';
        return json;
    }

    std::string GetPrimarySlot(const RE::TESObjectARMO& armor)
    {
        const auto mask = std::to_underlying(armor.GetSlotMask());
        static constexpr std::array slotNames{
            "Head", "Hair", "Body", "Hands", "Forearms", "Amulet", "Ring", "Feet",
            "Calves", "Shield", "Tail", "Long Hair", "Circlet", "Ears", "Mouth", "Neck",
            "Chest", "Back", "Misc 1", "Pelvis", "Decapitate Head", "Decapitate",
            "Pelvis 2", "Right Leg", "Left Leg", "Face Jewelry", "Chest 2", "Shoulder",
            "Left Arm", "Right Arm", "Misc 2", "FX"
        };
        for (std::size_t index = 0; index < slotNames.size(); ++index) {
            if ((mask & (1u << index)) != 0) return slotNames[index];
        }
        return "None";
    }

    std::string GetArmorType(const RE::TESObjectARMO& armor)
    {
        if (armor.IsLightArmor()) return "Light";
        if (armor.IsHeavyArmor()) return "Heavy";
        return "Clothing";
    }

    bool IsCatalogArmor(const RE::TESObjectARMO* armor)
    {
        if (!armor || armor->IsDeleted() || armor->IsIgnored() ||
            (armor->GetFormFlags() & RE::TESObjectARMO::RecordFlags::kNonPlayable) != 0) {
            return false;
        }
        const auto* name = armor->GetName();
        return name && name[0] != '\0' && armor->GetFile(0);
    }

    bool IsWardrobeName(const std::string& name)
    {
        return !name.empty() && name.size() <= 64 && std::none_of(name.begin(), name.end(),
            [](unsigned char character) { return character < 0x20; });
    }

    nlohmann::json ArmorJson(const RE::TESObjectARMO& armor)
    {
        return {
            { "name", armor.GetName() },
            { "plugin", armor.GetFile(0)->GetFilename() },
            { "formId", HexIndex(armor.GetFormID(), 8) },
            { "slot", GetPrimarySlot(armor) },
            { "type", GetArmorType(armor) },
            { "weight", armor.GetWeight() }
        };
    }

    nlohmann::json ValidateOutfits(const nlohmann::json& input)
    {
        nlohmann::json output = { { "outfits", nlohmann::json::array() }, { "hoverPreview", false } };
        if (!input.is_object() || !input.contains("outfits") || !input["outfits"].is_array()) return output;
        if (input.contains("hoverPreview") && input["hoverPreview"].is_boolean()) output["hoverPreview"] = input["hoverPreview"];
        std::unordered_set<std::string> outfitNames;
        for (const auto& sourceOutfit : input["outfits"]) {
            if (!sourceOutfit.is_object() || !sourceOutfit.value("name", nlohmann::json{}).is_string()) continue;
            const auto name = sourceOutfit["name"].get<std::string>();
            if (!IsWardrobeName(name) || !outfitNames.insert(name).second || output["outfits"].size() >= 100) continue;
            nlohmann::json outfit = { { "name", name }, { "variants", nlohmann::json::array() } };
            const auto variants = sourceOutfit.value("variants", nlohmann::json::array());
            std::unordered_set<std::string> variantNames;
            if (variants.is_array()) for (const auto& sourceVariant : variants) {
                if (!sourceVariant.is_object() || !sourceVariant.value("name", nlohmann::json{}).is_string()) continue;
                const auto variantName = sourceVariant["name"].get<std::string>();
                if (!IsWardrobeName(variantName) || !variantNames.insert(variantName).second || outfit["variants"].size() >= 50) continue;
                nlohmann::json variant = { { "name", variantName }, { "items", nlohmann::json::array() } };
                std::unordered_set<RE::FormID> itemIds;
                const auto items = sourceVariant.value("items", nlohmann::json::array());
                if (items.is_array()) for (const auto& sourceItem : items) {
                    if (!sourceItem.is_object() || !sourceItem.value("formId", nlohmann::json{}).is_string()) continue;
                    const auto text = sourceItem["formId"].get<std::string>();
                    RE::FormID formId{};
                    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), formId, 16);
                    auto* armor = parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size()
                        ? RE::TESForm::LookupByID<RE::TESObjectARMO>(formId) : nullptr;
                    if (armor && IsCatalogArmor(armor) && itemIds.insert(formId).second) variant["items"].push_back(ArmorJson(*armor));
                }
                outfit["variants"].push_back(std::move(variant));
            }
            if (outfit["variants"].empty()) outfit["variants"].push_back({ { "name", "Default" }, { "items", nlohmann::json::array() } });
            output["outfits"].push_back(std::move(outfit));
        }
        return output;
    }

    void SaveOutfits()
    {
        const auto file = OutfitFile();
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        if (error) {
            SKSE::log::error("Could not create outfit directory: {}", error.message());
            return;
        }
        const auto temporary = file.string() + ".tmp";
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            SKSE::log::error("Could not write outfit JSON");
            return;
        }
        stream << g_outfits.dump(2) << '\n';
        stream.close();
        std::filesystem::copy_file(temporary, file, std::filesystem::copy_options::overwrite_existing, error);
        std::filesystem::remove(temporary, error);
    }

    void LoadOutfits()
    {
        std::ifstream stream(OutfitFile(), std::ios::binary);
        if (!stream) return;
        try {
            g_outfits = ValidateOutfits(nlohmann::json::parse(stream));
            SKSE::log::info("Loaded {} outfit(s) from JSON", g_outfits["outfits"].size());
        } catch (const nlohmann::json::exception& error) {
            SKSE::log::warn("Ignoring invalid outfit JSON: {}", error.what());
        }
    }

    void SendOutfits(MAGELIGHT_API::ViewId view)
    {
        if (view && g_magelight.v4()) g_magelight.v4()->InteropCall(view, "outfits:state", g_outfits.dump().c_str());
    }

    void OnOutfitsRequested(MAGELIGHT_API::ViewId view, const char*, void*) { SendOutfits(view); }

    void OnOutfitsSaved(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        try {
            const auto parsed = nlohmann::json::parse(argument ? argument : "", nullptr, false);
            if (parsed.is_discarded()) return;
            g_outfits = ValidateOutfits(parsed);
            SaveOutfits();
            SendOutfits(view);
        } catch (const nlohmann::json::exception&) {
            SKSE::log::warn("Ignoring invalid outfit update from UI");
        }
    }

    std::vector<ArmorInfo> GetPluginArmors(std::string_view pluginName)
    {
        std::vector<ArmorInfo> items;
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) return items;

        for (const auto* armor : dataHandler->GetFormArray<RE::TESObjectARMO>()) {
            if (!IsCatalogArmor(armor)) continue;
            const auto* source = armor->GetFile(0);
            if (!source || _stricmp(source->GetFilename().data(), pluginName.data()) != 0) continue;

            const std::string name = armor->GetName();
            items.push_back({
                name,
                std::string(pluginName),
                HexIndex(armor->GetFormID(), 8),
                GetPrimarySlot(*armor),
                GetArmorType(*armor),
                armor->GetWeight()
            });
        }
        std::ranges::sort(items, {}, &ArmorInfo::name);
        return items;
    }

    std::string SerializeArmors(std::string_view plugin, const std::vector<ArmorInfo>& items)
    {
        std::ostringstream json;
        json << "{\"plugin\":\"" << JsonEscape(plugin) << "\",\"items\":[";
        for (std::size_t index = 0; index < items.size(); ++index) {
            if (index != 0) json << ',';
            const auto& item = items[index];
            json << "{\"name\":\"" << JsonEscape(item.name)
                << "\",\"plugin\":\"" << JsonEscape(item.plugin)
                << "\",\"formId\":\"" << item.formId
                << "\",\"slot\":\"" << JsonEscape(item.slot)
                << "\",\"type\":\"" << item.type
                << "\",\"weight\":" << std::fixed << std::setprecision(1) << item.weight << '}';
        }
        json << "]}";
        return json.str();
    }

    std::vector<PluginInfo> GetLoadedPlugins()
    {
        std::vector<PluginInfo> plugins;
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) return plugins;

        plugins.reserve(dataHandler->GetLoadedModCount() + dataHandler->GetLoadedLightModCount());
        const auto regularMods = dataHandler->GetLoadedMods();
        for (std::uint32_t index = 0; index < dataHandler->GetLoadedModCount(); ++index) {
            if (regularMods[index]) plugins.push_back(DescribePlugin(*regularMods[index]));
        }

        const auto lightMods = dataHandler->GetLoadedLightMods();
        for (std::uint32_t index = 0; index < dataHandler->GetLoadedLightModCount(); ++index) {
            if (lightMods[index]) plugins.push_back(DescribePlugin(*lightMods[index]));
        }

        std::unordered_map<std::string, std::size_t> pluginIndexes;
        pluginIndexes.reserve(plugins.size());
        for (std::size_t index = 0; index < plugins.size(); ++index) {
            pluginIndexes.emplace(plugins[index].name, index);
        }
        for (const auto* armor : dataHandler->GetFormArray<RE::TESObjectARMO>()) {
            if (!IsCatalogArmor(armor)) continue;
            const auto* source = armor->GetFile(0);
            const auto match = pluginIndexes.find(std::string(source->GetFilename()));
            if (match != pluginIndexes.end()) ++plugins[match->second].armorCount;
        }
        std::ranges::reverse(plugins);
        return plugins;
    }

    void SendPluginList(MAGELIGHT_API::ViewId view)
    {
        if (view && g_magelight.v4()) {
            g_magelight.v4()->InteropCall(view, "plugins:list", g_pluginsJson.c_str());
        }
    }

    void OnPluginListRequested(MAGELIGHT_API::ViewId view, const char*, void*)
    {
        SendPluginList(view);
    }

    void ProcessArmorRequest(void* user)
    {
        std::unique_ptr<ArmorRequest> request(static_cast<ArmorRequest*>(user));
        const auto items = GetPluginArmors(request->plugin);
        const auto json = SerializeArmors(request->plugin, items);
        g_magelight.v4()->InteropCall(request->view, "items:list", json.c_str());
        SKSE::log::info("Sent {} armor items from '{}'", items.size(), request->plugin);
    }

    void OnPluginSelected(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        auto* request = new ArmorRequest{ view, argument ? argument : "" };
        if (g_magelight.v4()->PostGameTask(&ProcessArmorRequest, request) != MAGELIGHT_API::Result::Ok) {
            delete request;
            SKSE::log::error("Could not schedule armor scan for selected plugin");
        }
    }

    void InitializeMagelight()
    {
        LoadOutfits();
        const auto plugins = GetLoadedPlugins();
        g_pluginsJson = SerializePlugins(plugins);
        SKSE::log::info("Found {} loaded plugins", plugins.size());

        if (!g_magelight.acquire("SkyrimOutfitSystemRemake", "Skyrim Outfit System Remake", 0, 30, 1)) {
            SKSE::log::warn("Magelight UI 0.30.1+ is unavailable; the wardrobe UI will use manifest-only mode");
            return;
        }

        if (g_magelight.v4()->FindView(g_magelight.id(), "wardrobe", &g_wardrobeView) != MAGELIGHT_API::Result::Ok || !g_wardrobeView) {
            SKSE::log::error("Could not find the manifest view 'wardrobe'");
            return;
        }

        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "plugins:request", &OnPluginListRequested, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "plugins:select", &OnPluginSelected, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "outfits:request", &OnOutfitsRequested, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "outfits:save", &OnOutfitsSaved, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:open", &OnPreviewOpen, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:close", &OnPreviewClose, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:orbit", &OnPreviewOrbit, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:set-items", &OnPreviewSetItems, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "wardrobe:close", &OnWardrobeClose, nullptr);
        g_magelight.onClose(g_wardrobeView, &OnWardrobeHidden);
        SendPluginList(g_wardrobeView);
        SendOutfits(g_wardrobeView);
        InitializePhantasm();
        SKSE::log::info("Sent loaded plugin list to Magelight view {}", g_wardrobeView);
    }

    void OnSKSEMessage(SKSE::MessagingInterface::Message* message)
    {
        if (message && message->type == SKSE::MessagingInterface::kDataLoaded) InitializeMagelight();
    }
}

SKSEPluginInfo(
    .Version = REL::Version{ 0, 1, 0, 0 },
    .Name = "SkyrimOutfitSystemRemake",
    .Author = "Albert",
    .SupportEmail = ""
)

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    SKSE::Init(skse);
    SKSE::GetMessagingInterface()->RegisterListener(OnSKSEMessage);
    return true;
}
