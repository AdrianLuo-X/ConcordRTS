// Issue the same group orders with the serial planner and the candidate
// executor. Compare simulation state after every tick, including interruptions.
template<class MakeProbe>
bool runRuntimeGroupPassageSmoke(const MakeProbe& makeProbe, std::string& error) {
    std::cout << std::unitbuf;
    std::string scene = "setup";
    const auto fail = [&](const std::string& why) {
        error = "Group passage " + scene + ": " + why;
        return false;
    };
    auto source = makeProbe();
    if (source->config.multiplayerActive || source->config.noCooldown
        || !source->config.modRootPath.empty() || !source->config.gameModeRulesOverride.empty())
        return fail("ordinary offline rules required");
    source->report = buildRuntimeStartupReport(source->config, &source->world, &source->theater,
        &source->art, &source->rules, &source->mapFacts);
    if (!source->report.success) return fail("could not load rules and terrain");
    source->rulesLoaded = source->artLoaded = source->theaterLoaded = true;
    int land = -1, water = -1;
    for (int i = 0; i < static_cast<int>(source->theater.getTotalTileSlots()); ++i) {
        TerrainCell c;
        c.tileIndex = i;
        c.subTileIndex = 0;
        const auto info = runtimeTerrainInfoForCell(*source, c);
        if (info.shore || info.ramp || info.bridge || info.cliff) continue;
        if (info.water && water < 0) water = i;
        if (info.passable && !info.water && land < 0) land = i;
        if (land >= 0 && water >= 0) break;
    }
    if (land < 0 || water < 0) return fail("flat land and water required");

    const auto step = [](auto& s) {
        RuntimeSnapshotActiveStateScope active(s);
        ++s.tick;
        advanceRuntimeSimulation(s, false);
        completeRuntimeWorldRefresh(s);
    };
    const auto digest = [&](const auto& s) {
        RuntimeSnapshotActiveStateScope active(s);
        error.clear();
        return runtimeStandaloneSimulationStateHash(s, error);
    };
    const auto prepare = [&](auto& s, bool parallel, std::vector<int>& ids) {
        seedRuntimeLoadScratch(s, *source, false);
        s.config.playerSlots.clear();
        s.config.gameMode = "Battle";
        s.config.playerCountry = "Americans";
        s.config.fixedTickHz = 30;
        s.config.computerAiEnabled = s.config.shortGame = s.config.superweapons = s.config.crates = false;
        s.runtimeSoundsEnabled = s.runtimePreferencePersistenceEnabled = s.visionEnabled = false;
        s.runtimeSuppressPlayerAudioFeedback = true;
        s.mapFacts = {};
        s.mapFactsLoaded = false;
        s.report.map.size.clear();
        s.report.map.localSize.clear();
        s.report.map.width = s.report.map.height = -1;
        s.world.accessObjects().clear();
        s.world.accessTerrainCells().clear();
        s.world.accessTerrainObjects().clear();
        s.world.accessSmudges().clear();
        s.terrainByCell.clear();
        s.terrainInfoByCell.clear();
        const bool bridge = scene == "bridge" || scene == "collapse";
        const auto& overlays = s.rules.getOverlayTypes();
        for (int y = 1; y <= 23; ++y) for (int x = 1; x <= 33; ++x) {
            TerrainCell cell;
            cell.x = x;
            cell.y = y;
            cell.cellIndex512 = y * 512 + x;
            const bool channel = bridge ? (x > 13 && x < 19)
                : (scene != "open" && scene != "landing" && x == 16 && y != 12);
            cell.tileIndex = channel ? water : land;
            cell.subTileIndex = 0;
            if (bridge && x >= 13 && x <= 19 && y >= 11 && y <= 13) {
                const char* id = x == 13 ? "LOBRDB21" : x == 19 ? "LOBRDB19" : "LOBRDB01";
                const auto found = std::find_if(overlays.begin(), overlays.end(),
                    [id](const auto& entry) { return entry.id == id; });
                if (found == overlays.end()) return fail("missing bridge overlay");
                cell.hasOverlay = true;
                cell.overlayType = id;
                cell.overlayFrame = y - 11;
                cell.overlayImage = found->image;
                cell.overlayIndex = static_cast<int>(found - overlays.begin());
            }
            s.world.accessTerrainCells().push_back(cell);
        }
        s.economy.owner = s.config.playerCountry;
        const bool landing = scene == "landing";
        if (landing) {
            auto& slot = s.config.playerSlots.emplace_back();
            slot.enabled = slot.human = slot.local = true;
            slot.country = s.config.playerCountry;
            auto& opponent = s.config.playerSlots.emplace_back();
            opponent.enabled = true;
            opponent.country = "Russians";
            s.economy.owner = runtimeSkirmishOwnerForSlot(0);
        }
        for (int i = 0; i < (landing ? 6 : 14); ++i) {
            const char* type = landing ? (i < 3 ? "MTNK" : "SHAD") : (i < 8 ? "MTNK" : "E1");
            const RuntimeCellPoint start{4 + 2 * (i % 4), 8 + 2 * (i / 4)};
            auto* o = addRuntimeObjectInstance(s, runtimeBuildKindForUnitTypeId(s.rules, type), type, start);
            if (!o) return fail("cannot create group");
            o->facing = runtimeFacingFromDelta(1, 0);
            o->mission = "Sleep";
            o->harvestAutoSearchSuspended = true;
            ids.push_back(o->instanceId);
        }
        if (landing && !addRuntimeObjectInstanceForOwner(s, runtimeSkirmishOwnerForSlot(1),
                RuntimeBuildKind::Building, "NAPOWR", {2, 20})) return fail("opponent setup");
        initializeRuntimeNavigation(s);
        initializeRuntimeEconomy(s);
        initializeRuntimeTriggers(s);
        s.economy.skirmishStartApplied = s.triggers.bootstrapComplete = true;
        s.humanHouseAuthorities.clear();
        RuntimeHumanHouseAuthority local;
        local.country = s.config.playerCountry;
        local.owner = s.economy.owner = landing ? runtimeSkirmishOwnerForSlot(0) : local.country;
        local.canonicalOwner = runtimeCanonicalHumanHouseOwner(local.owner);
        local.localFacade = true;
        s.humanHouseAuthorities.push_back(local);
        ensureRuntimeSubcellsInitialized(s);
        ensureRuntimeSpecialMechanismsInitialized(s);
        ensureRuntimeSuperWeaponsInitialized(s);
        ensureRuntimeLightingInitialized(s);
        ensureRuntimeParticlesInitialized(s);
        initializeRuntimeOfflineGameplayRouting(s);
        if (bridge) {
            s.destroyableBridges = true;
            for (int y = 11; y <= 13; ++y) for (int x : {12, 20}) {
                auto& info = s.terrainInfoByCell.at(runtimeCellKey(x, y));
                info.ramp = true;
                info.movementRampType = 1;
            }
            s.pathTerrainCache.valid = s.pathTerrainCache.dynamicValid = false;
        }
        s.pathCandidateRunnerChecked = true;
        if (parallel) s.pathCandidateRunner = std::make_unique<PathGoalCandidateRunner>(
            4, true, concord::tasks::ExecutorConfig{}, PathGoalCandidateMode::Parallel);
        return true;
    };
    std::size_t adopted = 0;
    const auto run = [&]() {
        auto serial = makeProbe();
        auto parallel = makeProbe();
        std::vector<int> ids, otherIds;
        if (!prepare(*serial, false, ids) || !prepare(*parallel, true, otherIds)) return false;
        if (ids != otherIds) return fail("initial roster differs");
        const bool landing = scene == "landing";
        const bool denied = scene == "sealed" || scene == "collapse";
        const RuntimeCellPoint gate{16, 12};
        RuntimeCellPoint goal{27, 12};
        int orders = 0, obstacle = -1, leader = -1, trigger = -1, released = -1;
        const auto command = [&](auto& s, bool stop) {
            RuntimeSnapshotActiveStateScope active(s);
            s.selectedObjectIds = stop ? std::vector<int>{leader} : ids;
            if (stop) {
                issueRuntimeStopCommand(s);
                const auto* actor = findObjectById(s, leader);
                return actor && !actor->renderMoveActive;
            }
            issueRuntimeMoveCommand(s, goal);
            return s.lastCommand.acceptedCount == static_cast<int>(ids.size())
                && s.lastCommand.rejectedCount == 0;
        };
        const auto move = [&] {
            ++orders;
            return command(*serial, false) && command(*parallel, false);
        };
        if (!move()) return fail("initial group order rejected");
        if (landing) {
            for (int i = 0; i < 3; ++i) {
                const auto& ground = serial->behaviors.at(ids[i]);
                const auto& air = serial->behaviors.at(ids[i + 3]);
                if (!ground.pendingHasSharedGoal || ground.pendingSharedGoal != goal
                    || air.pendingHasSharedGoal || ground.moveTarget != air.moveTarget)
                    return fail("landing conflict did not preserve ground formation");
            }
        }
        std::map<int, int> waiting, worst;
        std::set<int> passed;
        std::vector<std::pair<int, int>> order;
        int repaths = 0, blocked = 0, idle = 0, bridgeTraffic = 0, rampTraffic = 0, fatalities = 0;
        int firstBlock = -1, firstFailure = -1, bodyWait = 0;
        int checked = 0;
        const auto compare = [&] {
            const auto hash = digest(*serial);
            if (!hash || !error.empty() || hash != digest(*parallel) || !error.empty())
                return fail("planner mismatch at tick " + std::to_string(serial->tick) + " " + error);
            ++checked;
            return true;
        };
        if (!compare()) return false;
        // Check a mid-order save and a replay that starts at the same tick.
        decltype(serial) loaded, viewer;
        RuntimeMatchReplayHeader header, decoded;
        RuntimeMatchReplayWriter writer;
        RuntimeMatchReplayReader reader;
        std::stringstream bytes(std::ios::in | std::ios::out | std::ios::binary);
        std::set<int> loadDifferences;
        const auto checkLoaded = [&]() {
            for (const int id : ids) {
                const auto* a = findObjectById(*serial, id);
                const auto* b = findObjectById(*loaded, id);
                if (a && b && a->alive == b->alive && a->x == b->x && a->y == b->y
                    && a->airborne == b->airborne && a->facing == b->facing
                    && a->renderMoveActive == b->renderMoveActive
                    && std::abs(runtimeObjectRenderX(*a) - runtimeObjectRenderX(*b)) <= 1e-8
                    && std::abs(runtimeObjectRenderY(*a) - runtimeObjectRenderY(*b)) <= 1e-8) continue;
                if (!loadDifferences.insert(id).second) continue;
                std::cout << "Load difference " << id << " tick=" << serial->tick << '\n';
                const auto describe = [&](auto& s, const auto* o, const char* role) {
                    if (!o) return;
                    std::cout << "Pose " << role << ' ' << id << ' ' << o->x << ',' << o->y
                        << " xy=" << runtimeObjectRenderX(*o) << ',' << runtimeObjectRenderY(*o)
                        << " facing=" << int(o->facing) << " active=" << o->renderMoveActive
                        << " air=" << o->airborne << " finished=" << s.skirmishMatchFinished;
                    const auto it = s.behaviors.find(id);
                    if (it != s.behaviors.end()) {
                        const auto& m = it->second;
                        std::cout << " kind=" << int(m.kind) << " state=" << int(m.state)
                            << " cool=" << m.moveCooldownTicks << " remaining=" << m.renderMoveTicksRemaining
                            << " total=" << m.renderMoveTicksTotal << " path=" << m.path.size()
                            << " pending=" << m.pathRequestPending << " shared=" << m.pendingHasSharedGoal
                            << " group=" << m.pendingIgnoredObjectIds.size() << " target="
                            << m.moveTarget.x << ',' << m.moveTarget.y;
                    }
                    std::cout << '\n';
                };
                describe(*serial, a, "live");
                describe(*loaded, b, "load");
            }
        };
        const auto checkpoint = [&]() {
            const auto& s = *serial;
            RuntimeSnapshotActiveStateScope active(s);
            std::ostringstream save;
            IniFile ini;
            if (!writeRuntimeStateToStream(s, save, error) || !ini.loadFromString(save.str()))
                return fail("movement save " + error);
            // Exercise full ordinary loads both with and without the optional
            // group section, and reject a duplicate actor in its final row.
            const auto text = save.str();
            const auto first = text.find("\n[FormationMoveRoutes]\n");
            const auto after = first == std::string::npos ? first : text.find("\n[", first + 1);
            if (after == std::string::npos || ini.getValue("FormationMoveRoutes", "Count", "") != "6")
                return fail("incomplete group save");
            const auto probeLoad = [&](const std::string& payload, bool valid) {
                auto scratch = makeProbe();
                seedRuntimeLoadScratch(*scratch, s, s.visionEnabled);
                RuntimeSnapshotActiveStateScope nested(*scratch);
                IniFile doc;
                std::string why;
                if (!doc.loadFromString(payload)) return false;
                const bool accepted = materializeRuntimeLoadStateFromIni(*scratch, doc, why);
                return valid ? accepted : (!accepted && why.starts_with("invalid formation move"));
            };
            if (!probeLoad(text.substr(0, first) + text.substr(after), true)) return fail("legacy movement load");
            auto duplicate = text;
            const auto row = text.find("\n5=", first);
            if (row == std::string::npos || row >= after) return fail("missing last group row");
            duplicate.replace(row + 3, text.find('\n', row + 3) - (row + 3),
                ini.getValue("FormationMoveRoutes", "0", ""));
            if (!probeLoad(duplicate, false)) return fail("duplicate move accepted");
            std::cout << "Landing legacy load and duplicate rejection passed\n";
            loaded = makeProbe();
            seedRuntimeLoadScratch(*loaded, s, s.visionEnabled);
            {
                RuntimeSnapshotActiveStateScope loadScope(*loaded);
                if (!materializeRuntimeLoadStateFromIni(*loaded, ini, error))
                    return fail("movement load " + error);
                loaded->runtimeSoundsEnabled = loaded->runtimePreferencePersistenceEnabled = false;
                initializeRuntimeOfflineGameplayRouting(*loaded);
                for (const int id : ids) {
                    const auto& a = s.behaviors.at(id);
                    const auto& b = loaded->behaviors.at(id);
                    if (a.pendingIgnoredObjectIds != b.pendingIgnoredObjectIds || a.path != b.path
                        || a.pendingHasSharedGoal != b.pendingHasSharedGoal
                        || (a.pendingHasSharedGoal && a.pendingSharedGoal != b.pendingSharedGoal))
                        return fail("movement intent changed at load for " + std::to_string(id));
                }
            }
            checkLoaded();
            header.fixedTickHz = s.config.fixedTickHz;
            header.initialTick = s.tick;
            header.initialHash = runtimeMatchReplayStateHash(s, error);
            header.compatibility = s.rules.getDetailRulesHash();
            header.config = serializeRuntimeMatchReplayConfig(s.config);
            if (!header.initialHash || !writeRuntimeMatchReplayWorld(s, header.initialState, error)
                || !writer.begin(bytes, header, error) || !reader.begin(bytes, decoded, error)
                || header != decoded) return fail("recording setup " + error);
            viewer = makeProbe();
            seedRuntimeLoadScratch(*viewer, s, s.visionEnabled);
            std::vector<std::pair<std::string, std::uint64_t>> actual;
            if (!restoreRuntimeMatchReplayWorld(*viewer, decoded.config, decoded.initialState,
                    decoded.initialTick, decoded.initialHash, error, &actual, nullptr)) {
                std::string aux;
                decltype(actual) expected;
                runtimeMatchReplayStateHash(s, aux, &expected);
                const auto same = std::mismatch(expected.begin(), expected.end(), actual.begin(), actual.end());
                std::cout << "Landing replay matching sections=" << same.first - expected.begin()
                    << " of " << expected.size() << " restored=" << actual.size() << '\n';
                return fail("replay setup " + error);
            }
            viewer->runtimeSoundsEnabled = viewer->runtimePreferencePersistenceEnabled = false;
            return true;
        };
        const auto record = [&](bool finish) {
            RuntimeMatchReplayRecord sent, received;
            sent.kind = finish ? RuntimeMatchReplayRecordKind::Finish : RuntimeMatchReplayRecordKind::Step;
            sent.tick = serial->tick;
            sent.stateHash = runtimeMatchReplayStateHash(*serial, error);
            if (!sent.stateHash || !writer.append(sent, error) || !reader.next(received, error)
                || received != sent) return fail("record " + error);
            if (!finish) {
                step(*loaded);
                step(*viewer);
            }
            if (viewer->tick != received.tick || loaded->tick != received.tick
                || runtimeMatchReplayStateHash(*viewer, error) != received.stateHash)
                return fail("replay divergence at " + std::to_string(received.tick));
            checkLoaded();
            return true;
        };
        const auto mutate = [&](auto& s, bool open) {
            RuntimeSnapshotActiveStateScope active(s);
            if (scene == "collapse") {
                const auto damage = damageRuntimeBridgeAtCell(s, gate, s.rules.getBridgeStrength(),
                    0, -1, s.economy.owner);
                return damage.hit && damage.destroyed;
            }
            if (!open) {
                const auto* wall = addRuntimeObjectInstance(s, RuntimeBuildKind::Building, "GAPILL", gate);
                if (!wall || (obstacle >= 0 && obstacle != wall->instanceId)) return false;
                obstacle = wall->instanceId;
            } else {
                if (!runtimeApplyCrateObjectOnlyDamage(s, gate, obstacle, 100000.0, "Super", s.tick))
                    return false;
                const auto* wall = findObjectById(s, obstacle);
                if (wall && wall->alive) return false;
            }
            completeRuntimeWorldRefresh(s);
            return true;
        };
        for (int n = 0; n < 3600; ++n) {
            auto& s = *serial;
            const int now = s.tick;
            if ((scene == "breach" || scene == "sealed") && now == 30) {
                trigger = now;
                if (!mutate(s, false) || !mutate(*parallel, false)) return fail("blocker creation");
            }
            if (scene == "breach" && now == 480) {
                if (!passed.empty()) return fail("crossed intact blocker");
                released = now;
                if (!mutate(s, true) || !mutate(*parallel, true) || !move()) return fail("opening failed");
            }
            if (scene == "collapse" && trigger < 0 && bridgeTraffic > 0) {
                trigger = now;
                if (!mutate(s, false) || !mutate(*parallel, false)) return fail("bridge damage");
            }
            if ((scene == "stop" || scene == "hold") && trigger < 0) {
                for (const int id : ids) {
                    const auto* o = findObjectById(s, id);
                    if (o && o->x == gate.x && o->y == gate.y
                        && (scene == "hold" || o->kind == WorldObjectKind::Unit)) {
                        leader = id;
                        break;
                    }
                }
                if (leader >= 0) {
                    trigger = now;
                    if (!command(s, true) || !command(*parallel, true)) return fail("lead stop");
                }
            }
            if ((scene == "stop" || scene == "hold") && trigger >= 0 && now == trigger + 90) {
                const auto* stopped = findObjectById(s, leader);
                if (!stopped || stopped->x != gate.x || stopped->y != gate.y)
                    return fail("leader did not hold the gap");
                released = now;
                if (!move()) return fail("resume order rejected");
            }
            if (scene == "reverse" && trigger < 0 && !passed.empty()) {
                trigger = now;
                goal = {6, 12};
                if (!move()) return fail("return order rejected");
            }
            if (s.skirmishMatchFinished || parallel->skirmishMatchFinished)
                return fail("match ended before arrival");
            if (landing && now == 60) {
                const bool moving = std::any_of(ids.begin(), ids.begin() + 3, [&](int id) {
                    const auto* o = findObjectById(s, id);
                    return o && o->renderMoveActive;
                });
                if (!moving) return fail("checkpoint missed active ground movement");
                if (!checkpoint()) return false;
            }
            step(s);
            step(*parallel);
            if (!compare() || (viewer && !record(false))) return false;
            if (s.actionSummary.repathsThisTick != parallel->actionSummary.repathsThisTick
                || s.pathFailureStats.recordedFailures != parallel->pathFailureStats.recordedFailures
                || s.interactionStatus != parallel->interactionStatus)
                return fail("planner feedback mismatch at tick " + std::to_string(s.tick));
            repaths += s.actionSummary.repathsThisTick;
            if (s.pathFailureStats.recordedFailures && firstFailure < 0) firstFailure = s.tick;
            bool busy = false;
            fatalities = 0;
            for (const int id : ids) {
                const auto* o = findObjectById(s, id);
                if (!o || !o->alive) {
                    ++fatalities;
                    if (scene != "collapse") return fail("unit lost");
                    continue;
                }
                if (o->x == 16 && scene != "landing" && scene != "open"
                    && scene != "collapse" && scene != "bridge" && o->y != 12)
                    return fail("crossed outside single-cell opening");
                if (o->x >= 20 && passed.insert(id).second) order.emplace_back(id, s.tick);
                if (o->onBridge && o->x == 16) ++bridgeTraffic;
                if ((o->x == 12 || o->x == 20)
                    && s.terrainInfoByCell.at(runtimeCellKey(o->x, o->y)).ramp) ++rampTraffic;
                const auto it = s.behaviors.find(id);
                const bool waitingNow = it != s.behaviors.end()
                    && it->second.state == RuntimeBehaviorState::Blocked;
                waiting[id] = waitingNow ? waiting[id] + 1 : 0;
                if (waitingNow) {
                    if (firstBlock < 0) firstBlock = s.tick;
                    ++blocked;
                    if (o->renderMoveActive) ++bodyWait;
                    worst[id] = std::max(worst[id], waiting[id]);
                }
                busy |= o->renderMoveActive || (it != s.behaviors.end()
                    && it->second.kind == RuntimeBehaviorKind::Move
                    && it->second.state != RuntimeBehaviorState::Complete);
            }
            idle = busy ? 0 : idle + 1;
            if (denied ? (trigger >= 0 && s.tick - trigger >= 900)
                       : (idle >= 90 && (scene != "breach" || released > 0))) break;
        }
        const auto& stats = parallel->pathCandidateRunner->stats();
        std::cout << "Passage " << scene << " ticks=" << serial->tick << " hashes=" << checked
            << " moves=" << orders << " leader=" << leader << " changed=" << trigger << " resumed=" << released
            << " repaths=" << repaths << " blockedUnitTicks=" << blocked << " firstBlock=" << firstBlock
            << " pathFailures=" << serial->pathFailureStats.recordedFailures << " firstFailure=" << firstFailure
            << " bodyWait=" << bodyWait << " bridge=" << bridgeTraffic << " ramp=" << rampTraffic << " lost=" << fatalities
            << " idle=" << idle << " adopted=" << stats.adopted << " crossed=" << order.size() << '\n';
        for (const auto& [id, tick] : order) std::cout << "Cross " << scene << ' ' << id << ' ' << tick << '\n';
        int arrived = 0;
        for (const int id : ids) {
            const auto* o = findObjectById(*serial, id);
            if (!o || !o->alive) continue;
            const int radius = std::max(std::abs(o->x - goal.x), std::abs(o->y - goal.y));
            if (radius <= (landing ? 1 : 3)) ++arrived;
            if (waiting[id] > 0) {
                const auto& move = serial->behaviors.at(id);
                const auto cell = runtimeCellPointForObject(*o);
                const auto next = move.path.empty() ? cell : move.path.front();
                const auto admission = runtimeGroundBodyTransitionAdmission(*serial, *o, cell, next);
                std::cout << "Wait " << scene << ' ' << id << " at=" << cell.x << ',' << cell.y
                    << " pose=" << runtimeObjectRenderX(*o) << ',' << runtimeObjectRenderY(*o)
                    << " active=" << o->renderMoveActive << " next=" << next.x << ',' << next.y
                    << " count=" << move.path.size() << " held=" << admission.held
                    << " body=" << admission.bodyBlocked << " pending=" << move.pathRequestPending
                    << " blocks=" << move.blockedTicks << " repathAt=" << move.nextRepathTick
                    << " goal=" << move.moveTarget.x << ',' << move.moveTarget.y << '\n';
            }
            std::cout << "End " << scene << ' ' << id << ' ' << o->type << " cell=" << o->x << ','
                << o->y << " sub=" << o->subCell << " maxBlocked=" << worst[id] << '\n';
        }
        if (landing) {
            if (!viewer || !record(true) || !writer.finished() || !reader.finished())
                return fail("unfinished replay " + error);
            std::istringstream replay(bytes.str(), std::ios::binary);
            std::uint64_t steps = 0, commands = 0;
            if (!validateRuntimeMatchReplay(replay, decoded, steps, commands, error)
                || decoded != header || commands || steps != std::uint64_t(serial->tick - header.initialTick))
                return fail("replay validation " + error);
            std::cout << "Landing replay and load ticks=" << steps << '\n';
            if (!loadDifferences.empty()) {
                for (const int id : ids) {
                    const auto* o = findObjectById(*loaded, id);
                    if (o) std::cout << "Load end " << id << ' ' << o->x << ',' << o->y
                        << " active=" << o->renderMoveActive << " air=" << o->airborne << '\n';
                }
                return fail("saved movement diverged");
            }
        }
        adopted += stats.adopted;
        if (stats.mismatches || stats.unavailable) return fail("candidate runner failed");
        if (scene == "bridge" && (!bridgeTraffic || !rampTraffic)) return fail("unused bridge or ramp");
        if ((scene == "stop" || scene == "hold") && (leader < 0 || released < 0)) return fail("no stop in the gap");
        if (scene == "reverse" && trigger < 0) return fail("no reversal");
        if (denied) {
            if (trigger < 0 || (scene == "sealed" && !passed.empty())
                || (!blocked && firstFailure < 0 && !fatalities) || arrived == static_cast<int>(ids.size()))
                return fail("missing blocked-route feedback");
        } else if (arrived != static_cast<int>(ids.size()) || idle < 90
            || (scene != "reverse" && passed.size() != ids.size())) return fail("group did not settle");
        return true;
    };
    int cases = 0, failures = 0;
    for (const char* name : {"open", "gap", "bridge", "breach", "reverse", "hold", "stop", "sealed", "collapse", "landing"}) {
        scene = name;
        if (!run()) {
            std::cerr << error << '\n';
            ++failures;
        }
        ++cases;
    }
    std::cout << "Group passage scenes=" << cases << " failed=" << failures
        << " adopted=" << adopted << '\n';
    if (failures || !adopted) return fail("incomplete scenarios or no parallel work");
    return true;
}
