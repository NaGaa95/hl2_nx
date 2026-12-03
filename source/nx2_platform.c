/* nx2_platform.c -- Nintendo Switch 2 (kaiHEN + libounce) platform helpers
 *
 * This software may be modified and distributed under the terms
 * of the MIT license.  See the LICENSE file for details.
 */

#if defined(__SWITCH2__)

#include <switch.h>
#include <kaihen.h>

#include "nx2_platform.h"
#include "so_util.h"

// ---------------------------------------------------------------------------
// HID: libounce ends the program when HID refuses the keyboard or the mouse,
// which depends on the game kaiHEN runs the homebrew in, and the touch screen
// reports in that game's output range unless the Switch's 1280x720 is asked
// for before touch is activated
// ---------------------------------------------------------------------------

static void nx2HidActivate(u32 command) {
  const u64 aruid = appletGetAppletResourceUserId();
  (void)serviceDispatchIn(hidGetServiceSession(), command, aruid, .in_send_pid = true);
}

void __wrap_hidInitializeKeyboard(void) {
  nx2HidActivate(31); // ActivateKeyboard
}

void __wrap_hidInitializeMouse(void) {
  nx2HidActivate(21); // ActivateMouse
}

void __real_hidInitializeTouchScreen(void);

void __wrap_hidInitializeTouchScreen(void) {
  (void)hidSetTouchScreenOutputRanges(1280, 720);
  __real_hidInitializeTouchScreen();
}

// ---------------------------------------------------------------------------
// CPU
// ---------------------------------------------------------------------------

u64 nx2CoreMask(void) {
  static u64 s_mask;
  if (!s_mask) {
    u64 mask = 0;
    svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    s_mask = (mask & 0xFF) ? (mask & 0xFF) : 0x3F;
  }
  return s_mask;
}

int nx2CoreCount(void) {
  return __builtin_popcountll(nx2CoreMask());
}

int nx2CoreAt(unsigned n) {
  u64 rest = nx2CoreMask();
  for (n %= (unsigned)__builtin_popcountll(rest); n; n--)
    rest &= rest - 1;
  return __builtin_ctzll(rest);
}

int nx2NextWorkerCore(void) {
  static unsigned s_next;
  const u64 workers = nx2CoreMask() & ~1ull;
  if (!workers)
    return -2;
  unsigned n = __atomic_fetch_add(&s_next, 1, __ATOMIC_RELAXED) % (unsigned)__builtin_popcountll(workers);
  u64 rest = workers;
  for (; n; n--)
    rest &= rest - 1;
  return __builtin_ctzll(rest);
}

static Mutex s_boostMutex;
static bool s_boostOn, s_boostBroken;
static int s_boostEnd; // the end tried first: 0 SetCpuBoostMode(Normal), 1 CancelCpuBoostMode
static u32 s_boostFrom;
static AppletOperationMode s_boostMode;

static u32 nx2PerformanceConfiguration(void) {
  u32 configuration = 0;
  appletGetCurrentPerformanceConfiguration(&configuration);
  return configuration;
}

// whether the configuration from before the boost is back, waiting up to
// 100 ms for the system to apply it (docking changes it too: the boost is over)
static bool nx2BoostRestored(void) {
  for (int i = 0; i < 20; i++) {
    if (appletGetOperationMode() != s_boostMode || nx2PerformanceConfiguration() == s_boostFrom)
      return true;
    svcSleepThread(5000000);
  }
  return false;
}

void nx2SetCpuBoost(bool on) {
  mutexLock(&s_boostMutex);
  if (on && !s_boostOn && !s_boostBroken) {
    s_boostFrom = nx2PerformanceConfiguration();
    s_boostMode = appletGetOperationMode();
    s_boostOn = R_SUCCEEDED(appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad));
  } else if (!on && s_boostOn) {
    s_boostOn = false;
    bool ended = false;
    for (int k = 0; k < 2 && !ended; k++) {
      const int end = (s_boostEnd + k) % 2;
      (void)(end ? appletCancelCpuBoostMode() : appletSetCpuBoostMode(ApmCpuBoostMode_Normal));
      if (nx2BoostRestored()) {
        s_boostEnd = end;
        ended = true;
      }
    }
    // neither brought the configuration back: no more boosts in this run
    s_boostBroken = !ended;
  }
  mutexUnlock(&s_boostMutex);
}

// ---------------------------------------------------------------------------
// display
// ---------------------------------------------------------------------------

bool nx2Docked(void) {
  return appletGetOperationMode() == AppletOperationMode_Console;
}

void nx2ModeSize(int *width, int *height) {
  s32 w = 1920, h = 1080;
  if (nx2Docked()) {
    // the system's TV output setting (AM's default display resolution)
    w = 3840;
    h = 2160;
    s32 tv_w = 0, tv_h = 0;
    if (R_SUCCEEDED(appletGetDefaultDisplayResolution(&tv_w, &tv_h)) && tv_w > 0 && tv_h > 0) {
      w = tv_w;
      h = tv_h;
    }
    if (h > NX2_MAX_HEIGHT) {
      w = w * NX2_MAX_HEIGHT / h;
      h = NX2_MAX_HEIGHT;
    }
  }
  *width = w;
  *height = h;
}

