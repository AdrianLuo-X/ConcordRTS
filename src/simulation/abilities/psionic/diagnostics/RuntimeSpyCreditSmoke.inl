// Use a cash transfer so that an accidental second reward is observable.
template<class MakeProbe>
bool runRuntimeSpyCreditSmoke(const MakeProbe& makeProbe, std::string& error) {
    IniFile fixture;
    if (!fixture.loadFromString(R"VAULT(
[General]
SpyMoneyStealPercent=25%
[InfantryTypes]
0=COURIER
[BuildingTypes]
0=VAULT
[COURIER]
Strength=100
Speed=6
Agent=yes
Infiltrate=yes
[VAULT]
Strength=1000
Foundation=1x1
Storage=2000
Spyable=yes
)VAULT")) {
        error = "Cannot parse the infiltration fixture";
        return false;
    }
    for (int hz : {15, 30, 60}) {
        auto live = makeProbe();
        auto& s = *live;
        const auto fail = [&](const std::string& message) {
            error = "Spy credits hz=" + std::to_string(hz) + " tick=" + std::to_string(s.tick)
                + " " + message;
            return false;
        };
        if (s.config.multiplayerActive || s.config.noCooldown) return fail("ordinary offline mode required");
        s.config.fixedTickHz = hz;
        s.config.computerAiEnabled = s.config.shortGame = s.config.crates = false;
        s.config.playerSlots.clear();
        s.config.playerCountry = "Americans";
        s.runtimeSoundsEnabled = s.runtimePreferencePersistenceEnabled = s.visionEnabled = false;
        s.runtimeSuppressPlayerAudioFeedback = true;
        if (!s.rules.loadFromIni(fixture)) return fail("rules");
        s.rulesLoaded = s.economy.skirmishStartApplied = s.triggers.bootstrapComplete = true;
        s.economy.owner = "Americans";
        s.economy.credits = 100;
        auto& defender = s.computerAiByOwner["russians"];
        defender.initialized = true;
        defender.owner = defender.country = "Russians";
        defender.credits = 1003;
        s.structureFootprints["VAULT"] = {1, 1, true};
        for (int y = 1; y <= 20; ++y) for (int x = 1; x <= 20; ++x) {
            TerrainCell cell;
            cell.x = x;
            cell.y = y;
            cell.cellIndex512 = runtimeCellKey(x, y);
            cell.tileIndex = cell.subTileIndex = 0;
            s.world.accessTerrainCells().push_back(cell);
        }
        initializeRuntimeNavigation(s);
        auto* building = addRuntimeObjectInstanceForOwner(s, "Russians",
            RuntimeBuildKind::Building, "VAULT", {15, 10});
        if (!building) return fail("building");
        building->buildAnimTicksRemaining = building->buildAnimTicksTotal = 0;
        const int vault = building->instanceId;
        const auto* actor = addRuntimeObjectInstanceForOwner(s, "Americans",
            RuntimeBuildKind::Infantry, "COURIER", {4, 10});
        if (!actor) return fail("agent");
        const int spy = actor->instanceId;
        const auto balance = [](const auto& state, int amount) {
            return runtimeRepairDepotCreditBalance(state, "Americans") == 100 + amount
                && runtimeRepairDepotCreditBalance(state, "Russians") == 1003 - amount;
        };
        const auto pending = [&](const auto& state) {
            const auto order = state.behaviors.find(spy);
            const auto* unit = findObjectById(state, spy);
            const auto* target = findObjectById(state, vault);
            return unit && target && unit->owner == "Americans" && target->owner == "Russians"
                && order != state.behaviors.end() && order->second.kind == RuntimeBehaviorKind::Move
                && order->second.targetObjectId == vault && order->second.pendingAllowedOccupiedObjectId == vault;
        };
        const auto advance = [](auto& state) {
            RuntimeSnapshotActiveStateScope scope(state);
            advanceRuntimeSimulation(state);
            completeRuntimeWorldRefresh(state);
        };
        const auto enter = [&]() {
            const auto* target = findObjectById(s, vault);
            if (!target) return false;
            applySelection(s, {spy}, false, false);
            issueRuntimeCommand(s, runtimeCellPointForObject(*target), target);
            return pending(s) && balance(s, 0);
        };
        if (!enter() || !enter() || completeRuntimeSpyInfiltration(s, spy))
            return fail("repeated order or premature entry");
        // Checkpoint only once the agent has physically left the starting cell.
        while (pending(s) && s.tick < hz * 15 && findObjectById(s, spy)->x < 8) {
            ++s.tick;
            advance(s);
            if (!balance(s, 0)) return fail("early transfer");
        }
        if (!pending(s) || findObjectById(s, spy)->x < 8) return fail("agent did not approach");
        const int savedAt = s.tick;
        const auto restore = [&](auto& to) {
            std::ostringstream data;
            IniFile image;
            if (!writeRuntimeStateToStream(s, data, error) || !image.loadFromString(data.str())) return false;
            seedRuntimeLoadScratch(to, s, false);
            RuntimeSnapshotActiveStateScope scope(to);
            if (!materializeRuntimeLoadStateFromIni(to, image, error)) return false;
            to.runtimeSoundsEnabled = to.runtimePreferencePersistenceEnabled = to.visionEnabled = false;
            to.runtimeSuppressPlayerAudioFeedback = true;
            return to.tick == s.tick;
        };
        auto saved = makeProbe(), interrupted = makeProbe();
        if (!restore(*saved) || !restore(*interrupted)) return fail("approach load " + error);
        if (!pending(*saved) || !pending(*interrupted)
            || !balance(*saved, 0) || !balance(*interrupted, 0)) return fail("approach state");
        while (findObjectById(s, spy) && s.tick < hz * 30) {
            ++s.tick;
            ++saved->tick;
            advance(s);
            advance(*saved);
            const bool arrived = !findObjectById(s, spy);
            if (arrived != !findObjectById(*saved, spy) || !balance(s, arrived ? 250 : 0)
                || !balance(*saved, arrived ? 250 : 0)) return fail("entry timing or amount");
        }
        const int arrival = s.tick;
        const auto once = [&](auto& state) {
            return !findObjectById(state, spy) && !state.behaviors.contains(spy)
                && !completeRuntimeSpyInfiltration(state, spy) && balance(state, 250);
        };
        if (!once(s) || !once(*saved) || !findObjectById(s, vault)) return fail("duplicate completion");
        auto paid = makeProbe();
        if (!restore(*paid) || !once(*paid)) return fail("post-entry load " + error);
        const auto destroy = [&](auto& state) {
            RuntimeSnapshotActiveStateScope scope(state);
            RuntimeObjectExitRequest death;
            death.kind = RuntimeObjectExitKind::Destroyed;
            death.objectId = vault;
            death.tick = state.tick;
            death.suppressCrew = true;
            death.reason = "infiltration target destroyed";
            return queueRuntimeObjectExit(state, death) == RuntimeObjectExitQueueResult::Queued
                && drainRuntimeObjectExitQueue(state) && !findObjectById(state, vault);
        };
        // Use the observed entry tick. Destroy the same target immediately
        // before movement in one branch, immediately after entry in another.
        auto& lost = *interrupted;
        while (lost.tick + 1 < arrival) {
            ++lost.tick;
            advance(lost);
            if (!pending(lost) || !balance(lost, 0)) return fail("interrupted approach");
        }
        ++lost.tick;
        if (lost.tick != arrival || !destroy(lost) || !destroy(*saved)) return fail("target exit");
        advance(lost);
        for (int n = 0; n <= hz * 2; ++n) {
            const auto* survivor = findObjectById(lost, spy);
            if (!survivor || survivor->owner != "Americans" || completeRuntimeSpyInfiltration(lost, spy)
                || !balance(lost, 0) || !once(s) || !once(*saved) || !once(*paid))
                return fail("reward after destruction or replay");
            if (n == hz * 2) break;
            for (auto* branch : {live.get(), saved.get(), paid.get(), interrupted.get()}) {
                ++branch->tick;
                advance(*branch);
            }
        }
        const auto order = lost.behaviors.find(spy);
        if (order != lost.behaviors.end() && (order->second.targetObjectId == vault
            || order->second.pendingAllowedOccupiedObjectId == vault)) return fail("stale entry");
        std::cout << "Spy credits hz=" << hz << " saved=" << savedAt << " arrival=" << arrival
                  << " orders=2 transferred=250 destroyedBefore=0 destroyedAfter=250"
                  << " payer=753 receiver=350 checkedThrough=" << s.tick << '\n';
    }
    return true;
}
