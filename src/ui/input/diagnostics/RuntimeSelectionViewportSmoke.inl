// Repeat real pointer input through the three routes of the map test.
// Compare immediate dispatch to a fresh window replaying the captured bytes.
{
    struct View {
        int width;
        int height;
        int tile;
    };
    int matched = 0, radarChecks = 0;
    for (const auto layout : std::array<View, 6>{{
             {1024, 768, 60}, {1024, 768, 90}, {1280, 720, 60},
             {1280, 720, 90}, {1920, 1080, 60}, {1920, 1080, 90}}}) {
        const auto label = "viewport-" + std::to_string(layout.width) + "x"
            + std::to_string(layout.height) + "-" + std::to_string(layout.tile);
        const auto resize = [&](auto& state, auto& window) {
            if (!need(SetWindowPos(window.window, nullptr, -32000, -32000, layout.width,
                    layout.height, SWP_NOACTIVATE | SWP_NOZORDER) != 0, label + " resize")) return false;
            const auto area = ownClient(window);
            if (!need(area.right == layout.width && area.bottom == layout.height,
                    label + " client dimensions")) return false;
            state.camera.tileWidth = layout.tile;
            state.camera.tileHeight = layout.tile / 2;
            const auto view = freshViewport(window);
            state.cameraClampViewport = runtimeRenderPlacementPixelRect(view);
            clampRuntimeMapCamera(state, view);
            invalidateRuntimeObjectProjectionCache(state);
            return true;
        };
        struct Result {
            std::vector<std::vector<std::uint8_t>> commands;
            std::vector<int> selection;
            std::string outcome;
            bool operator==(const Result&) const = default;
        };
        std::array<Result, 3> direct;
        for (int mode : {1, 2}) {
            runCase(label + "-orders-" + std::to_string(mode), *normal, mode,
                [&](auto& state, auto& window, auto& witness, const Send& send, const Save& save, const Tick&) {
                if (!resize(state, window) || !need(!state.selectedObjectIds.empty(), label + " unit")) return;
                const int actor = state.selectedObjectIds.front();
                const auto unit = pointForObject(state, window, actor);
                if (!need(unit.has_value(), label + " projected unit")) return;
                const auto clientArea = ownClient(window);
                const auto cursorIs = [&](auto pos, RuntimeCursorRequest request) {
                    const auto actual = runtimeCursorForPoint(state, clientArea, pos);
                    return actual && actual == runtimeCursorLoadRequest(request);
                };
                state.selectedObjectIds.clear();
                need(cursorIs(*unit, RuntimeCursorRequest::StockArrow), label + " arrow");
                clicked(send, *unit);
                if (!need(state.selectedObjectIds == std::vector<int>{actor}
                        && cursorIs(*unit, RuntimeCursorRequest::StockAction), label + " single pick")) return;
                send(WM_RBUTTONDOWN, *unit, MK_RBUTTON);
                send(WM_RBUTTONUP, *unit, 0);
                if (!need(state.selectedObjectIds.empty() && witness.commands.empty()
                        && !state.rightPointer.active, label + " cancel selection")) return;

                const auto view = freshViewport(window);
                auto a = *unit, b = *unit;
                a.x = std::max(view.left, a.x - 8);
                a.y = std::max(view.top, a.y - 8);
                b.x = std::min(view.right - 1, b.x + 8);
                b.y = std::min(view.bottom - 1, b.y + 8);
                send(WM_LBUTTONDOWN, a, MK_LBUTTON);
                send(WM_MOUSEMOVE, b, MK_LBUTTON);
                if (!need(state.leftPointer.moved, label + " drag threshold")) return;
                send(WM_LBUTTONUP, b, 0);
                if (!need(selectionContains(state, actor) && !state.leftPointer.active
                        && !state.leftPointer.moved && witness.commands.empty(), label + " box selection")) return;

                send(WM_MOUSEMOVE, *unit, MK_CONTROL);
                need(state.forceAttackHeld, label + " modified pointer");
                send(WM_KEYUP, {}, VK_CONTROL);
                need(!state.forceAttackHeld, label + " key release");
                send(WM_MOUSEMOVE, *unit, MK_CONTROL);
                need(state.forceAttackHeld, label + " modified pointer again");
                send(WM_KILLFOCUS, {}, 0);
                need(!state.forceAttackHeld && selectionContains(state, actor), label + " focus loss");
                send(WM_SETFOCUS, {}, 0);

                const auto target = enemyTarget(state, window);
                if (!need(target.has_value(), label + " visible target")) return;
                auto actors = state.selectedObjectIds;
                std::sort(actors.begin(), actors.end());
                const auto before = authority(state);
                for (unsigned flags : {unsigned(MK_CONTROL), unsigned(MK_CONTROL | MK_SHIFT)}) {
                    send(WM_LBUTTONDOWN, *target, MK_LBUTTON | flags);
                    send(WM_LBUTTONUP, *target, flags);
                }
                send(WM_KEYUP, {}, VK_CONTROL);
                if (!need(!state.forceAttackHeld && witness.commands.size() == 2,
                        label + " two consecutive orders")) return;
                Result result;
                for (const auto& command : witness.commands) {
                    if (!need(command.accepted && command.applied == (mode == 1) && !command.payload.empty(),
                            label + " routing")) return;
                    RuntimeMultiplayerGameplayCommand decoded;
                    std::string error;
                    if (!need(decodeRuntimeMultiplayerGameplayCommand(command.payload, decoded, error),
                            label + " decode recorded order")) return;
                    const auto* order = std::get_if<RuntimeMultiplayerGameplayTargetOrderCommand>(&decoded.body);
                    const auto kind = result.commands.empty() ? RuntimeMultiplayerGameplayTargetOrderKind::Attack
                                                               : RuntimeMultiplayerGameplayTargetOrderKind::AttackMove;
                    if (!need(order && order->order == kind && order->objectIds == actors,
                            label + " selected actors and order type")) return;
                    result.commands.push_back(command.payload);
                }
                need(result.commands[0] != result.commands[1], label + " distinct modified orders");
                if (mode == 2) {
                    if (!need(before == authority(state), label + " capture did not apply")) return;
                    std::string error;
                    if (!need(witness.replay(error), label + " wire replay")) return;
                    replayedCommands += result.commands.size();
                    save("viewport-replay", 0);
                }
                if (!need(state.lastCommand.valid && state.lastCommand.acceptedCount > 0,
                        label + " gameplay feedback")) return;
                result.selection = state.selectedObjectIds;
                result.outcome = authority(state);
                if (mode == 1) direct.at(window.path) = result;
                else if (need(result == direct.at(window.path), label + " replay matches immediate dispatch")) ++matched;
                trace << label << " cursor=arrow,action orders=attack,attack-move path=" << window.path << " route=" << mode << " actor=" << actor
                      << " pick=" << unit->x << ',' << unit->y << " box=" << a.x << ',' << a.y
                      << ',' << b.x << ',' << b.y << " selected=" << result.selection.size()
                      << " target=" << target->x << ',' << target->y << " commands=" << result.commands.size()
                      << " accepted=" << state.lastCommand.acceptedCount
                      << " feedbackTicks=" << state.lastCommand.feedbackLatencyTicks << '\n';
            });
        }
        runCase(label + "-radar", *factorySeed, 1,
            [&](auto& state, auto& window, auto& witness, const Send& send, const Save&, const Tick&) {
            if (!resize(state, window) || !need(runtimeRadarAvailable(state), label + " radar power")) return;
            const auto area = ownClient(window);
            const auto radar = runtimeRadarRect(runtimeSidebarRect(area));
            auto pixel = center;
            for (pixel.y = radar.top; pixel.y < radar.bottom; pixel.y += 2) {
                for (pixel.x = radar.left; pixel.x < radar.right; pixel.x += 2) {
                    if (!runtimeRadarCellAtPoint(state, radar, pixel)) continue;
                    const auto cursor = runtimeCursorForPoint(state, area, pixel);
                    need(cursor && cursor == runtimeCursorLoadRequest(RuntimeCursorRequest::StockHand),
                        label + " radar cursor");
                    const auto selected = state.selectedObjectIds;
                    clicked(send, pixel);
                    trace << label << " path=" << window.path << " cursor=hand radar="
                          << pixel.x << ',' << pixel.y << " commands=" << witness.commands.size() << '\n';
                    if (need(state.interactionStatus.starts_with("radar jump ") && !state.leftPointer.active
                            && selected == state.selectedObjectIds && witness.commands.empty(),
                            label + " radar click only moves the view")) ++radarChecks;
                    return;
                }
            }
            need(false, label + " radar pixel");
        });
    }
    expect(matched == 18 && radarChecks == 18, "all selection and radar layouts");
    output << "Viewport orders matched=" << matched << " radar jumps=" << radarChecks << '\n';
}
