// Keep damage from the impact separate from subsequent radiation ticks.
// The shell owns resource loading and supplies independent scratch sessions.
template<class MakeProbe>
bool runRuntimeDamageTimelineSmoke(const MakeProbe& makeProbe, std::string& error) {
    std::cout << std::unitbuf;
    const auto fail = [&](const std::string& why) {
        error = "Damage timeline: " + why;
        return false;
    };
    auto stock = makeProbe();
    if (stock->config.multiplayerActive || stock->config.noCooldown
        || !stock->config.modRootPath.empty() || !stock->config.gameModeRulesOverride.empty())
        return fail("ordinary offline rules required");
    stock->report = buildRuntimeStartupReport(stock->config, &stock->world, &stock->theater,
        &stock->art, &stock->rules, &stock->mapFacts);
    if (!stock->report.success) return fail("could not load test rules");
    stock->rulesLoaded = stock->artLoaded = stock->theaterLoaded = true;
    const auto* blast = stock->rules.findWeaponType("Demobomb");
    const auto* wh = stock->rules.findWarheadType("DemobombWH");
    if (!blast || !wh || blast->damage != 300 || blast->warhead != wh->id
        || wh->cellSpread != 8 || wh->percentAtMax != 0.1 || !wh->affectsAllies || !wh->affectsEnemies)
        return fail("expected ordinary blast profile");
    const std::array<std::string, 3> owner{
        runtimeSkirmishOwnerForSlot(0), runtimeSkirmishOwnerForSlot(1), runtimeSkirmishOwnerForSlot(2)};
    const auto setup = [&](int hz) {
        auto box = makeProbe();
        auto& s = *box;
        seedRuntimeLoadScratch(s, *stock, false);
        s.tick = 200;
        s.config.fixedTickHz = hz;
        s.config.playerCountry = "Americans";
        s.config.gameMode = "Battle";
        s.config.computerAiEnabled = s.config.shortGame = s.config.superweapons = s.config.crates = false;
        s.runtimeSoundsEnabled = s.runtimePreferencePersistenceEnabled = s.visionEnabled = false;
        s.runtimeSuppressPlayerAudioFeedback = true;
        s.config.playerSlots.clear();
        for (const auto& country : {"Americans", "British", "Russians"}) {
            RuntimeConfig::PlayerSlot slot;
            slot.enabled = slot.human = true;
            slot.local = s.config.playerSlots.empty();
            slot.team = s.config.playerSlots.size() == 2 ? "2" : "1";
            slot.country = country;
            s.config.playerSlots.push_back(slot);
        }
        initializeRuntimeSkirmishPlayerIdentities(s, s.config.playerCountry);
        s.economy.owner = owner[0];
        s.skirmishModeAlliesAllowed = s.skirmishModeRulesLoaded = true;
        s.economy.skirmishStartApplied = s.triggers.loaded = s.triggers.bootstrapComplete = true;
        s.humanHouseAuthorities.clear();
        s.world.accessObjects().clear();
        s.world.accessTerrainCells().clear();
        s.world.accessTerrainObjects().clear();
        s.world.accessSmudges().clear();
        s.terrainByCell.clear();
        s.terrainInfoByCell.clear();
        s.mapFacts = {};
        s.mapFactsLoaded = false;
        s.report.map.size.clear();
        s.report.map.localSize.clear();
        s.report.map.width = s.report.map.height = -1;
        for (int y = 1; y <= 48; ++y) for (int x = 1; x <= 48; ++x) {
            TerrainCell cell;
            cell.x = x;
            cell.y = y;
            cell.tileIndex = cell.subTileIndex = 0;
            cell.cellIndex512 = runtimeCellKey(x, y);
            s.world.accessTerrainCells().push_back(cell);
        }
        s.particles.reset(hz);
        s.particlesInitialized = s.particles.alignEmptyStateTick(s.tick);
        initializeRuntimeNavigation(s);
        ensureRuntimeSubcellsInitialized(s);
        ensureRuntimeSpecialMechanismsInitialized(s);
        ensureRuntimeSuperWeaponsInitialized(s);
        ensureRuntimeLightingInitialized(s);
        initializeRuntimeOfflineGameplayRouting(s);
        return box;
    };
    const auto add = [&](auto& s, int side, const std::string& type, int dx, int dy) {
        const auto kind = type == "CAPRS03" ? RuntimeBuildKind::Building
            : runtimeBuildKindForUnitTypeId(s.rules, type);
        auto* obj = addRuntimeObjectInstanceForOwner(s, owner[side], kind, type, {24 + dx, 24 + dy});
        if (!obj) return -1;
        obj->mission = "Sleep";
        obj->weaponCooldownTicksRemaining = 1000;
        obj->buildAnimTicksTotal = obj->buildAnimTicksRemaining = 0;
        clearRuntimeRenderPosition(*obj);
        return obj->instanceId;
    };
    const auto hp = [](const auto& s, int id) {
        const auto* obj = findRuntimeObjectByIdIncludingInactive(s, id);
        return obj ? obj->health : -1;
    };
    const auto hit = [&](auto& s, int attacker, int target, bool area) {
        RuntimeProjectileEffect p;
        p.actorId = nextRuntimeProjectileActorId(s);
        p.attackerObjectId = attacker;
        p.owner = owner[0];
        p.targetObjectId = target;
        p.toCell = p.currentCell = {24, 24};
        p.ag = p.affectsEnemies = p.affectsAllies = true;
        p.damage = area ? blast->damage : 20000;
        p.warheadId = area ? blast->warhead : "AP";
        if (area) {
            p.weaponId = blast->id;
            p.cellSpread = wh->cellSpread;
        }
        return applyRuntimeProjectileImpact(s, p);
    };

    // Check the rounded falloff against the input table, independently of
    // the simulation's armor lookup and distance calculation.
    IniFile raw;
    if (!raw.loadFromFile(stock->report.rulesPath)) return fail("unavailable damage table");
    const auto verses = splitRuntimeTokenList(raw.getValue(blast->warhead, "Verses", ""));
    const std::array<std::string, 11> armors{"none", "flak", "plate", "light", "medium",
        "heavy", "wood", "steel", "concrete", "special_1", "special_2"};
    if (verses.size() != armors.size()) return fail("unexpected armor columns");
    int comparisons = 0;
    for (bool shelter : {false, true}) {
        auto box = setup(30);
        auto& s = *box;
        RuntimeSnapshotActiveStateScope active(s);
        if (!runtimeOwnersAreAllied(s, owner[0], owner[1]) || runtimeOwnersAreAllied(s, owner[0], owner[2]))
            return fail("test alliances");
        struct Target {
            int id, side, distance, before;
            std::string type;
        };
        std::vector<Target> targets;
        const auto place = [&](int side, const std::string& type, int dx, int dy) {
            const int id = add(s, side, type, dx, dy);
            targets.push_back({id, side, std::abs(dx) + std::abs(dy), hp(s, id), type});
            return id;
        };
        const int source = add(s, 0, "DTRUCK", -15, 0);
        const int center = place(2, "MTNK", 0, 0);
        int house = -1, carrier = -1, foot = -1, cargo = -1;
        if (!shelter) {
            place(0, "MTNK", -4, 0);
            place(1, "MTNK", 0, -4);
            place(2, "MTNK", 4, 0);
            place(2, "FV", 0, 4);
            place(2, "MTNK", 8, 0);
            place(2, "FV", 0, 8);
            place(2, "MTNK", 9, 0);
        } else {
            house = place(2, "CAPRS03", 6, 0);
            carrier = place(2, "BFRT", -6, 0);
            foot = add(s, 2, "E1", 5, 0);
            if (house < 0 || carrier < 0 || foot < 0) return fail("host setup");
            ensureRuntimeGarrisonsInitialized(s);
            if (!s.garrisons.tryEnter(s.rules, s.world.accessObjects(), foot, house).entered())
                return fail("enter building");
            // Initial cargo must never reserve a ground infantry slot.
            const auto seat = runtimeCellPointForObject(*findObjectById(s, carrier));
            auto* passenger = addRuntimeObjectInstanceForOwner(s, owner[2], RuntimeBuildKind::Infantry,
                "E1", seat, std::nullopt, true, true);
            if (!passenger) return fail("initial cargo setup");
            passenger->alive = true;
            cargo = passenger->instanceId;
            s.pendingTransportTargets[cargo] = carrier;
            if (!completeRuntimeTransportEntry(s, cargo, true)) return fail("board transport");
        }
        const int footHp = hp(s, foot), cargoHp = hp(s, cargo);
        if (source < 0 || std::any_of(targets.begin(), targets.end(), [](const auto& t) {
                return t.id < 0 || t.before <= 0;
            }) || !hit(s, source, center, true)) return fail("area impact");
        std::set<std::string> armorClasses;
        for (const auto& t : targets) {
            const std::string armor = toLowerAsciiLocal(trimAsciiLocal(raw.getValue(t.type, "Armor", "")));
            const auto column = std::find(armors.begin(), armors.end(), armor);
            if (column == armors.end()) return fail("armor column " + t.type);
            armorClasses.insert(armor);
            const auto& text = verses[column - armors.begin()];
            if (text.size() < 2 || text.back() != '%' || text.find_first_not_of("0123456789") != text.size() - 1
                || text.size() > 4) return fail("expected integer armor percentage");
            const int percent = std::stoi(text);
            if (percent > 500) return fail("damage percentage");
            const int expected = t.distance > 8 ? 0 : (300 * percent * (80 - 9 * t.distance) + 4000) / 8000;
            const int after = hp(s, t.id);
            std::cout << "Blast step=" << s.tick << " target=" << t.type << " armor=" << armor
                << " side=" << t.side << " distance=" << t.distance << " before=" << t.before
                << " after=" << after << " loss=" << t.before - after << " expected=" << expected << '\n';
            if (after <= 0 || t.before - after != expected) return fail("blast damage " + t.type);
            ++comparisons;
        }
        if (!shelter && armorClasses.size() < 2) return fail("armor diversity");
        if (shelter) {
            const auto* h = findObjectById(s, house);
            const auto* v = findObjectById(s, carrier);
            if (!h || !v || footHp <= 0 || cargoHp <= 0 || hp(s, foot) != footHp || hp(s, cargo) != cargoHp
                || h->garrisonOccupantIds != std::vector<int>{foot}
                || v->transportPassengerIds != std::vector<int>{cargo}) return fail("occupant protection");
            std::cout << "Shelter distance=6 garrison=" << footHp << " cargo=" << cargoHp << '\n';
        }
    }

    // A direct lethal hit leaves one death weapon in flight. Its blast
    // kills two trucks at equal distance. Each truck reaches a different
    // infantry target outside the first blast. The three sources belong
    // to different houses, so credit cannot follow the original attacker.
    int loads = 0, paired = 0, impacts = 0;
    for (int hz : {15, 30, 60}) {
        auto box = setup(hz);
        auto& s = *box;
        RuntimeSnapshotActiveStateScope active(s);
        const int gun = add(s, 0, "MTNK", -13, 0);
        const std::array<int, 5> victim{
            add(s, 2, "DTRUCK", 0, 0), add(s, 0, "DTRUCK", 0, -5), add(s, 1, "DTRUCK", 0, 5),
            add(s, 2, "E1", 0, -10), add(s, 2, "E1", 0, 10)};
        if (gun < 0 || add(s, 1, "MTNK", 16, 16) < 0 || add(s, 2, "MTNK", 16, -16) < 0)
            return fail("team setup");
        for (int id : victim) {
            auto* obj = findMutableObjectById(s, id);
            if (!obj) return fail("target setup");
            obj->health = 1;
            if (obj->kind == WorldObjectKind::Infantry) assignRuntimeInfantrySubcellAtCurrentLocation(s, *obj);
        }
        auto* shooter = findMutableObjectById(s, gun);
        const int price = runtimeVeterancyObjectCost(s, *findObjectById(s, victim[0]));
        const int threshold = runtimeVeterancyPromotionThreshold(s, *shooter);
        if (price <= 0 || threshold <= price) return fail("promotion threshold");
        shooter->veterancy = 0;
        shooter->veterancyExperience = threshold - 1;
        const auto totals = [&](const auto& state, int side) {
            const auto it = state.matchScores.find(toLowerAsciiLocal(owner[side]));
            return it == state.matchScores.end() ? RuntimeMatchScoreEntry{} : it->second;
        };
        const auto stamp = [&](const auto& state) {
            std::ostringstream out;
            const auto* a = findObjectById(state, gun);
            out << state.tick << " gun=" << (a ? a->veterancy : -1) << ','
                << (a ? a->veterancyExperience : -1) << " next=" << state.deathWeapons.nextRequestId();
            for (int id : victim) {
                out << " hp=" << hp(state, id);
                for (const auto& d : state.deathWeapons.triggeredObjects()) if (d.objectId == id)
                    out << " died=" << d.deathTick << " request=" << d.emittedRequestId;
            }
            for (const auto& p : state.projectiles) if (p.deathWeaponRequestId)
                out << " flight=" << p.actorId << '/' << p.deathWeaponRequestId << '/' << p.deathWeaponCascadeDepth;
            for (int i = 0; i < 3; ++i) {
                const auto t = totals(state, i);
                out << " side" << i << '=' << t.unitsDestroyed << '/' << t.unitsLost << '/' << t.score;
            }
            return out.str();
        };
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
            ++loads;
            if (to.runtimeProjectileImpactObserver || stamp(from) != stamp(to)) {
                std::cout << "Saved " << stamp(from) << "\nLoaded " << stamp(to) << '\n';
                return fail("restored authority");
            }
            return true;
        };
        const auto trigger = [&](auto& state) {
            RuntimeSnapshotActiveStateScope scope(state);
            if (!hit(state, gun, victim[0], false)) return fail("direct hit");
            const auto one = stamp(state);
            std::cout << "Overkill hz=" << hz << " threshold=" << threshold << " value=" << price
                << " step=" << one << '\n';
            const auto* a = findObjectById(state, gun);
            if (!a || a->veterancy != 1 || a->veterancyExperience != price - 1
                || hp(state, victim[0]) != 0 || !state.deathWeapons.hasTriggered(victim[0])
                || totals(state, 0).unitsDestroyed != 1 || totals(state, 2).unitsLost != 1)
                return fail("single kill and promotion");
            (void)hit(state, gun, victim[0], false);
            if (stamp(state) != one) return fail("same-tick repeated hit changed credit or emitted twice");
            return true;
        };
        auto before = makeProbe();
        if (!restore(s, *before, false) || !trigger(s) || !trigger(*before)) return false;
        if (stamp(s) != stamp(*before)) return fail("load before impact");
        auto flight = makeProbe();
        auto snapshot = makeProbe();
        if (!restore(s, *flight, false) || !restore(s, *snapshot, true)) return false;
        struct Event {
            int step, source, depth;
            std::uint64_t request, cascade;
            std::string side;
            std::array<int, 5> health;
            bool operator==(const Event&) const = default;
        };
        std::array<std::vector<Event>, 4> traces;
        const auto watch = [&](auto& state, std::vector<Event>& trace) {
            state.runtimeProjectileImpactObserver = [&](const RuntimeProjectileEffect& p, bool after) {
                if (!after || !p.deathWeaponRequestId) return;
                Event event{state.tick, p.attackerObjectId, static_cast<int>(p.deathWeaponCascadeDepth),
                    p.deathWeaponRequestId, p.deathWeaponCascadeId, p.owner, {}};
                for (std::size_t i = 0; i < victim.size(); ++i) event.health[i] = hp(state, victim[i]);
                trace.push_back(event);
            };
        };
        watch(s, traces[0]);
        watch(*before, traces[1]);
        watch(*flight, traces[2]);
        watch(*snapshot, traces[3]);
        const auto step = [](auto& state) {
            RuntimeSnapshotActiveStateScope scope(state);
            ++state.tick;
            advanceRuntimeSimulation(state, false);
            completeRuntimeWorldRefresh(state);
        };
        for (int i = 0; i < hz * 2; ++i) {
            step(s);
            int index = 0;
            for (auto* other : {before.get(), flight.get(), snapshot.get()}) {
                step(*other);
                if (stamp(s) != stamp(*other) || traces[0] != traces[++index]) {
                    std::cout << "Original " << stamp(s) << "\nResumed " << stamp(*other) << '\n';
                    return fail("continued damage or order");
                }
                ++paired;
            }
            if (traces[0].size() >= 3) break;
        }
        const auto& events = traces[0];
        std::cout << "Cascade hz=" << hz << " impacts=" << events.size() << " step=" << stamp(s) << '\n';
        for (const auto& event : events) {
            std::cout << "Explosion step=" << event.step << " source=" << event.source
                << " request=" << event.request << " cascade=" << event.cascade << " depth=" << event.depth
                << " side=" << (std::find(owner.begin(), owner.end(), event.side) - owner.begin()) << " hp=";
            for (int value : event.health) std::cout << value << ' ';
            std::cout << '\n';
        }
        if (events.size() != 3 || s.skirmishMatchFinished || !s.pendingObjectExits.empty())
            return fail("complete death chain");
        const std::array<int, 3> sides{2, 0, 1};
        for (std::size_t i = 0; i < events.size(); ++i) {
            const auto& e = events[i];
            if (e.source != victim[i] || e.side != owner[sides[i]] || e.depth != (i ? 1 : 0)
                || e.cascade != events[0].request || !e.request
                || (i && (e.step < events[i-1].step || e.request != events[i-1].request + 1)))
                return fail("emission lineage");
            for (std::size_t j = 0; j < victim.size(); ++j)
                if (e.health[j] != (j <= i + 2 ? 0 : 1)) return fail("blast order");
            ++impacts;
        }
        for (std::size_t i = 0; i < victim.size(); ++i) {
            const int death = i == 0 ? 200 : i <= 2 ? events[0].step : events[i-2].step;
            if (std::count_if(s.deathWeapons.triggeredObjects().begin(), s.deathWeapons.triggeredObjects().end(),
                [&](const auto& d) {
                    return d.objectId == victim[i] && d.deathTick == death
                        && d.emittedRequestId == (i < 3 ? events[i].request : 0);
                }) != 1 || hp(s, victim[i]) != 0) return fail("death tick or request");
        }
        const auto credit = [&](const auto& state) {
            const auto* a = findObjectById(state, gun);
            const auto first = totals(state, 0), ally = totals(state, 1), enemy = totals(state, 2);
            return a && a->veterancy == 1 && a->veterancyExperience == price - 1
                && first.unitsDestroyed == 2 && first.unitsLost == 1
                && ally.unitsDestroyed == 1 && ally.unitsLost == 1
                && enemy.unitsDestroyed == 2 && enemy.unitsLost == 3;
        };
        if (!credit(s)) return fail("kill ownership");
        auto done = makeProbe();
        if (!restore(s, *done, false)) return false;
        watch(*done, traces[1]);
        const auto next = s.deathWeapons.nextRequestId();
        for (int i = 0; i < hz; ++i) {
            step(s);
            step(*done);
            if (!credit(s) || stamp(s) != stamp(*done) || traces[0].size() != 3 || traces[1].size() != 3
                || s.deathWeapons.nextRequestId() != next) return fail("post-death duplicate");
            ++paired;
        }
        for (auto* state : {&s, before.get(), flight.get(), snapshot.get(), done.get()})
            state->runtimeProjectileImpactObserver = {};
    }
    std::cout << "Damage timeline comparisons=" << comparisons << " impacts=" << impacts
        << " restores=" << loads << " paired=" << paired << '\n';
    return comparisons == 11 && impacts == 9 && loads == 12 && paired >= 105;
}
