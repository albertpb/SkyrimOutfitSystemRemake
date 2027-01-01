#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// Adapts the model of a ring to another finger, and those of rings and amulets to another body slot. It only works on the bytes of the file, without the game.
namespace RingModel
{
    enum class Finger : std::uint8_t
    {
        kLeftThumb, kLeftIndex, kLeftMiddle, kLeftRing, kLeftPinky,
        kRightThumb, kRightIndex, kRightMiddle, kRightRing, kRightPinky
    };

    inline constexpr std::uint32_t kFingerCount = 10;

    // The name of a finger in outfits.json.
    std::optional<Finger> FingerFromKey(std::string_view key);
    std::string_view FingerKey(Finger finger);

    enum class Result
    {
        kMoved,
        kKept,        // drawn where its author put it: an amulet, or a ring that is not made for a single finger
        kUnsupported  // not a model this can read; the data is unchanged
    };

    // Moves the ring to the finger, and from body slot 36 to the given one (30-61). Without a finger it is an amulet,
    // which only goes from body slot 35 to the given one.
    Result Adapt(std::vector<std::uint8_t>& nif, std::optional<Finger> finger, std::uint16_t slot);
}
