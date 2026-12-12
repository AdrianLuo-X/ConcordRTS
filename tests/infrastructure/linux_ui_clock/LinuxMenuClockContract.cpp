#include "runtime/host/RuntimeUiClockLinux.h"
#include "MainMenuControllerTestHost.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <time.h>

namespace {
using namespace concord::main_menu;

void require(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::_Exit(1);
    }
}

struct LateReader {
    const RuntimeUiClock* clock = nullptr;
    RuntimeUiTimeMs last = 0;

    ~LateReader() {
        require(clock && clock->nowMs() >= last, "Late clock read failed");
        std::puts("Linux clock still readable at teardown");
        std::fflush(stdout);
    }
} late;

RuntimeUiTimeMs referenceMs() {
    timespec ts{};
    require(clock_gettime(CLOCK_MONOTONIC, &ts) == 0, "Monotonic reference failed");
    return static_cast<RuntimeUiTimeMs>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

void finishPhase(RuntimeMainMenuController& menu, MenuPhase expected) {
    const auto start = menu.phaseStarted;
    const auto duration = (slotCount(menu) - 1 + kAnimationFrames) * kAnimationFrameMs;
    const auto deadline = referenceMs() + 10000;
    while (menu.phase == expected) {
        require(referenceMs() < deadline, "Controller phase timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(12));
        const auto before = referenceMs();
        const bool changed = updateDynamicState(menu);
        const auto after = referenceMs();
        if (menu.phase != expected) {
            require(changed && after >= start + duration, "Premature phase change");
            if (expected == MenuPhase::SlideOut) {
                require(before <= menu.phaseStarted && menu.phaseStarted <= after,
                        "Slide-in did not use the sampled clock");
            }
        } else {
            require(before < start + duration, "Phase stalled beyond deadline");
        }
    }
}
} // namespace

int main() {
    const RuntimeUiClock& clock = runtimeLinuxUiClock();
    late.clock = &clock;
    {
        std::jthread reader([&] {
            require(&runtimeLinuxUiClock() == &clock, "Clock identity changed");
            auto previous = clock.nowMs();
            for (int i = 0; i < 4096; ++i) {
                const auto before = referenceMs();
                const auto now = clock.nowMs();
                require(previous <= now && before <= now && now <= referenceMs(),
                        "Clock units, epoch or order differ");
                previous = now;
            }
        });
    }

    MainMenuTestHost host;
    RuntimeMainMenuController menu(host, clock);
    menu.phase = MenuPhase::Idle;
    const auto before = referenceMs();
    beginAction(menu, MenuAction::OpenSinglePlayer);
    require(menu.phase == MenuPhase::SlideOut &&
            before <= menu.phaseStarted && menu.phaseStarted <= referenceMs(),
            "Action did not start on the Linux clock");
    finishPhase(menu, MenuPhase::SlideOut);
    require(menu.page == MenuPage::SinglePlayer && menu.phase == MenuPhase::SlideIn,
            "Single-player menu did not open");
    finishPhase(menu, MenuPhase::SlideIn);
    require(menu.phase == MenuPhase::Idle, "Menu did not settle");

    menu.closing = true;
    host.events.clear();
    require(!updateDynamicState(menu) && host.events.empty(), "Closed menu polled services");
    late.last = clock.nowMs();
    std::puts("Linux monotonic samples=4096 menu=home-to-single-player phases=2 closing=ok");
}
