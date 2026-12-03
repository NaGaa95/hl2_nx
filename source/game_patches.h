/* game_patches.h -- compatibility fixes for the original Android modules */

#ifndef __GAME_PATCHES_H__
#define __GAME_PATCHES_H__

void apply_game_patches(void);

// whether the engine shows its menus (IEngineVGui::IsGameUIVisible)
int game_ui_visible(void);

#endif
