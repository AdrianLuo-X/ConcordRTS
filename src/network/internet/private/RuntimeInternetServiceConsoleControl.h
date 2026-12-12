#pragma once

#include "network/internet/RuntimeInternetServiceProcess.h"

#ifdef __linux__
#include <signal.h>
#endif

namespace runtime_service_console_detail {

// Private synchronous seam for the original console operations. The native
// handler only sets its atomic stop flag; it never borrows the host or config.
class Control {
public:
    virtual ~Control() = default;
    virtual bool install() noexcept = 0;
#ifndef __linux__
    virtual void resetStop() noexcept = 0;
#endif
    virtual bool stopRequested() const noexcept = 0;
    virtual void idleTwoMilliseconds() = 0;
    virtual void remove() noexcept = 0;
};

class SystemControl final : public Control {
public:
#ifdef __linux__
    SystemControl() = default;
    ~SystemControl() override;
    SystemControl(const SystemControl&) = delete;
    SystemControl& operator=(const SystemControl&) = delete;
#endif
    bool install() noexcept override;
#ifndef __linux__
    void resetStop() noexcept override;
#endif
    bool stopRequested() const noexcept override;
    void idleTwoMilliseconds() override;
    void remove() noexcept override;

#ifdef __linux__
private:
    struct sigaction previousInterrupt_{};
    struct sigaction previousTermination_{};
    bool installed_ = false;
#endif
};

// The sole original post-open loop. Native tests either delegate to the same
// SystemControl or inject registration/stop decisions; the host is always real.
int runOpenedHost(
    RuntimeInternetServiceHost& host,
    const RuntimeInternetServiceHostDeploymentConfig& deployment,
    Control& control
);

} // namespace runtime_service_console_detail
