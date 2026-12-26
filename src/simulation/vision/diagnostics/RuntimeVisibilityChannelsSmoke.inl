// Compare the observer's view, hit test, attack order and actual sidebar pixel.
// The orders use the real visibility check even when the target cannot be picked.
template<class State, class Inspect>
bool runRuntimeVisibilityChannelsSmoke(State& live, Inspect&& inspect, std::string& error) {
    using Cell = RuntimeCellVisibility;
    const auto fail = [&](const std::string& reason) {
        error = "Visibility channels: " + reason;
        return false;
    };
    constexpr int hz = 30;
    const std::string local = "Americans", enemy = "Russians", ally = "British";
    int samples = 0;
    const auto sample = [&](State& s, const std::string& label, Cell cell,
                            bool exposed, bool radar, bool starting = false, bool inRange = false) {
        RuntimeSnapshotActiveStateScope scope(s);
        const auto* target = findObjectById(s, 1);
        if (!target || !findObjectById(s, 2) || !s.visionEnabled || !s.vision.hasObserver(local))
            return fail(label + " vision setup");
        const auto actual = s.vision.visibilityFor(local, 64, 64);
        const bool visible = runtimeObjectVisibleToOwner(s, local, *target);
        s.selectedObjectIds = {2};
        RuntimeMultiplayerGameplayTargetOrderCommand order;
        order.order = RuntimeMultiplayerGameplayTargetOrderKind::Primary;
        order.objectIds = {2};
        order.target = RuntimeMultiplayerGameplayObjectTarget{1};
        RuntimeMultiplayerGameplayCommand command;
        command.body = order;
        std::string reason;
        const bool legal = prevalidateRuntimeMultiplayerGameplayCommand(s, local, command, reason);
        const auto cursor = runtimeTargetCursorIntent(s, *target);
        const bool readyToFire = legal && cursor == RuntimeTargetCursorIntent::Attack;
        const bool attack = readyToFire || (legal && cursor == RuntimeTargetCursorIntent::AttackOutOfRange);

        const auto worldHash = s.world.deterministicSimulationStateHash();
        const auto pulses = s.vision.serializeFireReveals(s.tick);
        const auto result = inspect(s);
        if (!result) return fail(label + " display probe");
        const auto [picked, marker] = *result;
        std::cout << "Visibility " << label << " tick=" << s.tick << " cell=" << static_cast<int>(actual)
                  << " visible=" << visible << " pick=" << picked << " attack=" << attack
                  << " inRange=" << readyToFire << " radar=" << marker << " available=" << runtimeRadarAvailable(s)
                  << " frame=" << runtimeRadarTransitionFrame(s) << '\n';
        if (worldHash != s.world.deterministicSimulationStateHash() || pulses != s.vision.serializeFireReveals(s.tick)
            || actual != s.vision.visibilityFor(local, 64, 64) || visible != runtimeObjectVisibleToOwner(s, local, *target))
            return fail(label + " drawing changed simulation");
        if (actual != cell || visible != exposed || picked != exposed || legal != exposed || attack != exposed
            || readyToFire != inRange || runtimeRadarAvailable(s) != radar
            || (radar && runtimeRadarTransitionActive(s) != starting) || marker != (radar && exposed && !starting))
            return fail(label + " mismatch " + reason);
        if (attack) {
            if (!dispatchRuntimeTargetOrderFromUi(s, order.order, {64, 64}, target)
                || s.lastCommand.acceptedCount != 1 || !s.behaviors.contains(2)
                || s.behaviors.at(2).targetObjectId != 1)
                return fail(label + " attack dispatch");
            issueRuntimeStopCommand(s);
        }
        s.selectedObjectIds.clear();
        ++samples;
        return true;
    };

    for (int direction : {-1, 1}) {
        auto storage = std::make_unique<State>();
        auto& s = *storage;
        s.config = live.config;
        s.config.playerSlots.clear();
        s.config.fixedTickHz = hz;
        s.config.computerAiEnabled = s.config.multiplayerActive = s.config.noCooldown = false;
        s.config.playerCountry = local;
        s.report = live.report;
        s.art = live.art;
        s.theater = live.theater;
        s.rules = live.rules;
        s.artLoaded = s.theaterLoaded = s.rulesLoaded = true;
        s.visionEnabled = true;
        s.economy.owner = local;
        s.economy.skirmishStartApplied = s.triggers.bootstrapComplete = true;
        s.runtimeSoundsEnabled = s.runtimePreferencePersistenceEnabled = false;
        s.runtimeSuppressPlayerAudioFeedback = true;
        s.world = live.world;
        s.world.accessObjects().clear();
        s.world.accessTerrainCells().clear();
        s.world.accessTerrainObjects().clear();
        s.world.accessSmudges().clear();
        for (int y = 40; y <= 105; ++y) for (int x = 40; x <= 105; ++x) {
            TerrainCell cell;
            cell.x = x; cell.y = y;
            cell.cellIndex512 = runtimeCellKey(x, y);
            cell.tileIndex = cell.subTileIndex = 0;
            s.world.accessTerrainCells().push_back(cell);
        }
        if (!prepareRuntimeFlatTestWalls(s, error)) return false;
        const auto add = [&](const std::string& id, const std::string& house, int x, int y, WorldObjectKind kind) {
            WorldObjectInstance unit;
            unit.instanceId = static_cast<int>(s.world.getObjects().size()) + 1;
            unit.kind = kind;
            unit.type = id;
            unit.owner = house;
            unit.mission = "Guard";
            unit.x = x; unit.y = y;
            unit.cell = runtimeCellKey(x, y);
            unit.currentAmmo = -1;
            unit.health = runtimeMaxHealthForObject(s, unit);
            unit.alive = true;
            s.world.accessObjects().push_back(unit);
        };
        add("HTNK", enemy, 64, 64, WorldObjectKind::Unit);
        add("MTNK", local, 85, 64, WorldObjectKind::Unit);
        add("NANRCT", local, 91, 80, WorldObjectKind::Structure);
        add("GAAIRC", local, 84, 80, WorldObjectKind::Structure);
        add("MTNK", ally, 64, 68, WorldObjectKind::Unit);
        initializeRuntimeLocalProductionLanes(s.economy);
        initializeRuntimeNavigation(s);
        s.structureFootprints = buildRuntimeStructureFootprints(s);
        rebuildRuntimeEconomyPower(s);
        ensureRuntimeSpecialMechanismsInitialized(s);
        RuntimeSnapshotActiveStateScope active(s);
        std::vector<RuntimeVisionObserverDefinition> observers{{local, {}}, {enemy, {}}, {ally, {}}};
        const auto refresh = [&](State& state, int tick) {
            state.tick = tick;
            state.vision.update(state.world, &state.rules, observers, tick);
        };
        const auto pulse = [&](int x) {
            auto shooter = *findObjectById(s, 1);
            shooter.x = x;
            shooter.cell = runtimeCellKey(x, 64);
            clearRuntimeRenderPosition(shooter);
            const auto* weapon = s.rules.findWeaponType("105mm");
            return weapon && s.vision.notifyWeaponFired(shooter, *findObjectById(s, 2), *weapon, s.tick, hz);
        };
        std::cout << "Visibility order=" << direction << '\n';
        refresh(s, 70);
        if (!sample(s, "unexplored", Cell::Shrouded, false, true)) return false;
        const int first = 64 + direction * 3;
        const int second = 64 - direction * 3;
        if (!pulse(first) || s.vision.isCellVisibleTo(local, 64, 65)
            || !s.vision.isCellVisibleTo(local, first, 64)) return fail("circle edge");
        if (!sample(s, "edge", Cell::Visible, true, true)) return false;
        refresh(s, 100);
        if (!pulse(second)) return fail("overlapping reveal");
        if (!sample(s, "overlap", Cell::Visible, true, true)) return false;
        auto* plant = findMutableObjectById(s, 3);
        const int fullHealth = plant->health;
        plant->health = 1;
        rebuildRuntimeEconomyPower(s);
        if (!sample(s, "blackout", Cell::Visible, true, false)) return false;
        findMutableObjectById(s, 3)->health = fullHealth;
        rebuildRuntimeEconomyPower(s);
        if (!sample(s, "restoring", Cell::Visible, true, true, true)) return false;
        const int transition = (runtimeRadarFrameCount * runtimeRadarFrameDurationMs * hz + 999) / 1000;
        refresh(s, 100 + transition - 1);
        if (!sample(s, "last-animation", Cell::Visible, true, true, true)) return false;
        refresh(s, 100 + transition);
        if (!sample(s, "powered", Cell::Visible, true, true)) return false;

        std::ostringstream bytes;
        IniFile data;
        auto restored = std::make_unique<State>();
        seedRuntimeLoadScratch(*restored, s, false);
        if (!writeRuntimeStateToStream(s, bytes, error) || !data.loadFromString(bytes.str())
            || !materializeRuntimeLoadStateFromIni(*restored, data, error)) return fail("restore " + error);
        if (restored->tick != s.tick
            || restored->vision.serializeFireReveals(s.tick) != s.vision.serializeFireReveals(s.tick))
            return fail("pulse deadlines after load");
        for (auto* branch : {&s, restored.get()}) {
            RuntimeSnapshotActiveStateScope current(*branch);
            auto& v = branch->vision;
            refresh(*branch, 219);
            if (!v.isCellVisibleTo(local, first, 64) || !v.isCellVisibleTo(local, second, 64))
                return fail("early expiry");
            if (!sample(*branch, "last-both", Cell::Visible, true, true)) return false;
            refresh(*branch, 220);
            if (v.isCellVisibleTo(local, first, 64) || !v.isCellVisibleTo(local, second, 64))
                return fail("wrong reveal removed");
            if (!sample(*branch, "one-left", Cell::Visible, true, true)) return false;
            refresh(*branch, 249);
            if (!sample(*branch, "last-one", Cell::Visible, true, true)) return false;
            refresh(*branch, 250);
            if (!sample(*branch, "expired", Cell::Shrouded, false, true)) return false;
        }
        observers.front().sharedVisionOwners = {ally};
        refresh(s, 251);
        if (!sample(s, "shared", Cell::Visible, true, true)) return false;
        observers.front().sharedVisionOwners.clear();
        refresh(s, 252);
        if (!sample(s, "explored", Cell::Fogged, true, true)) return false;
        add("GAGAP", enemy, 68, 64, WorldObjectKind::Structure);
        findMutableObjectById(s, 6)->poweredOperational = true;
        refresh(s, 253);
        if (!sample(s, "jammed", Cell::Shrouded, false, true)) return false;
        observers.front().sharedVisionOwners = {ally};
        refresh(s, 254);
        if (!sample(s, "shared-in-gap", Cell::Visible, true, true)) return false;
        findMutableObjectById(s, 1)->cloaked = true;
        refresh(s, 255);
        if (!sample(s, "cloaked", Cell::Visible, false, true)) return false;
        findMutableObjectById(s, 1)->cloaked = false;
        observers.front().sharedVisionOwners.clear();
        refresh(s, 256);
        if (!sample(s, "share-ended", Cell::Shrouded, false, true)) return false;
        findMutableObjectById(s, 6)->poweredOperational = false;
        refresh(s, 257);
        if (!sample(s, "gap-off", Cell::Fogged, true, true)) return false;
        auto* tank = findMutableObjectById(s, 2);
        tank->x = 61;
        tank->cell = runtimeCellKey(61, 64);
        clearRuntimeRenderPosition(*tank);
        refresh(s, 258);
        if (!sample(s, "in-range", Cell::Visible, true, true, false, true)) return false;
    }
    std::cout << "Visibility channels passed: samples=" << samples << " saves=2 orders=2\n";
    return true;
}
