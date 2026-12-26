// Exercise the planner and real construction on the same flat terrain as the
// base target checks. Record eligibility separately from funding and placement.
template<class Make, class Step, class Overlay>
bool runRuntimeBaseDefenseSelectionSmoke(const Make& make, const Step& step, const Overlay& overlay,
    const std::string& key, std::string& error) {
    using Role = RuntimeComputerAiStructureRole;
    const auto fail = [&](const std::string& message) {
        error = "AI defense selection: " + message;
        return false;
    };
    const std::array<std::string, 3> countries{"Americans", "Russians", "YuriCountry"};
    const std::array<std::string, 3> keys{"AlliedBaseDefenses", "SovietBaseDefenses", "ThirdBaseDefenses"};
    IniFile stock;
    if (!stock.loadFromFile("local_data/rulesmd.ini")) return fail("missing rules");
    int failures = 0, orders = 0;
    const auto check = [&](bool ok, const std::string& name) {
        if (!ok) {
            ++failures;
            std::cerr << "Defense mismatch " << name << '\n';
        }
    };
    const auto priority = [](const auto& s, const auto& ai) {
        return runtimeComputerAiStructureCandidates(s.rules.getComputerBaseBuildingRules(), ai, Role::Defense);
    };
    const auto inspect = [&](const auto& s, const auto& ai, const std::string& name,
                             const std::vector<std::string>& expected) {
        const auto actual = priority(s, ai);
        std::cout << "Defense " << name << " priority";
        for (const auto& id : actual) std::cout << ' ' << id;
        std::cout << '\n';
        check(actual == expected, name + " priority");
        const auto reason = [&](const std::string& id) {
            const auto* b = findRuntimeBuildingTypeById(s.rules, id);
            if (!b) return "unknown-building";
            if (!runtimeComputerAiBuildingCountsAsDefense(*b) && toUpperAsciiLocal(b->buildCat) != "COMBAT")
                return "wrong-role";
            const auto item = runtimeComputerAiBuildItem(s, id, ai.owner);
            if (!item) return "not-in-catalog";
            if (runtimeBuildItemHasSecretLabUnlock(s, ai.owner, *item)) return "unexpected-unlock";
            const bool allowed = runtimeComputerAiItemAllowed(s, ai, *item);
            if (allowed) return "available";
            if (!runtimeBuildItemMeetsStolenTechRequirements(s, ai.owner, *item)) return "stolen-tech";
            if (item->cost <= 0 || item->wall) return "cost-or-wall";
            if (!runtimeOwnerHasCompatibleFactory(s, ai.owner, *item)) return "factory";
            if (item->techLevel < 0 || item->techLevel > s.economy.techLevel) return "tech-level";
            if (!runtimeBuildItemVisibleForCountry(s, *item, ai.country)) return "country";
            if (b->aiBasePlanningSide >= 0 && b->aiBasePlanningSide != runtimeBasePlanningSideForCountry(ai.country))
                return "side";
            if (!s.config.superweapons && runtimeIsSuperweaponCatalogItem(*item)) return "superweapons";
            if (!runtimeBuildLimitBlockReason(s, ai.owner, *item, true, false).empty()) return "limit";
            if (!runtimeComputerAiPrerequisitesMet(s, ai.owner, *item)) return "prerequisite";
            return "unexpected-filter";
        };
        std::vector<std::string> ids = expected;
        for (const auto& id : actual)
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        for (const auto& b : s.rules.getBuildingTypes())
            if (runtimeComputerAiBuildingCountsAsDefense(b)
                && std::find(ids.begin(), ids.end(), b.id) == ids.end()) ids.push_back(b.id);
        std::vector<std::string> available;
        for (const auto& id : ids) {
            const std::string status = reason(id);
            std::cout << "Candidate " << name << ' ' << id << ' ' << status << '\n';
            check(!status.starts_with("unexpected"), name + " " + id + " " + status);
            if (status == "available") available.push_back(id);
        }
        const auto item = runtimeComputerAiSelectStructureForRole(s, ai, Role::Defense);
        std::cout << "Defense " << name << " available";
        for (const auto& id : available) std::cout << ' ' << id;
        std::cout << " selected=" << (item ? item->typeId : "none") << '\n';
        check(item ? std::find(available.begin(), available.end(), item->typeId) != available.end()
                   : available.empty(), name + " eligibility");
        return item;
    };
    const auto stockList = [&](int side) {
        std::istringstream values(stock.getValue("AI", keys[side], ""));
        std::vector<std::string> ids;
        for (std::string id; std::getline(values, id, ',');)
            if (!trimAsciiLocal(id).empty()) ids.push_back(trimAsciiLocal(id));
        return ids;
    };
    struct Opening {
        std::string name;
        int side;
        std::string enemy;
        std::vector<std::string> replacement;
        std::string first;
    };
    const Opening openings[]{
        {"air", 1, "ORCA", {}, "NALASR"},
        {"armor", 1, "MTNK", {}, "NALASR"},
        {"infantry", 1, "E1", {}, "NALASR"},
        {"allied", 0, "ORCA", {}, "GAPILL"},
        {"third", 2, "MTNK", {}, "YAGGUN"},
        {"map-air", 1, "ORCA", {"MISSING", "NAPOWR", "NASAM", "NAFLAK", "NALASR"}, "NAFLAK"},
        {"map-bunker", 1, "E1", {"NABNKR"}, "NABNKR"},
        {"map-allied", 0, "ORCA", {"NASAM", "GAPILL"}, "NASAM"},
        {"map-third", 2, "MTNK", {"NATBNK", "YAGGUN"}, "NATBNK"}
    };
    for (const auto& test : openings) {
        auto box = make(countries[test.side], "Easy", 30);
        auto& s = *box;
        RuntimeSnapshotActiveStateScope active(s);
        auto& ai = s.computerAiByOwner.at(key);
        ai.credits = 15000;
        auto ids = stockList(test.side);
        if (ids.empty()) return fail(test.name + " missing stock list");
        if (!test.replacement.empty()) {
            ids = test.replacement;
            std::string value;
            for (const auto& id : ids) value += (value.empty() ? "" : ", ") + id;
            if (!overlay(s, "[AI]\n" + keys[test.side] + "=" + value + "\n"))
                return fail(test.name + " map layer");
        }
        const auto kind = runtimeBuildKindForUnitTypeId(s.rules, test.enemy);
        const auto* threat = addRuntimeObjectInstanceForOwner(s, s.economy.owner, kind, test.enemy, {10, 51});
        if (!threat || !threat->alive) return fail(test.name + " missing enemy");
        const int enemyId = threat->instanceId;
        int built = 0;
        const int wanted = test.name == "map-air" ? 2 : 1;
        for (int decision = 0; decision < 24 && built < wanted; ++decision) {
            const auto m = runtimeComputerAiMetrics(s, ai);
            const auto plan = runtimeComputerAiSelectStructure(s, ai, runtimeComputerAiProfile(s, ai), m);
            const auto choice = runtimeComputerAiSelectStructureForRole(s, ai, Role::Defense);
            if (!plan || !choice || plan->typeId != choice->typeId) {
                step(s, test.name, decision);
                continue;
            }
            const std::string name = test.name + (built ? "-rebuild" : "");
            const auto* enemy = findObjectById(s, enemyId);
            check(enemy && enemy->alive && enemy->type == test.enemy, name + " enemy");
            inspect(s, ai, name, ids);
            check(plan->typeId == test.first, name + " order");
            if (test.name == "map-air" && !built) {
                s.economy.techLevel = 1;
                const auto low = inspect(s, ai, "low-tech", ids);
                check(low && low->typeId == "NALASR", "low-tech fallback");
                s.economy.techLevel = 10;
                ai.country = countries[0];
                check(!inspect(s, ai, "switch-side", stockList(0)), "other side without its yard");
                ai.country = countries[test.side];
                check(priority(s, ai) == ids, "restore side");
            }
            const int serial = ai.productionSerial, count = ai.structuresBuilt;
            const auto spent = ai.creditsSpent;
            std::vector<int> before;
            for (const auto& obj : s.world.getObjects()) before.push_back(obj.instanceId);
            const auto after = step(s, name, decision);
            const WorldObjectInstance* placed = nullptr;
            for (const auto& obj : s.world.getObjects()) {
                if (!obj.alive || obj.kind != WorldObjectKind::Structure || obj.type != ai.lastBuildType
                    || !runtimeComputerAiOwnerMatches(obj, ai.owner)
                    || std::find(before.begin(), before.end(), obj.instanceId) != before.end()) continue;
                if (placed) return fail(name + " duplicate placement");
                placed = &obj;
            }
            if (!placed) return fail(name + " missing placement " + ai.lastBuildType);
            std::cout << "Placed " << name << " enemy=" << test.enemy << " tick=" << s.tick
                      << " order=" << plan->typeId << " actual=" << placed->type << " id=" << placed->instanceId
                      << " x=" << placed->x << " y=" << placed->y << " spent=" << ai.creditsSpent - spent
                      << " defenses=" << after.defenses << '\n';
            check(ai.productionSerial == serial + 1 && ai.structuresBuilt == count + 1
                && ai.creditsSpent - spent == plan->cost && placed->type == plan->typeId
                && after.defenses == m.defenses + 1, name + " accounting");
            ++built;
            ++orders;
            if (built < wanted) {
                RuntimeObjectExitRequest loss;
                loss.objectId = placed->instanceId;
                loss.tick = s.tick;
                loss.kind = RuntimeObjectExitKind::Destroyed;
                loss.reason = "defense rebuild check";
                loss.suppressCrew = loss.suppressDeathWeapon = true;
                if (queueRuntimeObjectExit(s, loss) != RuntimeObjectExitQueueResult::Queued)
                    return fail("queue loss");
                drainRuntimeObjectExitQueue(s);
                if (findObjectById(s, loss.objectId) || runtimeComputerAiMetrics(s, ai).defenses != m.defenses)
                    return fail("release lost slot");
            }
        }
        check(built == wanted, test.name + " build count");
    }
    {
        auto box = make(countries[1], "Easy", 30);
        auto& s = *box;
        RuntimeSnapshotActiveStateScope active(s);
        auto& ai = s.computerAiByOwner.at(key);
        std::string layer = "[AI]\nSovietBaseDefenses=MISSING,NAPOWR\n";
        for (const auto& b : s.rules.getBuildingTypes())
            if (runtimeComputerAiBuildingCountsAsDefense(b)) layer += "[" + b.id + "]\nTechLevel=-1\n";
        if (!overlay(s, layer)) return fail("empty pool overlay");
        check(!inspect(s, ai, "empty", {"MISSING", "NAPOWR"}), "no eligible defense");
        for (int i = 0; i < 18; ++i) step(s, "empty", i);
        const auto m = runtimeComputerAiMetrics(s, ai);
        check(!inspect(s, ai, "empty-late", {"MISSING", "NAPOWR"}) && m.defenses == 0
              && m.techCenters == 1, "continue base construction");
    }
    for (const auto& field : keys) {
        const auto digest = [&](std::string list) {
            IniFile ini;
            RulesDatabase rules;
            if (!ini.loadFromString("[BuildingTypes]\n0=TEST\n[TEST]\nStrength=100\n[AI]\n"
                                    + field + "=" + list + "\n") || !rules.loadFromIni(ini))
                return std::uint64_t{};
            return rules.getDetailRulesHash();
        };
        const auto a = digest("LEFT,RIGHT");
        check(a && a == digest("LEFT, RIGHT") && a != digest("RIGHT,LEFT")
            && a != digest("LEFT"), field + " rule identity");
    }
    std::cout << "Defense selection orders=" << orders << " mismatches=" << failures << '\n';
    if (failures) return fail(std::to_string(failures) + " mismatches");
    return true;
}
