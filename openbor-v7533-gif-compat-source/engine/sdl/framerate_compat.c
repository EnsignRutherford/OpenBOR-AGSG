#include "SDL2_framerate.h"

void SDL_initFramerate(FPSmanager *manager)
{
    if(manager)
    {
        manager->frame_ms = 5;
        manager->last_tick = SDL_GetTicks();
    }
}

int SDL_setFramerate(FPSmanager *manager, Uint32 rate)
{
    if(!manager || rate == 0)
    {
        return -1;
    }

    manager->frame_ms = 1000 / rate;
    if(manager->frame_ms == 0)
    {
        manager->frame_ms = 1;
    }
    manager->last_tick = SDL_GetTicks();
    return 0;
}

Uint32 SDL_framerateDelay(FPSmanager *manager)
{
    Uint32 now;
    Uint32 elapsed;
    Uint32 delay;

    if(!manager)
    {
        return 0;
    }

    now = SDL_GetTicks();
    elapsed = now - manager->last_tick;
    delay = elapsed < manager->frame_ms ? manager->frame_ms - elapsed : 0;
    if(delay)
    {
        SDL_Delay(delay);
    }
    manager->last_tick = SDL_GetTicks();
    return delay;
}
