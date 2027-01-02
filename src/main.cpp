#include <SKSE/SKSE.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESFile.h>
#include <RE/T/TESNPC.h>
#include <RE/T/TESObjectARMO.h>
#include <RE/T/TESRace.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/ProcessLists.h>
#include <RE/A/ActorEquipManager.h>
#include <RE/S/ScriptEventSourceHolder.h>
#include <RE/T/TESCellAttachDetachEvent.h>
#include <MagelightUI_Mod.h>
#include <Phantasm_API.h>
#include <nlohmann/json.hpp>
#include "ActorVirtuals.h"
#include "LegacyImport.h"
#include "OutfitRuntime.h"

#include <spdlog/sinks/basic_file_sink.h>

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
#include <functional>
#include <iomanip>
#include <memory>
#include <numbers>
#include <optional>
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
    PHANTASM_API::ViewId g_npcPreviewView = 0;
    RE::FormID g_npcPreviewActor = 0;
    // The way the NPC faced, in radians, when the preview's camera was last pointed at their front.
    std::optional<float> g_npcPreviewHeading;
    // One preview actor per sex, indexed by PreviewSex; g_previewSex is the one on show.
    enum PreviewSex : std::size_t { kPreviewFemale, kPreviewMale, kPreviewSexCount };
    std::array<RE::ActorHandle, kPreviewSexCount> g_previewActors;
    PreviewSex g_previewSex = kPreviewFemale;
    // True while the wardrobe is on screen, whether or not a view is currently drawing.
    bool g_previewWanted = false;
    std::vector<OutfitRuntime::PreviewItem> g_previewEquipment;
    nlohmann::json g_outfits = {
        { "enabled", true },
        { "outfits", nlohmann::json::array() },
        { "hoverPreview", false },
        { "showSlots", false },
        { "previewSex", "female" },
        { "managedNpcs", nlohmann::json::array() }
    };
    std::uint32_t g_npcPortraitGeneration = 0;
    // Set when the existing file could not be backed up, so that it is never overwritten.
    bool g_outfitSavingDisabled = false;
    // Goes up when the outfits change other than by the UI's own saves. A save made from older data is ignored.
    int g_outfitsRevision = 0;

    // Version 1 stored runtime form IDs, which change with the load order. Version 2 stores plugin + local ID.
    constexpr int kOutfitFormatVersion = 2;

    constexpr std::string_view kPluginFile = "SkyrimOutfitSystemRemake.esp";
    // DummyOutfit has its own FaceGen files. DummyOutfitMale takes its traits, face included, from a Skyrim.esm template.
    constexpr std::array<RE::FormID, kPreviewSexCount> kPreviewActorLocalIds{ 0x00000D62, 0x00000D63 };

    std::filesystem::path OutfitFile()
    {
        wchar_t path[MAX_PATH]{};
        ::GetModuleFileNameW(nullptr, path, MAX_PATH);
        return std::filesystem::path(path).parent_path() / "Data" / "SKSE" / "Plugins" /
            "SkyrimOutfitSystemRemake" / "outfits.json";
    }

    std::filesystem::path ManagedNpcsFile()
    {
        wchar_t path[MAX_PATH]{};
        ::GetModuleFileNameW(nullptr, path, MAX_PATH);
        return std::filesystem::path(path).parent_path() / "Data" / "SKSE" / "Plugins" /
            "SkyrimOutfitSystemRemake" / "managed_npcs.json";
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

    struct NearbyNpcsRequest
    {
        MAGELIGHT_API::ViewId view;
        float radiusMeters;
    };

    struct AddNpcRequest
    {
        MAGELIGHT_API::ViewId view;
        RE::FormID formId;
    };

    struct RemoveNpcRequest
    {
        MAGELIGHT_API::ViewId view;
        std::string formId;
    };

    struct NpcPreviewRequest
    {
        MAGELIGHT_API::ViewId view;
        RE::FormID formId;
    };

    struct NpcUpdateRequest
    {
        MAGELIGHT_API::ViewId view;
        std::string formId;
        bool hasEnabled{ false };
        bool enabled{ true };
        bool hasAssignment{ false };
        std::string context;
        std::string outfit;
        std::string variant;
    };

    struct NpcPortraitRequest
    {
        MAGELIGHT_API::ViewId view;
        RE::FormID formId;
        std::uint32_t generation;
    };

    // Magelight calls JS listeners on its own page thread, where RE:: and this plugin's state are off limits.
    // Listeners copy their argument and do the rest here, on the game thread and in call order.
    void PostToGame(std::function<void()> work)
    {
        auto* boxed = new std::function<void()>(std::move(work));
        const auto run = [](void* user) {
            const std::unique_ptr<std::function<void()>> task(static_cast<std::function<void()>*>(user));
            (*task)();
        };
        if (!g_magelight.v4() || g_magelight.v4()->PostGameTask(run, boxed) != MAGELIGHT_API::Result::Ok) {
            delete boxed;
            SKSE::log::error("Could not schedule work on the game thread");
        }
    }

    std::string HexIndex(std::uint32_t value, int width);

    // Plugins may hold text in a legacy code page, often in translated mods. JSON must be UTF-8, and nlohmann throws on
    // anything else, so every game string passes through here before it reaches JSON or the UI.
    std::string ToUtf8(std::string_view text)
    {
        if (text.empty()) return {};
        const auto size = static_cast<int>(text.size());
        if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0) > 0) return std::string(text);
        // With "Unicode UTF-8" enabled in Windows the system code page is UTF-8 itself, so assume Western European.
        const UINT codePage = ::GetACP() == CP_UTF8 ? 1252 : CP_ACP;
        std::wstring wide(static_cast<std::size_t>(::MultiByteToWideChar(codePage, 0, text.data(), size, nullptr, 0)), L'\0');
        ::MultiByteToWideChar(codePage, 0, text.data(), size, wide.data(), static_cast<int>(wide.size()));
        const auto wideSize = static_cast<int>(wide.size());
        std::string utf8(static_cast<std::size_t>(::WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideSize, nullptr, 0, nullptr, nullptr)), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideSize, utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr);
        return utf8;
    }

    std::string ToUtf8(const char* text) { return text ? ToUtf8(std::string_view(text)) : std::string{}; }

    // Finds a plugin by the UTF-8 name used in JSON.
    const RE::TESFile* FindPlugin(std::string_view name)
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) return nullptr;
        if (const auto* file = data->LookupModByName(name)) return file;
        const std::string wanted(name);
        for (const auto* file : data->files) {
            if (file && _stricmp(ToUtf8(file->GetFilename()).c_str(), wanted.c_str()) == 0) return file;
        }
        return nullptr;
    }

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
            default:
                if (static_cast<unsigned char>(character) < 0x20) {
                    escaped += "\\u" + HexIndex(static_cast<unsigned char>(character), 4);
                } else {
                    escaped += character;
                }
                break;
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

    void SendNpcPreviewState(std::string_view state, std::string_view imageUrl = {}, std::string_view reason = {})
    {
        if (!g_wardrobeView || !g_magelight.v4()) return;
        std::string json = "{\"state\":\"" + std::string(state) + "\"";
        if (!imageUrl.empty()) json += ",\"imageUrl\":\"" + JsonEscape(imageUrl) + "\"";
        if (!reason.empty()) json += ",\"reason\":\"" + JsonEscape(reason) + "\"";
        json += '}';
        g_magelight.v4()->InteropCall(g_wardrobeView, "npcs:preview-state", json.c_str());
    }

    std::string Base64Encode(const std::vector<std::uint8_t>& bytes)
    {
        static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string result;
        result.reserve((bytes.size() + 2) / 3 * 4);
        for (std::size_t index = 0; index < bytes.size(); index += 3) {
            const auto remaining = bytes.size() - index;
            const auto value = (static_cast<std::uint32_t>(bytes[index]) << 16) |
                (remaining > 1 ? static_cast<std::uint32_t>(bytes[index + 1]) << 8 : 0) |
                (remaining > 2 ? static_cast<std::uint32_t>(bytes[index + 2]) : 0);
            result += alphabet[(value >> 18) & 0x3F];
            result += alphabet[(value >> 12) & 0x3F];
            result += remaining > 1 ? alphabet[(value >> 6) & 0x3F] : '=';
            result += remaining > 2 ? alphabet[value & 0x3F] : '=';
        }
        return result;
    }

    void WriteLittleEndian(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value)
    {
        bytes[offset] = static_cast<std::uint8_t>(value);
        bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8);
        bytes[offset + 2] = static_cast<std::uint8_t>(value >> 16);
        bytes[offset + 3] = static_cast<std::uint8_t>(value >> 24);
    }

    std::string RgbaToBmpDataUrl(const PHANTASM_API::Still& still)
    {
        if (!still.rgba || still.width == 0 || still.height == 0 || still.width > 512 || still.height > 512) return {};
        const std::size_t rowSize = (static_cast<std::size_t>(still.width) * 3 + 3) & ~std::size_t(3);
        const std::size_t imageSize = rowSize * still.height;
        std::vector<std::uint8_t> bmp(54 + imageSize, 0);
        bmp[0] = 'B'; bmp[1] = 'M';
        WriteLittleEndian(bmp, 2, static_cast<std::uint32_t>(bmp.size()));
        WriteLittleEndian(bmp, 10, 54);
        WriteLittleEndian(bmp, 14, 40);
        WriteLittleEndian(bmp, 18, still.width);
        WriteLittleEndian(bmp, 22, still.height);
        bmp[26] = 1;
        bmp[28] = 24;
        WriteLittleEndian(bmp, 34, static_cast<std::uint32_t>(imageSize));
        for (std::uint32_t y = 0; y < still.height; ++y) {
            const auto sourceY = still.height - 1 - y;
            auto* destination = bmp.data() + 54 + rowSize * y;
            const auto* source = still.rgba + static_cast<std::size_t>(sourceY) * still.width * 4;
            for (std::uint32_t x = 0; x < still.width; ++x) {
                destination[x * 3] = source[x * 4 + 2];
                destination[x * 3 + 1] = source[x * 4 + 1];
                destination[x * 3 + 2] = source[x * 4];
            }
        }
        return "data:image/bmp;base64," + Base64Encode(bmp);
    }

    void OnNpcPortrait(const PHANTASM_API::Still* still, void* user)
    {
        std::unique_ptr<NpcPortraitRequest> request(static_cast<NpcPortraitRequest*>(user));
        if (!still || !still->ok || request->generation != g_npcPortraitGeneration || !g_magelight.v4()) return;
        const auto imageUrl = RgbaToBmpDataUrl(*still);
        if (imageUrl.empty()) return;
        const auto json = "{\"formId\":\"" + HexIndex(request->formId, 8) + "\",\"imageUrl\":\"" + imageUrl + "\"}";
        g_magelight.v4()->InteropCall(request->view, "npcs:portrait", json.c_str());
    }

    void RequestNpcPortrait(MAGELIGHT_API::ViewId view, RE::FormID formId, std::uint32_t generation)
    {
        if (!g_phantasm) return;
        auto* request = new NpcPortraitRequest{ view, formId, generation };
        std::uint32_t requestId = 0;
        constexpr auto hintedSize = offsetof(PHANTASM_API::Interface1, RequestStillHinted) +
            sizeof(decltype(PHANTASM_API::Interface1::RequestStillHinted));
        const auto result = g_phantasm->size >= hintedSize
            ? g_phantasm->RequestStillHinted(g_phantasmClient, formId, 128, 160, PHANTASM_API::Framing::Portrait,
                "lighting=studio;aim=face;zoom=1.15", &OnNpcPortrait, request, &requestId)
            : g_phantasm->RequestStill(g_phantasmClient, formId, 128, 160, PHANTASM_API::Framing::Portrait,
                &OnNpcPortrait, request, &requestId);
        if (result != PHANTASM_API::Result::Ok) delete request;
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

    std::vector<OutfitRuntime::PreviewItem> ReadPreviewItems(const char* argument)
    {
        std::vector<OutfitRuntime::PreviewItem> items;
        const auto parsed = nlohmann::json::parse(argument ? argument : "", nullptr, false);
        if (!parsed.is_object() || !parsed.contains("items") || !parsed["items"].is_array()) return items;
        for (const auto& source : parsed["items"]) {
            if (!source.is_object()) continue;
            const auto text = source.value("formId", nlohmann::json{});
            const auto finger = source.value("finger", nlohmann::json{});
            if (!text.is_string()) continue;
            const auto& id = text.get_ref<const std::string&>();
            OutfitRuntime::PreviewItem item;
            const auto result = std::from_chars(id.data(), id.data() + id.size(), item.armorId, 16);
            if (result.ec != std::errc{} || result.ptr != id.data() + id.size() ||
                std::ranges::contains(items, item.armorId, &OutfitRuntime::PreviewItem::armorId)) continue;
            if (finger.is_string()) item.finger = RingModel::FingerFromKey(finger.get_ref<const std::string&>());
            items.push_back(item);
        }
        return items;
    }

    std::optional<float> NpcPreviewHeading()
    {
        const auto* actor = RE::TESForm::LookupByID<RE::Actor>(g_npcPreviewActor);
        return actor ? std::optional(actor->GetAngleZ()) : std::nullopt;
    }

    void OnPhantasmEvent(const PHANTASM_API::Event* event, void*)
    {
        if (!event || event->size < offsetof(PHANTASM_API::Event, key)) return;
        const bool isWardrobePreview = event->view == g_previewView;
        const bool isNpcPreview = event->view == g_npcPreviewView;
        if (!isWardrobePreview && !isNpcPreview) return;
        // Phantasm points the camera at the front each time a view starts to draw.
        if (isNpcPreview) g_npcPreviewHeading = event->kind == PHANTASM_API::EventKind::Shown ? NpcPreviewHeading() : std::nullopt;
        switch (event->kind) {
        case PHANTASM_API::EventKind::Shown:
            if (isWardrobePreview) SendPreviewState("shown", event->imageUrl ? event->imageUrl : "");
            else SendNpcPreviewState("shown", event->imageUrl ? event->imageUrl : "");
            break;
        case PHANTASM_API::EventKind::Waiting:
            if (isWardrobePreview) SendPreviewState("waiting", {}, event->reason ? event->reason : "busy");
            else SendNpcPreviewState("waiting", {}, event->reason ? event->reason : "busy");
            break;
        case PHANTASM_API::EventKind::Ended:
            if (isWardrobePreview) {
                g_previewView = 0;
                SendPreviewState("ended", {}, event->reason ? event->reason : "unavailable");
            } else {
                g_npcPreviewView = 0;
                SendNpcPreviewState("ended", {}, event->reason ? event->reason : "unavailable");
            }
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

    // Preview actors are only ever disabled. Marking one as deleted frees it while the engine's movement jobs may still
    // be using it, which crashes the game (SkyrimSE.exe+0783642 on 1.6.1170).
    void DisablePreviewActor(RE::Actor& actor)
    {
        if (actor.IsDeleted() || actor.IsDisabled()) return;
        actor.Disable();
        SKSE::log::info("Disabled DummyOutfit preview actor {:08X}", actor.GetFormID());
    }

    // Hides the preview actor and keeps it for the next preview.
    void RetirePreviewActor()
    {
        const auto handle = g_previewActors[g_previewSex];
        const auto actor = handle.get();
        if (!actor) return;
        OutfitRuntime::ClearPreviewOutfit(actor->GetFormID());
        // Phantasm closes its view in a later game task, so let that run before the actor goes away.
        PostToGame([handle] {
            if (g_previewWanted && handle == g_previewActors[g_previewSex]) return;  // reopened meanwhile
            if (const auto retired = handle.get()) DisablePreviewActor(*retired);
        });
    }

    // The actor of the open preview. Its 3D may still be loading: Phantasm waits for it.
    RE::Actor* PreviewActor()
    {
        const auto actor = g_previewActors[g_previewSex].get();
        return actor && !actor->IsDeleted() ? actor.get() : nullptr;
    }

    // Null when the mod's esp is not enabled.
    RE::TESNPC* PreviewActorBase()
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        return data ? data->LookupForm<RE::TESNPC>(kPreviewActorLocalIds[g_previewSex], kPluginFile) : nullptr;
    }

    RE::Actor* AcquirePreviewActor()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* base = PreviewActorBase();
        if (!player || !data || !base || !player->GetParentCell()) return nullptr;

        // Keep the renderer actor in the loaded cell but far away horizontally. A vertical offset is resolved by the
        // movement controller back onto the ground beside the player.
        auto location = player->GetPosition();
        location.x += 5000.0F;
        location.y += 5000.0F;
        if (auto* existing = PreviewActor()) {
            if (existing->IsDisabled()) {
                // Moved while it has no 3D, so it is never seen beside the player.
                existing->MoveTo(player);
                ActorVirtuals::SetPosition(*existing, location, false);
                existing->Enable(false);
                existing->EnableAI(false);
                existing->SetCollision(false);
                SKSE::log::info("Reused DummyOutfit preview actor {:08X}", existing->GetFormID());
            }
            return existing;
        }
        // A mod can change the template's face, so the body takes its skin tone from there and not from our record.
        if (const auto* face = base->baseTemplateForm ? base->baseTemplateForm->As<RE::TESNPC>() : nullptr) {
            base->bodyTintColor = face->bodyTintColor;
        }
        const auto handle = data->CreateReferenceAtLocation(base, location, player->GetAngle(), player->GetParentCell(),
            player->GetWorldspace(), nullptr, nullptr, RE::ObjectRefHandle(), false, true);
        auto reference = handle.get();
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        if (!actor) {
            SKSE::log::warn("Could not create the DummyOutfit preview actor");
            return nullptr;
        }
        g_previewActors[g_previewSex] = actor->CreateRefHandle();
        // Reapply the off-scene transform without attaching a controller that can move it back into view.
        ActorVirtuals::SetPosition(*actor, location, false);
        actor->EnableAI(false);
        actor->SetCollision(false);
        actor->SetActivationBlocked(true);
        SKSE::log::info("Created DummyOutfit preview actor {:08X}", actor->GetFormID());
        return actor;
    }

    bool OpenWardrobePreview(RE::Actor* actor)
    {
        if (!g_phantasm || !actor) return false;
        PHANTASM_API::ViewId view = 0;
        const auto result = g_phantasm->OpenView(g_phantasmClient, "wardrobe", actor->GetFormID(), 512, 768,
            PHANTASM_API::Framing::Figure, &view);
        if (result != PHANTASM_API::Result::Ok) return false;
        g_previewView = view;
        // The outfit on the preview actor is a try-on: Phantasm need not keep each one in memory as their last look.
        g_phantasm->SetHint(view, "keepLook", "off");
        g_phantasm->SetHint(view, "pose", "classic");
        g_phantasm->SetHint(view, "lighting", "studio");
        g_phantasm->SetHint(view, "floor", "off");
        g_phantasm->SetHint(view, "backdrop", "transparent");
        SendPreviewState("opening");
        return true;
    }

    void ProcessPreviewOpen();

    void ApplyPreviewEquipment()
    {
        if (!g_previewWanted) return;
        auto* actor = PreviewActor();
        if (!g_previewView || !actor) {
            // The game can unload the actor while the wardrobe is open, which ends its view: start over.
            if (g_phantasm && g_previewView) g_phantasm->CloseView(g_previewView);
            g_previewView = 0;
            ProcessPreviewOpen();
            return;
        }
        OutfitRuntime::SetPreviewOutfit(actor->GetFormID(), g_previewEquipment);
        OutfitRuntime::RefreshActor(actor->GetFormID());
        // The view stays open, with its picture and camera. Models that are already loaded are swapped by now, so show
        // them at once; the page sends preview:refresh later for those that were still loading.
        g_phantasm->Refresh(g_previewView);
    }

    void ProcessPreviewOpen()
    {
        g_previewWanted = true;
        if (g_previewView) return;
        if (!g_phantasm) {
            SendPreviewState("unavailable", {}, "phantasm-not-installed");
            return;
        }
        auto* actor = AcquirePreviewActor();
        if (!actor) {
            SendPreviewState("unavailable", {}, PreviewActorBase() ? "preview-actor-unavailable" : "plugin-not-enabled");
            SKSE::log::warn("Preview actor {}:{:08X} is unavailable", kPluginFile, kPreviewActorLocalIds[g_previewSex]);
            return;
        }
        OutfitRuntime::SetPreviewOutfit(actor->GetFormID(), g_previewEquipment);
        OutfitRuntime::RefreshActor(actor->GetFormID());
        if (!OpenWardrobePreview(actor)) {
            g_previewWanted = false;
            RetirePreviewActor();
            SendPreviewState("unavailable", {}, "open-refused");
            SKSE::log::warn("Phantasm refused the player preview");
        }
    }

    void OnPreviewOpen(MAGELIGHT_API::ViewId, const char*, void*) { PostToGame(&ProcessPreviewOpen); }

    void ClosePreview()
    {
        g_previewWanted = false;
        if (g_phantasm && g_previewView) g_phantasm->CloseView(g_previewView);
        g_previewView = 0;
        RetirePreviewActor();
        SendPreviewState("idle");
    }

    void SetPreviewSex(PreviewSex sex)
    {
        if (sex == g_previewSex) return;
        if (g_phantasm && g_previewView) g_phantasm->CloseView(g_previewView);
        g_previewView = 0;
        RetirePreviewActor();
        g_previewSex = sex;
        if (g_previewWanted) ProcessPreviewOpen();
    }

    void OnPreviewSetSex(MAGELIGHT_API::ViewId, const char* argument, void*)
    {
        const auto parsed = nlohmann::json::parse(argument ? argument : "", nullptr, false);
        if (!parsed.is_object() || !parsed.contains("sex")) return;
        PostToGame([sex = parsed["sex"] == "male" ? kPreviewMale : kPreviewFemale] { SetPreviewSex(sex); });
    }

    void CloseNpcPreview()
    {
        if (g_phantasm && g_npcPreviewView) g_phantasm->CloseView(g_npcPreviewView);
        g_npcPreviewView = 0;
        SendNpcPreviewState("idle");
    }

    void OnPreviewClose(MAGELIGHT_API::ViewId, const char*, void*) { PostToGame(&ClosePreview); }

    void ProcessWardrobeClose()
    {
        ClosePreview();
        CloseNpcPreview();
        if (g_wardrobeView && g_magelight.v4()) {
            auto* ui = g_magelight.v4();
            if (ui->GetUIModeOwner() == g_magelight.id()) ui->ReleaseUIMode(g_magelight.id());
            ui->ShowView(g_wardrobeView, false);
        }
    }

    void OnWardrobeClose(MAGELIGHT_API::ViewId, const char*, void*) { PostToGame(&ProcessWardrobeClose); }

    // Runs on the game thread: see MagelightMod::acquire.
    void OnWardrobeHidden(MAGELIGHT_API::ViewId)
    {
        ClosePreview();
        CloseNpcPreview();
    }

    void OnPreviewOrbit(MAGELIGHT_API::ViewId, const char* argument, void*)
    {
        PostToGame([dx = ReadJsonNumber(argument, "dx"), dy = ReadJsonNumber(argument, "dy")] {
            if (g_phantasm && g_previewView) g_phantasm->Orbit(g_previewView, dx, dy);
        });
    }

    void OnPreviewRefresh(MAGELIGHT_API::ViewId, const char*, void*)
    {
        PostToGame([] {
            if (g_phantasm && g_previewView) g_phantasm->Refresh(g_previewView);
        });
    }

    void OnPreviewSetItems(MAGELIGHT_API::ViewId, const char* argument, void*)
    {
        PostToGame([items = ReadPreviewItems(argument)] {
            if (g_previewView && items == g_previewEquipment) return;
            g_previewEquipment = items;
            ApplyPreviewEquipment();
        });
    }

    std::string HexIndex(std::uint32_t value, int width)
    {
        std::ostringstream stream;
        stream << std::uppercase << std::hex << std::setfill('0') << std::setw(width) << value;
        return stream.str();
    }

    void OnVariantSlotsRequested(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        PostToGame([view, items = ReadPreviewItems(argument)] {
            const auto* preview = PreviewActor();
            const auto* player = RE::PlayerCharacter::GetSingleton();
            const auto* race = preview ? preview->GetRace() : player ? player->GetRace() : nullptr;
            if (!race || !g_magelight.v4()) return;
            auto slots = nlohmann::json::object();
            const auto masks = OutfitRuntime::DrawnSlots(items, *race);
            for (std::size_t index = 0; index < items.size(); ++index) {
                auto numbers = nlohmann::json::array();
                for (std::uint32_t bit = 0; bit < 32; ++bit) {
                    if ((masks[index] & (1u << bit)) != 0) numbers.push_back(30 + bit);
                }
                slots[HexIndex(items[index].armorId, 8)] = std::move(numbers);
            }
            g_magelight.v4()->InteropCall(view, "variant:slots", slots.dump().c_str());
        });
    }

    PluginInfo DescribePlugin(const RE::TESFile& file)
    {
        PluginInfo plugin;
        plugin.name = ToUtf8(file.GetFilename());
        if (file.IsLight()) {
            plugin.type = "ESL";
            plugin.loadOrder = "FE:" + HexIndex(file.GetSmallFileCompileIndex(), 3);
        } else {
            const auto extension = plugin.name.size() >= 4 ? plugin.name.substr(plugin.name.size() - 4) : std::string{};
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
        const auto mask = armor.GetSlotMask().underlying();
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
            { "name", ToUtf8(armor.GetName()) },
            { "formId", HexIndex(armor.GetFormID(), 8) },
            { "slot", GetPrimarySlot(armor) },
            { "type", GetArmorType(armor) },
            { "weight", armor.GetWeight() }
        };
    }

    std::optional<RE::FormID> ParseFormId(std::string_view text)
    {
        RE::FormID id = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), id, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) return std::nullopt;
        return id;
    }

    std::string JsonString(const nlohmann::json& object, const char* key)
    {
        const auto match = object.find(key);
        return match != object.end() && match->is_string() ? match->get<std::string>() : std::string{};
    }

    // Identifies a form independently of the load order.
    struct PortableId
    {
        std::string plugin;
        RE::FormID localId{ 0 };
    };

    bool IsGeneratedId(RE::FormID id) { return id >= 0xFF000000; }

    // The plugin whose load-order slot the ID uses. For injected records this is not the plugin that defines the form.
    std::string PluginOwningId(RE::FormID id)
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data || IsGeneratedId(id)) return {};
        const auto index = static_cast<std::uint8_t>(id >> 24);
        const auto* file = index == 0xFE
            ? data->LookupLoadedLightModByIndex(static_cast<std::uint16_t>((id >> 12) & 0xFFF))
            : data->LookupLoadedModByIndex(index);
        return file ? ToUtf8(file->GetFilename()) : std::string{};
    }

    std::optional<PortableId> ReadPortableId(const nlohmann::json& source, const char* pluginKey, const char* localKey, const char* formKey)
    {
        auto plugin = JsonString(source, pluginKey);
        if (const auto localId = ParseFormId(JsonString(source, localKey)); localId && !plugin.empty()) {
            return PortableId{ std::move(plugin), *localId & 0xFFFFFF };
        }

        // Runtime ID: sent by the UI for a newly added item, or read from a version 1 file.
        const auto id = ParseFormId(JsonString(source, formKey));
        if (!id || IsGeneratedId(*id)) return std::nullopt;
        const auto* form = RE::TESForm::LookupByID(*id);
        const auto* definingFile = form ? form->GetFile(0) : nullptr;
        // A saved plugin name that disagrees with the current form means the load order changed: trust the name.
        if (plugin.empty() || (definingFile && _stricmp(ToUtf8(definingFile->GetFilename()).c_str(), plugin.c_str()) == 0)) {
            plugin = PluginOwningId(*id);
        }
        if (plugin.empty()) return std::nullopt;
        return PortableId{ std::move(plugin), (*id >> 24) == 0xFE ? *id & 0xFFF : *id & 0xFFFFFF };
    }

    // Returns 0 while the plugin is not loaded. A non-zero ID does not imply that the form itself is loaded.
    RE::FormID ResolvePortableId(const PortableId& id)
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        const auto* file = FindPlugin(id.plugin);
        if (!file || file->compileIndex == 0xFF || (file->compileIndex == 0xFE && id.localId > 0xFFF)) return 0;
        return data->LookupFormID(id.localId, file->GetFilename());
    }

    // The UI needs a unique key for unresolved entries. It is deliberately not valid hex, so it never matches a form.
    std::string RuntimeKey(const PortableId& id, RE::FormID resolved)
    {
        return resolved ? HexIndex(resolved, 8) : "missing:" + id.plugin + "|" + HexIndex(id.localId, 3);
    }

    std::optional<nlohmann::json> NormalizeItem(const nlohmann::json& source)
    {
        const auto id = ReadPortableId(source, "plugin", "localId", "formId");
        if (!id) return std::nullopt;
        const auto resolved = ResolvePortableId(*id);
        const auto* armor = resolved ? RE::TESForm::LookupByID<RE::TESObjectARMO>(resolved) : nullptr;
        const bool available = IsCatalogArmor(armor);
        nlohmann::json item;
        if (available) {
            item = ArmorJson(*armor);
        } else {
            const auto weight = source.find("weight");
            item = {
                { "name", JsonString(source, "name") },
                { "formId", RuntimeKey(*id, 0) },
                { "slot", JsonString(source, "slot") },
                { "type", JsonString(source, "type") },
                { "weight", weight != source.end() && weight->is_number() ? weight->get<float>() : 0.0F }
            };
        }
        item["plugin"] = id->plugin;
        item["localId"] = HexIndex(id->localId, 3);
        item["available"] = available;
        if (const auto hidden = source.find("hidden"); hidden != source.end() && *hidden == true) item["hidden"] = true;
        if (const auto finger = RingModel::FingerFromKey(JsonString(source, "finger")); finger && JsonString(item, "slot") == "Ring") {
            item["finger"] = RingModel::FingerKey(*finger);
        }
        return item;
    }

    std::optional<nlohmann::json> NormalizeNpcIdentity(const nlohmann::json& source)
    {
        nlohmann::json npc = { { "available", true } };
        if (const auto id = ReadPortableId(source, "plugin", "localId", "formId")) {
            // Placed references may not be loaded yet, so only the plugin is required here.
            const auto resolved = ResolvePortableId(*id);
            npc["plugin"] = id->plugin;
            npc["localId"] = HexIndex(id->localId, 3);
            npc["formId"] = RuntimeKey(*id, resolved);
            npc["available"] = resolved != 0;
        } else if (const auto runtimeId = ParseFormId(JsonString(source, "formId"))) {
            // Generated references (FFxxxxxx) belong to no plugin; keep the runtime ID as is.
            npc["formId"] = HexIndex(*runtimeId, 8);
        } else {
            return std::nullopt;
        }
        npc["baseId"] = JsonString(source, "baseId");
        if (const auto base = ReadPortableId(source, "basePlugin", "baseLocalId", "baseId")) {
            const auto resolved = ResolvePortableId(*base);
            npc["basePlugin"] = base->plugin;
            npc["baseLocalId"] = HexIndex(base->localId, 3);
            npc["baseId"] = resolved ? HexIndex(resolved, 8) : "";
        }
        return npc;
    }

    // Runtime IDs are only meaningful for this session, so they are left out of the file.
    nlohmann::json StoredOutfits()
    {
        auto stored = g_outfits;
        stored["version"] = kOutfitFormatVersion;
        for (auto& outfit : stored["outfits"]) {
            for (auto& variant : outfit["variants"]) {
                for (auto& item : variant["items"]) {
                    item.erase("formId");
                    item.erase("available");
                }
            }
        }
        for (auto& npc : stored["managedNpcs"]) {
            npc.erase("available");
            if (npc.contains("localId")) npc.erase("formId");
            if (npc.contains("baseLocalId")) npc.erase("baseId");
        }
        return stored;
    }

    bool HasOutfitVariant(const nlohmann::json& outfits, std::string_view outfitName, std::string_view variantName)
    {
        for (const auto& outfit : outfits) {
            if (outfit.value("name", "") != outfitName) continue;
            for (const auto& variant : outfit["variants"]) {
                if (variant.value("name", "") == variantName) return true;
            }
        }
        return false;
    }

    // Clears assignments to outfits or variants that no longer exist, so that a later one with the same name is not
    // assigned by surprise.
    void ClearDanglingAssignments(nlohmann::json& data)
    {
        for (auto& npc : data["managedNpcs"]) {
            for (const auto context : OutfitRuntime::kAssignmentKeys) {
                auto& assignment = npc[context];
                if (!HasOutfitVariant(data["outfits"], JsonString(assignment, "outfit"), JsonString(assignment, "variant"))) {
                    assignment = { { "outfit", "" }, { "variant", "" } };
                }
            }
        }
    }

    nlohmann::json ValidateOutfits(const nlohmann::json& input)
    {
        nlohmann::json output = {
            { "enabled", true },
            { "outfits", nlohmann::json::array() },
            { "hoverPreview", false },
            { "showSlots", false },
            { "previewSex", "female" },
            { "managedNpcs", nlohmann::json::array() }
        };
        if (!input.is_object()) return output;
        if (input.contains("enabled") && input["enabled"].is_boolean()) output["enabled"] = input["enabled"];
        if (input.contains("hoverPreview") && input["hoverPreview"].is_boolean()) output["hoverPreview"] = input["hoverPreview"];
        if (input.contains("showSlots") && input["showSlots"].is_boolean()) output["showSlots"] = input["showSlots"];
        if (input.contains("previewSex") && input["previewSex"] == "male") output["previewSex"] = "male";
        std::unordered_set<std::string> npcIds;
        const auto managedNpcs = input.value("managedNpcs", nlohmann::json::array());
        if (managedNpcs.is_array()) for (const auto& sourceNpc : managedNpcs) {
            if (!sourceNpc.is_object()) continue;
            auto identity = NormalizeNpcIdentity(sourceNpc);
            if (!identity || !npcIds.insert(JsonString(*identity, "formId")).second || output["managedNpcs"].size() >= OutfitRuntime::kMaxManagedNpcs) continue;
            const bool enabled = !sourceNpc.contains("enabled") || !sourceNpc["enabled"].is_boolean() || sourceNpc["enabled"].get<bool>();
            auto npc = std::move(*identity);
            npc["name"] = sourceNpc.value("name", "Unnamed NPC");
            npc["enabled"] = enabled;
            for (const auto context : OutfitRuntime::kAssignmentKeys) {
                nlohmann::json assignment = { { "outfit", "" }, { "variant", "" } };
                if (sourceNpc.contains(context) && sourceNpc[context].is_object()) {
                    const auto& sourceAssignment = sourceNpc[context];
                    if (sourceAssignment.contains("outfit") && sourceAssignment["outfit"].is_string()) assignment["outfit"] = sourceAssignment["outfit"];
                    if (sourceAssignment.contains("variant") && sourceAssignment["variant"].is_string()) assignment["variant"] = sourceAssignment["variant"];
                }
                npc[context] = std::move(assignment);
            }
            output["managedNpcs"].push_back(std::move(npc));
        }
        if (!input.contains("outfits") || !input["outfits"].is_array()) return output;
        std::unordered_set<std::string> outfitNames;
        for (const auto& sourceOutfit : input["outfits"]) {
            if (!sourceOutfit.is_object() || !sourceOutfit.value("name", nlohmann::json{}).is_string()) continue;
            const auto name = sourceOutfit["name"].get<std::string>();
            if (!IsWardrobeName(name) || !outfitNames.insert(name).second || output["outfits"].size() >= OutfitRuntime::kMaxOutfits) continue;
            nlohmann::json outfit = { { "name", name }, { "variants", nlohmann::json::array() } };
            const auto variants = sourceOutfit.value("variants", nlohmann::json::array());
            std::unordered_set<std::string> variantNames;
            if (variants.is_array()) for (const auto& sourceVariant : variants) {
                if (!sourceVariant.is_object() || !sourceVariant.value("name", nlohmann::json{}).is_string()) continue;
                const auto variantName = sourceVariant["name"].get<std::string>();
                if (!IsWardrobeName(variantName) || !variantNames.insert(variantName).second || outfit["variants"].size() >= 50) continue;
                nlohmann::json variant = { { "name", variantName }, { "items", nlohmann::json::array() } };
                std::unordered_set<std::string> itemIds;
                const auto items = sourceVariant.value("items", nlohmann::json::array());
                if (items.is_array()) for (const auto& sourceItem : items) {
                    if (!sourceItem.is_object()) continue;
                    auto item = NormalizeItem(sourceItem);
                    if (item && itemIds.insert(JsonString(*item, "formId")).second) variant["items"].push_back(std::move(*item));
                }
                outfit["variants"].push_back(std::move(variant));
            }
            if (outfit["variants"].empty()) outfit["variants"].push_back({ { "name", "Default" }, { "items", nlohmann::json::array() } });
            output["outfits"].push_back(std::move(outfit));
        }
        ClearDanglingAssignments(output);
        return output;
    }

    bool SaveOutfits()
    {
        if (g_outfitSavingDisabled) {
            SKSE::log::error("Outfits were not saved: the existing file could not be backed up");
            return false;
        }
        const auto file = OutfitFile();
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        if (error) {
            SKSE::log::error("Could not create outfit directory: {}", error.message());
            return false;
        }
        const auto temporary = file.string() + ".tmp";
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            SKSE::log::error("Could not write outfit JSON");
            return false;
        }
        stream << StoredOutfits().dump(2) << '\n';
        stream.close();
        if (!stream) {
            SKSE::log::error("Could not finish writing outfit JSON; the previous file was kept");
            return false;
        }
        std::filesystem::copy_file(temporary, file, std::filesystem::copy_options::overwrite_existing, error);
        if (error) {
            SKSE::log::error("Could not replace outfit JSON: {}", error.message());
            return false;
        }
        std::filesystem::remove(temporary, error);
        return true;
    }

    // Never replaces an earlier backup unless asked to. On failure, saving stays off for this session.
    void BackupOutfits(const char* name, std::filesystem::copy_options options)
    {
        std::error_code error;
        std::filesystem::copy_file(OutfitFile(), OutfitFile().parent_path() / name, options, error);
        if (!error) return;
        g_outfitSavingDisabled = true;
        SKSE::log::error("Could not back up outfits.json as {}: {}", name, error.message());
    }

    void MigrateManagedNpcs()
    {
        std::ifstream stream(ManagedNpcsFile(), std::ios::binary);
        if (!stream) return;
        try {
            const auto parsed = nlohmann::json::parse(stream);
            if (parsed.is_array() && g_outfits["managedNpcs"].empty()) {
                auto combined = g_outfits;
                combined["managedNpcs"] = parsed;
                g_outfits = ValidateOutfits(combined);
                if (!SaveOutfits()) return;
                stream.close();
                std::error_code error;
                std::filesystem::remove(ManagedNpcsFile(), error);
                SKSE::log::info("Migrated {} managed NPC(s) into outfits.json", g_outfits["managedNpcs"].size());
            }
        } catch (const nlohmann::json::exception& error) {
            SKSE::log::warn("Ignoring invalid managed NPC JSON: {}", error.what());
        }
    }

    void LoadOutfits()
    {
        std::ifstream stream(OutfitFile(), std::ios::binary);
        if (!stream) return;
        try {
            const auto parsed = nlohmann::json::parse(stream);
            stream.close();
            const bool migrate = parsed.value("version", 1) < kOutfitFormatVersion;
            if (migrate) BackupOutfits("outfits.v1.backup.json", std::filesystem::copy_options::skip_existing);
            g_outfits = ValidateOutfits(parsed);
            SKSE::log::info("Loaded {} outfit(s) from JSON", g_outfits["outfits"].size());
            if (migrate && SaveOutfits()) SKSE::log::info("Migrated outfits.json to version {}", kOutfitFormatVersion);
        } catch (const nlohmann::json::exception& error) {
            SKSE::log::warn("Ignoring invalid outfit JSON: {}", error.what());
            BackupOutfits("outfits.invalid.json", std::filesystem::copy_options::overwrite_existing);
        }
    }

    void SendOutfits(MAGELIGHT_API::ViewId view)
    {
        if (!view || !g_magelight.v4()) return;
        auto state = g_outfits;
        state["revision"] = g_outfitsRevision;
        state["canShowOutfits"] = OutfitRuntime::CanShowOutfits();
        g_magelight.v4()->InteropCall(view, "outfits:state", state.dump().c_str());
    }

    void OnOutfitsRequested(MAGELIGHT_API::ViewId view, const char*, void*)
    {
        PostToGame([view] { SendOutfits(view); });
    }

    void RefreshNpcPreview()
    {
        if (!g_phantasm || !g_npcPreviewView) return;
        g_phantasm->Refresh(g_npcPreviewView);
        // A refresh draws the NPC the way they face now but leaves the camera where it was, so it is turned as much as
        // they turned in the meantime.
        const auto heading = NpcPreviewHeading();
        if (!g_npcPreviewHeading || !heading) return;
        const auto turn = std::remainder((*heading - *g_npcPreviewHeading) * 180.0F / std::numbers::pi_v<float>, 360.0F);
        if (g_phantasm->Orbit(g_npcPreviewView, turn, 0.0F) == PHANTASM_API::Result::Ok) g_npcPreviewHeading = heading;
    }

    // Dresses the managed actors after a change made in the interface, and shows it in the open NPC preview.
    void ApplyOutfits()
    {
        OutfitRuntime::Configure(g_outfits);
        OutfitRuntime::RefreshAll();
        RefreshNpcPreview();
    }

    void ProcessOutfitsSave(MAGELIGHT_API::ViewId view, const std::string& argument)
    {
        try {
            const auto parsed = nlohmann::json::parse(argument, nullptr, false);
            if (parsed.is_discarded()) return;
            if (parsed.is_object() && parsed.value("revision", 0) != g_outfitsRevision) return;
            g_outfits = ValidateOutfits(parsed);
            SaveOutfits();
            SendOutfits(view);
            ApplyOutfits();
        } catch (const nlohmann::json::exception& error) {
            SKSE::log::warn("Ignoring invalid outfit update from UI: {}", error.what());
        }
    }

    void OnOutfitsSaved(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        PostToGame([view, text = std::string(argument ? argument : "")] { ProcessOutfitsSave(view, text); });
    }

    nlohmann::json AttributeJson(RE::ActorValueOwner& owner, RE::ActorValue value)
    {
        const auto current = (std::max)(0.0F, owner.GetActorValue(value));
        const auto maximum = (std::max)(current, owner.GetPermanentActorValue(value));
        return { { "current", static_cast<int>(std::lround(current)) }, { "maximum", static_cast<int>(std::lround(maximum)) } };
    }

    nlohmann::json NearbyNpcJson(RE::Actor& actor, float distanceMeters)
    {
        const auto* base = actor.GetActorBase();
        const auto* race = actor.GetRace();
        auto* owner = actor.AsActorValueOwner();
        const auto name = ToUtf8(actor.GetDisplayFullName());
        nlohmann::json npc = {
            { "formId", HexIndex(actor.GetFormID(), 8) },
            { "baseId", base ? HexIndex(base->GetFormID(), 8) : "" },
            { "name", name.empty() ? "Unnamed NPC" : name },
            { "title", "Nearby NPC" },
            { "distance", std::round(distanceMeters * 10.0F) / 10.0F },
            { "race", race ? ToUtf8(race->GetFullName()) : "Unknown" },
            { "gender", base && static_cast<std::underlying_type_t<RE::SEX>>(base->GetSex()) == 1 ? "Female" : "Male" },
            { "level", actor.GetLevel() },
            { "className", "NPC" },
            { "faction", "Unknown" }
        };
        if (owner) {
            npc["health"] = AttributeJson(*owner, RE::ActorValue::kHealth);
            npc["stamina"] = AttributeJson(*owner, RE::ActorValue::kStamina);
            npc["magicka"] = AttributeJson(*owner, RE::ActorValue::kMagicka);
            npc["skills"] = nlohmann::json::array({
                { { "name", "One-Handed" }, { "value", static_cast<int>(std::lround(owner->GetActorValue(RE::ActorValue::kOneHanded))) } },
                { { "name", "Two-Handed" }, { "value", static_cast<int>(std::lround(owner->GetActorValue(RE::ActorValue::kTwoHanded))) } },
                { { "name", "Archery" }, { "value", static_cast<int>(std::lround(owner->GetActorValue(RE::ActorValue::kArchery))) } },
                { { "name", "Sneak" }, { "value", static_cast<int>(std::lround(owner->GetActorValue(RE::ActorValue::kSneak))) } },
                { { "name", "Speech" }, { "value", static_cast<int>(std::lround(owner->GetActorValue(RE::ActorValue::kSpeech))) } }
            });
        }
        return npc;
    }

    bool IsPreviewDummy(const RE::Actor& actor)
    {
        const auto* base = actor.GetActorBase();
        const auto* source = base ? base->GetFile(0) : nullptr;
        return source && _stricmp(source->GetFilename().data(), kPluginFile.data()) == 0 &&
            std::ranges::find(kPreviewActorLocalIds, base->GetLocalFormID()) != kPreviewActorLocalIds.end();
    }

    // Adopts one of the preview actors stored in the loaded game, one per sex so that saves never gain more, and
    // disables the rest: earlier versions could leave several.
    void RemoveStalePreviewDummies()
    {
        g_previewActors.fill({});
        std::vector<RE::FormID> stale;
        {
            const auto& [forms, lock] = RE::TESForm::GetAllForms();
            const RE::BSReadLockGuard guard{ lock };
            if (!forms) return;
            for (const auto& [id, form] : *forms) {
                if (!IsGeneratedId(id) || !form) continue;
                const auto* actor = form->As<RE::Actor>();
                if (actor && IsPreviewDummy(*actor)) stale.push_back(id);
            }
        }
        for (const auto id : stale) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
            if (!actor || actor->IsDeleted()) continue;
            DisablePreviewActor(*actor);
            auto& adopted = g_previewActors[actor->GetActorBase()->GetLocalFormID() == kPreviewActorLocalIds[kPreviewMale] ? kPreviewMale : kPreviewFemale];
            if (!adopted) adopted = actor->CreateRefHandle();
        }
        if (!stale.empty()) SKSE::log::info("Found {} stored DummyOutfit reference(s)", stale.size());
    }

    // Catches stale actors that only appear when their cell attaches.
    class PreviewDummyCleanupSink final : public RE::BSTEventSink<RE::TESCellAttachDetachEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(const RE::TESCellAttachDetachEvent* event, RE::BSTEventSource<RE::TESCellAttachDetachEvent>*) override
        {
            if (!event || !event->attached || !event->reference) return RE::BSEventNotifyControl::kContinue;
            auto* actor = event->reference->As<RE::Actor>();
            if (!actor || !IsPreviewDummy(*actor)) return RE::BSEventNotifyControl::kContinue;
            // The current actor also attaches, before its handle is stored; by the time this runs it is known.
            PostToGame([handle = actor->CreateRefHandle()] {
                if (std::ranges::find(g_previewActors, handle) != g_previewActors.end()) return;
                if (const auto stale = handle.get()) DisablePreviewActor(*stale);
            });
            return RE::BSEventNotifyControl::kContinue;
        }
    } g_previewDummyCleanupSink;

    void RegisterPreviewDummyCleanup()
    {
        if (auto* source = RE::ScriptEventSourceHolder::GetSingleton()) {
            source->AddEventSink<RE::TESCellAttachDetachEvent>(&g_previewDummyCleanupSink);
        }
    }

    bool UsesCharacterSkeleton(const RE::TESRace& race)
    {
        for (const auto& model : race.skeletonModels) {
            const auto* path = model.GetModel();
            if (!path || !path[0]) continue;
            std::string normalized(path);
            std::ranges::transform(normalized, normalized.begin(), [](unsigned char value) {
                return static_cast<char>(std::tolower(value));
            });
            std::ranges::replace(normalized, '/', '\\');
            if (normalized.contains("actors\\character\\")) return true;
        }
        return false;
    }

    bool IsHumanoidRace(const RE::TESRace* race, std::uint32_t depth = 0)
    {
        if (!race || depth >= 8) return false;
        const auto& flags = race->data.flags;
        if (flags.all(RE::RACE_DATA::Flag::kPlayable)) return true;
        const bool hasFace = flags.all(RE::RACE_DATA::Flag::kFaceGenHead);
        const bool hasNpcCapabilities = flags.any(
            RE::RACE_DATA::Flag::kAllowPCDialogue,
            RE::RACE_DATA::Flag::kCanPickupItems,
            RE::RACE_DATA::Flag::kCanDualWield);
        if (hasFace && (UsesCharacterSkeleton(*race) || hasNpcCapabilities)) return true;
        return IsHumanoidRace(race->armorParentRace, depth + 1) || IsHumanoidRace(race->morphRace, depth + 1);
    }

    // Written by the Export button in the menu of Skyrim Outfit System SE.
    std::filesystem::path LegacyExportFile()
    {
        return OutfitFile().parent_path().parent_path() / "OutfitSystemData.json";
    }

    // The original stores characters by their ID in the load order of the time of the export.
    std::optional<nlohmann::json> FindLegacyCharacter(std::uint32_t exportedId)
    {
        constexpr std::uint32_t kOfficialPlugins = 5;  // Skyrim.esm, Update.esm and the three DLCs, always in this order
        auto* data = RE::TESDataHandler::GetSingleton();
        auto formId = exportedId;
        if (data && !IsGeneratedId(exportedId) && (exportedId >> 24) >= kOfficialPlugins) {
            const bool light = (exportedId >> 24) == 0xFE;
            std::vector<RE::FormID> candidates;
            const auto consider = [&](RE::FormID id) {
                const auto* form = RE::TESForm::LookupByID(id);
                const auto* candidate = form ? form->As<RE::Actor>() : nullptr;
                if (candidate && IsHumanoidRace(candidate->GetRace()) && !IsPreviewDummy(*candidate)) candidates.push_back(id);
            };
            if (light) {
                for (RE::FormID index = 0; index <= 0xFFF; ++index) consider(0xFE000000 | (index << 12) | (exportedId & 0xFFF));
            } else {
                for (RE::FormID index = kOfficialPlugins; index < 0xFE; ++index) consider((index << 24) | (exportedId & 0xFFFFFF));
            }
            const auto closest = LegacyImport::ClosestCharacter(exportedId, candidates);
            if (!closest) return std::nullopt;
            formId = *closest;
        }
        const auto* form = RE::TESForm::LookupByID(formId);
        const auto* actor = form ? form->As<RE::Actor>() : nullptr;
        // Only an official character may be missing here: it has no form while it is not loaded.
        if (form ? !actor : IsGeneratedId(formId)) return std::nullopt;
        const auto* base = actor ? actor->GetActorBase() : nullptr;
        auto npc = NormalizeNpcIdentity({
            { "formId", HexIndex(formId, 8) },
            { "baseId", base ? HexIndex(base->GetFormID(), 8) : "" }
        });
        if (!npc || JsonString(*npc, "formId") != HexIndex(formId, 8)) return std::nullopt;
        const auto name = actor ? ToUtf8(const_cast<RE::Actor*>(actor)->GetDisplayFullName()) : std::string{};
        (*npc)["name"] = formId == 0x14 ? "Player" : name.empty() ? "NPC " + HexIndex(formId, 8) : name;
        return npc;
    }

    std::optional<LegacyImport::Result> ReadLegacyExport()
    {
        try {
            std::ifstream stream(LegacyExportFile(), std::ios::binary);
            return LegacyImport::Merge(nlohmann::json::parse(stream), g_outfits, &FindLegacyCharacter);
        } catch (const nlohmann::json::exception& error) {
            SKSE::log::warn("Could not read OutfitSystemData.json: {}", error.what());
            return std::nullopt;
        }
    }

    nlohmann::json LegacyCounts(const LegacyImport::Result& result)
    {
        return {
            { "outfits", result.outfits }, { "existingOutfits", result.existingOutfits }, { "skippedOutfits", result.skippedOutfits },
            { "characters", result.characters }, { "movedCharacters", result.movedCharacters }, { "existingCharacters", result.existingCharacters },
            { "skippedCharacters", result.skippedCharacters }
        };
    }

    void SendLegacyState(MAGELIGHT_API::ViewId view, const char* status, const std::optional<LegacyImport::Result>& result,
        const std::string& backup = {})
    {
        nlohmann::json state = { { "status", status } };
        if (result) state.update(LegacyCounts(*result));
        if (!backup.empty()) state["backup"] = backup;
        if (g_magelight.v4()) g_magelight.v4()->InteropCall(view, "legacy:state", state.dump().c_str());
    }

    void OnLegacyRequested(MAGELIGHT_API::ViewId view, const char*, void*)
    {
        PostToGame([view] {
            std::error_code error;
            if (!std::filesystem::exists(LegacyExportFile(), error)) {
                SendLegacyState(view, "none", std::nullopt);
                return;
            }
            const auto result = ReadLegacyExport();
            SendLegacyState(view, result ? "ready" : "unreadable", result);
        });
    }

    // The name of the copy: empty when there is no outfits.json yet, nothing when it could not be made.
    std::optional<std::string> BackupBeforeImport()
    {
        std::error_code error;
        if (!std::filesystem::exists(OutfitFile(), error)) {
            if (error) return std::nullopt;
            return std::string{};
        }
        // Numbered, so that a second import does not replace the copy made before the first.
        for (int number = 1; number < 1000; ++number) {
            auto name = std::format("outfits.before-import-{}.json", number);
            const auto backup = OutfitFile().parent_path() / name;
            if (std::filesystem::exists(backup, error)) continue;
            if (!std::filesystem::copy_file(OutfitFile(), backup, error) || error) return std::nullopt;
            return name;
        }
        return std::nullopt;
    }

    void OnLegacyImport(MAGELIGHT_API::ViewId view, const char*, void*)
    {
        PostToGame([view] {
            const auto result = ReadLegacyExport();
            if (!result) {
                SendLegacyState(view, "unreadable", std::nullopt);
                return;
            }
            const auto previous = g_outfits;
            const auto backup = BackupBeforeImport();
            if (!backup) {
                SKSE::log::error("Nothing was imported: outfits.json could not be backed up");
                SendLegacyState(view, "failed", std::nullopt);
                return;
            }
            g_outfits = ValidateOutfits(result->data);
            if (!SaveOutfits()) {
                g_outfits = previous;
                SendLegacyState(view, "failed", std::nullopt);
                return;
            }
            ++g_outfitsRevision;
            SKSE::log::info("Imported from Skyrim Outfit System: {}", LegacyCounts(*result).dump());
            SendOutfits(view);
            SendLegacyState(view, "imported", result, *backup);
            ApplyOutfits();
        });
    }

    void ProcessNearbyNpcsRequest(void* user)
    {
        std::unique_ptr<NearbyNpcsRequest> request(static_cast<NearbyNpcsRequest*>(user));
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* processLists = RE::ProcessLists::GetSingleton();
        std::vector<nlohmann::json> nearbyNpcs;
        std::vector<RE::FormID> portraitActors;
        const auto portraitGeneration = ++g_npcPortraitGeneration;
        if (player && processLists) {
            // The player comes first and is always listed, whatever the radius.
            auto playerJson = NearbyNpcJson(*player, 0.0F);
            playerJson["title"] = "Player";
            nearbyNpcs.push_back(std::move(playerJson));
            portraitActors.push_back(player->GetFormID());
            const auto playerPosition = player->GetPosition();
            constexpr float kGameUnitsPerMeter = 70.0F;
            processLists->ForAllActors([&](RE::Actor* actor) {
                if (!actor || actor == player || ActorVirtuals::IsDead(*actor) || !IsHumanoidRace(actor->GetRace()) || !actor->GetActorBase() || IsPreviewDummy(*actor)) return RE::BSContainer::ForEachResult::kContinue;
                // The process lists keep actors that went indoors or were unloaded; those cannot be drawn.
                if (!actor->Is3DLoaded() || actor->IsDisabled()) return RE::BSContainer::ForEachResult::kContinue;
                const auto distanceMeters = actor->GetPosition().GetDistance(playerPosition) / kGameUnitsPerMeter;
                if (distanceMeters > request->radiusMeters) return RE::BSContainer::ForEachResult::kContinue;
                nearbyNpcs.push_back(NearbyNpcJson(*actor, distanceMeters));
                portraitActors.push_back(actor->GetFormID());
                return nearbyNpcs.size() >= 50 ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
            });
            std::ranges::sort(nearbyNpcs.begin() + 1, nearbyNpcs.end(), {}, [](const nlohmann::json& npc) { return npc["distance"].get<float>(); });
        }
        nlohmann::json npcs = nearbyNpcs;
        if (g_magelight.v4()) g_magelight.v4()->InteropCall(request->view, "npcs:nearby", npcs.dump().c_str());
        constexpr std::size_t kMaxNpcPortraits = 20;
        for (std::size_t index = 0; index < portraitActors.size() && index < kMaxNpcPortraits; ++index) {
            RequestNpcPortrait(request->view, portraitActors[index], portraitGeneration);
        }
        SKSE::log::info("Sent {} nearby NPC(s) within {:.0f} meters", npcs.size(), request->radiusMeters);
    }

    void ProcessAddNpcRequest(void* user)
    {
        std::unique_ptr<AddNpcRequest> request(static_cast<AddNpcRequest*>(user));
        auto* form = RE::TESForm::LookupByID(request->formId);
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        if (!actor || !actor->GetActorBase()) {
            SKSE::log::warn("Could not add NPC {:08X}: actor reference is unavailable", request->formId);
            return;
        }
        auto& managedNpcs = g_outfits["managedNpcs"];
        const auto exists = std::ranges::any_of(managedNpcs, [&](const nlohmann::json& npc) {
            return npc.value("formId", "") == HexIndex(request->formId, 8);
        });
        if (!exists) {
            const auto name = ToUtf8(actor->GetDisplayFullName());
            auto npc = NormalizeNpcIdentity({
                { "formId", HexIndex(request->formId, 8) },
                { "baseId", HexIndex(actor->GetActorBase()->GetFormID(), 8) }
            });
            if (!npc) return;
            // The file is shared by every save, so the player's entry is not named after one character.
            (*npc)["name"] = actor->IsPlayerRef() ? "Player" : name.empty() ? "Unnamed NPC" : name;
            (*npc)["enabled"] = true;
            for (const auto context : OutfitRuntime::kAssignmentKeys) {
                (*npc)[context] = { { "outfit", "" }, { "variant", "" } };
            }
            managedNpcs.push_back(std::move(*npc));
            SaveOutfits();
            SendOutfits(request->view);
            ApplyOutfits();
            SKSE::log::info("Added NPC {:08X} to managed NPCs", request->formId);
        }
    }

    void ProcessRemoveNpcRequest(void* user)
    {
        std::unique_ptr<RemoveNpcRequest> request(static_cast<RemoveNpcRequest*>(user));
        auto& managedNpcs = g_outfits["managedNpcs"];
        const auto& formId = request->formId;
        for (auto iterator = managedNpcs.begin(); iterator != managedNpcs.end(); ++iterator) {
            if (iterator->value("formId", "") != formId) continue;
            const auto name = iterator->value("name", "Unnamed NPC");
            managedNpcs.erase(iterator);
            SaveOutfits();
            SendOutfits(request->view);
            ApplyOutfits();
            SKSE::log::info("Removed NPC '{}' ({}) from managed NPCs", name, formId);
            return;
        }
        SendOutfits(request->view);
    }

    void ProcessUpdateNpcRequest(void* user)
    {
        std::unique_ptr<NpcUpdateRequest> request(static_cast<NpcUpdateRequest*>(user));
        const auto& formId = request->formId;
        for (auto& npc : g_outfits["managedNpcs"]) {
            if (npc.value("formId", "") != formId) continue;
            if (request->hasEnabled) npc["enabled"] = request->enabled;
            const bool clears = request->outfit.empty() && request->variant.empty();
            if (request->hasAssignment && (clears || HasOutfitVariant(g_outfits["outfits"], request->outfit, request->variant))) {
                npc[request->context] = { { "outfit", request->outfit }, { "variant", request->variant } };
            }
            SaveOutfits();
            SendOutfits(request->view);
            ApplyOutfits();
            return;
        }
    }

    void ProcessNpcPreviewRequest(void* user)
    {
        std::unique_ptr<NpcPreviewRequest> request(static_cast<NpcPreviewRequest*>(user));
        auto* form = RE::TESForm::LookupByID(request->formId);
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        if (!g_phantasm || !actor || IsPreviewDummy(*actor)) {
            SendNpcPreviewState("unavailable", {}, "actor-unavailable");
            return;
        }
        PHANTASM_API::ViewId view = 0;
        const auto result = g_phantasm->OpenView(g_phantasmClient, "nearby-npc", actor->GetFormID(), 512, 768,
            PHANTASM_API::Framing::Figure, &view);
        if (result != PHANTASM_API::Result::Ok) {
            SendNpcPreviewState("unavailable", {}, "open-refused");
            SKSE::log::warn("Phantasm refused the NPC preview ({})", static_cast<int>(result));
            return;
        }
        g_npcPreviewView = view;
        g_npcPreviewActor = actor->GetFormID();
        g_npcPreviewHeading.reset();
        g_phantasm->SetHint(view, "pose", "classic");
        g_phantasm->SetHint(view, "lighting", "studio");
        g_phantasm->SetHint(view, "floor", "off");
        g_phantasm->SetHint(view, "backdrop", "transparent");
        SendNpcPreviewState("opening");
    }

    void OnNearbyNpcsRequested(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        const auto radius = std::clamp(ReadJsonNumber(argument, "radius"), 1.0F, 60.0F);
        auto* request = new NearbyNpcsRequest{ view, radius > 0.0F ? radius : 15.0F };
        if (g_magelight.v4()->PostGameTask(&ProcessNearbyNpcsRequest, request) != MAGELIGHT_API::Result::Ok) {
            delete request;
            SKSE::log::error("Could not schedule nearby NPC scan");
        }
    }

    bool ReadRequestedFormId(const char* argument, RE::FormID& formId)
    {
        const auto text = argument ? std::string_view(argument) : std::string_view{};
        const auto marker = text.find("\"formId\"");
        const auto colon = marker == std::string_view::npos ? std::string_view::npos : text.find(':', marker);
        const auto begin = colon == std::string_view::npos ? std::string_view::npos : text.find('"', colon);
        const auto end = begin == std::string_view::npos ? std::string_view::npos : text.find('"', begin + 1);
        std::uint32_t value = 0;
        if (end == std::string_view::npos || std::from_chars(text.data() + begin + 1, text.data() + end, value, 16).ec != std::errc{}) return false;
        formId = value;
        return true;
    }

    void OnNpcPreviewOpened(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        RE::FormID formId = 0;
        if (!ReadRequestedFormId(argument, formId)) {
            SendNpcPreviewState("unavailable", {}, "invalid-actor");
            return;
        }
        auto* request = new NpcPreviewRequest{ view, formId };
        if (g_magelight.v4()->PostGameTask(&ProcessNpcPreviewRequest, request) != MAGELIGHT_API::Result::Ok) {
            delete request;
            SendNpcPreviewState("unavailable", {}, "request-failed");
        }
    }

    void OnNpcPreviewClosed(MAGELIGHT_API::ViewId, const char*, void*) { PostToGame(&CloseNpcPreview); }

    void OnNpcPreviewRefresh(MAGELIGHT_API::ViewId, const char*, void*) { PostToGame(&RefreshNpcPreview); }

    void OnNpcPreviewOrbit(MAGELIGHT_API::ViewId, const char* argument, void*)
    {
        PostToGame([dx = ReadJsonNumber(argument, "dx"), dy = ReadJsonNumber(argument, "dy")] {
            if (g_phantasm && g_npcPreviewView) g_phantasm->Orbit(g_npcPreviewView, dx, dy);
        });
    }

    void OnNpcAdded(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        RE::FormID formId = 0;
        if (!ReadRequestedFormId(argument, formId)) {
            SKSE::log::warn("Ignoring invalid NPC add request");
            return;
        }
        auto* request = new AddNpcRequest{ view, formId };
        if (g_magelight.v4()->PostGameTask(&ProcessAddNpcRequest, request) != MAGELIGHT_API::Result::Ok) {
            delete request;
            SKSE::log::error("Could not schedule NPC add request");
        }
    }

    void OnNpcRemoved(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        const auto parsed = nlohmann::json::parse(argument ? argument : "", nullptr, false);
        const auto formId = parsed.is_object() ? JsonString(parsed, "formId") : std::string{};
        if (formId.empty()) {
            SKSE::log::warn("Ignoring invalid NPC remove request");
            return;
        }
        auto* request = new RemoveNpcRequest{ view, formId };
        if (g_magelight.v4()->PostGameTask(&ProcessRemoveNpcRequest, request) != MAGELIGHT_API::Result::Ok) {
            delete request;
            SKSE::log::error("Could not schedule NPC remove request");
        }
    }

    void OnNpcUpdated(MAGELIGHT_API::ViewId view, const char* argument, void*)
    {
        const auto parsed = nlohmann::json::parse(argument ? argument : "", nullptr, false);
        const auto formId = parsed.is_object() ? JsonString(parsed, "formId") : std::string{};
        if (formId.empty()) {
            SKSE::log::warn("Ignoring invalid NPC update request");
            return;
        }
        auto* request = new NpcUpdateRequest{ view, formId };
        if (parsed.contains("enabled") && parsed["enabled"].is_boolean()) {
            request->hasEnabled = true;
            request->enabled = parsed["enabled"].get<bool>();
        }
        for (const auto context : OutfitRuntime::kAssignmentKeys) {
            if (!parsed.contains(context) || !parsed[context].is_object()) continue;
            const auto& assignment = parsed[context];
            if (assignment.contains("outfit") && assignment["outfit"].is_string() && assignment.contains("variant") && assignment["variant"].is_string()) {
                request->hasAssignment = true;
                request->context = context;
                request->outfit = assignment["outfit"].get<std::string>();
                request->variant = assignment["variant"].get<std::string>();
                break;
            }
        }
        if (!request->hasEnabled && !request->hasAssignment) {
            delete request;
            return;
        }
        if (g_magelight.v4()->PostGameTask(&ProcessUpdateNpcRequest, request) != MAGELIGHT_API::Result::Ok) {
            delete request;
            SKSE::log::error("Could not schedule NPC update request");
        }
    }

    std::vector<ArmorInfo> GetPluginArmors(std::string_view pluginName)
    {
        std::vector<ArmorInfo> items;
        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        const auto* plugin = FindPlugin(pluginName);
        if (!dataHandler || !plugin) return items;

        for (const auto* armor : dataHandler->GetFormArray<RE::TESObjectARMO>()) {
            if (!IsCatalogArmor(armor)) continue;
            if (armor->GetFile(0) != plugin) continue;

            items.push_back({
                ToUtf8(armor->GetName()),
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
            const auto match = pluginIndexes.find(ToUtf8(source->GetFilename()));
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
        MigrateManagedNpcs();
        RemoveStalePreviewDummies();
        RegisterPreviewDummyCleanup();
        OutfitRuntime::Configure(g_outfits);
        OutfitRuntime::InitializeEvents();
        OutfitRuntime::RefreshAll();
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
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "legacy:request", &OnLegacyRequested, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "legacy:import", &OnLegacyImport, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "npcs:request", &OnNearbyNpcsRequested, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "npcs:add", &OnNpcAdded, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "npcs:remove", &OnNpcRemoved, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "npcs:update", &OnNpcUpdated, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "npcs:preview-open", &OnNpcPreviewOpened, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "npcs:preview-close", &OnNpcPreviewClosed, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "npcs:preview-refresh", &OnNpcPreviewRefresh, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "npcs:preview-orbit", &OnNpcPreviewOrbit, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:open", &OnPreviewOpen, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:close", &OnPreviewClose, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:orbit", &OnPreviewOrbit, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:refresh", &OnPreviewRefresh, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:set-items", &OnPreviewSetItems, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "variant:slots-request", &OnVariantSlotsRequested, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "preview:set-sex", &OnPreviewSetSex, nullptr);
        g_magelight.v4()->RegisterJSListenerEx(g_wardrobeView, "wardrobe:close", &OnWardrobeClose, nullptr);
        g_magelight.onClose(g_wardrobeView, &OnWardrobeHidden);
        SendPluginList(g_wardrobeView);
        SendOutfits(g_wardrobeView);
        InitializePhantasm();
        SKSE::log::info("Sent loaded plugin list to Magelight view {}", g_wardrobeView);
    }

    // Documents/My Games/Skyrim Special Edition/SKSE/SkyrimOutfitSystemRemake.log
    void InitializeLog()
    {
        const auto directory = SKSE::log::log_directory();
        if (!directory) return;
        try {
            auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((*directory / "SkyrimOutfitSystemRemake.log").string(), true);
            auto logger = std::make_shared<spdlog::logger>("SkyrimOutfitSystemRemake", std::move(sink));
            logger->set_level(spdlog::level::info);
            logger->flush_on(spdlog::level::info);
            logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [%t] %v");
            spdlog::set_default_logger(std::move(logger));
        } catch (const std::exception&) {
            // The plugin works without a log, for example when the Documents folder is read-only.
        }
    }

    void OnSKSEMessage(SKSE::MessagingInterface::Message* message)
    {
        if (!message) return;
        if (message->type == SKSE::MessagingInterface::kDataLoaded) {
            InitializeMagelight();
        } else if (message->type == SKSE::MessagingInterface::kPostLoadGame || message->type == SKSE::MessagingInterface::kNewGame) {
            RemoveStalePreviewDummies();
            OutfitRuntime::Configure(g_outfits);
            OutfitRuntime::RefreshAll();
        }
    }
}

SKSEPluginInfo(
    .Version = REL::Version{ 0, 3, 0, 0 },
    .Name = "SkyrimOutfitSystemRemake",
    .Author = "Albert",
    .SupportEmail = ""
)

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    InitializeLog();
    SKSE::Init(skse);
    SKSE::log::info("SkyrimOutfitSystemRemake 0.3.0 loading on Skyrim {}", REL::Module::get().version().string("."));
    OutfitRuntime::InstallHooks();
    SKSE::GetMessagingInterface()->RegisterListener(OnSKSEMessage);
    return true;
}
