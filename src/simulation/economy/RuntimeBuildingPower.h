#pragma once

#include "world/model/GameWorld.h"
#include "data/rules/RulesDatabase.h"
#include "render/buildings/RuntimeBioReactorAnimation.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string_view>

// Occupants are retained in the same authoritative manifest as transports.
// Queued entrants do not supply power until their entry completes.
inline int runtimeBuildingAbsorbedCount(
    const BuildingType& building,
    const WorldObjectInstance& object
) {
    return building.infantryAbsorb
        ? static_cast<int>(std::min(object.transportPassengerIds.size(),
            static_cast<std::size_t>(std::max(0, building.passengers))))
        : 0;
}

inline int runtimeBuildingPowerAtHealth(
    const BuildingType& building,
    const WorldObjectInstance& object,
    int health
) {
    const int count = runtimeBuildingAbsorbedCount(building, object);
    const std::int64_t power = static_cast<std::int64_t>(building.power)
        + static_cast<std::int64_t>(building.extraPower)
            * static_cast<std::int64_t>(count);
    const int rated = static_cast<int>(std::clamp<std::int64_t>(power,
        std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
    // Drains stay constant. Missing health or strength has no usable ratio.
    if (rated <= 0 || health < 0 || building.strength <= 0
        || health >= building.strength) {
        return rated;
    }

    // Truncate the health fraction before applying it to combined output.
    // Two 32-bit limbs keep a full 64 fractional bits without depending on
    // the host floating-point mode or a compiler-specific wide integer.
    const auto strength = static_cast<std::uint64_t>(building.strength);
    const auto scaled = static_cast<std::uint64_t>(health) << 32;
    const auto high = scaled / strength;
    const auto low = ((scaled % strength) << 32) / strength;
    const auto amount = static_cast<std::uint64_t>(rated);
    return static_cast<int>((high * amount + ((low * amount) >> 32)) >> 32);
}

inline int runtimeBuildingPowerOutput(
    const BuildingType& building,
    const WorldObjectInstance& object
) {
    return runtimeBuildingPowerAtHealth(building, object, object.health);
}

inline bool runtimeBuildingPowerAnimationVisible(
    const BuildingType& building,
    const WorldObjectInstance& object,
    std::string_view lowerAnimationKey,
    bool shadowPass = false
) {
    if (!building.infantryAbsorb) return true;
    // Blend the original empty/energized art by actual occupancy. Keep one
    // authored shadow at intermediate levels instead of darkening it twice.
    const int count = runtimeBuildingAbsorbedCount(building, object);
    const bool full = building.passengers > 0 && count == building.passengers;
    if (lowerAnimationKey == "activeanim") return !full;
    if (lowerAnimationKey == "activeanimtwo") return shadowPass ? full : count > 0;
    return true;
}

inline int runtimeBuildingPowerAnimationOpacity(
    const BuildingType& building,
    const WorldObjectInstance& object,
    std::string_view lowerAnimationKey
) {
    if (!building.infantryAbsorb || lowerAnimationKey != "activeanimtwo") return 255;
    if (building.passengers <= 0) return 0;
    return static_cast<int>(static_cast<std::int64_t>(runtimeBuildingAbsorbedCount(building, object))
        * 255 / building.passengers);
}
