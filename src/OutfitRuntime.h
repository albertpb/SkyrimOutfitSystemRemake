#pragma once

#include <nlohmann/json_fwd.hpp>
#include <array>
#include <cstdint>
#include <vector>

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

    void InstallHooks();
    void InitializeEvents();
    void Configure(const nlohmann::json& data);
    void RefreshAll();
    void SetPreviewOutfit(std::uint32_t actorId, const std::vector<std::uint32_t>& armorIds);
    void ClearPreviewOutfit(std::uint32_t actorId);
    void RefreshActor(std::uint32_t actorId);
}
