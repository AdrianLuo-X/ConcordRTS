    if (std::getenv("CONCORD_COMMAND_SMOKE_SUPPORT_RECHARGE_ONLY") != nullptr) {
        const auto captureRecharge = [&](RuntimeWindowState& state, const std::string& id, const std::string& stage) {
            if (root.empty() || (id != "NukeSpecial" && id != "IronCurtainSpecial"
                    && id != "AmericanParaDropSpecial" && id != "LightningStormSpecial")) return true;
            constexpr int width=800, height=600;
            state.activeBuildTab=RuntimeBuildKind::Defense;
            const RECT sidebar=runtimeSidebarRect({0,0,width,height});
            for (int page=0;page<runtimeBuildPageCount(state,sidebar);++page) {
                runtimeSetActiveBuildPage(state,page);
                const auto entries=runtimeVisibleSuperWeaponsOnBuildPage(state,sidebar);
                if (std::any_of(entries.begin(),entries.end(),[&](const auto* entry) {
                        return entry->superWeaponId==id;
                    })) break;
            }
            std::vector<std::uint32_t> pixels;
            if (!drawRuntimeStateOffscreenAtCell(state,{90,90},width,height,error,"",false,true,-1,&pixels,true)) return false;
            RuntimeBackBuffer buffer;
            HDC screen=GetDC(nullptr);
            const bool created=ensureRuntimeBackBuffer(buffer,screen,width,height);
            if(screen) ReleaseDC(nullptr,screen);
            if(!created) return false;
            std::copy(pixels.begin(),pixels.end(),static_cast<std::uint32_t*>(buffer.pixels));
            SetBkMode(buffer.memoryDc,TRANSPARENT);
            drawRuntimeSidebar(buffer.memoryDc,{0,0,width,height},state);
            drawRuntimeSuperWeaponTimerList(buffer.memoryDc,{0,0,sidebar.left,height},state);
            GdiFlush();
            const bool written=writeRuntimeSmokeBmp(root+"/"+id+"-"+stage+".bmp",buffer.pixels,width,height,error);
            releaseRuntimeBackBuffer(buffer); return written;
        };
        for(int hz : {30,60}) for(const auto& id : expected) {
            auto storage=fixture("Americans",hz); auto& state=*storage;
            const int tank=addUnit(state,"MTNK",WorldObjectKind::Unit,90,90,"Commander");
            const int building=addUnit(state,"GAPILE",WorldObjectKind::Structure,87,87,"Commander");
            SuperWeaponTarget target{{90,90},-1};
            std::optional<SuperWeaponTarget> second;
            if(id=="ForceShieldSpecial") target={{87,87},building};
            if(id=="IronCurtainSpecial" || id=="ChronoSphereSpecial") target.objectId=tank;
            if(id=="ChronoSphereSpecial") second=SuperWeaponTarget{{98,98},-1};
            if(!fire(state,id,target,second)) return fail("recharge launch "+id+": "+error);
            const auto* snapshot=state.superWeapons.findSidebarSnapshot("Commander",id);
            const int recharge=snapshot->rechargeTicks;
            if(snapshot->remainingTicks!=recharge || snapshot->progress!=0.0
                || runtimeSuperWeaponHasReadyLabel(*snapshot)) return fail("immediate recharge "+id);
            if(hz==30 && !captureRecharge(state,id,"accepted")) return fail(error);
            step(state,1);
            snapshot=state.superWeapons.findSidebarSnapshot("Commander",id);
            if(snapshot->remainingTicks!=recharge-1) return fail("first recharge tick "+id);
            step(state,hz*2-1);
            snapshot=state.superWeapons.findSidebarSnapshot("Commander",id);
            if(id=="ForceShieldSpecial") {
                if(!snapshot->chargePaused || snapshot->remainingTicks!=recharge-1)
                    return fail("shield blackout recharge suspension");
            } else if(snapshot->remainingTicks!=recharge-hz*2) return fail("effect held recharge "+id);
            if(hz==30 && !captureRecharge(state,id,"two-seconds")) return fail(error);
            std::ostringstream saved;
            if(!writeRuntimeStateToStream(state,saved,error)) return fail("recharge save "+id+": "+error);
            IniFile ini;
            auto loaded=std::make_unique<RuntimeWindowState>(); seedRuntimeLoadScratch(*loaded,state,false);
            if(!ini.loadFromString(saved.str()) || !materializeRuntimeLoadStateFromIni(*loaded,ini,error))
                return fail("recharge reload "+id+": "+error);
            const auto* restored=loaded->superWeapons.findSidebarSnapshot("Commander",id);
            if(!restored || restored->remainingTicks!=snapshot->remainingTicks
                || restored->chargePaused!=snapshot->chargePaused
                || loaded->superWeapons.stateHash()!=state.superWeapons.stateHash())
                return fail("recharge resume state "+id);
            const int restoredRemaining=restored->remainingTicks;
            step(state,1); step(*loaded,1);
            if(loaded->superWeapons.stateHash()!=state.superWeapons.stateHash())
                return fail("recharge continuation "+id);
            std::cout<<"Support recharge: "<<id<<" hz="<<hz<<" at-use="<<recharge
                <<" after-2s="<<restoredRemaining<<" save/resume=ok\n";
        }

        // Follow a fresh grant from its first source tick through a second
        // accepted cast. Idle time advances only the support system clock.
        using Phase = SuperWeaponRuntimeState;
        for (int hz : {30, 60}) for (const auto& id : expected) {
            auto storage = fixture("Americans", hz);
            auto& s = *storage;
            auto& powers = s.superWeapons;
            const std::string owner = "Commander";
            const auto* rule = s.rules.findSuperWeaponType(id);
            if (!rule || s.config.noCooldown) return fail("ordinary cycle setup " + id);
            const int cost = static_cast<int>(std::llround(rule->rechargeTimeMinutes * 60.0 * hz));
            if (cost < 2) return fail("ordinary recharge interval " + id);
            const auto inspect = [&] { return powers.findSidebarSnapshot(owner, id); };
            const auto bad = [&](const std::string& what) {
                return fail("cycle " + id + " hz=" + std::to_string(hz)
                    + " tick=" + std::to_string(s.tick) + " " + what);
            };
            auto clock = runtimeSuperWeaponContext(s);
            const auto advanceClock = [&] {
                clock.tick = ++s.tick;
                powers.tick(clock);
            };
            const auto checkCharge = [&](int remaining) {
                const auto* view = inspect();
                return view && view->rechargeTicks == cost && view->remainingTicks == remaining
                    && (view->state == Phase::Ready) == (remaining == 0)
                    && runtimeSuperWeaponHasReadyLabel(*view) == (remaining == 0);
            };
            // fixture() already reconciled the sources and advanced one tick.
            for (int paid = 1; paid <= cost; ++paid) {
                if (paid > 1) advanceClock();
                if (!checkCharge(cost - paid)) return bad("initial charge");
                if (paid == cost - 1 && powers.beginTargetSelection(owner, id, clock))
                    return bad("early initial selection");
            }

            const bool shield = id == "ForceShieldSpecial";
            const bool iron = id == "IronCurtainSpecial";
            const bool chrono = id == "ChronoSphereSpecial";
            SuperWeaponTarget target{{90, 90}, -1};
            if (shield) target = {{87, 87}, addUnit(s, "GAPILE", WorldObjectKind::Structure, 87, 87, owner)};
            if (iron || chrono) target.objectId = addUnit(s, "MTNK", WorldObjectKind::Unit, 90, 90, owner);
            const auto cast = [&](bool reuse) {
                auto context = runtimeSuperWeaponContext(s);
                context.emit = runtimeSuperWeaponEventSink(s);
                const SuperWeaponTarget destination{{98, 98}, -1};
                const auto& first = chrono && reuse ? destination : target;
                const auto& second = reuse ? target : destination;
                const auto select = [&](const SuperWeaponTarget& point) {
                    const auto before = powers.stateHash();
                    return powers.previewTarget(owner, id, point, context, &error)
                        && before == powers.stateHash()
                        && powers.submitTarget(owner, id, point, context, &error);
                };
                if (!powers.beginTargetSelection(owner, id, context, &error) || !select(first)
                    || (chrono && !select(second))) return false;
                const auto* view = inspect();
                return view && view->state == Phase::Launching && view->remainingTicks == cost
                    && !view->targetSelectionActive && view->launchTick == s.tick + 1;
            };
            if (!cast(false)) return bad("first cast " + error);

            const int protection = (shield || iron) ? rule->durationFrames * hz / 15 : 0;
            const int blackout = shield ? rule->blackoutDurationFrames * hz / 15 : 0;
            int retired = 0;
            for (int age = 1; age <= cost + blackout; ++age) {
                if (retired) advanceClock();
                else step(s);
                const auto* view = inspect();
                if (!view) return bad("grant disappeared");
                if (!retired && (view->state == Phase::Charging || view->state == Phase::Suspended))
                    retired = age;
                if ((shield || iron) && powers.isObjectProtected(target.objectId, s.tick) != (age <= protection))
                    return bad("protection boundary");
                // Launch earns one tick. The power recovery tick leaves
                // Suspended, then charging continues on the following tick.
                if (powers.isOwnerBlackout(owner, s.tick) != (age <= blackout)
                    || view->chargePaused != (age > 1 && age <= blackout)) return bad("blackout boundary");
                const int left = cost - age + std::min(age - 1, blackout);
                if (!checkCharge(left)) return bad("recharge");
                if (left == 1 && powers.beginTargetSelection(owner, id, runtimeSuperWeaponContext(s)))
                    return bad("early reuse");
            }
            if (!retired || !cast(true)) return bad("second cast " + error);
            std::cout << "Support cycle: " << id << " hz=" << hz << " first=" << cost
                << " retired=" << retired << " protected=" << protection << " blackout=" << blackout
                << " reuse=" << cost + blackout << " preview/launch=ok\n";
        }
        return true;
    }
