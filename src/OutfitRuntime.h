#pragma once

#include <nlohmann/json_fwd.hpp>

#include "RingModel.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace RE
{
    class TESRace;
}

namespace OutfitRuntime
{
    // The outfits a managed actor can be given, by their key in outfits.json. "global" goes over any of the others.
    // The Snow and Rain ones replace the one of the same place in that weather.
    inline constexpr std::array kAssignmentKeys{
        "global", "combat",
        "world", "worldSnow", "worldRain",
        "town", "townSnow", "townRain",
        "cities", "citiesSnow", "citiesRain",
        "dungeons", "dungeonsSnow", "dungeonsRain"
    };

    inline constexpr std::size_t kMaxOutfits = 500;
    inline constexpr std::size_t kMaxManagedNpcs = 500;

    struct PreviewItem
    {
        std::uint32_t armorId{ 0 };
        std::optional<RingModel::Finger> finger;

        bool operator==(const PreviewItem&) const = default;
    };

    void InstallHooks();
    // False when the hooks that draw the outfits could not be installed, usually because of another mod.
    bool CanShowOutfits();
    void InitializeEvents();
    void Configure(const nlohmann::json& data);
    void RefreshAll();
    void SetPreviewOutfit(std::uint32_t actorId, const std::vector<PreviewItem>& items);
    // The body slots each item is drawn in when they are worn together, as a mask; 0 for those that are not drawn.
    std::vector<std::uint32_t> DrawnSlots(const std::vector<PreviewItem>& items, const RE::TESRace& race);
    void ClearPreviewOutfit(std::uint32_t actorId);
    void RefreshActor(std::uint32_t actorId);
}
