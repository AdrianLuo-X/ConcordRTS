// Record the decision on the actual simulation tick, separately from the
// projectile launch and the actor's transition back to an idle mission.
template<class MakeProbe>
bool runRuntimeGuardTimelineSmoke(const MakeProbe& makeProbe, std::string& error) {
    std::cout << std::unitbuf;
    auto stock = makeProbe();
    if (stock->config.multiplayerActive || stock->config.noCooldown
        || !stock->config.modRootPath.empty() || !stock->config.gameModeRulesOverride.empty()) {
        error = "Guard timeline requires ordinary offline rules";
        return false;
    }
    stock->report = buildRuntimeStartupReport(stock->config, &stock->world, &stock->theater,
        &stock->art, &stock->rules, &stock->mapFacts);
    if (!stock->report.success) {
        error = "Guard timeline could not load rules";
        return false;
    }
    stock->rulesLoaded = stock->artLoaded = stock->theaterLoaded = true;
    int tile = -1;
    for (int i = 0; i < static_cast<int>(stock->theater.getTotalTileSlots()); ++i) {
        TerrainCell c;
        c.tileIndex = i;
        c.subTileIndex = 0;
        const auto info = runtimeTerrainInfoForCell(*stock, c);
        if (info.passable && !info.water && !info.shore && !info.cliff && !info.ramp && !info.bridge) {
            tile = i;
            break;
        }
    }
    if (tile < 0) {
        error = "Guard timeline needs flat ground";
        return false;
    }

    struct Target {
        std::string type;
        int dx = 0;
        int dy = 0;
        bool wounded = false;
        bool hidden = false;
        bool air = false;
    };
    struct Case {
        std::string name;
        Target a;
        Target b{};
        int rearCount = 0;
        int moving = 0;
    };

    int cases = 0, failures = 0;
    const auto run = [&](const Case& c, bool swap) {
        const auto fail = [&](const std::string& why) {
            std::cout << "Guard failure " << c.name << " rear=" << c.rearCount
                << " moving=" << c.moving << " swap=" << swap << " reason=" << why << '\n';
            return false;
        };
        auto storage = makeProbe();
        auto& s = *storage;
        seedRuntimeLoadScratch(s, *stock, false);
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
        for (int y = 1; y <= 32; ++y) for (int x = 1; x <= 52; ++x) {
            TerrainCell cell;
            cell.x = x;
            cell.y = y;
            cell.tileIndex = tile;
            cell.subTileIndex = 0;
            cell.cellIndex512 = runtimeCellKey(x, y);
            s.world.accessTerrainCells().push_back(cell);
        }

        const bool area = c.name == "area";
        const bool chase = c.name == "chase";
        const bool manual = c.name == "manual";
        const bool delayed = c.name == "reveal" || area;
        const RuntimeCellPoint home{32, 24};
        int front = -1, a = -1, b = -1;
        std::vector<int> rear;
        const auto add = [&](bool enemy, const Target& spec, RuntimeCellPoint pos) {
            auto* o = addRuntimeObjectInstanceForOwner(s, enemy ? "Russians" : s.economy.owner,
                runtimeBuildKindForUnitTypeId(s.rules, spec.type), spec.type, pos);
            if (!o) return -1;
            o->mission = enemy ? "Sleep" : "Guard";
            o->facing = runtimeFacingFromDelta(enemy ? -1 : 1, 0);
            o->harvestAutoSearchSuspended = true;
            if (spec.wounded) o->health = 1;
            if (spec.air) o->airborne = true;
            return o->instanceId;
        };
        const auto spawnEnemies = [&]() {
            const auto spawn = [&](const Target& target) {
                return add(true, target, {home.x + target.dx, home.y + target.dy});
            };
            if (swap && !c.b.type.empty()) b = spawn(c.b);
            a = spawn(c.a);
            if (!swap && !c.b.type.empty()) b = spawn(c.b);
        };
        const auto spawnFront = [&]() {
            front = add(false, {"MTNK"}, {home.x - int(area), home.y});
        };
        if (swap) {
            spawnEnemies();
            spawnFront();
        }
        for (int i = 0; i < c.rearCount; ++i) {
            const int id = add(false, {"MTNK"}, {2 + i % 10, 2 + i / 10});
            if (id < 0) return fail("rear creation");
            rear.push_back(id);
        }
        if (!swap) {
            spawnFront();
            spawnEnemies();
        }
        if (front < 0 || a < 0 || (b < 0 && !c.b.type.empty())) return fail("front creation");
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
        // Apply stealth after unit initialization. A cloak flag without
        // the corresponding capability is cleared by the live simulation.
        const auto conceal = [&](int id) {
            if (auto* target = findMutableObjectById(s, id); target && target->alive) {
                target->crateCloakable = true;
                target->cloakCooldownTicks = 0;
                runtimeSetObjectCloaked(s, *target, true, "guard visibility control");
            }
        };
        if (c.a.hidden) conceal(a);
        if (c.b.hidden) conceal(b);
        if (c.moving) {
            s.selectedObjectIds.assign(rear.begin(), rear.begin() + c.moving);
            issueRuntimeMoveCommand(s, {19, 8});
            if (s.lastCommand.acceptedCount != c.moving || s.lastCommand.rejectedCount)
                return fail("rear order");
        }
        s.selectedObjectIds = {front};
        if (area && !dispatchRuntimeTargetOrderFromUi(s,
                RuntimeMultiplayerGameplayTargetOrderKind::GuardDestination, home))
            return fail("guard order");

        const auto describe = [&](int id, const Target& spec) {
            const auto* actor = findObjectById(s, front);
            const auto* target = findObjectById(s, id);
            if (!actor || !target || target->airborne != spec.air
                || (spec.wounded && target->health != 1)) return false;
            const auto profile = runtimeWeaponProfileForObject(s, *actor, target);
            const auto armor = runtimeTargetEffectiveArmor(s, *target, profile.warhead);
            const bool visible = runtimeObjectVisibleToOwner(s, actor->owner, *target);
            const double range = profile.weapon
                ? runtimeWeaponDistanceToTarget(s, *actor, *target, *profile.weapon)
                : runtimeCellDistanceToObjectFootprint(s, runtimeCellPointForObject(*actor), *target);
            std::cout << "Candidate " << c.name << " swap=" << swap << " id=" << id
                << " type=" << spec.type << " distance=" << range << " hp=" << target->health
                << " armor=" << armor << " visible=" << visible << " air=" << target->airborne
                << " weapon=" << profile.weaponId << " multiplier="
                << (profile.warhead ? runtimeWarheadArmorMultiplier(profile.warhead, armor) : 0.0) << '\n';
            return visible != spec.hidden;
        };
        if (!describe(a, c.a) || (b >= 0 && !describe(b, c.b))) return fail("candidate setup");

        RuntimeGuardScanProbe probe(s.combatDetails, front);
        int shot = -1, shotTarget = -1, switched = -1, reveal = -1;
        int withdrew = -1, lost = -1, guard = -1, replacementShot = -1, activeRear = -1;
        int leftHome = -1;
        bool rejectedTarget = false;
        std::string releaseMission;
        int returned = -1, reacquired = -1, refired = -1;
        const auto shift = [&](int dx) {
            auto* t = findMutableObjectById(s, a);
            if (!t || !t->alive) return false;
            t->x = home.x + dx;
            t->y = home.y;
            t->cell = runtimeCellKey(t->x, t->y);
            t->renderX = t->x;
            t->renderY = t->y;
            initializeRuntimeNavigation(s);
            return true;
        };
        const auto observe = [&](const auto& effects) {
            for (const auto& effect : effects) {
                if (effect.attackerObjectId != front || effect.spawnTick != s.tick) continue;
                if (returned >= 0 && effect.spawnTick > returned && effect.targetObjectId == a
                    && refired < 0) refired = effect.spawnTick;
                if (shot < 0) {
                    shot = effect.spawnTick;
                    shotTarget = effect.targetObjectId;
                }
                if (switched >= 0 && effect.spawnTick > switched && effect.targetObjectId == b
                    && replacementShot < 0) replacementShot = effect.spawnTick;
            }
        };
        for (int n = 0; n < 600; ++n) {
            if (delayed && reveal < 0 && probe.firstScan >= 0) {
                auto* t = findMutableObjectById(s, a);
                if (!t || probe.firstLock >= 0) return fail("invisible lock");
                if (area && (!s.playerCommands.travelling.contains(front)
                    || !s.playerCommands.travelling.at(front).guarding))
                    return fail("early area scan");
                t->crateCloakable = false;
                runtimeDecloakObject(s, *t, "guard visibility control");
                reveal = s.tick;
            }
            if (manual && probe.firstLock >= 0 && switched < 0) {
                const auto* t = findObjectById(s, b);
                if (!t || probe.firstTarget != a) return fail("manual control");
                s.selectedObjectIds = {front};
                issueRuntimeAttackCommand(s, *t);
                const auto it = s.behaviors.find(front);
                if (it == s.behaviors.end() || it->second.autoAcquired
                    || it->second.targetObjectId != b || it->second.kind != RuntimeBehaviorKind::Attack)
                    return fail("replacement rejected");
                switched = s.tick;
            }
            if (shot >= 0 && (!manual || replacementShot >= 0) && withdrew < 0) {
                withdrew = s.tick;
                // Change the visible target's position at a tick boundary.
                if ((chase || area) && !shift(14)) return fail("withdrawal setup");
            }
            if (area && lost >= 0 && s.tick == lost + 16) {
                if (!shift(4)) return fail("return setup");
                returned = s.tick;
            }
            if (withdrew >= 0 && !area && (!chase || s.tick >= withdrew + 90)) {
                conceal(a);
                if (b >= 0) conceal(b);
            }
            ++s.tick;
            advanceRuntimeSimulation(s, false);
            completeRuntimeWorldRefresh(s);
            if (s.skirmishMatchFinished) return fail("unexpected game end");
            const auto* actor = findObjectById(s, front);
            if (!actor || !actor->alive) return fail("front lost");
            if (probe.firstScan == s.tick) {
                activeRear = 0;
                for (const int id : rear) {
                    const auto it = s.behaviors.find(id);
                    if (it != s.behaviors.end() && it->second.kind == RuntimeBehaviorKind::Move)
                        ++activeRear;
                }
            }
            if (probe.firstLock == s.tick) {
                const auto* t = findObjectById(s, probe.firstTarget);
                if (!t || !runtimeObjectVisibleToOwner(s, actor->owner, *t)) rejectedTarget = true;
            }
            observe(s.projectiles);
            observe(s.recentExpiredProjectiles);
            if (withdrew < 0) continue;
            const auto order = s.behaviors.find(front);
            const bool attacking = order != s.behaviors.end()
                && order->second.kind == RuntimeBehaviorKind::Attack
                && order->second.state != RuntimeBehaviorState::Complete;
            if (runtimeCellPointForObject(*actor) != home && leftHome < 0) leftHome = s.tick;
            if (lost < 0 && !attacking) {
                lost = s.tick;
                releaseMission = actor->mission;
            }
            if (lost >= 0 && guard < 0 && !attacking && !actor->renderMoveActive
                && actor->mission == "Guard") guard = s.tick;
            if (!area && guard >= 0) break;
            if (area && lost >= 0) {
                if (attacking && returned < 0) return fail("out-of-area attack");
                if (returned >= 0 && attacking && reacquired < 0
                    && order->second.targetObjectId == a && order->second.autoAcquired)
                    reacquired = s.tick;
                if (refired >= 0 && reacquired >= 0) break;
            }
        }
        const auto* actor = findObjectById(s, front);
        if (!actor) return fail("missing observer");
        const auto pos = runtimeCellPointForObject(*actor);
        std::cout << "Guard result " << c.name << " rear=" << c.rearCount << " moving=" << c.moving
            << " activeRear=" << activeRear << " swap=" << swap << " front=" << front
            << " a=" << a << " b=" << b << " scan=" << probe.firstScan << " reveal=" << reveal
            << " lock=" << probe.firstLock << " target=" << probe.firstTarget
            << " shot=" << shot << " launchTarget=" << shotTarget << " manual=" << switched
            << " replacementShot=" << replacementShot << " withdraw=" << withdrew << " depart=" << leftHome
            << " release=" << lost << " mission=" << releaseMission << " guard=" << guard
            << " returned=" << returned << " relock=" << reacquired << " refire=" << refired
            << " end=" << pos.x << ',' << pos.y << '\n';
        if (probe.firstScan < 1 || probe.firstLock < probe.firstScan || rejectedTarget
            || shot < probe.firstLock || withdrew < shot || lost <= withdrew || guard < lost)
            return fail("timeline");
        if (!manual && shotTarget != probe.firstTarget) return fail("launch mismatch");
        if (manual && (switched < 0 || replacementShot <= switched)) return fail("manual fire");
        if (delayed && (reveal < 0 || probe.firstLock <= reveal)) return fail("early detection");
        if (c.name == "rear") {
            if (activeRear != c.moving) return fail("rear activity");
            // At 30 Hz the first rotation is tick 8. A single rear move
            // changes the available slots while leaving most units idle.
            const int expected = swap || c.rearCount < 80 || c.moving == 80 ? 8 : c.moving ? 80 : 24;
            if (probe.firstScan != expected || probe.firstLock != probe.firstScan)
                return fail("rotation");
        }
        if (chase && leftHome < 0) return fail("no pursuit");
        if (area && (leftHome >= 0 || guard != lost || returned <= guard
            || reacquired <= returned || refired < reacquired)) return fail("guard re-entry");
        if (area && (pos != home || !s.playerCommands.travelling.contains(front)
            || !s.playerCommands.travelling.at(front).guarding)) return fail("guard area lost");
        if (probe.firstTarget != a && probe.firstTarget != b) return fail("wrong enemy");
        if (c.name == "armor" || c.name == "health") {
            if (probe.firstTarget != (swap ? b : a)) return fail("same bucket tie");
        } else {
            const int expected = c.name == "air" || c.name == "hidden" ? b : a;
            if (probe.firstTarget != expected) return fail("target filter or distance");
        }
        return true;
    };

    const auto pair = [&](const Case& c) {
        for (const bool swap : {false, true}) {
            ++cases;
            if (!run(c, swap)) ++failures;
        }
    };
    const Target tank{"HTNK", 4, 0};
    pair({"rear", tank});
    for (const int count : {8, 80})
        for (const int moving : {0, 1, count}) pair({"rear", tank, {}, count, moving});
    pair({"nearWeak", {"E1", 3, 0}, {"HTNK", 5, 0}});
    pair({"nearStrong", {"HTNK", 3, 0}, {"E1", 5, 0}});
    pair({"armor", tank, {"FV", 0, 4}});
    pair({"health", tank, {"HTNK", 0, 4, true}});
    pair({"farWounded", tank, {"HTNK", 5, 0, true}});
    pair({"air", {"ZEP", 3, 0, false, false, true}, tank});
    pair({"hidden", {"HTNK", 3, 0, false, true}, tank});
    pair({"reveal", {"HTNK", 4, 0, false, true}});
    pair({"manual", tank, {"HTNK", 5, 0}});
    pair({"chase", tank});
    pair({"area", {"HTNK", 4, 0, false, true}});
    std::cout << "Guard timeline cases=" << cases << " failed=" << failures << '\n';
    if (failures) error = "Guard timeline checks failed";
    return failures == 0;
}
