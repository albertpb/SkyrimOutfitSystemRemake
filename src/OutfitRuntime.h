#pragma once

#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <vector>

namespace OutfitRuntime
{
    void InstallHooks();
    void InitializeEvents();
    void Configure(const nlohmann::json& data);
    void RefreshAll();
    void SetPreviewOutfit(std::uint32_t actorId, const std::vector<std::uint32_t>& armorIds);
    void ClearPreviewOutfit(std::uint32_t actorId);
    void RefreshActor(std::uint32_t actorId);
}
