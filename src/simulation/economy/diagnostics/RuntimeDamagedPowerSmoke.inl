// Only the two fixed loads are staged. The generator goes through deployment,
// purchase, construction, damage and a player repair with an active order.
template<class MakeProbe>
bool runRuntimeDamagedPowerSmoke(const MakeProbe& makeProbe, std::string& error) {
    const auto fail = [&](const std::string& why) {
        error = "Power grid: " + why;
        return false;
    };
    auto storage = makeProbe();
    auto& state = *storage;
    auto& config = state.config;
    if (config.fixedTickHz != 30 || config.multiplayerActive || !config.modRootPath.empty()
        || config.gameMode != "Battle" || !config.gameModeRulesOverride.empty()
        || config.startingCredits != 10000 || config.startingUnits != 0
        || config.playerCountry != "Americans" || config.techLevel != 10)
        return fail("requires standard offline economy settings");
    config.playerSlots.assign(2, {});
    for (int i = 0; i < 2; ++i) {
        auto& slot = config.playerSlots[i];
        slot.enabled = true;
        slot.local = slot.human = i == 0;
        slot.country = i ? "Russians" : "Americans";
        slot.color = i ? "DarkRed" : "Gold";
        slot.startPosition = i + 1;
        slot.difficulty = "Medium";
        slot.team = "-";
    }
    state.runtimePreferencePersistenceEnabled = false;
    state.runtimeSoundsEnabled = false;
    state.report = buildRuntimeStartupReport(config, &state.world, &state.theater,
        &state.art, &state.rules, &state.mapFacts);
    state.rulesLoaded = state.report.rulesLoaded;
    state.artLoaded = state.report.artLoaded;
    state.theaterLoaded = state.report.theaterLoaded;
    if (!state.report.success || !state.report.configFileLoaded || !state.rulesLoaded
        || !state.artLoaded || !state.theaterLoaded) return fail("startup");
    const auto* plant = state.rules.findBuildingType("GAPOWR");
    const auto* radar = state.rules.findBuildingType("GAAIRC");
    const auto* defense = state.rules.findBuildingType("NASAM");
    if (!plant || plant->strength != 750 || plant->power != 200
        || !radar || !radar->radar || radar->power != -50
        || !defense || !defense->powered || defense->power != -50
        || state.rules.getSpecialMechanismRules().repairStep != 8)
        return fail("requires standard supply, consumers and repair increment");
    initializeRuntimeNavigation(state);
    initializeRuntimeEconomy(state);
    if (!initializeRuntimeSkirmishStart(state) || !initializeRuntimeTriggers(state))
        return fail("opening");
    state.visionEnabled = true;
    updateRuntimeVisionState(state);
    ensureRuntimeComputerAiStates(state);
    RuntimeSnapshotActiveStateScope scope(state);
    const auto owner = state.economy.owner;
    const bool instant = config.noCooldown;
    if (runtimeNoCooldownForOwner(state, owner) != instant
        || runtimeNoCooldownForOwner(state, runtimeSkirmishOwnerForSlot(1)))
        return fail("convenience setting scope");
    const auto step = [](auto& world) {
        RuntimeSnapshotActiveStateScope active(world);
        ++world.tick;
        advanceRuntimeSimulation(world, false);
    };
    const auto objectId = [&](const std::string& key) {
        for (const auto& obj : state.world.getObjects())
            if (obj.alive && obj.owner == owner && obj.type == key) return obj.instanceId;
        return -1;
    };
    applySelection(state, {state.economy.skirmishStartObjectId}, false, false);
    if (!dispatchRuntimeSecondaryActionForSelectionFromUi(state)) return fail("deployment");
    const auto queue = [&](const std::string& key, RuntimeBuildCatalogItem& item) {
        const auto* entry = findRuntimeGameplayCatalogItem(state, owner, key);
        if (!entry || !evaluateRuntimeTechTreeDecision(state, *entry).canQueue) return false;
        item = *entry;
        return dispatchRuntimeQueueProductionFromUi(state, item);
    };
    RuntimeBuildCatalogItem generator;
    while (state.tick < 600) {
        const auto* item = findRuntimeGameplayCatalogItem(state, owner, "GAPOWR");
        if (item && evaluateRuntimeTechTreeDecision(state, *item).canQueue) break;
        step(state);
    }
    if (!queue("GAPOWR", generator)) return fail("generator order");
    for (int n = 0; n < 600 && !runtimeReadyProductionForItem(state, generator); ++n)
        step(state);
    const auto ready = runtimeOldestReadyPlacement(state);
    const auto site = findRuntimePlacementCellNearBase(state, generator);
    if (!ready || !site || !beginRuntimePlacementFromUi(state, *ready, true)
        || !placeRuntimeReadyBuilding(state, *site)) return fail("generator placement");
    const int source = objectId("GAPOWR");
    if (source < 0) return fail("placed generator");
    const auto waitForOpening = [&](int id) {
        for (int i = 0; i < 300; ++i) {
            const auto* obj = findObjectById(state, id);
            if (!obj || !obj->alive) return false;
            if (obj->buildAnimTicksRemaining <= 0) return true;
            step(state);
        }
        return false;
    };
    std::cout << "Generator placed tick=" << state.tick << " supply="
              << state.economy.powerProduced << " instant=" << instant << '\n';
    if (!waitForOpening(source)) return fail("generator opening");
    const auto addLoad = [&](const std::string& key, RuntimeBuildKind kind, int price) {
        RuntimeBuildCatalogItem load;
        const auto* entry = findRuntimeGameplayCatalogItem(state, owner, key);
        if (entry) load = *entry;
        else {
            load.typeId = key;
            load.kind = kind;
            load.cost = price;
            load.buildTicks = 1;
        }
        if (!stageRuntimeReadyPlacementForProbe(state, load)) return false;
        const auto cell = findRuntimePlacementCellNearBase(state, load);
        return cell && placeRuntimeReadyBuilding(state, *cell) && waitForOpening(objectId(key));
    };
    if (!addLoad("GAAIRC", RuntimeBuildKind::Building, radar->cost)) return fail("radar load");
    if (!addLoad("NASAM", RuntimeBuildKind::Defense, defense->cost)) return fail("defense load");
    const int launcher = objectId("NASAM");
    step(state);
    const auto grid = [&](const auto& world, int hp, int supply) {
        const auto* target = findObjectById(world, source);
        const auto* gun = findObjectById(world, launcher);
        const bool online = supply >= 100;
        return target && target->health == hp && world.economy.powerProduced == supply
            && world.economy.powerUsed == 100 && runtimeHasOwnedRadar(world)
            && runtimeRadarAvailable(world) == online && gun && gun->alive
            && runtimeObjectHasOperationalPower(world, *gun) == online;
    };
    const auto report = [&](const char* phase, const auto& world) {
        const auto* target = findObjectById(world, source);
        const auto* gun = findObjectById(world, launcher);
        std::cout << "Grid phase=" << phase << " tick=" << world.tick
                  << " hp=" << (target ? target->health : -1)
                  << " supply=" << world.economy.powerProduced << " drain=" << world.economy.powerUsed
                  << " radar=" << runtimeRadarAvailable(world)
                  << " defense=" << (gun && runtimeObjectHasOperationalPower(world, *gun))
                  << " credits=" << world.economy.credits
                  << " lanes=" << runtimeProductionLanesStateHash(world.economy.localProductionLanes)
                  << '\n';
    };
    report("full", state);
    if (!grid(state, 750, 200)) return fail("full output");
    const auto damage = [&](int amount) {
        const auto* obj = findObjectById(state, source);
        if (!obj) return false;
        auto cell = runtimeCellPointForObject(*obj);
        return runtimeApplyCrateObjectOnlyDamage(state, cell, source, amount, "Super", state.tick);
    };
    if (!damage(375)) return fail("first impact");
    report("hit-half", state);
    step(state);
    report("balance", state);
    if (!grid(state, 375, 100)) return fail("exact balance");
    RuntimeBuildCatalogItem order;
    if (!queue("GAPILE", order)) return fail("in-flight order");
    step(state);
    const auto& lanes = state.economy.localProductionLanes;
    if (bool(runtimeReadyProductionForItem(state, order)) != instant)
        return fail("in-flight order mode");
    state.runtimeSoundIntentHistory.clear();
    if (!damage(1)) return fail("second impact");
    report("hit-low", state);
    step(state);
    report("low", state);
    if (!grid(state, 374, 99)) return fail("low power");
    const auto countCue = [](const auto& world, const std::string& id) {
        const auto& events = world.runtimeSoundIntentHistory;
        return std::count(events.begin(), events.end(), id);
    };
    if (countCue(state, runtimeSoundIntentLowPower) != 1
        || countCue(state, runtimeSoundIntentPowerOff) != 1)
        return fail("warning count");
    const auto low = runtimeProductionTimingForItem(state, order, 1, 99, 100);
    const auto full = runtimeProductionTimingForItem(state, order, 1, 100, 100);
    if (!low.valid || !full.valid || low.lowPowerSpeed >= full.lowPowerSpeed)
        return fail("production penalty");
    // Start a second independent lane while the first order is still active or ready.
    RuntimeBuildCatalogItem secondary;
    if (!queue("ATESLA", secondary)) return fail("new low-power order");
    const auto nextOrderHash = [&](int supply) {
        auto shadow = lanes;
        int cash = state.economy.credits;
        RuntimeProductionAdvanceHooks hooks;
        hooks.productionRate = [&](RuntimeProductionLane, const RuntimeProductionLaneOrder& pending) {
            const auto& product = pending.itemKey == order.typeId ? order : secondary;
            const auto timing = runtimeProductionTimingForItem(state, product, 1, supply, 100);
            return runtimeSidebarProductionRate(product.kind, timing.productionRate);
        };
        hooks.completeImmediately = [instant](auto, const auto&) { return instant; };
        runtimeAdvanceProductionLanes(shadow, cash, hooks);
        return runtimeProductionLanesStateHash(shadow);
    };
    const auto expectedLow = nextOrderHash(99);
    const auto expectedFull = nextOrderHash(100);
    if ((expectedLow == expectedFull) != instant) return fail("power controls");
    std::ostringstream saved;
    if (!writeRuntimeStateToStream(state, saved, error)) return false;
    IniFile ini;
    if (!ini.loadFromString(saved.str())) return fail("saved grid parse");
    auto other = makeProbe();
    seedRuntimeLoadScratch(*other, state, state.visionEnabled);
    if (!materializeRuntimeLoadStateFromIni(*other, ini, error)) return false;
    other->runtimeSoundsEnabled = false;
    other->runtimePreferencePersistenceEnabled = false;
    const auto equivalent = [&]() {
        return other->tick == state.tick && other->economy.credits == state.economy.credits
            && other->economy.powerProduced == state.economy.powerProduced
            && other->economy.powerUsed == state.economy.powerUsed
            && runtimeProductionLanesStateHash(other->economy.localProductionLanes)
                == runtimeProductionLanesStateHash(lanes)
            && other->repairingStructureTicks == state.repairingStructureTicks;
    };
    if (!equivalent() || !grid(*other, 374, 99)) return fail("saved deficit");
    const int before = state.economy.credits;
    step(state);
    step(*other);
    const int firstDebit = before - state.economy.credits;
    report("first", state);
    if (!equivalent() || firstDebit <= 0 || runtimeProductionLanesStateHash(lanes) != expectedLow
        || bool(runtimeReadyProductionForItem(state, secondary)) != instant)
        return fail("first low-power debit after load");
    if (!dispatchRuntimeStructureToolFromUi(state, RuntimeSidebarTool::Repair, source)
        || !dispatchRuntimeStructureToolFromUi(*other, RuntimeSidebarTool::Repair, source))
        return fail("repair command");
    const int interval = runtimeBuildingRepairInterval(
        state.rules.getSpecialMechanismRules(), config.fixedTickHz);
    for (int n = 1; n <= interval; ++n) {
        const auto expected = nextOrderHash(99);
        step(state);
        step(*other);
        if (runtimeProductionLanesStateHash(lanes) != expected || !equivalent() || !grid(state, n == interval ? 382 : 374, 99)
            || !grid(*other, n == interval ? 382 : 374, 99))
            return fail("repair interval " + std::to_string(n));
    }
    report("repaired", state);
    // A repair updates health before the next grid sample. A save between
    // these two events must not switch the consumers on a tick early.
    std::ostringstream atRepair;
    if (!writeRuntimeStateToStream(state, atRepair, error)) return false;
    IniFile repairIni;
    if (!repairIni.loadFromString(atRepair.str())) return fail("repair save parse");
    auto justRepaired = makeProbe();
    seedRuntimeLoadScratch(*justRepaired, state, state.visionEnabled);
    if (!materializeRuntimeLoadStateFromIni(*justRepaired, repairIni, error)) return false;
    justRepaired->runtimeSoundsEnabled = false;
    justRepaired->runtimePreferencePersistenceEnabled = false;
    report("loaded-repair", *justRepaired);
    std::ostringstream repeated;
    if (!writeRuntimeStateToStream(*justRepaired, repeated, error)) return false;
    const auto key = "GridSample0=" + std::to_string(source) + "|374";
    if (atRepair.str().find(key) == std::string::npos
        || repeated.str().find(key) == std::string::npos)
        return fail("repair grid sample did not survive a second save");
    auto invalidText = atRepair.str();
    invalidText.replace(invalidText.find(key), key.size(),
        "GridSample0=" + std::to_string(source) + "|1");
    IniFile invalid;
    if (!invalid.loadFromString(invalidText)) return fail("bad sample setup");
    {
        auto rejected = makeProbe();
        seedRuntimeLoadScratch(*rejected, state, state.visionEnabled);
        std::string reason;
        if (materializeRuntimeLoadStateFromIni(*rejected, invalid, reason)
            || reason != "inconsistent generator repair grid sample")
            return fail("impossible repair history accepted");
    }
    if (const auto* folder = std::getenv("CONCORD_POWER_GRID_OUTPUT"); folder && *folder) {
        const auto path = std::filesystem::path(folder) / "repair.ini";
        if (std::filesystem::exists(path)) return fail("repair save already exists");
        std::filesystem::create_directories(path.parent_path());
        if (!saveRuntimeState(state, pathString(path), error)
            || !loadRuntimeState(*justRepaired, pathString(path), error)) return false;
        report("loaded-file", *justRepaired);
    }
    const bool sameSample = grid(*justRepaired, 382, 99)
        && justRepaired->tick == state.tick
        && justRepaired->economy.credits == state.economy.credits
        && runtimeProductionLanesStateHash(justRepaired->economy.localProductionLanes)
            == runtimeProductionLanesStateHash(lanes);
    const auto restored = nextOrderHash(101);
    step(state);
    step(*other);
    report("restored", state);
    step(*justRepaired);
    report("first-after-repair-load", *justRepaired);
    const bool sameNext = grid(*justRepaired, 382, 101)
        && justRepaired->generatorHealthAtLastGridUpdate.empty()
        && state.generatorHealthAtLastGridUpdate.empty()
        && justRepaired->tick == state.tick
        && justRepaired->economy.credits == state.economy.credits
        && runtimeProductionLanesStateHash(justRepaired->economy.localProductionLanes) == restored;
    if (runtimeProductionLanesStateHash(lanes) != restored || !grid(state, 382, 101) || !grid(*other, 382, 101) || !equivalent())
        return fail("restored grid");
    step(state);
    step(*other);
    if (!equivalent() || countCue(state, runtimeSoundIntentLowPower) != 1
        || countCue(state, runtimeSoundIntentPowerOff) != 1
        || countCue(state, runtimeSoundIntentPowerOn) != 1)
        return fail("repeated or missing notification");
    // Check withdrawal through the same UI command used during a game.
    const int cash = state.economy.credits;
    const int refund = runtimeBuildingSaleRefund(plant, state.rules.getRefundPercent());
    if (!dispatchRuntimeStructureToolFromUi(state, RuntimeSidebarTool::Sell, source)
        || findObjectById(state, source) || state.repairingStructureTicks.contains(source)
        || state.economy.credits != cash + refund || state.economy.powerProduced != 0
        || state.economy.powerUsed != 100 || runtimeRadarAvailable(state))
        return fail("sale and power refresh");
    report("sold", state);

    // Isolate the owner calculation from the computer's build decisions.
    auto control = makeProbe();
    seedRuntimeLoadScratch(*control, state, false);
    RuntimeSnapshotActiveStateScope controlScope(*control);
    control->world.accessObjects().clear();
    control->economy.owner = owner;
    control->runtimeSoundsEnabled = false;
    control->runtimeSuppressPlayerAudioFeedback = true;
    control->runtimePreferencePersistenceEnabled = false;
    const auto remote = runtimeSkirmishOwnerForSlot(1);
    const auto add = [&](const std::string& house, const std::string& type, int health) {
        auto& objects = control->world.accessObjects();
        WorldObjectInstance building;
        building.kind = WorldObjectKind::Structure;
        building.instanceId = 1 + static_cast<int>(objects.size());
        building.alive = true;
        building.owner = house;
        building.type = type;
        building.health = health;
        building.x = 60 + building.instanceId * 5;
        building.y = 60;
        building.cell = runtimeCellKey(building.x, building.y);
        objects.push_back(building);
        return building.instanceId;
    };
    add(owner, "GAPOWR", 374);
    const int second = add(owner, "GAPOWR", 750);
    add(owner, "GAAIRC", 1);
    const int localGun = add(owner, "NASAM", 1);
    const int remotePlant = add(remote, "GAPOWR", 374);
    add(remote, "GAAIRC", 1);
    const int remoteGun = add(remote, "NASAM", 1);
    const auto verifyOwners = [&](int ours, int theirs) {
        rebuildRuntimeEconomyPower(*control);
        RuntimeEconomyState foreign;
        foreign.owner = remote;
        refreshRuntimeEconomyMetricsForOwner(*control, foreign);
        const auto* localDefense = findObjectById(*control, localGun);
        const auto* remoteDefense = findObjectById(*control, remoteGun);
        return control->economy.powerProduced == ours && control->economy.powerUsed == 100
            && foreign.powerProduced == theirs && foreign.powerUsed == 100
            && localDefense && remoteDefense
            && runtimeObjectHasOperationalPower(*control, *localDefense) == (ours >= 100)
            && runtimeObjectHasOperationalPower(*control, *remoteDefense) == (theirs >= 100);
    };
    if (!verifyOwners(299, 99)) return fail("independent grids with damaged drains");
    auto* extra = findMutableObjectById(*control, second);
    auto* opponent = findMutableObjectById(*control, remotePlant);
    if (!extra || !opponent) return fail("control generators");
    extra->health = 4;
    opponent->health = 375;
    if (!verifyOwners(100, 100)) return fail("one extra point");
    extra = findMutableObjectById(*control, second);
    if (!extra) return fail("second generator");
    extra->health = 3;
    if (!verifyOwners(99, 100)) return fail("one point lost");
    // Opt in only with both sound catalogs and the referenced samples installed.
    // Resolve events without playing them or touching the player's volume settings.
    if (const char* mode = std::getenv("CONCORD_POWER_AUDIO_SEQUENCE");
        mode && std::string(mode) == "1") {
        auto& probe = *control;
        probe.runtimeSoundEffectsEnabled = true;
        probe.runtimeSoundVolume = 100;
        const auto gridCue = [](const std::string& intent) {
            return intent == runtimeSoundIntentPowerOff || intent == runtimeSoundIntentPowerOn
                || intent == runtimeSoundIntentLowPower;
        };
        const std::vector<std::string> lost{runtimeSoundIntentPowerOff, runtimeSoundIntentLowPower};
        const std::vector<std::string> restoredCues{runtimeSoundIntentPowerOn};
        for (int hz : {15, 30, 60}) {
            for (int voice : {100, 0}) {
                probe.config.fixedTickHz = hz;
                probe.runtimeVoiceVolume = voice;
                if (!loadRuntimeSoundDatabase(probe) || !probe.evaLoaded)
                    return fail("power audio catalogs");
                probe.runtimePowerStateObserved = false;
                const int start = probe.tick + 60 * hz;
                int checks = 0;
                const auto sample = [&](int dt, bool localUp, bool remoteUp,
                                        const std::vector<std::string>& expected) {
                    ++checks;
                    probe.tick = start + dt;
                    auto* local = findMutableObjectById(probe, second);
                    auto* otherPlant = findMutableObjectById(probe, remotePlant);
                    if (!local || !otherPlant) return false;
                    local->health = localUp ? 4 : 3;
                    otherPlant->health = remoteUp ? 375 : 374;
                    probe.runtimeSoundIntentHistory.clear();
                    probe.runtimeSoundPlaybackHistory.clear();
                    if (!verifyOwners(localUp ? 100 : 99, remoteUp ? 100 : 99)) return false;
                    std::vector<std::string> intents, resolved;
                    for (const auto& intent : probe.runtimeSoundIntentHistory)
                        if (gridCue(intent)) intents.push_back(intent);
                    for (const auto& cue : probe.runtimeSoundPlaybackHistory) {
                        if (!gridCue(cue.intent)) continue;
                        const bool eva = cue.intent == runtimeSoundIntentLowPower;
                        const auto section = eva ? "EVA_LowPower"
                            : cue.intent == runtimeSoundIntentPowerOff ? "PowerOff" : "PowerOn";
                        const auto status = eva && !voice ? "eva-subtitle-only-muted" : "resolved";
                        if (cue.tick != probe.tick || cue.eva != eva || cue.section != section
                            || !cue.playable || cue.sample.empty() || cue.status != status
                            || (eva && cue.volumePercent != voice)) return false;
                        resolved.push_back(cue.intent);
                    }
                    return intents == expected && resolved == expected;
                };
                const int recovery = 4 + 6 * hz;
                const int cooldown = 3 * hz;
                const int nextRecovery = recovery + cooldown + 1;
                if (!sample(0, true, true, {}) || !sample(1, true, false, {})
                    || !sample(2, true, true, {}) || !sample(3, false, true, lost)
                    || !sample(3, false, true, {}) || !sample(recovery - 1, false, true, {})
                    || !sample(recovery, true, true, restoredCues)
                    || !sample(recovery + cooldown - 1, false, true, {})
                    || !sample(recovery + cooldown, false, true, {})
                    || !sample(nextRecovery, true, true, restoredCues)
                    || !sample(nextRecovery + cooldown, false, true, lost)
                    || !sample(nextRecovery + cooldown, false, true, {}))
                    return fail("power audio hz=" + std::to_string(hz) + " voice="
                        + std::to_string(voice) + " check=" + std::to_string(checks));
                std::cout << "Power audio passed hz=" << hz << " voice=" << voice
                          << " checks=" << checks << '\n';
            }
        }
    }
    std::cout << "Separate grids passed: 299/99 100/100 99/100 drain=100 refund=" << refund << '\n';
    if (!sameSample) return fail("grid advanced during repair load");
    if (!sameNext) return fail("first step after repair load");
    std::cout << "Grid passed interval=" << interval << " lowRate=" << low.lowPowerSpeed
              << " normalRate=" << full.lowPowerSpeed << " debit=" << firstDebit
              << " instant=" << instant << '\n';
    return true;
}
