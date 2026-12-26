#pragma once

class RuntimeCombatDetailsState;

// A diagnostic watches one actor in one world on the simulation thread.
// No observer, pointer or timing history is part of saved simulation state.
class RuntimeGuardScanProbe final {
public:
    RuntimeGuardScanProbe(const RuntimeCombatDetailsState& world, int actor) noexcept
        : world_(&world), actor_(actor), previous_(current_) {
        current_ = this;
    }
    ~RuntimeGuardScanProbe() { current_ = previous_; }
    RuntimeGuardScanProbe(const RuntimeGuardScanProbe&) = delete;
    RuntimeGuardScanProbe& operator=(const RuntimeGuardScanProbe&) = delete;

    static void observe(const RuntimeCombatDetailsState& world, int actor,
                        int tick, int target) noexcept {
        auto* sample = current_;
        if (!sample || sample->world_ != &world || sample->actor_ != actor) return;
        if (sample->firstScan < 0) sample->firstScan = tick;
        if (target >= 0 && sample->firstLock < 0) {
            sample->firstLock = tick;
            sample->firstTarget = target;
        }
    }

    int firstScan = -1;
    int firstLock = -1;
    int firstTarget = -1;

private:
    const RuntimeCombatDetailsState* world_;
    int actor_;
    RuntimeGuardScanProbe* previous_;
    inline static thread_local RuntimeGuardScanProbe* current_ = nullptr;
};
