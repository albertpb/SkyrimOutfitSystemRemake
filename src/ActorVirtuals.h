#pragma once

#include <SKSE/SKSE.h>
#include <RE/A/Actor.h>

// Built without VR support, this CommonLib declares one virtual function too many in TESObjectREFR (AsProjectile). The
// compiler then calls the next function in the game's table instead of the intended one, for everything from 0x90 on:
// IsInCombat, for example, called UpdateCombat and seemed always true for the player. These give the position in the
// table, which is the same in 1.5.97, 1.6.x and 1.7.x. Do not call an Actor virtual above 0x8F in any other way.
namespace ActorVirtuals
{
    inline bool IsDead(const RE::Actor& actor)
    {
        return REL::RelocateVirtual<decltype(&RE::Actor::IsDead)>(0x99, 0x9A, &actor, true);
    }

    inline void SetPosition(RE::Actor& actor, const RE::NiPoint3& position, bool updateController)
    {
        using Function = void (RE::Actor::*)(const RE::NiPoint3&, bool);
        REL::RelocateVirtual<Function>(0xA9, 0xAB, &actor, position, updateController);
    }

    inline bool IsInCombat(const RE::Actor& actor)
    {
        return REL::RelocateVirtual<decltype(&RE::Actor::IsInCombat)>(0xE3, 0xE5, &actor);
    }
}
