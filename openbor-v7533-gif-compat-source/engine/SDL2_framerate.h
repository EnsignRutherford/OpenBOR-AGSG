#ifndef OPENBOR_SDL2_FRAMERATE_H
#define OPENBOR_SDL2_FRAMERATE_H

#include <SDL2/SDL.h>

typedef struct FPSmanager
{
    Uint32 frame_ms;
    Uint32 last_tick;
} FPSmanager;

void SDL_initFramerate(FPSmanager *manager);
int SDL_setFramerate(FPSmanager *manager, Uint32 rate);
Uint32 SDL_framerateDelay(FPSmanager *manager);

#endif
