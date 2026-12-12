#pragma once

#include "ui/time/RuntimeUiClock.h"

// A process-lifetime borrow for local presentation. No simulation time is sampled.
const RuntimeUiClock& runtimeLinuxUiClock() noexcept;
