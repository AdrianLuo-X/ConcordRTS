// Observe an actual offline opening. Re-run the accepted queue on copies to
// isolate rate changes without changing the live economy or player settings.
struct RuntimeOrderTimingSample {
    int firstDebit = 0;
    int completion = 0;
    std::vector<int> balances;
};

RuntimeOrderTimingSample sampleRuntimeOrderTiming(
    RuntimeProductionLanesState lanes, int credits, RuntimeProductionRate rate,
    bool instant, const std::string& key
) {
    RuntimeProductionAdvanceHooks hooks;
    hooks.productionRate = [rate](auto, const auto&) { return rate; };
    hooks.completeImmediately = [instant](auto, const auto&) { return instant; };
    RuntimeOrderTimingSample result;
    const int initial = credits;
    for (int step = 1; step <= 6000; ++step) {
        const auto events = runtimeAdvanceProductionLanes(lanes, credits, hooks);
        result.balances.push_back(credits);
        if (credits < initial && !result.firstDebit) result.firstDebit = step;
        for (const auto& event : events) {
            if (event.itemKey == key
                && (event.kind == RuntimeProductionAdvanceKind::PlacementReady
                    || event.kind == RuntimeProductionAdvanceKind::CompletionDeferred)) {
                result.completion = step;
                return result;
            }
        }
    }
    return result;
}

