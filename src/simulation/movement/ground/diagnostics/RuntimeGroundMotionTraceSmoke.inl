// Track the logical cell separately from the body between ticks. No camera,
// window, wall clock or frame capture participates in these measurements.
template<class MakeProbe>
bool runRuntimeGroundMotionTraceSmoke(const MakeProbe& makeProbe, std::string& error) {
    auto assets = makeProbe();
    assets->report = buildRuntimeStartupReport(assets->config, &assets->world,
        &assets->theater, &assets->art, &assets->rules, &assets->mapFacts);
    if (!assets->report.success || assets->config.multiplayerActive || assets->config.noCooldown
        || !assets->config.modRootPath.empty() || !assets->config.gameModeRulesOverride.empty()) {
        error = "Ground motion requires ordinary offline rules and a loaded map";
        return false;
    }

    struct Pose {
        int x, y, facing;
        double bodyX, bodyY;
        bool moving;
        bool operator==(const Pose&) const = default;
    };
    const auto readPose = [](const auto& actor) {
        const auto offset = worldObjectSubCellOffset(actor);
        return Pose{actor.x, actor.y, int(actor.facing),
            runtimeObjectRenderX(actor) + offset.x, runtimeObjectRenderY(actor) + offset.y,
            actor.renderMoveActive};
    };
    const auto distance = [](const Pose& a, const Pose& b) {
        return std::hypot(a.bodyX - b.bodyX, a.bodyY - b.bodyY);
    };
    int cases = 0;
    std::cout << std::unitbuf
        << "motion,type,hz,route,tick,event,cellX,cellY,facing,bodyX,bodyY,moving\n";
    for (const std::string type : {"E1", "MTNK", "FV"}) for (int hz : {30, 60}) {
        int clearTicks = 0;
        for (const std::string route : {"straight", "ore", "diagonal", "turn", "stop", "reverse"}) {
            const auto fail = [&](const std::string& why) {
                error = "Ground motion " + type + " " + std::to_string(hz) + " " + route + ": " + why;
                return false;
            };
            auto storage = makeProbe();
            auto& s = *storage;
            s.config.fixedTickHz = hz;
            s.config.playerSlots.clear();
            s.config.computerAiEnabled = s.config.crates = s.config.shortGame = false;
            s.config.superweapons = s.runtimeSoundsEnabled = s.visionEnabled = false;
            s.runtimePreferencePersistenceEnabled = false;
            s.runtimeSuppressPlayerAudioFeedback = true;
            s.rules = assets->rules;
            s.art = assets->art;
            s.theater = assets->theater;
            s.report = assets->report;
            s.rulesLoaded = s.artLoaded = s.theaterLoaded = true;
            s.economy.owner = "Americans";
            s.economy.credits = 10000;
            s.economy.skirmishStartApplied = s.triggers.bootstrapComplete = true;
            initializeRuntimeLocalProductionLanes(s.economy);
            RuntimeHumanHouseAuthority local;
            local.owner = s.economy.owner;
            local.canonicalOwner = "americans";
            local.localFacade = true;
            s.humanHouseAuthorities.push_back(std::move(local));
            for (int y = 1; y <= 30; ++y) for (int x = 1; x <= 32; ++x) {
                TerrainCell cell;
                cell.x = x;
                cell.y = y;
                cell.cellIndex512 = runtimeCellKey(x, y);
                cell.tileIndex = cell.subTileIndex = 0;
                s.world.accessTerrainCells().push_back(cell);
            }

            const bool diagonal = route == "diagonal";
            auto* unit = addRuntimeObjectInstance(s, runtimeBuildKindForUnitTypeId(s.rules, type.c_str()),
                type.c_str(), {6, 8});
            if (!unit) return fail("missing unit");
            const int id = unit->instanceId;
            unit->facing = runtimeFacingFromDelta(route == "turn" ? -1 : 1, diagonal ? 1 : 0);
            initializeRuntimeNavigation(s);
            for (int y = 1; y <= 30; ++y) for (int x = 1; x <= 32; ++x) {
                auto& info = s.terrainInfoByCell.at(runtimeCellKey(x, y));
                const bool ore = route == "ore" && x >= 11 && x <= 17;
                info.movementLandType = info.authoredLandType = ore
                    ? RuntimeTerrainLandType::Tiberium : RuntimeTerrainLandType::Clear;
                info.water = info.shore = info.bridge = false;
                info.passable = true;
                info.cost = 10;
            }
            RuntimeSnapshotActiveStateScope active(s);
            applySelection(s, {id}, false, false);
            RuntimeCellPoint goal{22, diagonal ? 24 : 8};
            const auto pose = [&] { return readPose(*findObjectById(s, id)); };
            const auto log = [&](const char* event) {
                const auto p = pose();
                std::cout << "motion," << type << ',' << hz << ',' << route << ',' << s.tick << ','
                    << event << ',' << p.x << ',' << p.y << ',' << p.facing << ','
                    << p.bodyX << ',' << p.bodyY << ',' << p.moving << '\n';
            };
            const auto step = [&] {
                ++s.tick;
                advanceRuntimeSimulation(s, false);
                completeRuntimeWorldRefresh(s);
                const auto* actor = findObjectById(s, id);
                return actor && actor->alive;
            };
            const auto order = [&] {
                const auto before = pose();
                issueRuntimeMoveCommand(s, goal);
                return s.lastCommand.acceptedCount == 1 && s.behaviors.contains(id)
                    && pose() == before;
            };
            const auto start = pose();
            log("start");
            if (!order()) return fail("move rejected or advanced without a tick");
            bool interrupted = false;
            int firstBody = -1, firstCell = -1, firstTurn = -1, arrival = -1, rest = -1;
            int entry = -1, exit = -1;
            for (int i = 0; i < 90 * hz; ++i) {
                const auto prev = pose();
                if (!step()) return fail("lost unit");
                const auto p = pose();
                if (!std::isfinite(distance(prev, p)) || distance(prev, p) > 0.5)
                    return fail("invalid body displacement");
                if (p.x != prev.x || p.y != prev.y) {
                    log("cell");
                    if (firstCell < 0) firstCell = s.tick;
                    if (std::abs(p.x - prev.x) > 1 || std::abs(p.y - prev.y) > 1)
                        return fail("skipped a cell");
                    if (diagonal ? p.y != p.x + 2 : p.y != 8) return fail("unexpected route");
                    if (p.x == 11) entry = s.tick;
                    if (p.x == 18) exit = s.tick;
                }
                if (firstBody < 0 && distance(start, p) > 1e-9) {
                    log("body");
                    firstBody = s.tick;
                }
                if (p.facing != prev.facing) {
                    log("turn");
                    if (firstTurn < 0) firstTurn = s.tick;
                }
                if (!interrupted && (route == "stop" || route == "reverse") && p.x >= 13
                    && p.moving && distance(prev, p) > 1e-9) {
                    interrupted = true;
                    if (route == "stop") {
                        issueRuntimeStopCommand(s);
                        const auto stopped = pose();
                        log("stop");
                        if (distance(stopped, p) > 1e-9 || stopped.moving) return fail("stop jumped");
                        for (int t = 0; t < hz; ++t)
                            if (!step() || pose() != stopped) return fail("drift while stopped");
                        log("restart");
                    } else {
                        goal = {4, 8};
                        log("reverse");
                    }
                    if (!order()) return fail("interrupted order rejected or changed position");
                    continue;
                }
                if (p.x == goal.x && p.y == goal.y) {
                    if (arrival < 0) {
                        log("arrive");
                        arrival = s.tick;
                    }
                    if (!p.moving && !s.behaviors.contains(id)) {
                        rest = s.tick;
                        log("settled");
                        for (int t = 0; t < hz; ++t)
                            if (!step() || pose() != p) return fail("drift after arrival");
                        log("idle");
                        break;
                    }
                }
            }
            if (firstCell < 1 || firstBody < 1 || arrival < firstCell || rest < arrival
                || ((route == "turn" || route == "reverse") && firstTurn < 1)
                || ((route == "stop" || route == "reverse") && !interrupted))
                return fail("missing motion event");
            if (route == "straight" || route == "ore") {
                if (entry < 1 || exit <= entry) return fail("missing terrain boundaries");
                if (route == "straight") clearTicks = exit - entry;
                else if (type == "E1" ? exit - entry != clearTicks : exit - entry <= clearTicks)
                    return fail("unexpected travel time across ore");
            }
            std::cout << "Motion summary " << type << ' ' << hz << ' ' << route << " cell=" << firstCell
                << " body=" << firstBody << " turn=" << firstTurn << " arrival=" << arrival
                << " rest=" << rest << " crossing=" << (exit < 0 ? -1 : exit - entry) << '\n';
            ++cases;
        }
    }
    std::cout << "Ground motion trace passed: " << cases << " routes\n";
    return true;
}
