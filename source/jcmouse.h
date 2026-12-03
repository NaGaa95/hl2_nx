/* jcmouse.h -- Switch 2: a Joy-Con sliding on a surface (or a USB mouse) as SDL's mouse
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#ifndef JCMOUSE_H
#define JCMOUSE_H

#include <SDL2/SDL.h>

// sends the pointer's new samples to SDL as mouse events of the window
void jcmouse_pump(SDL_Window *window);
// stick or touch input hides the cursor until the pointer moves again
void jcmouse_track(const SDL_Event *ev);
// draws the cursor over the frame, in the engine's GL context or with an SDL renderer
void jcmouse_draw_gl(SDL_Window *window);
void jcmouse_draw_sdl(SDL_Window *window, SDL_Renderer *ren);

#endif