template<class State>
bool runRuntimeSkirmishProductionTimingSmoke(State& state, std::string& error) {
    const auto& config = state.config;
    const auto fail = [&](const std::string& reason) {
        error = "Opening timing: " + reason;
        return false;
    };
    if (config.multiplayerActive || !config.modRootPath.empty() || config.gameMode != "Battle"
        || !config.gameModeRulesOverride.empty() || config.fixedTickHz != 30
        || config.startingCredits != 10000 || config.startingUnits != 0 || config.techLevel != 10
        || config.playerCountry != "Americans" || !config.computerAiEnabled
        || config.crates || config.superweapons || config.buildOffAlly
        || !config.mcvRepacks || !config.shortGame
        || (config.gameSpeed != 1 && config.gameSpeed != 3 && config.gameSpeed != 5)) {
        return fail("requires standard two-start skirmish settings and speed 1, 3 or 5");
    }
    state.config.playerSlots.assign(2, {});
    for (int index = 0; index < 2; ++index) {
        auto& slot = state.config.playerSlots[index];
        slot.enabled = true;
        slot.local = slot.human = index == 0;
        slot.country = index == 0 ? "Americans" : "Russians";
        slot.color = index == 0 ? "Gold" : "DarkRed";
        slot.startPosition = index + 1;
        slot.difficulty = "Medium";
        slot.team = "-";
    }
    state.runtimePreferencePersistenceEnabled = false;
    state.runtimeSuppressPlayerAudioFeedback = true;
    state.runtimeSoundsEnabled = false;
    state.report = buildRuntimeStartupReport(state.config, &state.world, &state.theater,
        &state.art, &state.rules, &state.mapFacts);
    state.artLoaded = state.report.artLoaded;
    state.rulesLoaded = state.report.rulesLoaded;
    state.theaterLoaded = state.report.theaterLoaded;
    if (!state.report.success || !state.report.configFileLoaded || !state.rulesLoaded
        || !state.artLoaded || !state.theaterLoaded) return fail("startup or configuration");
    initializeRuntimeNavigation(state);
    initializeRuntimeEconomy(state);
    if (!initializeRuntimeSkirmishStart(state) || !initializeRuntimeTriggers(state))
        return fail("skirmish initialization");
    state.visionEnabled = true;
    updateRuntimeVisionState(state);
    ensureRuntimeComputerAiStates(state);
    RuntimeSnapshotActiveStateScope snapshot(state);
    const auto owner = state.economy.owner;
    const auto enemy = runtimeSkirmishOwnerForSlot(1);
    const int id = state.economy.skirmishStartObjectId;
    const auto* yard = state.rules.findBuildingType(runtimeConstructionYardForCountry("Americans"));
    const auto* enemyYard = state.rules.findBuildingType(runtimeConstructionYardForCountry("Russians"));
    const auto* mcv = findObjectById(state, id);
    if (!yard || !enemyYard || !mcv || mcv->type != yard->undeploysInto || mcv->owner != owner)
        return fail("initial construction vehicle");
    if (state.economy.credits != 10000 || state.computerAiByOwner.size() != 1
        || state.computerAiByOwner.begin()->second.credits != 10000) return fail("initial balances");
    if (runtimeNoCooldownForOwner(state, owner) != config.noCooldown
        || runtimeNoCooldownForOwner(state, enemy)) return fail("instant production scope");
    const auto start = runtimeCellPointForObject(*mcv);
    int opponents = 0;
    for (const auto& object : state.world.getObjects()) {
        if (!object.alive || object.owner != enemy || object.type != enemyYard->undeploysInto) continue;
        ++opponents;
        const auto cell = runtimeCellPointForObject(object);
        std::cout << "Opening enemyCell=" << cell.x << ',' << cell.y << " credits="
                  << state.computerAiByOwner.begin()->second.credits << '\n';
    }
    if (opponents != 1) return fail("opponent start");
    const auto timing = runtimeGameSpeedTiming(config.gameSpeed, config.fixedTickHz);
    const double reference = (6 - config.gameSpeed) * 0.016 * 15.0 / config.fixedTickHz;
    if (std::abs(timing.secondsPerTick * 1.5 - reference) > 1e-12) return fail("pacing");
    std::cout << "Opening speed=" << config.gameSpeed << " instant=" << config.noCooldown
              << " hz=" << config.fixedTickHz << " stepMs=" << timing.secondsPerTick * 1000
              << " unscaledMs=" << reference * 1000 << " seed=" << config.simulationRandomSeed
              << " cell=" << start.x << ',' << start.y << " credits=" << state.economy.credits
              << " power=" << state.economy.powerProduced << '/' << state.economy.powerUsed
              << " grows=" << state.rules.getTiberiumGrows()
              << " spreads=" << state.rules.getTiberiumSpreads() << '\n';
    applySelection(state, {id}, false, false);
    if (!dispatchRuntimeSecondaryActionForSelectionFromUi(state)) return fail("MCV order");
    using Clock = std::chrono::steady_clock;
    const auto millis = [](auto duration) {
        return std::chrono::duration<double, std::milli>(duration).count();
    };
    const int limit = runtimeHostLoopCatchupLimit(false);
    double credit = 0.0;
    auto last = Clock::now();
    const auto tick = [&]() {
        if (state.runtimeMenuOpen || state.skirmishMatchFinished) return false;
        while (!timing.ready(credit, 0, limit)) {
            const auto now = Clock::now();
            credit = timing.accumulate(credit, std::chrono::duration<double>(now - last).count(), limit);
            last = now;
            if (!timing.ready(credit, 0, limit)) {
                std::this_thread::sleep_for(std::chrono::duration<double>(
                    std::max(0.0, timing.secondsPerTick - credit)));
            }
        }
        credit = timing.consume(credit);
        ++state.tick;
        advanceRuntimeSimulation(state, false);
        return true;
    };

    for (const std::string key : {"GAPOWR", "GAPILE", "E1"}) {
        const int deadline = state.tick + 600;
        RuntimeBuildCatalogItem item;
        for (;;) {
            const auto* entry = findRuntimeGameplayCatalogItem(state, owner, key);
            if (entry && evaluateRuntimeTechTreeDecision(state, *entry).canQueue) {
                item = *entry;
                break;
            }
            if (state.tick >= deadline || !tick()) return fail("availability " + key);
        }
        const bool infantry = key == "E1";
        const int price = infantry ? 200 : key == "GAPOWR" ? 800 : 500;
        if (item.cost != price || state.economy.powerProduced < state.economy.powerUsed) {
            std::cerr << "Opening cost=" << item.cost << " power=" << state.economy.powerProduced
                      << '/' << state.economy.powerUsed << '\n';
            return fail("cost or power " + key);
        }
        const auto base = runtimeProductionTimingForItem(state, item, 1,
            state.economy.powerProduced, state.economy.powerUsed);
        if (!base.valid) return fail("base timing " + key);
        const auto rate = base.productionRate;
        const auto sidebar = runtimeSidebarProductionRate(item.kind, rate);
        const int multiplier = infantry ? 8 : 16;
        if (!rate.numerator || !rate.denominator || !sidebar.denominator
            || std::uint64_t(sidebar.numerator) * rate.denominator
                != std::uint64_t(rate.numerator) * sidebar.denominator * multiplier)
            return fail("rate " + key);
        const int before = state.economy.credits;
        const auto ordered = state.tick;
        if (!dispatchRuntimeQueueProductionFromUi(state, item)) return fail("order " + key);
        const auto& lanes = state.economy.localProductionLanes;
        if (state.economy.credits != before) return fail("charge before advance " + key);
        const auto authored = sampleRuntimeOrderTiming(lanes, before, rate, false, key);
        const auto accelerated = sampleRuntimeOrderTiming(lanes, before, sidebar, false, key);
        const auto immediate = sampleRuntimeOrderTiming(lanes, before, sidebar, true, key);
        if (!authored.firstDebit || !accelerated.firstDebit || immediate.firstDebit != 1
            || immediate.completion != 1 || accelerated.completion <= 1
            || accelerated.completion >= authored.completion
            || authored.balances.back() != before - price
            || accelerated.balances.back() != before - price
            || immediate.balances.back() != before - price) return fail("queue controls " + key);
        if (key == "GAPOWR") {
            // Test the offline menu boundary with a pending order. Wall time
            // spent in the modal menu must never be offered to the next step.
            const auto pending = runtimeProductionLanesStateHash(lanes);
            const auto pauseStart = Clock::now();
            setRuntimeMenuOpen(state, true);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const bool advanced = tick();
            setRuntimeMenuOpen(state, false);
            if (advanced || state.tick != ordered || state.economy.credits != before
                || runtimeProductionLanesStateHash(lanes) != pending) return fail("paused order");
            std::cout << "Opening pausedMs=" << millis(Clock::now() - pauseStart)
                      << " tick=" << state.tick << " debit=0\n";
            credit = 0.0;
            last = Clock::now();
        }
        const auto& expected = config.noCooldown ? immediate : accelerated;
        int firstDebit = -1;
        const auto wallStart = Clock::now();
        // Exclude isolated queue sampling from the next live time budget.
        last = wallStart;
        credit = 0.0;
        double debitMs = 0.0;
        for (int step = 0; step < expected.completion; ++step) {
            if (!tick()) return fail("match stopped " + key);
            if (state.economy.credits != expected.balances[step]) {
                std::cerr << "Opening balance=" << state.economy.credits
                          << " expected=" << expected.balances[step] << '\n';
                return fail("live debit at step " + std::to_string(step + 1) + " " + key);
            }
            if (state.economy.credits < before && firstDebit < 0) {
                firstDebit = state.tick;
                debitMs = millis(Clock::now() - wallStart);
            }
            if (infantry && step + 1 < expected.completion && state.economy.completedInfantry != 0)
                return fail("premature delivery");
            if (!infantry && bool(runtimeReadyProductionForItem(state, item))
                != (step + 1 == expected.completion)) return fail("ready boundary " + key);
        }
        if (firstDebit - ordered != expected.firstDebit) return fail("first debit " + key);
        const int paid = state.tick;
        const auto duration = millis(Clock::now() - wallStart);
        std::cout << "Order item=" << key << " order=" << ordered << " first=" << firstDebit
                  << " paid=" << paid << " cost=" << before - state.economy.credits
                  << " balance=" << state.economy.credits << " multiplier=" << multiplier
                  << " baseFirst=" << authored.firstDebit << " baseSteps=" << authored.completion
                  << " sidebarFirst=" << accelerated.firstDebit
                  << " sidebarSteps=" << accelerated.completion << " instantSteps=" << immediate.completion
                  << " firstMs=" << debitMs << " paidMs=" << duration << '\n';
        if (!infantry) {
            const auto placement = runtimeOldestReadyPlacement(state);
            const auto cell = findRuntimePlacementCellNearBase(state, item);
            if (!placement || !cell || !beginRuntimePlacementFromUi(state, *placement, true)
                || !placeRuntimeReadyBuilding(state, *cell)) return fail("placement " + key);
            std::cout << "Placement item=" << key << " tick=" << state.tick << " offset="
                      << cell->x - start.x << ',' << cell->y - start.y << '\n';
        } else {
            for (;;) {
                const auto& objects = state.world.getObjects();
                const auto unit = std::find_if(objects.begin(), objects.end(), [&](const auto& o) {
                    return o.alive && o.owner == owner && o.type == key;
                });
                if (unit != objects.end()) {
                    const auto cell = runtimeCellPointForObject(*unit);
                    std::cout << "Delivery item=" << key << " tick=" << state.tick
                              << " cell=" << cell.x << ',' << cell.y << '\n';
                    break;
                }
                if (state.tick >= paid + 300 || !tick()) return fail("delivery " + key);
            }
        }
    }
    if (state.economy.credits != 8500 || state.economy.completedInfantry != 1)
        return fail("final balance or delivery count");
    std::cout << "Opening passed tick=" << state.tick << " balance=" << state.economy.credits << '\n';
    return true;
}
