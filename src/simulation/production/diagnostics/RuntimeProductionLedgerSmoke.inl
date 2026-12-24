// Extend the opening timing test in its own offline match. All purchases use
// the sidebar. Only the shortfall, exact funds and grid boundaries are staged.
template<class State>
bool runRuntimeProductionLedgerSmoke(State& s, std::string& error) {
    if (!runRuntimeSkirmishProductionTimingSmoke(s, error)) return false;
    RuntimeSnapshotActiveStateScope snapshot(s);
    auto& economy = s.economy;
    const auto owner = economy.owner;
    const auto& lanes = economy.localProductionLanes;
    const bool instant = s.config.noCooldown;
    const auto fail = [&](const std::string& message) {
        error = "Production ledger at tick " + std::to_string(s.tick) + ": " + message;
        return false;
    };
    const auto owned = [&](const auto& house, const std::string& key) {
        std::vector<int> ids;
        for (const auto& o : s.world.getObjects())
            if (o.alive && o.owner == house && o.type == key) ids.push_back(o.instanceId);
        return ids;
    };

    // The opponent uses a separate budget. An ordinary AI purchase settles
    // on creation. Its next build deadline is not a partial player payment.
    int computerOrders = 0;
    const auto step = [&]() {
        if (s.skirmishMatchFinished || s.computerAiByOwner.size() != 1) return fail("match stopped");
        const auto prior = s.computerAiByOwner.begin()->second;
        ++s.tick;
        advanceRuntimeSimulation(s, false);
        if (s.computerAiByOwner.size() != 1) return fail("opponent removed");
        const auto& ai = s.computerAiByOwner.begin()->second;
        const int cost = ai.creditsSpent - prior.creditsSpent;
        if (ai.credits != prior.credits + (ai.incomeEarned - prior.incomeEarned) - cost
            || cost < 0 || runtimeNoCooldownForOwner(s, ai.owner)) return fail("opponent account");
        if (ai.productionSerial != prior.productionSerial) {
            const auto units = owned(ai.owner, ai.lastBuildType);
            if (ai.productionSerial != prior.productionSerial + 1 || cost <= 0 || units.empty()
                || ai.structuresBuilt + ai.unitsBuilt + ai.infantryBuilt
                    != prior.structuresBuilt + prior.unitsBuilt + prior.infantryBuilt + 1)
                return fail("opponent purchase");
            std::cout << "Computer tick=" << s.tick << " serial=" << ai.productionSerial
                      << " item=" << ai.lastBuildType << " debit=" << cost << " balance=" << ai.credits
                      << " next=" << ai.nextBuildTick << '\n';
            ++computerOrders;
        }
        return true;
    };
    const auto lookup = [&](const std::string& key, int count, RuntimeBuildCatalogItem& result) {
        for (int i = 0; i < 600; ++i) {
            const auto* entry = findRuntimeGameplayCatalogItem(s, owner, key);
            if (entry && evaluateRuntimeTechTreeDecision(s, *entry).canQueue
                && int(findRuntimeFactoryAnchorCandidatesForOwner(s, *entry, owner, false).size()) == count) {
                result = *entry;
                return true;
            }
            if (!step()) return false;
        }
        return fail("factory or prerequisites for " + key);
    };
    RuntimeBuildCatalogItem infantry;
    if (!lookup("E1", 1, infantry)) return false;
    if (infantry.cost != 200) return fail("infantry price");
    const auto& foot = lanes.lanes[runtimeProductionLaneIndex(RuntimeProductionLane::Infantry)];
    const auto frozen = [&](const std::string& name) {
        const auto before = runtimeProductionLanesStateHash(lanes);
        const int cash = economy.credits;
        for (int i = 0; i < 6; ++i) {
            if (!step()) return false;
            if (runtimeProductionLanesStateHash(lanes) != before || economy.credits != cash)
                return fail(name + " changed order or balance");
        }
        return true;
    };

    // Reserve all but the last credit short of a full purchase, then refund
    // only the debits that actually reached the active serial.
    const int budget = economy.credits;
    const auto originalInfantry = owned(owner, infantry.typeId);
    economy.credits = infantry.cost - 1;
    std::cout << "Short order=" << s.tick << " balance=" << economy.credits << '\n';
    if (!dispatchRuntimeQueueProductionFromUi(s, infantry)) return fail("short order");
    for (int i = 0; economy.credits && i < 600; ++i) {
        const int before = economy.credits;
        if (!step()) return false;
        if (!foot.active || foot.active->creditsSpent + economy.credits != infantry.cost - 1)
            return fail("partial debit");
        if (before > economy.credits)
            std::cout << "Short tick=" << s.tick << " debit=" << before - economy.credits
                      << " balance=" << economy.credits << '\n';
    }
    if (economy.credits || !foot.active) return fail("shortfall");
    if (!frozen("empty balance")) return false;
    if (!dispatchRuntimeBuildButtonSecondaryActionFromUi(s, infantry) || !foot.onHold
        || !dispatchRuntimeBuildButtonSecondaryActionFromUi(s, infantry) || foot.active
        || !foot.queued.empty() || economy.credits != infantry.cost - 1
        || owned(owner, infantry.typeId) != originalInfantry) return fail("short refund");
    std::cout << "Short cancel=" << s.tick << " refund=" << economy.credits << '\n';

    // With sufficient funds a hold must preserve even fractional progress.
    // Remove a duplicate from the tail without refunding the active order.
    economy.credits = budget;
    if (!instant) {
        if (!dispatchRuntimeQueueProductionFromUi(s, infantry)) return fail("hold order");
        if (!step()) return false;
        if (!foot.active || foot.active->creditsSpent <= 0) return fail("started infantry");
        const auto serial = foot.active->serial;
        const int spent = foot.active->creditsSpent;
        if (!dispatchRuntimeQueueProductionFromUi(s, infantry) || foot.queued.size() != 1
            || !dispatchRuntimeBuildButtonSecondaryActionFromUi(s, infantry) || !foot.queued.empty()
            || !foot.active || foot.active->serial != serial || economy.credits != budget - spent
            || !dispatchRuntimeBuildButtonSecondaryActionFromUi(s, infantry) || !foot.onHold)
            return fail("tail cancellation or hold");
        if (!frozen("hold")) return false;
        if (!dispatchRuntimeQueueProductionFromUi(s, infantry) || foot.onHold
            || !foot.queued.empty()) return fail("resume");
        if (!step()) return false;
        if (!foot.active || foot.active->serial != serial || foot.active->creditsSpent <= spent)
            return fail("resumed serial");
        const int refund = foot.active->creditsSpent;
        if (!dispatchRuntimeBuildButtonSecondaryActionFromUi(s, infantry)
            || !dispatchRuntimeBuildButtonSecondaryActionFromUi(s, infantry)
            || economy.credits != budget || foot.active || !foot.queued.empty()
            || owned(owner, infantry.typeId) != originalInfantry) return fail("active refund");
        std::cout << "Hold serial=" << serial << " first=" << spent << " cancel=" << s.tick
                  << " refund=" << refund << " balance=" << budget << '\n';
    }

    const auto generators = owned(owner, "GAPOWR");
    if (generators.size() != 1) return fail("opening power supply");
    const auto supply = [&](int hp) {
        auto* plant = findMutableObjectById(s, generators.front());
        if (!plant) return fail("generator missing");
        plant->health = hp;
        rebuildRuntimeEconomyPower(s);
        std::cout << "Grid tick=" << s.tick << " power=" << economy.powerProduced
                  << '/' << economy.powerUsed << '\n';
        if ((economy.powerProduced < economy.powerUsed) != (hp == 1))
            return fail("grid boundary");
        return true;
    };
    int firstTankSteps = 0;
    int firstFactory = -1;
    int deliveries = 0;
    const auto purchase = [&](const std::string& key, int factories, bool varyPower) {
        RuntimeBuildCatalogItem item;
        if (!lookup(key, factories, item)) return false;
        const auto lane = runtimeProductionLaneForCatalogItem(s, item);
        if (!lane || item.cost <= 0 || economy.credits < item.cost) return fail("price or lane " + key);
        const auto& channel = lanes.lanes[runtimeProductionLaneIndex(*lane)];
        const bool place = item.kind == RuntimeBuildKind::Building || item.kind == RuntimeBuildKind::Defense;
        const bool tank = key == "MTNK";
        int expectedHost = -1;
        if (tank) {
            const auto anchors = findRuntimeFactoryAnchorCandidatesForOwner(s, item, owner, false);
            if (factories == 1) firstFactory = anchors.front()->instanceId;
            expectedHost = firstFactory;
            if (factories == 2) {
                for (const auto* host : anchors)
                    if (host->instanceId != firstFactory) expectedHost = host->instanceId;
                if (expectedHost == firstFactory || !applyRuntimePlayerPrimaryFactory(s, owner, firstFactory))
                    return fail("initial primary");
            }
        }
        const auto previous = owned(owner, key);
        const int cash = economy.credits;
        const int ordered = s.tick;
        if (!dispatchRuntimeQueueProductionFromUi(s, item) || economy.credits != cash)
            return fail("order " + key);
        if (tank && factories == 2 && !applyRuntimePlayerPrimaryFactory(s, owner, expectedHost))
            return fail("switch primary after order");
        const auto full = runtimeProductionTimingForItem(s, item, factories,
            economy.powerProduced, economy.powerUsed);
        if (!full.valid || economy.powerProduced < economy.powerUsed) return fail("initial power");
        const auto sidebar = runtimeSidebarProductionRate(item.kind, full.productionRate);
        const auto base = sampleRuntimeOrderTiming(lanes, cash, full.productionRate, false, key);
        const auto normal = sampleRuntimeOrderTiming(lanes, cash, sidebar, false, key);
        if (normal.completion <= 1 || normal.completion >= base.completion
            || std::uint64_t(sidebar.numerator) * full.productionRate.denominator
                != std::uint64_t(full.productionRate.numerator) * sidebar.denominator * (place ? 16 : 8))
            return fail("rate control " + key);
        std::cout << "Sidebar item=" << key << " order=" << ordered << " factories=" << factories
                  << " price=" << item.cost << " balance=" << cash << " base=" << base.completion
                  << " normal=" << normal.completion << " instant=" << instant << '\n';
        int paid = 0, ready = -1, created = -1, producedId = -1;
        bool observedSlowdown = false;
        for (int i = 1; i <= 1200; ++i) {
            if (varyPower && i == 3 && !supply(1)) return false;
            if (varyPower && i == 9 && !supply(750)) return false;
            const int before = economy.credits;
            const auto oldTrips = economy.resourceTrips;
            if (!step()) return false;
            if (oldTrips != economy.resourceTrips) return fail("unexpected income during order " + key);
            const int debit = before - economy.credits;
            if (debit < 0 || paid + debit > item.cost) return fail("debit outside price " + key);
            paid += debit;
            if (debit) std::cout << "Payment item=" << key << " tick=" << s.tick
                                 << " debit=" << debit << " paid=" << paid << " balance=" << economy.credits << '\n';
            if (channel.active && channel.active->creditsSpent != paid) return fail("active ledger " + key);
            if (instant && paid != item.cost) return fail("instant charge " + key);
            if (!instant && !varyPower && i <= normal.completion && economy.credits != normal.balances[i - 1])
                return fail("sidebar rate " + key);
            if (varyPower && i >= 3 && i <= 8 && i <= normal.completion
                && economy.credits > normal.balances[i - 1]) observedSlowdown = true;
            if (paid == item.cost && ready < 0) ready = s.tick;
            if (place) {
                if (bool(runtimeReadyProductionForItem(s, item)) != (ready >= 0))
                    return fail("placement boundary " + key);
                if (ready >= 0) {
                    const auto placement = runtimeOldestReadyPlacement(s);
                    const auto cell = findRuntimePlacementCellNearBase(s, item);
                    if (!placement || !cell || !beginRuntimePlacementFromUi(s, *placement, true)
                        || !placeRuntimeReadyBuilding(s, *cell)) return fail("placement " + key);
                }
            }
            const auto now = owned(owner, key);
            if (now.size() == previous.size()) {
                if (place && ready >= 0) return fail("placed object missing " + key);
                continue;
            }
            if (ready < 0 || now.size() != previous.size() + 1 || channel.active
                || channel.ready || !channel.queued.empty()) return fail("delivery count " + key);
            for (int id : now)
                if (std::find(previous.begin(), previous.end(), id) == previous.end()) producedId = id;
            created = s.tick;
            break;
        }
        if (producedId < 0 || cash - economy.credits != item.cost) return fail("missing delivery " + key);
        if (varyPower) {
            if (!observedSlowdown || ready - ordered <= normal.completion) return fail("grid loss or recovery");
        } else if (ready - ordered != (instant ? 1 : normal.completion)) return fail("ready tick " + key);
        if (tank) {
            if (factories == 1) firstTankSteps = ready - ordered;
            if (factories == 2 && !instant && ready - ordered >= firstTankSteps)
                return fail("two factory rate");
        }
        int hostId = -1;
        const auto inDoor = [&]() {
            for (const auto& lease : s.factoryDeliveries.leases()) {
                if (lease.producedObjectId == producedId) {
                    hostId = lease.hostId;
                    return true;
                }
            }
            return false;
        };
        if (tank && (!inDoor() || hostId != expectedHost)) return fail("wrong delivery factory");
        while (inDoor()) {
            if (s.tick - created >= 600) return fail("exit timeout " + key);
            if (!step()) return false;
        }
        if (owned(owner, key).size() != previous.size() + 1 || !findObjectById(s, producedId))
            return fail("duplicate or lost delivery " + key);
        std::cout << "Delivered item=" << key << " order=" << ordered << " ready=" << ready
                  << (place ? " placed=" : " spawned=") << created << " host=" << hostId
                  << " released=" << s.tick << " paid=" << paid << '\n';
        ++deliveries;
        return true;
    };

    economy.credits = infantry.cost;
    if (!purchase("E1", 1, false)) return false;
    if (economy.credits) return fail("exact balance");
    economy.credits += budget - infantry.cost;
    if (!purchase("GAPILL", 1, false) || !purchase("GAREFN", 1, !instant)
        || !purchase("GAWEAP", 1, false) || !purchase("MTNK", 1, false)
        || !purchase("GAWEAP", 1, false) || !purchase("MTNK", 2, false)) return false;
    for (int i = 0; !computerOrders && i < 1200; ++i)
        if (!step()) return false;
    if (!computerOrders || deliveries != 7 || owned(owner, "MTNK").size() != 2)
        return fail("final purchase counts");
    std::cout << "Production ledger passed deliveries=" << deliveries
              << " computer=" << computerOrders << " instant=" << instant << '\n';
    return true;
}
