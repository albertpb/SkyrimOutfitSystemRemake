#include <SKSE/SKSE.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESFile.h>
#include <RE/T/TESObjectARMO.h>
#include <MagelightUI_Mod.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace
{
    MAGELIGHT_API::MagelightMod g_magelight;
    MAGELIGHT_API::ViewId g_wardrobeView = 0;
    std::string g_pluginsJson = "[]";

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
        SendPluginList(g_wardrobeView);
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
