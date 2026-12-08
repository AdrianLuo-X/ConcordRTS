// ConcordRTS Win32 compatibility layer entry point (non-Windows platforms only).
// Provides the subset of the Win32 API used by ConcordRTS, implemented on SDL3.
// Note: the source tree may live on a case-insensitive volume; do not add a
// separate "Windows.h" here (it would replace this file).
#pragma once
#ifdef _WIN32
#error "win32compat must not be used on Windows"
#endif
#include "w32compat/types.h"
#include "w32compat/crt.h"
#include "w32compat/kernel.h"
#include "w32compat/user.h"
#include "w32compat/gdi.h"
#include "w32compat/mm.h"
