#pragma once

#include <nlohmann/json.hpp>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// Converts the file that the Export button of Skyrim Outfit System SE writes. No game code here.
namespace LegacyImport
{
    struct Result
    {
        nlohmann::json data;  // the current outfits.json data with the imported entries added
        int outfits{ 0 };
        int existingOutfits{ 0 };  // already here with the same items, so not added again
        int skippedOutfits{ 0 };   // over the limit
        int characters{ 0 };
        int movedCharacters{ 0 };  // of those, found at another place in the load order
        int existingCharacters{ 0 };  // already managed, so left as they are
        int skippedCharacters{ 0 };   // not found in this game
    };

    // Gives the managedNpcs fields that identify a character, or nothing when it cannot be found.
    using FindCharacter = std::function<std::optional<nlohmann::json>(std::uint32_t formId)>;

    // The file has a character's ID in the load order of its export, without the plugin. This picks the same character
    // after other plugins were added or removed: the candidates are characters with the same ID inside their plugin.
    // Empty when none is near, or when it is not clear which one it is.
    std::optional<std::uint32_t> ClosestCharacter(std::uint32_t formId, const std::vector<std::uint32_t>& candidates);

    // Only adds: nothing in "current" is changed or removed. Empty when "legacy" is not such a file.
    std::optional<Result> Merge(const nlohmann::json& legacy, const nlohmann::json& current, const FindCharacter& findCharacter);
}
