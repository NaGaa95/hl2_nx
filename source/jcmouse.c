/* jcmouse.c -- Switch 2: a Joy-Con sliding on a surface (or a USB mouse) as SDL's mouse
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#ifdef __SWITCH2__

#include <switch.h>
#include <SDL2/SDL.h>
#include <GLES3/gl3.h>

#include "config.h"
#include "game_patches.h"
#include "jcmouse.h"

// SDL's mouse input entry points (SDL_mouse_c.h, SDL 2.28)
int SDL_SendMouseMotion(SDL_Window *window, Uint32 mouseID, int relative, int x, int y);
int SDL_SendMouseButton(SDL_Window *window, Uint32 mouseID, Uint8 state, Uint8 button);

#define STICK_THRESHOLD 16000
#define MAX_SAMPLES     16

static const struct { u32 bit; Uint8 button; } k_buttons[] = {
  { HidMouseButton_Left,   SDL_BUTTON_LEFT },
  { HidMouseButton_Right,  SDL_BUTTON_RIGHT },
  { HidMouseButton_Middle, SDL_BUTTON_MIDDLE },
};

// '#' outline, '.' fill, the hotspot at the top left
static const char *const k_arrow[] = {
  "#",
  "##",
  "#.#",
  "#..#",
  "#...#",
  "#....#",
  "#.....#",
  "#......#",
  "#.......#",
  "#........#",
  "#.........#",
  "#......####",
  "#...#..#",
  "#..##..#",
  "#.# #..#",
  "##   #..#",
  "     #..#",
  "      ##",
};

static int g_open;            // 1 open, -1 unavailable
static int g_width, g_height; // the pointer area: the window
static int g_seen;
static u64 g_sample;          // the newest sample sent
static int g_active;          // moved since the sticks or the touch screen were last used
static int g_synced;          // SDL has the pointer's absolute position
static int g_x, g_y;
static u32 g_buttons;

static void send_buttons(SDL_Window *window, u32 buttons) {
  for (size_t i = 0; i < sizeof(k_buttons) / sizeof(k_buttons[0]); i++) {
    const u32 bit = k_buttons[i].bit;
    if ((buttons ^ g_buttons) & bit)
      SDL_SendMouseButton(window, 0, (buttons & bit) ? SDL_PRESSED : SDL_RELEASED, k_buttons[i].button);
  }
  g_buttons = buttons;
}

void jcmouse_pump(SDL_Window *window) {
  int w = 0, h = 0;
  if (!config.joycon_mouse) {
    // turned off in the launcher
    g_active = 0;
    if (window && g_buttons)
      send_buttons(window, 0);
    return;
  }
  if (!window || g_open < 0)
    return;
  SDL_GetWindowSize(window, &w, &h);
  if (w <= 0 || h <= 0)
    return;
  if (!g_open) {
    g_open = R_SUCCEEDED(hidInitializeNmouse(NULL, 0, w, h, HidNmousePointerType_Default)) ? 1 : -1;
    if (g_open < 0)
      return;
    hidSetMergedNmouseSourceTypes(HidNmouseType_JoyLeft | HidNmouseType_JoyRight | HidNmouseType_StandardMouse);
    g_width = w;
    g_height = h;
  } else if (w != g_width || h != g_height) {
    hidSetNmousePointerRanges(w, h);
    g_width = w;
    g_height = h;
  }

  HidNmouseHandle handle;
  HidNmouseStateWithDelta s[MAX_SAMPLES];
  size_t n = 0;
  if (R_FAILED(hidGetMergedNmouseHandle(&handle)) ||
      R_FAILED(hidGetNmouseStatesWithDelta(handle, s, MAX_SAMPLES, &n)) || !n)
    return;
  if (!g_seen) {
    g_seen = 1;
    g_sample = s[0].sampling_number;
    g_x = s[0].x;
    g_y = s[0].y;
    return;
  }

  // newest first
  int dx = 0, dy = 0;
  for (size_t i = 0; i < n && s[i].sampling_number > g_sample; i++) {
    dx += s[i].delta_x;
    dy += s[i].delta_y;
  }
  g_sample = s[0].sampling_number;
  if (dx || dy)
    g_active = 1;

  if (g_active) {
    if (SDL_GetRelativeMouseMode()) {
      g_synced = 0;
      if (dx || dy)
        SDL_SendMouseMotion(window, 0, 1, dx, dy);
    } else if (!g_synced || s[0].x != g_x || s[0].y != g_y) {
      g_synced = 1;
      SDL_SendMouseMotion(window, 0, 0, s[0].x, s[0].y);
    }
  }
  g_x = s[0].x;
  g_y = s[0].y;
  send_buttons(window, g_active ? s[0].buttons & (HidMouseButton_Left | HidMouseButton_Right | HidMouseButton_Middle) : 0);
}

void jcmouse_track(const SDL_Event *ev) {
  switch (ev->type) {
  case SDL_CONTROLLERAXISMOTION:
    if (ev->caxis.axis <= SDL_CONTROLLER_AXIS_RIGHTY &&
        (ev->caxis.value > STICK_THRESHOLD || ev->caxis.value < -STICK_THRESHOLD))
      g_active = 0;
    break;
  case SDL_CONTROLLERBUTTONDOWN:
    if (ev->cbutton.button >= SDL_CONTROLLER_BUTTON_DPAD_UP &&
        ev->cbutton.button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
      g_active = 0;
    break;
  case SDL_FINGERDOWN:
    g_active = 0;
    break;
  }
}

// the cursor at SDL's position, where a click lands; in relative mode (mouse
// look) only while the game shows its menus, which follow that position
static int cursor(SDL_Window *window, int out_w, int out_h, int *x, int *y) {
  int ww = 0, wh = 0;
  if (!g_active || !window || (SDL_GetRelativeMouseMode() && !game_ui_visible()))
    return 0;
  SDL_GetWindowSize(window, &ww, &wh);
  if (ww <= 0 || wh <= 0 || out_w <= 0 || out_h <= 0)
    return 0;
  SDL_GetMouseState(x, y);
  *x = *x * out_w / ww;
  *y = *y * out_h / wh;
  return 1;
}

typedef void (*SpanFn)(void *ctx, int x, int y, int w, int h, int white);

static void draw_arrow(int x, int y, int height, SpanFn fn, void *ctx) {
  const int s = height / 450 > 1 ? height / 450 : 1;
  for (size_t r = 0; r < sizeof(k_arrow) / sizeof(k_arrow[0]); r++) {
    const char *row = k_arrow[r];
    for (int c = 0; row[c];) {
      int len = 1;
      while (row[c + len] == row[c])
        len++;
      if (row[c] != ' ')
        fn(ctx, x + c * s, y + (int)r * s, len * s, s, row[c] == '.');
      c += len;
    }
  }
}

static void gl_span(void *ctx, int x, int y, int w, int h, int white) {
  const float v = white ? 1.0f : 0.0f;
  glScissor(x, *(const int *)ctx - y - h, w, h);
  glClearColor(v, v, v, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
}

void jcmouse_draw_gl(SDL_Window *window) {
  int w = 0, h = 0, x, y;
  SDL_GL_GetDrawableSize(window, &w, &h);
  if (!cursor(window, w, h, &x, &y))
    return;

  GLint fbo = 0, box[4];
  GLfloat clear[4];
  GLboolean mask[4];
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
  glGetIntegerv(GL_SCISSOR_BOX, box);
  glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
  glGetBooleanv(GL_COLOR_WRITEMASK, mask);

  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  glEnable(GL_SCISSOR_TEST);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  draw_arrow(x, y, h, gl_span, &h);

  glColorMask(mask[0], mask[1], mask[2], mask[3]);
  glClearColor(clear[0], clear[1], clear[2], clear[3]);
  glScissor(box[0], box[1], box[2], box[3]);
  if (!scissor)
    glDisable(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
}

static void sdl_span(void *ctx, int x, int y, int w, int h, int white) {
  const Uint8 v = white ? 255 : 0;
  const SDL_Rect r = { x, y, w, h };
  SDL_SetRenderDrawColor(ctx, v, v, v, 255);
  SDL_RenderFillRect(ctx, &r);
}

void jcmouse_draw_sdl(SDL_Window *window, SDL_Renderer *ren) {
  int w = 0, h = 0, x, y;
  SDL_GetRendererOutputSize(ren, &w, &h);
  if (cursor(window, w, h, &x, &y))
    draw_arrow(x, y, h, sdl_span, ren);
}

#endif