bool nx2DisplayChanged(void) {
  static Event s_event;
  static bool s_event_open;
  if (!s_event_open)
    s_event_open = R_SUCCEEDED(appletGetDefaultDisplayResolutionChangeEvent(&s_event));
  if (!s_event_open || R_FAILED(eventWait(&s_event, 0)))
    return false;
  eventClear(&s_event);
  return true;
}

// ---------------------------------------------------------------------------
// code mapping
// ---------------------------------------------------------------------------

bool nx2CanMapCode(void) {
  Service ro;
  return R_SUCCEEDED(kaihenGetRoSession(&ro));
}

// ---------------------------------------------------------------------------
// exit: the homebrew loader runs the next program in this same process. It
// parks the threads a program leaves running and releases the code it mapped,
// but libnx's teardown (the GPU, the services) must not race the game's
// threads, and the modules' data mirrors (so_util.c) have to go before the
// loader reuses the heap. So every other thread is paused when the exit
// starts (-Wl,--wrap=__libnx_exit) and, after the teardown
// (-Wl,--wrap=__nx_exit), handed to the loader: resumed on this thread's core
// at the lowest priority, where none can run before the loader parks it (it
// parks only threads that are not paused). A teardown that waits on a paused
// thread ends the process instead, as does an exit from another thread.
// ---------------------------------------------------------------------------

// libnx's ThreadVars, the last 0x20 bytes of every thread's TLS
typedef struct {
  u32 magic;
  Handle handle;
  void *thread;
  void *reent;
  void *tls_tp;
} Nx2ThreadVars;

#define NX2_THREADVARS_MAGIC 0x21545624 // "!TV$"
#define NX2_MAX_PAUSED 256

static Handle s_paused[NX2_MAX_PAUSED];
static int s_num_paused;
static Thread s_watchdog;
static UEvent s_teardown_done;
static bool s_watchdog_on;

// the lowest priority the process may use (kaiHEN's host game refuses 63)
static s32 nx2LowestPriority(void) {
  u64 mask = 0;
  if (R_SUCCEEDED(svcGetInfo(&mask, InfoType_PriorityMask, CUR_PROCESS_HANDLE, 0)) && mask)
    return 63 - __builtin_clzll(mask);
  return 0x3B;
}

static void nx2PauseThreads(void) {
  const u64 own_slot = (u64)(uintptr_t)armGetTls() & ~0x1FFull;
  for (u64 addr = 0;;) {
    MemoryInfo info;
    u32 page_info;
    if (R_FAILED(svcQueryMemory(&info, &page_info, addr)))
      break;
    if (info.type == MemType_ThreadLocal && (info.perm & Perm_R)) {
      for (u64 slot = info.addr; slot + 0x200 <= info.addr + info.size; slot += 0x200) {
        const Nx2ThreadVars *vars = (const Nx2ThreadVars *)(uintptr_t)(slot + 0x200 - sizeof(Nx2ThreadVars));
        Handle handle = vars->handle;
        u64 id;
        s32 index;
        // (a handle that still names a thread that has not ended)
        if (slot == own_slot || vars->magic != NX2_THREADVARS_MAGIC || handle == INVALID_HANDLE ||
            R_FAILED(svcGetThreadId(&id, handle)) || R_SUCCEEDED(svcWaitSynchronization(&index, &handle, 1, 0)))
          continue;
        if (R_SUCCEEDED(svcSetThreadActivity(handle, ThreadActivity_Paused)) && s_num_paused < NX2_MAX_PAUSED)
          s_paused[s_num_paused++] = handle;
      }
    }
    const u64 next = info.addr + info.size;
    if (next <= addr)
      break;
    addr = next;
  }
}

static void nx2Watchdog(void *arg) {
  (void)arg;
  if (R_FAILED(waitSingle(waiterForUEvent(&s_teardown_done), 5000000000ull)))
    svcExitProcess();
}

void NX_NORETURN __real___libnx_exit(int rc);

void NX_NORETURN __wrap___libnx_exit(int rc) {
  if (threadGetCurHandle() != envGetMainThreadHandle())
    svcExitProcess();
  nx2PauseThreads();
  ueventCreate(&s_teardown_done, false);
  if (R_SUCCEEDED(threadCreate(&s_watchdog, nx2Watchdog, NULL, NULL, 0x4000, 0x2C, nx2CoreAt(1))))
    s_watchdog_on = R_SUCCEEDED(threadStart(&s_watchdog));
  __real___libnx_exit(rc);
}

void NX_NORETURN __real___nx_exit(Result rc, LoaderReturnFn retaddr);

void NX_NORETURN __wrap___nx_exit(Result rc, LoaderReturnFn retaddr) {
  if (s_watchdog_on) {
    ueventSignal(&s_teardown_done);
    threadWaitForExit(&s_watchdog);
  }
  so_unmap_mirrors();

  const s32 core = (s32)svcGetCurrentProcessorNumber();
  const s32 priority = nx2LowestPriority();
  svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core);
  for (int i = 0; i < s_num_paused; i++) {
    if (R_SUCCEEDED(svcSetThreadPriority(s_paused[i], priority)) &&
        R_SUCCEEDED(svcSetThreadCoreMask(s_paused[i], core, 1u << core)))
      svcSetThreadActivity(s_paused[i], ThreadActivity_Runnable);
  }
  __real___nx_exit(rc, retaddr);
}

#endif
