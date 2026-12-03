/* config.h -- global configuration and config file handling
 *
 * This software may be modified and distributed under the terms
 * of the MIT license.  See the LICENSE file for details.
 */

#ifndef __CONFIG_H__
#define __CONFIG_H__

// memory reserved for loading the Source modules (sum of the LOAD segments of
// the 25 preloaded ARM64 .so files, with headroom for page alignment).
// everything else becomes the newlib heap, which the game allocates from
// since its malloc/free imports resolve to newlib's.
#define SO_MEMORY_MB 96

// where the game data lives on the SD card. must contain hl2/, platform/,
// lib/ (the APK's arm64-v8a libraries) and assets/extras_dir.vpk.
#define DEFAULT_INSTALL_ROOT "/switch/hl2_nx"

#define CONFIG_NAME "config.txt"
#define LOG_NAME "debug.log"

// per-line SD card writes cost boot time; set to 1 when investigating a crash
#define DEBUG_LOG 0

extern int screen_width;
extern int screen_height;

typedef struct {
  int screen_width;
  int screen_height;
  char install_root[256];
  char gamedir[64];
  char args[256];
  char lang[32];
  int gamepad;
  int touch_hud;
  int console;
  int gyro_enabled;
  int gyro_sensitivity_x;
  int gyro_sensitivity_y;
  int gyro_invert_x;
  int gyro_invert_y;
  int gyro_space;     /* 0 local, 1 world, 2 player (see gyro.h) */
  int gyro_tighten;   /* anti-drift taper near zero */
  int gyro_accel;     /* speed-based acceleration multiplier */
  int joycon_mouse;   /* Switch 2: a Joy-Con on a surface or a USB mouse as the mouse */
} Config;

extern Config config;

int read_config(const char *file);
int write_config(const char *file);

#endif
