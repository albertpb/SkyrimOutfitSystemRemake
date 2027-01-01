#pragma once

#include <RE/Skyrim.h>

#include "RingModel.h"

// The game draws one armor per body slot, and putting one on takes off those that share a slot with it, so rings on
// several fingers would replace each other. Each one is drawn as a copy of the ring and its addon that only uses a
// free slot, with the model for that finger. The same goes for several amulets, whose models stay in their place.
namespace RingAddons
{
    // Lets the game open the models that are made while it runs. Also lets it show them in first person. Call once, before any is needed.
    void InstallHooks();

    struct Ring
    {
        RE::TESObjectARMO* armor{ nullptr };
        RE::TESObjectARMA* addon{ nullptr };
    };

    // Empty when a model could not be prepared. The copies are kept until the game closes, since actors point to them.
    // Without a finger it is an amulet.
    Ring Get(const RE::TESObjectARMO& armor, const RE::TESObjectARMA& addon, std::optional<RingModel::Finger> finger, std::uint32_t slotIndex);
}
