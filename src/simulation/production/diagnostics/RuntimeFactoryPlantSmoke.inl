// Continue the ordinary production test with its two working vehicle factories.
// Stage a foreign plant and a cash reserve, then use the regular order, capture,
// sale and save paths. No production rate or price is overridden.
template<class State>
bool runRuntimeFactoryPlantSmoke(State& s, std::string& error) {
    const auto fail = [&](const std::string& reason) {
        error = "Factory plant at tick " + std::to_string(s.tick) + ": " + reason;
        return false;
    };
    if (s.config.noCooldown) return fail("ordinary production required");
    if (!runRuntimeProductionLedgerSmoke(s, error)
        || !runtimeProductionLanePhaseBContract(s.rules, error)) return false;
    RuntimeSnapshotActiveStateScope active(s);
    const auto owner = s.economy.owner;
    if (s.computerAiByOwner.size() != 1) return fail("opponent");
    const auto other = s.computerAiByOwner.begin()->second.owner;
    const auto* rule = findRuntimeBuildingTypeById(s.rules, "NAINDP");
    const auto* tank = findRuntimeGameplayCatalogItem(s, owner, "MTNK");
    if (!rule || !rule->factoryPlant || !tank || tank->cost != 700) return fail("rules");
    const int full = tank->cost;
    const int price = static_cast<int>(static_cast<long double>(full) * rule->unitsCostBonus);
    const int sale = runtimeBuildingSaleRefund(rule, s.rules.getRefundPercent());
    if (price <= 0 || price >= full || sale <= 0) return fail("discount or sale");
    RuntimeBuildCatalogItem plant;
    plant.typeId = rule->id;
    const auto spot = findRuntimePlacementCellNearBase(s, plant);
    if (!spot) return fail("no plant site");
    auto* building = addRuntimeObjectInstanceForOwner(s, other, plant.kind, plant.typeId, *spot);
    if (!building) return fail("plant creation");
    const int id = building->instanceId;
    building->buildAnimTicksTotal = building->buildAnimTicksRemaining = 0;
    building->mission = "Guard";
    rebuildRuntimeEconomyPower(s);
    s.economy.credits = 5000;

    const auto lane = [](const auto& state) -> const auto& {
        return state.economy.localProductionLanes.lanes[runtimeProductionLaneIndex(RuntimeProductionLane::Vehicles)];
    };
    const auto count = [](const auto& state, const auto& house, const auto& type) {
        const auto& units = state.world.getObjects();
        return std::count_if(units.begin(), units.end(), [&](const auto& unit) {
            return unit.alive && unit.owner == house && unit.type == type;
        });
    };
    const auto check = [&](auto& state, const std::string& holder, int queuedPrice,
                           int cash, int otherCash, bool started) {
        const auto* item = findRuntimeGameplayCatalogItem(state, owner, "MTNK");
        const auto& orders = lane(state);
        if (!item || item->cost != queuedPrice || state.economy.credits != cash
            || state.computerAiByOwner.size() != 1
            || state.computerAiByOwner.begin()->second.credits != otherCash
            || count(state, owner, "MTNK") != 2 || count(state, other, "MTNK") != 0
            || count(state, owner, plant.typeId) != (holder == owner)
            || count(state, other, plant.typeId) != (holder == other)
            || orders.active.has_value() != started || orders.queued.size() != (started ? 1u : 2u))
            return false;
        if (started && (orders.active->itemKey != "MTNK" || orders.active->cost != price
            || orders.active->creditsSpent <= 0 || orders.active->creditsSpent >= price)) return false;
        for (const auto& order : orders.queued)
            if (order.itemKey != "MTNK" || order.cost != queuedPrice || order.creditsSpent != 0)
                return false;
        return true;
    };
    const auto transfer = [&](const auto& from, const auto& to) {
        const auto result = applyRuntimeOwnerTransitionBatch(s, {{id, from, to}},
            RuntimeOwnerTransitionRepairPolicy::ReleaseRelations, "plant ownership test");
        if (!result.applied) return false;
        completeRuntimeWorldRefresh(s);
        const auto* current = findObjectById(s, id);
        return current && current->owner == to;
    };
    const int enemyCash = s.computerAiByOwner.begin()->second.credits;
    for (int i = 0; i < 2; ++i) {
        const auto* order = findRuntimeGameplayCatalogItem(s, owner, "MTNK");
        if (!order || !dispatchRuntimeQueueProductionFromUi(s, *order)) return fail("queue");
    }
    if (!check(s, other, full, 5000, enemyCash, false)) return fail("foreign prices");
    if (!transfer(other, owner) || !check(s, owner, price, 5000, enemyCash, false))
        return fail("capture before production");
    for (auto& object : s.world.accessObjects())
        if (object.owner == owner && object.type == "GAPOWR" && object.alive) object.health = 1;
    rebuildRuntimeEconomyPower(s);
    if (s.economy.powerProduced >= s.economy.powerUsed || !check(s, owner, price, 5000, enemyCash, false))
        return fail("low power");
    for (int i = 0; i < 20 && (!lane(s).active || !lane(s).active->creditsSpent); ++i) {
        ++s.tick;
        advanceRuntimeSimulation(s, false);
        completeRuntimeWorldRefresh(s);
    }
    if (!lane(s).active) return fail("no active order");
    const auto serial = lane(s).active->serial;
    const int debit = lane(s).active->creditsSpent;
    const int cash = 5000 - debit;
    if (!check(s, owner, price, cash, enemyCash, true)) return fail("partial payment");
    if (!transfer(owner, other) || !check(s, other, full, cash, enemyCash, true))
        return fail("capture after payment");
    if (!transfer(other, owner) || !check(s, owner, price, cash, enemyCash, true))
        return fail("recapture");

    std::ostringstream bytes;
    IniFile save;
    auto restored = std::make_unique<State>();
    seedRuntimeLoadScratch(*restored, s, false);
    if (!writeRuntimeStateToStream(s, bytes, error) || !save.loadFromString(bytes.str())
        || !materializeRuntimeLoadStateFromIni(*restored, save, error)) return fail("load " + error);
    for (auto* branch : {&s, restored.get()}) {
        auto& state = *branch;
        RuntimeSnapshotActiveStateScope current(state);
        if (!check(state, owner, price, cash, enemyCash, true)
            || lane(state).active->serial != serial || lane(state).active->creditsSpent != debit)
            return fail("restored payment");
        if (!sellRuntimeStructure(state, id) || sellRuntimeStructure(state, id)
            || findObjectById(state, id) || !check(state, "", full, cash + sale, enemyCash, true)
            || lane(state).active->serial != serial || lane(state).active->creditsSpent != debit)
            return fail("sale, stale plant or duplicate refund");
        const auto cancel = [&] {
            const auto* order = findRuntimeGameplayCatalogItem(state, owner, "MTNK");
            return order && dispatchRuntimeBuildButtonSecondaryActionFromUi(state, *order);
        };
        if (!cancel() || !lane(state).queued.empty() || state.economy.credits != cash + sale
            || !cancel() || !lane(state).onHold || !cancel() || lane(state).active
            || state.economy.credits != 5000 + sale || count(state, owner, "MTNK") != 2
            || state.computerAiByOwner.begin()->second.credits != enemyCash) return fail("cancellation");
    }
    if (runtimeProductionLanesStateHash(s.economy.localProductionLanes)
        != runtimeProductionLanesStateHash(restored->economy.localProductionLanes))
        return fail("post-sale queue mismatch");
    std::cout << "Factory plant: base=" << full << " discounted=" << price << " debit=" << debit
        << " sale=" << sale << " balance=" << s.economy.credits
        << " capture/low-power/recapture/save/sale/cancel=ok\n";
    return true;
}
