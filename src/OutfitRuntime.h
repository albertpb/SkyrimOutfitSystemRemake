#pragma once

#include <nlohmann/json_fwd.hpp>
#include <array>
#include <cstdint>
#include <vector>

namespace OutfitRuntime
{
    // The outfits a managed actor can be given, by their key in outfits.json. "global" goes over any of the others.
    inline constexpr std::array kAssignmentKeys{ "global", "world", "town", "cities", "dungeons", "combat" };

    void InstallHooks();
    void InitializeEvents();
    void Configure(const nlohmann::json& data);
    void RefreshAll();
    void SetPreviewOutfit(std::uint32_t actorId, const std::vector<std::uint32_t>& armorIds);
    void ClearPreviewOutfit(std::uint32_t actorId);
    void RefreshActor(std::uint32_t actorId);
}
