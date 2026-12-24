// Compare two otherwise identical offline economies. Stage the same generator
// and refinery in both so that neither automatically grants a free harvester.
template<class MakeProbe>
bool runRuntimeMiningBalanceSmoke(const MakeProbe& makeProbe, std::string& error) {
    std::cout << std::unitbuf;
    const auto fail = [&](const std::string& reason) {
        error = "Mining balance: " + reason;
        return false;
    };
    const auto step = [](auto& world) {
        RuntimeSnapshotActiveStateScope active(world);
        ++world.tick;
        advanceRuntimeSimulation(world, false);
    };
    const auto prepare = [&](auto& s, int vehicles, std::vector<int>& ids) {
        auto& config = s.config;
        if (config.multiplayerActive || !config.modRootPath.empty() || config.gameMode != "Battle"
            || !config.gameModeRulesOverride.empty() || config.fixedTickHz != 30 || config.noCooldown
            || config.startingCredits != 10000 || config.startingUnits || config.crates
            || config.playerCountry != "Americans") return fail("requires an ordinary offline opening");
        config.computerAiEnabled = false;
        config.shortGame = false;
        config.playerSlots.assign(2, {});
        for (int i = 0; i < 2; ++i) {
            auto& slot = config.playerSlots[i];
            slot.enabled = true;
            slot.human = slot.local = !i;
            slot.country = i ? "Russians" : "Americans";
            slot.color = i ? "DarkRed" : "Gold";
            slot.startPosition = i + 1;
            slot.difficulty = "Medium";
            slot.team = "-";
        }
        s.runtimePreferencePersistenceEnabled = false;
        s.runtimeSoundsEnabled = false;
        s.runtimeSuppressPlayerAudioFeedback = true;
        s.report = buildRuntimeStartupReport(config, &s.world, &s.theater, &s.art, &s.rules, &s.mapFacts);
        s.theaterLoaded = s.report.theaterLoaded;
        s.artLoaded = s.report.artLoaded;
        s.rulesLoaded = s.report.rulesLoaded;
        if (!s.report.success || !s.rulesLoaded || !s.artLoaded || !s.theaterLoaded
            || !initializeRuntimeCooperativeSession(s)) return fail("startup");
        initializeRuntimeNavigation(s);
        initializeRuntimeEconomy(s);
        if (!initializeRuntimeSkirmishStart(s) || !initializeRuntimeTriggers(s))
            return fail("map setup");
        RuntimeSnapshotActiveStateScope active(s);
        s.visionEnabled = true;
        updateRuntimeVisionState(s);
        if (!deployRuntimeMcv(s, s.economy.skirmishStartObjectId, false)) return fail("deploy");
        for (int i = 0; i < 120; ++i) step(s);
        int refineryId = -1;
        for (const std::string key : {"GAPOWR", "GAREFN"}) {
            const auto* entry = findRuntimeGameplayCatalogItem(s, s.economy.owner, key);
            if (!entry) return fail("catalog " + key);
            const auto site = findRuntimePlacementCellNearBase(s, *entry);
            if (!site) return fail("site " + key);
            auto* building = addRuntimeObjectInstance(s, RuntimeBuildKind::Building, key, *site);
            if (!building) return fail("building " + key);
            building->buildAnimTicksTotal = building->buildAnimTicksRemaining = 0;
            building->mission = "Guard";
            if (key == "GAREFN") refineryId = building->instanceId;
            initializeRuntimeNavigation(s);
            rebuildRuntimeEconomyPower(s);
        }
        RuntimeBuildCatalogItem miner;
        miner.kind = RuntimeBuildKind::Unit;
        miner.typeId = "CMIN";
        for (int i = 0; i < vehicles; ++i) {
            const auto* host = findObjectById(s, refineryId);
            if (!host) return fail("refinery");
            const auto cell = findRuntimeSpawnCellNearObjectForOwner(s, miner, *host, s.economy.owner);
            if (!cell) return fail("miner spawn cell");
            auto* unit = addRuntimeObjectInstance(s, miner.kind, miner.typeId, *cell);
            if (!unit) return fail("miner spawn");
            ids.push_back(unit->instanceId);
            unit->mission = "Harvest";
            unit->harvestAutoSearchSuspended = false;
            RuntimeHarvesterTask task;
            task.phase = RuntimeHarvesterPhase::SeekingOre;
            normalizeRuntimeHarvesterTask(s, *unit, task);
            s.harvesterTasks[unit->instanceId] = task;
            initializeRuntimeNavigation(s);
        }
        rebuildRuntimeEconomyPower(s);
        updateRuntimeVisionState(s);
        completeRuntimeWorldRefresh(s);
        if (s.economy.credits != 10000 || s.economy.resourceTrips
            || s.economy.powerUsed > s.economy.powerProduced || s.skirmishMatchFinished
            || int(s.harvesterTasks.size()) != vehicles) return fail("initial economy");
        return true;
    };

    // Keep every cell at its map index. An empty cell, one bail of ore and
    // one bail of gems must be distinguishable even when totals are equal.
    const auto readField = [](const auto& s, auto& cells) {
        const auto& terrain = s.world.getTerrainCells();
        cells.resize(terrain.size());
        for (std::size_t i = 0; i < terrain.size(); ++i) {
            const auto& t = terrain[i];
            const int count = runtimeResourceBailCountForTerrain(t);
            cells[i] = t.overlayIsGem ? -count : count;
        }
    };
    const auto report = [](const auto& s, const auto& cells, int elapsed, int vehicles) {
        std::map<int, int> stages;
        int ore = 0, gems = 0, oreBails = 0, gemBails = 0;
        for (int count : cells) {
            if (!count) continue;
            ++stages[count];
            if (count < 0) { ++gems; gemBails -= count; }
            else { ++ore; oreBails += count; }
        }
        std::cout << "Field vehicles=" << vehicles << " elapsed=" << elapsed << " tick=" << s.tick
                  << " ore=" << ore << " gems=" << gems << " oreBails=" << oreBails
                  << " gemBails=" << gemBails << " trips=" << s.economy.resourceTrips
                  << " balance=" << s.economy.credits << " stages=";
        for (const auto& [bails, count] : stages)
            std::cout << (bails < 0 ? 'G' : 'O') << std::abs(bails) - 1 << ':' << count << ',';
        std::cout << '\n';
    };
    const auto compareEconomy = [&](const auto& left, const auto& right, const auto& ids,
                                    const auto& cells, auto& scratch) {
        readField(right, scratch);
        if (left.tick != right.tick || left.economy.credits != right.economy.credits
            || left.economy.resourceTrips != right.economy.resourceTrips
            || left.economy.storedResourceUnits != right.economy.storedResourceUnits
            || left.economy.storedResourceValue != right.economy.storedResourceValue
            || left.economy.storedResourceGemUnits != right.economy.storedResourceGemUnits
            || left.harvesterTasks.size() != right.harvesterTasks.size() || cells != scratch)
            return fail("save field or funds at " + std::to_string(left.tick));
        for (const int id : ids) {
            const auto* a = findObjectById(left, id);
            const auto* b = findObjectById(right, id);
            if (!a || !b || !a->alive || !b->alive || a->x != b->x || a->y != b->y
                || !left.harvesterTasks.contains(id) || !right.harvesterTasks.contains(id)
                || serializeRuntimeHarvesterTask(left.harvesterTasks.at(id))
                    != serializeRuntimeHarvesterTask(right.harvesterTasks.at(id)))
                return fail("save miner " + std::to_string(id) + " at " + std::to_string(left.tick));
        }
        return true;
    };

    constexpr int minute = 30 * 60;
    constexpr int duration = 20 * minute;
    std::vector<int> initial;
    for (const int vehicles : {0, 2}) {
        auto source = makeProbe();
        auto& s = *source;
        std::vector<int> ids;
        if (!prepare(s, vehicles, ids)) return false;
        RuntimeSnapshotActiveStateScope active(s);
        const int start = s.tick;
        std::vector<int> before, after, scratch;
        readField(s, before);
        if (!vehicles) initial = before;
        if (initial != before || before.empty()) return fail("different starting deposits");
        int trees = 0;
        for (const auto& tree : s.world.getTerrainObjects())
            if (runtimeTerrainObjectSpawnsOre(s, tree) && runtimeTerrainObjectOreSpawnAllowedByMode(s, tree))
                ++trees;
        std::cout << "Mining vehicles=" << vehicles << " grows=" << s.rules.getTiberiumGrows()
                  << " spreads=" << s.rules.getTiberiumSpreads() << " trees=" << trees << '\n';
        report(s, before, 0, vehicles);

        // Stream the real replay format in memory. The viewer starts from
        // the recorded initial world and processes each Step independently.
        RuntimeMatchReplayHeader header;
        header.fixedTickHz = s.config.fixedTickHz;
        header.initialTick = start;
        header.compatibility = s.rules.getDetailRulesHash();
        header.initialHash = runtimeMatchReplayStateHash(s, error);
        header.config = serializeRuntimeMatchReplayConfig(s.config);
        if (!header.initialHash || !writeRuntimeMatchReplayWorld(s, header.initialState, error))
            return fail("initial checkpoint " + error);
        std::stringstream bytes(std::ios::in | std::ios::out | std::ios::binary);
        RuntimeMatchReplayWriter writer;
        RuntimeMatchReplayReader reader;
        RuntimeMatchReplayHeader decoded;
        if (!writer.begin(bytes, header, error) || !reader.begin(bytes, decoded, error) || header != decoded)
            return fail("replay header " + error);
        auto viewer = makeProbe();
        seedRuntimeLoadScratch(*viewer, s, s.visionEnabled);
        if (!restoreRuntimeMatchReplayWorld(*viewer, decoded.config, decoded.initialState,
                decoded.initialTick, decoded.initialHash, error)) return fail("replay setup " + error);
        viewer->runtimeSoundsEnabled = false;
        viewer->runtimePreferencePersistenceEnabled = false;
        decltype(source) loaded;
        int firstChange = 0, firstGrowth = 0, firstSpread = 0, firstTree = 0;
        int trips = 0, income = 0, batches = 0;
        std::map<int, int> deposits;
        for (int elapsed = 1; elapsed <= duration; ++elapsed) {
            const int next = start + elapsed;
            bool treeDue = false;
            if (s.rules.getTiberiumSpreads()) {
                for (const auto& tree : s.world.getTerrainObjects()) {
                    if (runtimeTerrainObjectSpawnsOre(s, tree)
                        && runtimeTerrainObjectOreSpawnAllowedByMode(s, tree)
                        && runtimeTerrainOreSpawnEventDue(s, tree, next)) {
                        treeDue = true;
                        break;
                    }
                }
            }
            const int priorBalance = s.economy.credits;
            const auto priorTasks = s.harvesterTasks;
            step(s);
            if (s.tick != next || s.skirmishMatchFinished || s.harvesterTasks.size() != ids.size())
                return fail("stopped or unexpected worker at " + std::to_string(next));
            int received = 0;
            for (const int id : ids) {
                if (!priorTasks.contains(id) || !s.harvesterTasks.contains(id))
                    return fail("missing harvest task");
                const auto& old = priorTasks.at(id);
                const auto& task = s.harvesterTasks.at(id);
                if (task.cargoUnits < 0 || task.cargoGemUnits < 0 || task.cargoGemUnits > task.cargoUnits
                    || task.cargoValue != 25 * (task.cargoUnits + task.cargoGemUnits))
                    return fail("cargo composition at " + std::to_string(next));
                if (old.cargoUnits <= task.cargoUnits) continue;
                const int ore = old.cargoUnits - task.cargoUnits - (old.cargoGemUnits - task.cargoGemUnits);
                const int gems = old.cargoGemUnits - task.cargoGemUnits;
                if (ore < 0 || gems < 0 || (ore && gems) || (gems && old.cargoUnits != old.cargoGemUnits))
                    return fail("unload order");
                const int amount = 25 * ore + 50 * gems;
                received += amount;
                income += amount;
                ++deposits[id];
                ++batches;
                if (!task.cargoUnits) ++trips;
                std::cout << "Deposit vehicles=" << vehicles << " elapsed=" << elapsed
                          << " miner=" << id << " ore=" << ore << " gems=" << gems << " value=" << amount
                          << " income=" << income << " trips=" << trips << '\n';
            }
            if (s.economy.credits != priorBalance + received || s.economy.resourceTrips != trips
                || s.economy.credits != 10000 + income) return fail("income at " + std::to_string(next));

            readField(s, after);
            if (after.size() != before.size()) return fail("terrain extent changed");
            if (after != before) {
                const bool fieldDue = runtimeAnyOreFieldRuleDue(s);
                int denser = 0, added = 0, taken = 0;
                for (std::size_t i = 0; i < after.size(); ++i) {
                    if (!before[i] && after[i]) ++added;
                    else if (std::abs(after[i]) > std::abs(before[i])) ++denser;
                    if (std::abs(after[i]) < std::abs(before[i])) ++taken;
                }
                if ((added || denser) && !fieldDue && !treeDue) return fail("unscheduled regeneration");
                if (taken && !vehicles) return fail("unattended depletion");
                if (!firstChange) firstChange = elapsed;
                if (fieldDue && !treeDue) {
                    if (denser && !firstGrowth) firstGrowth = elapsed;
                    if (added && !firstSpread) firstSpread = elapsed;
                }
                if (treeDue && !fieldDue && (added || denser) && !firstTree) firstTree = elapsed;
                if (added || denser || firstChange == elapsed)
                    std::cout << "Change vehicles=" << vehicles << " elapsed=" << elapsed
                              << " field=" << fieldDue << " tree=" << treeDue << " added=" << added
                              << " denser=" << denser << " taken=" << taken << '\n';
            }
            before.swap(after);
            if (elapsed == 5 * minute || elapsed == 10 * minute || elapsed == duration)
                report(s, before, elapsed, vehicles);

            if (elapsed == 5 * minute) {
                std::ostringstream save;
                IniFile ini;
                if (!writeRuntimeStateToStream(s, save, error) || !ini.loadFromString(save.str()))
                    return fail("five-minute save " + error);
                loaded = makeProbe();
                seedRuntimeLoadScratch(*loaded, s, s.visionEnabled);
                if (!materializeRuntimeLoadStateFromIni(*loaded, ini, error)) return fail("load " + error);
                loaded->runtimeSoundsEnabled = false;
                loaded->runtimePreferencePersistenceEnabled = false;
            } else if (loaded) {
                step(*loaded);
            }
            if (loaded && !compareEconomy(s, *loaded, ids, before, scratch)) return false;

            RuntimeMatchReplayRecord record;
            record.tick = s.tick;
            record.kind = RuntimeMatchReplayRecordKind::Step;
            record.stateHash = runtimeMatchReplayStateHash(s, error);
            RuntimeMatchReplayRecord event;
            if (!record.stateHash || !writer.append(record, error) || !reader.next(event, error)
                || event != record) return fail("replay step " + std::to_string(next) + " " + error);
            step(*viewer);
            if (viewer->tick != event.tick || runtimeMatchReplayStateHash(*viewer, error) != event.stateHash)
                return fail("replay authority at " + std::to_string(next) + " " + error);
            if (elapsed % minute == 0)
                std::cout << "Checked vehicles=" << vehicles << " minute=" << elapsed / minute
                          << " replay=" << elapsed << " resumed=" << std::max(0, elapsed - 5 * minute)
                          << " income=" << income << '\n';
        }
        RuntimeMatchReplayRecord finish, end;
        finish.kind = RuntimeMatchReplayRecordKind::Finish;
        finish.tick = s.tick;
        finish.stateHash = runtimeMatchReplayStateHash(s, error);
        if (!finish.stateHash || !writer.append(finish, error) || !reader.next(end, error)
            || finish != end || !reader.finished() || !writer.finished()) return fail("finish " + error);
        std::istringstream savedReplay(bytes.str(), std::ios::binary);
        std::uint64_t steps = 0, commands = 0;
        if (!validateRuntimeMatchReplay(savedReplay, decoded, steps, commands, error)
            || steps != duration || commands || decoded != header) return fail("stream validation " + error);
        std::cout << "Mining result vehicles=" << vehicles << " firstChange=" << firstChange
                  << " firstFieldGrowth=" << firstGrowth << " firstFieldSpread=" << firstSpread
                  << " firstTree=" << firstTree << " batches=" << batches << " trips=" << trips
                  << " income=" << income << " replay=" << steps << " resumed=" << duration - 5 * minute << '\n';
        if (!firstChange || (!vehicles && (!firstGrowth || !firstSpread || trips || income))
            || (vehicles && (deposits.size() != ids.size() || trips < 2 || income <= 0)))
            return fail("incomplete field coverage");
    }
    std::cout << "Mining balance passed\n";
    return true;
}
