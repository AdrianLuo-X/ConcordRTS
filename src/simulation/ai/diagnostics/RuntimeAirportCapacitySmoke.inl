// Observe a diversion through a full reserve airfield. The original parking
// positions are the reference for touchdown, independent of the route planner.
template<class MakeProbe>
bool runRuntimeAirportCapacitySmoke(const MakeProbe& makeProbe, std::string& error) {
    auto assets = makeProbe();
    if (assets->config.noCooldown || assets->config.multiplayerActive
        || !assets->config.modRootPath.empty() || !assets->config.gameModeRulesOverride.empty()) {
        error = "Airport capacity requires ordinary offline rules";
        return false;
    }
    assets->report = buildRuntimeStartupReport(assets->config, &assets->world, &assets->theater,
        &assets->art, &assets->rules, &assets->mapFacts);
    if (!assets->report.success) {
        error = "Airport capacity could not load scenario";
        return false;
    }
    int cases = 0, paired = 0;
    for (const char* type : {"GAAIRC", "AMRADR"}) for (int hz : {15, 30, 60}) {
        auto session = makeProbe();
        auto& s = *session;
        const auto fail = [&](const std::string& why) {
            error = std::string("Airport capacity ") + type + " hz=" + std::to_string(hz)
                + " tick=" + std::to_string(s.tick) + " " + why;
            return false;
        };
        s.config.fixedTickHz = hz;
        s.config.computerAiEnabled = s.config.shortGame = s.config.crates = false;
        s.config.playerCountry = "Americans";
        s.config.startingUnits = 0;
        s.config.playerSlots.clear();
        for (int i : {0, 1}) {
            RuntimeConfig::PlayerSlot slot;
            slot.enabled = true;
            slot.local = slot.human = i == 0;
            slot.country = i ? "Russians" : "Americans";
            slot.color = i ? "Red" : "Gold";
            slot.startPosition = i + 1;
            s.config.playerSlots.push_back(slot);
        }
        s.world = assets->world;
        s.world.accessObjects().clear();
        s.report = assets->report;
        s.mapFacts = assets->mapFacts;
        s.rules = assets->rules;
        s.art = assets->art;
        s.theater = assets->theater;
        s.rulesLoaded = s.artLoaded = s.theaterLoaded = true;
        s.runtimeSoundsEnabled = s.runtimePreferencePersistenceEnabled = false;
        s.runtimeSuppressPlayerAudioFeedback = true;
        ensureRuntimeLightingInitialized(s);
        ensureRuntimeParticlesInitialized(s);
        initializeRuntimeNavigation(s);
        initializeRuntimeEconomy(s);
        initializeRuntimeSkirmishStart(s);
        ensureRuntimeRepairDepotsInitialized(s);
        s.triggers.loaded = s.triggers.bootstrapComplete = true;
        s.visionEnabled = false;
        const auto build = [&](const char* name, RuntimeCellPoint at) {
            auto* b = addRuntimeObjectInstance(s, RuntimeBuildKind::Building, name, at);
            if (!b) return -1;
            b->buildAnimTicksRemaining = 0;
            return b->instanceId;
        };
        if (build("GAPOWR", {40, 72}) < 0 || build("GAPOWR", {40, 100}) < 0) return fail("power");
        const auto fill = [&](int airport, auto& ids) {
            for (int n = 0; n < 4; ++n) {
                RuntimeBuildCatalogItem item;
                item.kind = RuntimeBuildKind::Unit;
                item.typeId = n % 2 ? "BEAG" : "ORCA";
                item.requiredFactory = "AircraftType";
                if (!completeRuntimeProductionOrder(s, item)) return false;
            }
            for (const auto& plane : s.world.getObjects()) {
                if (!plane.alive || plane.dockedToObjectId != airport) continue;
                const int pad = plane.dockIndex;
                if (pad < 0 || pad >= 4 || ids[pad] >= 0 || plane.airborne || plane.currentAmmo != 1)
                    return false;
                ids[pad] = plane.instanceId;
            }
            return *std::min_element(ids.begin(), ids.end()) >= 0;
        };
        std::array<int, 4> flight{-1,-1,-1,-1}, parked{-1,-1,-1,-1};
        const int home = build(type, {44, 76});
        if (home < 0 || !fill(home, flight)) return fail("home parking");
        const int reserve = build(type, {44, 100});
        if (reserve < 0 || !fill(reserve, parked)) return fail("reserve parking");
        const auto spot = [](const auto& p) {
            return std::make_tuple(p.x, p.y, runtimeObjectRenderX(p), runtimeObjectRenderY(p),
                runtimeObjectRenderLevel(p), p.facing);
        };
        std::array<decltype(spot(*findObjectById(s, parked[0]))), 4> reference;
        for (int i = 0; i < 4; ++i) reference[i] = spot(*findObjectById(s, parked[i]));
        const auto step = [](auto& state) {
            RuntimeSnapshotActiveStateScope active(state);
            ++state.tick;
            advanceRuntimeSimulation(state, false);
            completeRuntimeWorldRefresh(state);
        };
        initializeRuntimeOfflineGameplayRouting(s);
        step(s);
        auto* target = addRuntimeObjectInstanceForOwner(s, runtimeSkirmishOwnerForSlot(1),
            RuntimeBuildKind::Building, "NACNST", {90, 92}, std::nullopt, false);
        if (!target) return fail("target");
        target->buildAnimTicksRemaining = 0;
        const int enemy = target->instanceId;
        s.selectedObjectIds.assign(flight.begin(), flight.end());
        if (!dispatchRuntimeTargetOrderFromUi(s, RuntimeMultiplayerGameplayTargetOrderKind::Primary,
            runtimeCellPointForObject(*target), target) || s.lastCommand.acceptedCount != 4)
            return fail("group attack");
        int shots = 0;
        for (int n = 0; n < 30 * hz && shots < 4; ++n) {
            step(s);
            shots += s.actionSummary.attacksThisTick;
        }
        if (shots != 4) return fail("expected four launches");
        for (const int id : flight) {
            const auto* p = findObjectById(s, id);
            if (!p || !p->airborne || p->currentAmmo || p->dockedToObjectId != home)
                return fail("outbound reservation or ammo");
        }
        const auto* field = findObjectById(s, home);
        if (!field) return fail("departure field missing");
        const auto hit = runtimeProjectileTargetPosition(s, *field);
        RuntimeProjectileEffect strike;
        strike.actorId = nextRuntimeProjectileActorId(s);
        strike.attackerObjectId = enemy;
        strike.owner = runtimeSkirmishOwnerForSlot(1);
        strike.targetObjectId = home;
        strike.currentCell = strike.toCell = hit.cell;
        strike.toLevel = hit.level;
        strike.damage = 20000;
        strike.warheadId = "AP";
        strike.ag = strike.affectsEnemies = true;
        if (!applyRuntimeProjectileImpact(s, strike) || findObjectById(s, home)) return fail("field loss");
        const auto waiting = [&](int id) {
            const auto* p = findObjectById(s, id);
            const auto order = s.behaviors.find(id);
            return p && p->airborne && p->currentAmmo == 0 && p->dockedToObjectId < 0 && p->dockIndex < 0
                && order != s.behaviors.end() && order->second.kind == RuntimeBehaviorKind::Move
                && order->second.state == RuntimeBehaviorState::Blocked
                && order->second.pendingAllowedOccupiedObjectId < 0;
        };
        int stable = 0;
        for (int n = 0; n < 40 * hz && stable < 2 * hz; ++n) {
            step(s);
            stable = std::all_of(flight.begin(), flight.end(), waiting) ? stable + 1 : 0;
            for (int i = 0; i < 4; ++i) {
                const auto* p = findObjectById(s, parked[i]);
                if (!p || p->airborne || p->dockIndex != i || p->dockedToObjectId != reserve
                    || spot(*p) != reference[i]) return fail("displaced parked aircraft");
            }
        }
        if (stable < 2 * hz) return fail("full airport did not hold the flight");
        const auto restore = [&](auto& from, auto& to, bool canonical) {
            std::ostringstream bytes, normalized;
            IniFile ini, extra;
            if (!writeRuntimeStateToStream(from, bytes, error) || !ini.loadFromString(bytes.str()))
                return fail("write state " + error);
            if (canonical && (!writeRuntimeMultiplayerSnapshotExtension(from, bytes, error)
                || !extra.loadFromString(bytes.str())
                || !writeRuntimeMultiplayerSnapshotCanonicalIni(extra, normalized, error)
                || !extra.loadFromString(normalized.str()))) return fail("snapshot " + error);
            seedRuntimeLoadScratch(to, from, false);
            RuntimeSnapshotActiveStateScope loaded(to);
            if (!materializeRuntimeLoadStateFromIni(to, ini, error)
                || (canonical && !materializeRuntimeMultiplayerSnapshotExtension(to, extra, error)))
                return fail("restore state " + error);
            to.runtimeSoundsEnabled = to.runtimePreferencePersistenceEnabled = to.visionEnabled = false;
            initializeRuntimeOfflineGameplayRouting(to);
            return true;
        };
        auto saved = makeProbe(), snapshot = makeProbe();
        if (!restore(s, *saved, false) || !restore(s, *snapshot, true)) return false;
        const auto same = [&](auto& other) {
            if (s.tick != other.tick || s.aircraftServices.stateHash() != other.aircraftServices.stateHash()
                || serializeRuntimeActiveAircraftFlights(s) != serializeRuntimeActiveAircraftFlights(other))
                return false;
            for (int id : flight) {
                const auto* a = findObjectById(s, id);
                const auto* b = findObjectById(other, id);
                if (!a || !b || a->mission != b->mission || a->airborne != b->airborne
                    || a->currentAmmo != b->currentAmmo || a->dockedToObjectId != b->dockedToObjectId
                    || a->dockIndex != b->dockIndex || spot(*a) != spot(*b)) return false;
            }
            return true;
        };
        if (!same(*saved) || !same(*snapshot)) return fail("waiting state after load");
        const auto release = [&](auto& state, int pad) {
            RuntimeSnapshotActiveStateScope active(state);
            RuntimeObjectExitRequest exit;
            exit.kind = RuntimeObjectExitKind::ScriptRemoved;
            exit.tick = state.tick;
            exit.objectId = parked[pad];
            exit.suppressCrew = true;
            return queueRuntimeObjectExit(state, exit) == RuntimeObjectExitQueueResult::Queued
                && drainRuntimeObjectExitQueue(state) && !findObjectById(state, parked[pad]);
        };
        const int start = s.tick;
        int first = -1, firstPad = -1, complete = 0;
        std::set<int> opened;
        for (int n = 0; n < hz * 90; ++n) {
            // Open a non-prefix slot first. The other three remain occupied
            // until the first reservation has survived a complete retry period.
            if (n == hz || n == 4 * hz) {
                for (int pad : {2, 0, 3, 1}) {
                    if ((pad == 2) != (n == hz)) continue;
                    if (!release(s, pad) || !release(*saved, pad) || !release(*snapshot, pad))
                        return fail("release parked aircraft");
                    opened.insert(pad);
                }
            }
            step(s);
            step(*saved);
            step(*snapshot);
            if (!same(*saved) || !same(*snapshot)) return fail("divergence during diversion");
            paired += 2;
            std::set<int> assigned;
            complete = 0;
            for (int id : flight) {
                const auto* p = findObjectById(s, id);
                if (!p) return fail("aircraft missing");
                if (p->dockedToObjectId < 0) {
                    if (!waiting(id)) return fail("unassigned aircraft left holding state");
                    continue;
                }
                const int pad = p->dockIndex;
                if (p->dockedToObjectId != reserve || !opened.count(pad) || !assigned.insert(pad).second)
                    return fail("collision or wrong host");
                if (first < 0) {
                    first = id;
                    firstPad = pad;
                }
                if (id == first && pad != firstPad) return fail("first reservation moved");
                if (p->airborne) {
                    if (p->currentAmmo != 0) return fail("airborne reload");
                } else {
                    if (p->mission != "Dock" || spot(*p) != reference[pad]
                        || p->currentAmmo < 0 || p->currentAmmo > 1) return fail("touchdown pose or magazine");
                    if (p->currentAmmo == 1) ++complete;
                }
            }
            if (n >= 3 * hz && n < 4 * hz && (assigned.size() != 1 || firstPad != 2))
                return fail("single available pad");
            if (complete == 4) break;
        }
        if (complete != 4) return fail("service deadline");
        ++cases;
        std::cout << "Airport diversion " << type << " hz=" << hz << " waitTick=" << start
            << " serviceTick=" << s.tick << " firstPad=" << firstPad << " reloaded=" << complete << '\n';
    }
    std::cout << "Airport capacity passed cases=" << cases << " pairedTicks=" << paired << '\n';
    return true;
}
