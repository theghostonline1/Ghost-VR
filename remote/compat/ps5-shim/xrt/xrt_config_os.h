// SPDX-License-Identifier: BSL-1.0
// PS5 builds only (remote/build_ps5.sh puts this before Monado's include dir):
// Monado's OS detection knows Linux, Android, Windows and macOS. The PS5's libc is
// FreeBSD's; what WiVRn's session pieces use from Monado (os_time.h's
// clock_gettime(CLOCK_MONOTONIC), the math) is plain POSIX, i.e. Monado's Linux path.
#pragma once
#define XRT_OS_LINUX
#define XRT_OS_UNIX
