// Observe launched objects and the simulation's impact callback independently.
// The start of a carrier launch is not the release of its missile.
template<class MakeProbe>
bool runRuntimeWeaponTimelineSmoke(const MakeProbe& makeProbe, std::string& error) {
    std::cout << std::unitbuf;
    auto stock = makeProbe();
    auto& live = *stock;
    if (live.config.multiplayerActive || live.config.noCooldown
        || !live.config.modRootPath.empty() || !live.config.gameModeRulesOverride.empty()) {
        error = "Weapon timeline requires ordinary offline rules";
        return false;
    }
    live.report = buildRuntimeStartupReport(live.config, &live.world, &live.theater,
        &live.art, &live.rules, &live.mapFacts);
    if (!live.report.success) {
        error = "Could not load weapon test rules";
        return false;
    }
    live.rulesLoaded = live.artLoaded = live.theaterLoaded = true;
    int tile = -1;
    for (int i = 0; i < static_cast<int>(live.theater.getTotalTileSlots()); ++i) {
        TerrainCell c;
        c.tileIndex = i;
        c.subTileIndex = 0;
        const auto info = runtimeTerrainInfoForCell(live, c);
        if (info.passable && !info.water && !info.shore && !info.cliff && !info.ramp && !info.bridge) {
            tile = i;
            break;
        }
    }
    if (tile < 0) {
        error = "Weapon timeline needs flat ground";
        return false;
    }

    struct Case {
        std::string name;
        std::string unit;
        std::string weapon;
        int distance;
        int sourceLevel = 0;
        int targetLevel = 0;
    };
    struct Shot {
        int id = -1, tick = -1, impact = -1, expired = -1;
        int x = -1, y = -1, level = -1;
        double aimX = 0, aimY = 0;
        bool moved = false;
    };
    int cases = 0, failures = 0, shots = 0;
    const auto run = [&](const Case& c) {
        const auto fail = [&](const std::string& why) {
            std::cout << "Weapon failure " << c.name << " distance=" << c.distance
                << " reason=" << why << '\n';
            return false;
        };
        const bool launcher = c.name == "range";
        const bool air = c.name == "secondary";
        const bool forward = c.name == "forward";
        const bool lostAim = c.name == "lostAim";
        const bool moving = c.name == "moving" || forward || lostAim;
        const bool crossing = c.name == "crossing";
        const bool tracking = c.name == "tracking" || crossing;
        const bool exit = c.name == "exit";
        auto storage = makeProbe();
        auto& s = *storage;
        seedRuntimeLoadScratch(s, live, false);
        RuntimeSnapshotActiveStateScope active(s);
        s.config.playerSlots.clear();
        s.config.fixedTickHz = 30;
        s.config.playerCountry = "Americans";
        s.config.gameMode = "Battle";
        s.config.computerAiEnabled = s.config.shortGame = false;
        s.config.superweapons = s.config.crates = false;
        s.economy.owner = s.config.playerCountry;
        s.runtimeSuppressPlayerAudioFeedback = true;
        s.runtimeSoundsEnabled = s.runtimePreferencePersistenceEnabled = s.visionEnabled = false;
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
        for (int y = 1; y <= 30; ++y) for (int x = 1; x <= 44; ++x) {
            TerrainCell cell;
            cell.x = x;
            cell.y = y;
            cell.tileIndex = tile;
            cell.level = x < 18 ? c.sourceLevel : c.targetLevel;
            cell.subTileIndex = 0;
            cell.cellIndex512 = runtimeCellKey(x, y);
            s.world.accessTerrainCells().push_back(cell);
        }

        const RuntimeCellPoint origin{16, 14};
        const RuntimeCellPoint aim{origin.x + c.distance, origin.y};
        const auto add = [&](const std::string& type, bool enemy) {
            const auto pos = enemy ? aim : origin;
            auto* object = addRuntimeObjectInstanceForOwner(s, enemy ? "Russians" : s.economy.owner,
                runtimeBuildKindForUnitTypeId(s.rules, type), type, pos);
            if (!object) return -1;
            object->mission = enemy ? "Sleep" : "Guard";
            object->facing = object->turretFacing = runtimeFacingFromDelta(enemy ? -1 : 1, 0);
            object->level = enemy ? c.targetLevel : c.sourceLevel;
            object->renderLevel = object->level;
            if (!enemy && moving) object->weaponCooldownTicksRemaining = 18;
            if (enemy) {
                object->health = 100000;
                object->weaponCooldownTicksRemaining = 10000;
                if (air) object->airborne = true;
            }
            return object->instanceId;
        };
        const int source = add(c.unit, false);
        const int target = add(air ? "ZEP" : "HTNK", true);
        if (source < 0 || target < 0) return fail("unit setup");
        initializeRuntimeNavigation(s);
        initializeRuntimeEconomy(s);
        initializeRuntimeTriggers(s);
        s.economy.skirmishStartApplied = s.triggers.bootstrapComplete = true;
        s.economy.owner = s.config.playerCountry;
        s.humanHouseAuthorities.clear();
        RuntimeHumanHouseAuthority local;
        local.country = s.config.playerCountry;
        local.owner = s.economy.owner;
        local.canonicalOwner = runtimeCanonicalHumanHouseOwner(local.owner);
        local.localFacade = true;
        s.humanHouseAuthorities.push_back(local);
        ensureRuntimeSubcellsInitialized(s);
        ensureRuntimeSpecialMechanismsInitialized(s);
        ensureRuntimeSuperWeaponsInitialized(s);
        ensureRuntimeLightingInitialized(s);
        ensureRuntimeParticlesInitialized(s);
        initializeRuntimeOfflineGameplayRouting(s);
        s.pathCandidateRunnerChecked = true;
        const auto* actor = findObjectById(s, source);
        const auto* enemy = findObjectById(s, target);
        if (!actor || !enemy) return fail("missing unit");
        const auto profile = runtimeWeaponProfileForObject(s, *actor, enemy);
        if (!profile.weapon || profile.weaponId != c.weapon
            || profile.slot != (air ? RuntimeWeaponSlot::Secondary : RuntimeWeaponSlot::Primary))
            return fail("selection " + profile.weaponId + " " + runtimeWeaponSlotName(profile.slot));
        const auto& weapon = *profile.weapon;
        if (launcher && (weapon.minimumRange != 5 || weapon.range != 18)) return fail("range rules");
        const int burst = std::max(1, weapon.burst);
        if ((c.unit == "APOC" || c.unit == "FV") && burst != 2) return fail("burst rules");
        std::cout << "Weapon case " << c.name << " distance=" << c.distance << " unit=" << c.unit
            << " weapon=" << profile.weaponId << " slot=" << runtimeWeaponSlotName(profile.slot)
            << " burst=" << burst << " min=" << weapon.minimumRange << " max=" << weapon.range
            << " sourceLevel=" << actor->level << " targetLevel=" << enemy->level << '\n';
        s.selectedObjectIds = {source};
        if (moving) issueRuntimeMoveCommand(s, forward ? RuntimeCellPoint{18, 14} : RuntimeCellPoint{16, 27});
        else issueRuntimeAttackCommand(s, *enemy);
        if (s.lastCommand.acceptedCount != 1) return fail("order rejected");

        std::vector<Shot> rounds;
        int prepared = -1, release = -1, departed = -1;
        double distanceAtLaunch = -1;
        int shifted = -1, retargeted = -1;
        int readyTicks = 0, aligned = 0, deviating = 0, recentered = -1;
        bool turningAtExit = false;
        bool invalid = false;
        const auto findShot = [&](int id) -> Shot* {
            for (auto& r : rounds) if (r.id == id) return &r;
            return nullptr;
        };
        const auto launch = [&](int id, int tick, double x, double y, double z,
                                double tx, double ty, const std::string& kind) {
            if (findShot(id)) return;
            const auto* unit = findObjectById(s, source);
            if (!unit || tick != s.tick || kind != profile.weaponId) {
                invalid = true;
                return;
            }
            const int gap = rounds.empty() ? -1 : tick - rounds.back().tick;
            const auto order = s.behaviors.find(source);
            const bool travelling = order != s.behaviors.end() && order->second.kind == RuntimeBehaviorKind::Move;
            const bool displaced = runtimeObjectRenderX(*unit) != origin.x || runtimeObjectRenderY(*unit) != origin.y;
            Shot r;
            r.id = id;
            r.tick = tick;
            r.aimX = tx;
            r.aimY = ty;
            r.moved = travelling && displaced;
            rounds.push_back(r);
            std::cout << "Launch " << c.name << " id=" << id << " tick=" << tick
                << " gap=" << gap << " weapon=" << kind << " cell=" << unit->x << ',' << unit->y
                << " from=" << x << ',' << y << ',' << z << " aim=" << tx << ',' << ty
                << " moving=" << r.moved << " ammo=" << unit->currentAmmo << '\n';
        };
        const auto observe = [&](const RuntimeProjectileEffect& p) {
            if (launcher || p.attackerObjectId != source || p.generation != 0) return;
            if (p.spawnTick == s.tick) {
                if (p.targetObjectId != target || p.weaponSlot != runtimeWeaponSlotName(profile.slot))
                    invalid = true;
                launch(p.actorId, p.spawnTick, p.sourceX, p.sourceY, p.sourceZ,
                    p.targetX, p.targetY, p.weaponId);
            }
            auto* r = findShot(p.actorId);
            if (!r) return;
            if (tracking && shifted >= 0 && retargeted < 0 && r == &rounds.front()
                && (p.targetX != r->aimX || p.targetY != r->aimY)) retargeted = s.tick;
        };
        s.runtimeProjectileImpactObserver = [&](const RuntimeProjectileEffect& p, bool after) {
            if (after || p.attackerObjectId != source || p.generation != 0) return;
            if (launcher && !p.spawnedMissileDamage) return;
            observe(p);
            auto* r = launcher && !rounds.empty() ? &rounds.front() : findShot(p.actorId);
            if (!r || r->impact >= 0 || p.weaponId != profile.weaponId || p.spawnTick != r->tick) {
                invalid = true;
                return;
            }
            r->impact = s.tick;
            r->x = p.toCell.x;
            r->y = p.toCell.y;
            r->level = p.toLevel;
            std::cout << "Impact " << c.name << " id=" << r->id << " tick=" << s.tick
                << " at=" << r->x << ',' << r->y << ',' << r->level
                << " endpoint=" << p.targetX << ',' << p.targetY << ',' << p.targetZ
                << " targetPresent=" << (findObjectById(s, target) != nullptr) << '\n';
        };
        const int wanted = exit || moving || launcher ? 1 : burst * (c.name == "primary" || c.name == "flat" ? 2 : 1);
        for (int n = 0; n < 1600; ++n) {
            if ((exit && !rounds.empty() && departed < 0) || (lostAim && s.tick == 30)) {
                if (lostAim) {
                    const auto* tank = findObjectById(s, source);
                    turningAtExit = tank && tank->turretFacingClock.active()
                        && tank->turretFacing >= 0 && tank->turretFacing != tank->facing;
                }
                RuntimeObjectExitRequest leave;
                leave.objectId = target;
                leave.tick = s.tick;
                leave.kind = RuntimeObjectExitKind::ScriptRemoved;
                leave.reason = "weapon test withdrawal";
                if (queueRuntimeObjectExit(s, std::move(leave)) != RuntimeObjectExitQueueResult::Queued
                    || !drainRuntimeObjectExitQueue(s) || findObjectById(s, target))
                    return fail("target still present");
                departed = s.tick;
            }
            if (!rounds.empty() && tracking && shifted < 0) {
                auto* t = findMutableObjectById(s, target);
                if (!t) return fail("missing mobile target");
                if (crossing) {
                    // Give the target a short path, then let normal movement update its pose.
                    t->facing = runtimeFacingFromDelta(0, 1);
                    t->mission = "Moving";
                    RuntimeObjectBehavior move;
                    move.kind = RuntimeBehaviorKind::Move;
                    move.state = RuntimeBehaviorState::Moving;
                    move.moveTarget = {aim.x, aim.y + 2};
                    move.path.push_back({aim.x, aim.y + 1});
                    move.path.push_back(move.moveTarget);
                    s.behaviors[target] = std::move(move);
                } else {
                    // A single lateral step isolates the guidance update from the movement clock.
                    ++t->y;
                    t->renderY = t->y;
                    t->cell = runtimeCellKey(t->x, t->y);
                    initializeRuntimeNavigation(s);
                }
                shifted = s.tick;
            }
            int desired = -1;
            if (moving && rounds.empty()) {
                const auto* tank = findObjectById(s, source);
                const auto* unit = tank ? findRuntimeUnitType(s.rules, *tank) : nullptr;
                if (!unit || !unit->opportunityFire || unit->noMovingFire) return fail("opportunity rules");
                const auto order = s.behaviors.find(source);
                if (order != s.behaviors.end() && order->second.kind == RuntimeBehaviorKind::Move
                    && runtimeCombatCanAct(s, *tank) && tank->weaponCooldownTicksRemaining <= 1
                    && !s.combatDetails.hasPendingBurst(source)) {
                    const auto* candidate = selectRuntimeCombatOpportunityTarget(s, *tank, nullptr, 0.0,
                        unit->distributedFire, -1, false, false, true);
                    if (candidate && candidate->instanceId == target) {
                        ++readyTicks;
                        desired = runtimeFacingFromDelta(candidate->x - tank->x, candidate->y - tank->y);
                    }
                }
            }
            ++s.tick;
            advanceRuntimeSimulation(s, false);
            completeRuntimeWorldRefresh(s);
            if (s.skirmishMatchFinished || !findObjectById(s, source)) return fail("interrupted");
            if (lostAim && departed >= 0) {
                const auto& tank = *findObjectById(s, source);
                if (tank.turretFacing < 0 && !tank.turretFacingClock.active() && recentered < 0)
                    recentered = s.tick;
                if (s.tick == departed + 90) {
                    const auto move = s.behaviors.find(source);
                    std::cout << "Resume move departure=" << departed << " recentered=" << recentered
                        << " turning=" << turningAtExit << " cell=" << tank.x << ',' << tank.y << '\n';
                    if (!turningAtExit || recentered <= departed || !rounds.empty() || invalid
                        || tank.x != origin.x || tank.y <= origin.y || move == s.behaviors.end()
                        || move->second.kind != RuntimeBehaviorKind::Move
                        || move->second.moveTarget != RuntimeCellPoint{16, 27})
                        return fail("idle turn or path after target loss");
                    return true;
                }
            }
            if (desired >= 0) {
                const auto& tank = *findObjectById(s, source);
                const auto& clock = tank.turretFacingClock;
                const int turret = tank.turretFacing < 0 ? tank.facing : tank.turretFacing;
                if (turret == desired) ++aligned;
                if (turret != desired && (!clock.active() || clock.target != desired * 256)) ++deviating;
                if (readyTicks <= 5 || readyTicks % 10 == 0 || turret == desired)
                    std::cout << "Aim " << c.name << " tick=" << s.tick << " hull=" << tank.facing
                        << " turret=" << turret << " desired=" << desired << " clock="
                        << runtimeSerializeFacingClock(clock) << " position=" << runtimeObjectRenderX(tank)
                        << ',' << runtimeObjectRenderY(tank) << '\n';
            }
            if (launcher) {
                for (const auto& [id, m] : s.specialMechanisms.spawnedMissiles()) {
                    if (m.parentObjectId != source || m.targetObjectId != target) continue;
                    if (prepared < 0) {
                        prepared = s.tick;
                        const auto& unit = *findObjectById(s, source);
                        const auto* goal = findObjectById(s, target);
                        if (!goal) return fail("target lost during preparation");
                        const double distance = runtimeWeaponDistanceToTarget(s, unit, *goal, weapon);
                        std::cout << "Prepare range tick=" << prepared << " distance=" << distance
                            << " cell=" << unit.x << ',' << unit.y << '\n';
                        if (distance < weapon.minimumRange || distance > weapon.range) return fail("illegal range");
                        if ((runtimeCellPointForObject(unit) != origin) != (c.distance < 5 || c.distance > 18))
                            return fail("unnecessary move or no repositioning");
                    }
                    if (m.released && release < 0) {
                        const auto& unit = *findObjectById(s, source);
                        const auto* objective = findObjectById(s, target);
                        if (!objective) return fail("lost fixed target");
                        distanceAtLaunch = runtimeWeaponDistanceToTarget(s, unit, *objective, weapon);
                        release = s.tick;
                        launch(id, m.releaseTick, m.originX, m.originY, m.originZ, m.targetX, m.targetY, m.weaponId);
                    }
                }
            } else {
                for (const auto& p : s.projectiles) observe(p);
                for (const auto& p : s.recentExpiredProjectiles) if (p.spawnTick == s.tick) observe(p);
            }
            for (auto& r : rounds) {
                if (r.expired >= 0) continue;
                bool present = launcher && s.specialMechanisms.spawnedMissiles().contains(r.id);
                if (!launcher) for (const auto& p : s.projectiles) if (p.actorId == r.id) present = true;
                if (!present) {
                    r.expired = s.tick;
                    std::cout << "Expired " << c.name << " id=" << r.id << " tick=" << r.expired
                        << " impact=" << r.impact << '\n';
                }
            }
            if (invalid) return fail("launch or impact identity");
            if (static_cast<int>(rounds.size()) >= wanted && (!exit || s.tick > departed + 30)
                && std::all_of(rounds.begin(), rounds.end(), [](const Shot& r) { return r.expired >= 0; })) break;
        }
        s.runtimeProjectileImpactObserver = {};
        std::cout << "Weapon result " << c.name << " distance=" << c.distance << " prepared=" << prepared
            << " released=" << release << " range=" << distanceAtLaunch << " shots=" << rounds.size()
            << " ready=" << readyTicks << " aligned=" << aligned << " offAim=" << deviating
            << " shift=" << shifted << " follow=" << retargeted << " exit=" << departed << '\n';
        if (lostAim) return fail("target loss not checked");
        if (static_cast<int>(rounds.size()) != wanted) return fail("shot count");
        if (moving && (!rounds.front().moved || !readyTicks || !aligned)) return fail("no moving fire");
        if (moving && rounds.front().tick < 18) return fail("moving cooldown");
        if (exit && (rounds.front().impact != rounds.front().expired
            || rounds.front().x != aim.x || rounds.front().y != aim.y)) return fail("lost last aim point");
        if (tracking && (shifted < 0 || retargeted <= shifted)) return fail("no tracking");
        if (exit && (departed < 0 || rounds.front().expired <= departed)) return fail("target exit timing");
        if (launcher && (prepared < 0 || release <= prepared || distanceAtLaunch < 5 || distanceAtLaunch > 18))
            return fail("release timing or distance");
        int prev = -1;
        for (const auto& r : rounds) {
            if (r.tick <= prev || r.expired < r.tick) return fail("lifetime");
            if (!exit && (r.impact < r.tick || r.impact != r.expired)) return fail("unresolved hit");
            if (!tracking && !exit && (r.x != aim.x || r.y != aim.y)) return fail("stationary endpoint");
            if (crossing && (r.x != aim.x || r.y < aim.y || r.y > aim.y + 2)) return fail("path endpoint");
            if (tracking && !crossing && (r.x != aim.x || r.y != aim.y + 1)) return fail("tracking endpoint");
            if (!air && !exit && r.level != c.targetLevel) return fail("impact level");
            prev = r.tick;
            ++shots;
        }
        return true;
    };
    const auto test = [&](const Case& c) {
        ++cases;
        if (!run(c)) ++failures;
    };
    for (int distance : {4, 5, 6, 17, 18, 19}) test({"range", "V3", "V3Launcher", distance});
    test({"flat", "MTNK", "105mm", 4});
    test({"uphill", "MTNK", "105mm", 4, 0, 2});
    test({"downhill", "MTNK", "105mm", 4, 2, 0});
    test({"primary", "APOC", "120mmx", 4});
    test({"secondary", "APOC", "MammothTusk", 4});
    test({"fixed", "FV", "HoverMissile", 5});
    test({"forward", "MTNK", "105mm", 3});
    test({"moving", "MTNK", "105mm", 3});
    test({"lostAim", "MTNK", "105mm", 3});
    test({"tracking", "FV", "HoverMissile", 5});
    test({"crossing", "FV", "HoverMissile", 5});
    test({"exit", "FV", "HoverMissile", 5});
    std::cout << "Weapon timeline cases=" << cases << " shots=" << shots << " failed=" << failures << '\n';
    if (failures) error = "Weapon timeline checks failed";
    return failures == 0;
}
