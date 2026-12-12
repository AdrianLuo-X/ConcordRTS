#include "runtime/host/RuntimeUiClockLinux.h"

#include <chrono>
#include <new>

namespace {
class LinuxUiClock final : public RuntimeUiClock {
public:
    RuntimeUiTimeMs nowMs() const noexcept override {
        using namespace std::chrono;
        static_assert(steady_clock::is_steady);
        return static_cast<RuntimeUiTimeMs>(
            duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }
};
} // namespace

const RuntimeUiClock& runtimeLinuxUiClock() noexcept {
    // A prewarmed menu may make its last read during static destruction.
    // Keep the resource-free provider alive until the process exits.
    alignas(LinuxUiClock) static unsigned char storage[sizeof(LinuxUiClock)];
    static const auto* const clock = ::new (static_cast<void*>(storage)) LinuxUiClock;
    return *clock;
}
