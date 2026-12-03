/* nx2_platform.h -- Nintendo Switch 2 (kaiHEN + libounce) platform helpers
 *
 * Compiled only for the Switch 2 build (__SWITCH2__, set by libounce's rules).
 *
 * Link with:
 *   -lkaihen
 *   -Wl,--wrap=hidInitializeKeyboard,--wrap=hidInitializeMouse,--wrap=hidInitializeTouchScreen
 *   -Wl,--wrap=__libnx_exit,--wrap=__nx_exit
 *
 * This software may be modified and distributed under the terms
 * of the MIT license.  See the LICENSE file for details.
 */

#ifndef __NX2_PLATFORM_H__
#define __NX2_PLATFORM_H__

#if defined(__SWITCH2__)

#include <switch.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// the largest render size: the console's 4K output
#define NX2_MAX_WIDTH  3840
#define NX2_MAX_HEIGHT 2160

// the cores this process may use (six on the Switch 2)
u64 nx2CoreMask(void);
int nx2CoreCount(void);
// the n-th core of the mask, wrapping around
int nx2CoreAt(unsigned n);
// the cores after the main thread's (0), in turn: for a thread created on a
// core of its own (threadCreate's cpuid)
int nx2NextWorkerCore(void);

// FastLoad while loading. The boost ends with the Normal profile (or a cancel)
// and is checked against the configuration it started from: CancelCpuBoostMode
// alone leaves FastLoad's minimum GPU clock in place.
void nx2SetCpuBoost(bool on);

bool nx2Docked(void);
// the output size of the current mode: 1920x1080 handheld, the TV's
// resolution docked (at most 3840x2160)
void nx2ModeSize(int *width, int *height);
// whether AM signalled a change of the TV's resolution since the last call
// (on docking it can come after the operation mode change)
bool nx2DisplayChanged(void);

// whether kaiHEN's homebrew loader gave this program its RO session, through
// which code is mapped (svcMapProcessCodeMemory is not allowed in a game)
bool nx2CanMapCode(void);

#ifdef __cplusplus
}
#endif

#endif

#endif
