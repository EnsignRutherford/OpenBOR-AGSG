/*
 * OpenBOR - http://www.chronocrash.com
 * -----------------------------------------------------------------------
 * All rights reserved, see LICENSE in OpenBOR root for details.
 *
 * Copyright (c)  OpenBOR Team
 */

// Generic control stuff (keyboard+joystick)

#include "video.h"
#include "globals.h"
#include "control.h"
#include "stristr.h"
#include "sblaster.h"
#include "joysticks.h"
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include "openbor.h"

#define T_AXIS 7000

#ifdef ANDROID
#include "jniutils.h"
#endif

SDL_Joystick *joystick[JOY_LIST_TOTAL];         // SDL struct for joysticks
SDL_Haptic *joystick_haptic[JOY_LIST_TOTAL];   // SDL haptic for joysticks
static int usejoy;						        // To be or Not to be used?
static int numjoy;						        // Number of Joy(s) found
static int lastkey;						        // Last keyboard key Pressed
static int lastjoy;                             // Last joystick button/axis/hat input
#define GAMESTATION_GO_BUILTIN_PORTS 4
#define GAMESTATION_GAMEPAD_NAME "Gamestation Gamepad"
#define GAMESTATION_GAMEPAD_LITESTAR_NAME "LiteStar PC-GamePad"
#define GAMESTATION_GAMEPAD_LITESTAR_GUID "03000000ff1100000839000001010000"
#define GAMESTATION_GAMEPAD_HOME_BUTTON 28
static unsigned int gamestation_go_ports;
static unsigned int gamestation_external_gamepad_ports;
static u64 gamestation_go_event_buttons[JOY_LIST_TOTAL];
static int gamestation_go_default_port = -1;
static int gamestation_go_home_key_pressed;
#ifdef SDL2
static SDL_GameController *gamestation_gamepad[JOY_LIST_TOTAL];
static u64 gamestation_gamepad_buttons[JOY_LIST_TOTAL];
#define GAMEPAD_VIRTUAL_DPAD_UP    56
#define GAMEPAD_VIRTUAL_DPAD_RIGHT 57
#define GAMEPAD_VIRTUAL_DPAD_DOWN  58
#define GAMEPAD_VIRTUAL_DPAD_LEFT  59
static const int gamestation_gamepad_dpad_keys[SDL_CONTROLLER_BUTTON_MAX] =
{
    [SDL_CONTROLLER_BUTTON_DPAD_UP] = GAMEPAD_VIRTUAL_DPAD_UP,
    [SDL_CONTROLLER_BUTTON_DPAD_RIGHT] = GAMEPAD_VIRTUAL_DPAD_RIGHT,
    [SDL_CONTROLLER_BUTTON_DPAD_DOWN] = GAMEPAD_VIRTUAL_DPAD_DOWN,
    [SDL_CONTROLLER_BUTTON_DPAD_LEFT] = GAMEPAD_VIRTUAL_DPAD_LEFT
};
static u64 gamestation_gamepad_virtual_buttons[JOY_LIST_TOTAL];
#endif

typedef struct
{
    int up;
    int down;
    int left;
    int right;
    int attack;
    int jump;
    int special;
    int attack2;
    int start;
    int exit;
    int port;
} s_gamestation_go_controls;

static s_gamestation_go_controls gamestation_go_controls;

int sdl_game_started  = 0;

extern int default_keys[MAX_BTN_NUM];
extern s_playercontrols default_control;
static void gamestation_input_log(const char *format, ...);

static int gamestation_joystick_port(SDL_JoystickID instance)
{
    int port;

    for(port = 0; port < JOY_LIST_TOTAL; port++)
    {
        if(joystick[port] != NULL && SDL_JoystickInstanceID(joystick[port]) == instance)
        {
            return port;
        }
    }

    return -1;
}

static int gamestation_external_gamepad_matches(int port)
{
    char guid[33] = {""};

    if(port < 0 || port >= JOY_LIST_TOTAL || joystick[port] == NULL)
    {
        return 0;
    }

    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joystick[port]), guid, sizeof(guid));
    return strcmp(joysticks[port].Name, GAMESTATION_GAMEPAD_NAME) == 0 ||
           strcmp(joysticks[port].Name, GAMESTATION_GAMEPAD_LITESTAR_NAME) == 0 ||
           strcmp(guid, GAMESTATION_GAMEPAD_LITESTAR_GUID) == 0;
}

static void gamestation_external_gamepad_track(int port)
{
    if(!gamestation_external_gamepad_matches(port))
    {
        return;
    }

    if(!(gamestation_external_gamepad_ports & (1U << port)))
    {
        gamestation_external_gamepad_ports |= 1U << port;
        gamestation_input_log("Gamestation Gamepad: recognized external port %d name=\"%s\"; raw b%d maps to the default Exit action. External port mask=0x%X.",
                              port, joysticks[port].Name, GAMESTATION_GAMEPAD_HOME_BUTTON,
                              gamestation_external_gamepad_ports);
    }
}

#ifdef SDL2
static void gamestation_gamepad_open(int port, int device_index)
{
    char *mapping;

    if(port < 0 || port >= JOY_LIST_TOTAL || gamestation_gamepad[port] != NULL)
    {
        return;
    }

    if(!gamestation_external_gamepad_matches(port))
    {
        return;
    }

    if(!SDL_IsGameController(device_index))
    {
        gamestation_input_log("Gamestation Gamepad: recognized external port %d is a generic SDL joystick; raw b%d provides default Exit and Controls bindings remain available.",
                              port, GAMESTATION_GAMEPAD_HOME_BUTTON);
        return;
    }

    gamestation_gamepad[port] = SDL_GameControllerOpen(device_index);
    if(gamestation_gamepad[port] == NULL)
    {
        gamestation_input_log("Gamestation Gamepad: unable to open port %d as an SDL controller: %s", port, SDL_GetError());
        return;
    }

    gamestation_input_log("Gamestation Gamepad: SDL controller enabled on port %d (instance %d).",
                          port, SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamestation_gamepad[port])));
    mapping = SDL_GameControllerMapping(gamestation_gamepad[port]);
    if(mapping != NULL)
    {
        gamestation_input_log("Gamestation Gamepad: SDL controller mapping on port %d: %s", port, mapping);
        SDL_free(mapping);
    }
    else
    {
        gamestation_input_log("Gamestation Gamepad: no SDL controller mapping is available on port %d.", port);
    }
}

static void gamestation_gamepad_close(int port)
{
    if(port >= 0 && port < JOY_LIST_TOTAL && gamestation_gamepad[port] != NULL)
    {
        SDL_GameControllerClose(gamestation_gamepad[port]);
        gamestation_gamepad[port] = NULL;
        gamestation_gamepad_buttons[port] = 0;
        gamestation_gamepad_virtual_buttons[port] = 0;
    }
}

static void gamestation_gamepad_set_button(int port, int button, int pressed)
{
    int virtual_key;

    if(port < 0 || port >= JOY_LIST_TOTAL || button < 0 || button >= SDL_CONTROLLER_BUTTON_MAX)
    {
        return;
    }

    if(button < JOY_MAX_INPUTS)
    {
        if(pressed)
        {
            gamestation_gamepad_buttons[port] |= 1ULL << button;
        }
        else
        {
            gamestation_gamepad_buttons[port] &= ~(1ULL << button);
        }
    }

    if(button == SDL_CONTROLLER_BUTTON_GUIDE && pressed)
    {
        gamestation_input_log("Gamestation Gamepad: controller Guide/Home on port %d maps to the default Exit action.", port);
    }

    virtual_key = gamestation_gamepad_dpad_keys[button];
    if(virtual_key > 0)
    {
        if(pressed)
        {
            gamestation_gamepad_virtual_buttons[port] |= 1ULL << virtual_key;
            lastjoy = 1 + port * JOY_MAX_INPUTS + virtual_key;
            gamestation_input_log("Gamestation Gamepad: controller D-pad button=%d maps to virtual key %d on port %d.",
                                  button, virtual_key, port);
        }
        else
        {
            gamestation_gamepad_virtual_buttons[port] &= ~(1ULL << virtual_key);
        }
    }
}
#endif

static void gamestation_input_log(const char *format, ...)
{
    FILE *log_file;
    va_list arguments;

    log_file = fopen("Logs/GameStation-Go-input.log", "a");
    if(log_file == NULL)
    {
        return;
    }

    va_start(arguments, format);
    vfprintf(log_file, format, arguments);
    va_end(arguments);
    fputc('\n', log_file);
    fflush(log_file);
    fclose(log_file);
}

static void gamestation_input_log_reset(void)
{
    FILE *log_file = fopen("Logs/GameStation-Go-input.log", "w");

    if(log_file == NULL)
    {
        return;
    }

    fprintf(log_file, "OpenBOR v7533 GameStation raw SDL input diagnostic\n");
    fflush(log_file);
    fclose(log_file);
}

static void gamestation_go_set_defaults(void)
{
    gamestation_go_controls.up = 29;
    gamestation_go_controls.down = 32;
    gamestation_go_controls.left = 30;
    gamestation_go_controls.right = 31;
    gamestation_go_controls.attack = 1;
    gamestation_go_controls.jump = 3;
    gamestation_go_controls.special = 0;
    gamestation_go_controls.attack2 = 4;
    gamestation_go_controls.start = 7;
    gamestation_go_controls.exit = 28;
    gamestation_go_controls.port = -1;
}

static char *gamestation_go_trim(char *text)
{
    char *end;

    while(isspace((unsigned char)*text)) text++;
    end = text + strlen(text);
    while(end > text && isspace((unsigned char)end[-1])) *--end = '\0';
    return text;
}

static int *gamestation_go_control_value(const char *key)
{
    if(strcmp(key, "up") == 0) return &gamestation_go_controls.up;
    if(strcmp(key, "down") == 0) return &gamestation_go_controls.down;
    if(strcmp(key, "left") == 0) return &gamestation_go_controls.left;
    if(strcmp(key, "right") == 0) return &gamestation_go_controls.right;
    if(strcmp(key, "attack") == 0) return &gamestation_go_controls.attack;
    if(strcmp(key, "jump") == 0) return &gamestation_go_controls.jump;
    if(strcmp(key, "special") == 0) return &gamestation_go_controls.special;
    if(strcmp(key, "attack2") == 0) return &gamestation_go_controls.attack2;
    if(strcmp(key, "start") == 0) return &gamestation_go_controls.start;
    if(strcmp(key, "exit") == 0) return &gamestation_go_controls.exit;
    return NULL;
}

static void gamestation_go_load_controls(void)
{
    FILE *config;
    char line[256];
    int line_number = 0;

    gamestation_go_set_defaults();
    config = fopen("GameStation-Go-controls.cfg", "r");
    if(config == NULL)
    {
        gamestation_input_log("GameStation controls: GameStation-Go-controls.cfg missing; using built-in defaults.");
        return;
    }

    while(fgets(line, sizeof(line), config) != NULL)
    {
        char *key;
        char *value;
        char *equals;
        char *end;
        long parsed;
        int *destination;

        line_number++;
        key = gamestation_go_trim(line);
        if(*key == '\0' || *key == '#' || *key == ';')
        {
            continue;
        }

        equals = strchr(key, '=');
        if(equals == NULL)
        {
            gamestation_input_log("GameStation controls: line %d ignored (missing '=')", line_number);
            continue;
        }
        *equals = '\0';
        key = gamestation_go_trim(key);
        value = gamestation_go_trim(equals + 1);
        if(*key == '\0' || *value == '\0')
        {
            gamestation_input_log("GameStation controls: line %d ignored (empty key or value)", line_number);
            continue;
        }

        if(strcmp(key, "port") == 0 && strcmp(value, "auto") == 0)
        {
            gamestation_go_controls.port = -1;
            gamestation_input_log("GameStation controls: port=auto accepted");
            continue;
        }

        errno = 0;
        parsed = strtol(value, &end, 10);
        end = gamestation_go_trim(end);
        if(errno != 0 || *end != '\0')
        {
            gamestation_input_log("GameStation controls: line %d ignored (invalid value '%s')", line_number, value);
            continue;
        }

        if(strcmp(key, "port") == 0)
        {
            if(parsed < 0 || parsed >= GAMESTATION_GO_BUILTIN_PORTS)
            {
                gamestation_input_log("GameStation controls: line %d ignored (port %ld outside 0-%d)", line_number, parsed, GAMESTATION_GO_BUILTIN_PORTS - 1);
            }
            else
            {
                gamestation_go_controls.port = (int)parsed;
                gamestation_input_log("GameStation controls: port=%ld accepted", parsed);
            }
            continue;
        }

        destination = gamestation_go_control_value(key);
        if(destination == NULL)
        {
            gamestation_input_log("GameStation controls: line %d ignored (unknown key '%s')", line_number, key);
        }
        else if(parsed < 0 || parsed >= JOY_MAX_INPUTS)
        {
            gamestation_input_log("GameStation controls: line %d ignored (%s=%ld outside 0-%d)", line_number, key, parsed, JOY_MAX_INPUTS - 1);
        }
        else
        {
            *destination = (int)parsed;
            gamestation_input_log("GameStation controls: %s=%ld accepted", key, parsed);
        }
    }
    fclose(config);
}

static void gamestation_go_log_resolved_controls(void)
{
    gamestation_input_log("GameStation controls resolved: port=%s, up=%d down=%d left=%d right=%d attack=%d jump=%d special=%d attack2=%d start=%d exit=%d",
                          gamestation_go_controls.port < 0 ? "auto" : "forced",
                          gamestation_go_controls.up, gamestation_go_controls.down,
                          gamestation_go_controls.left, gamestation_go_controls.right,
                          gamestation_go_controls.attack, gamestation_go_controls.jump,
                          gamestation_go_controls.special, gamestation_go_controls.attack2,
                          gamestation_go_controls.start, gamestation_go_controls.exit);
    if(gamestation_go_controls.port >= 0)
    {
        gamestation_input_log("GameStation controls resolved: forced port=%d", gamestation_go_controls.port);
    }
}

#ifdef ANDROID
extern int nativeWidth;
extern int nativeHeight;
static TouchStatus touch_info;
#endif

/*
Here is where we aquiring all joystick events
and map them to BOR's layout.  Currently support
up to 4 controllers.
*/
void getPads(Uint8* keystate, Uint8* keystate_def)
{
	int i, j, x, axis;
	SDL_Event ev;
	while(SDL_PollEvent(&ev))
	{
		switch(ev.type)
		{
			case SDL_KEYUP:
#ifdef SDL2
				if(ev.key.keysym.scancode == SDL_SCANCODE_HOME)
				{
					gamestation_go_home_key_pressed = 0;
				}
#else
				if(ev.key.keysym.sym == SDLK_HOME)
				{
					gamestation_go_home_key_pressed = 0;
				}
#endif
				break;

			case SDL_KEYDOWN:
#ifdef SDL2
				lastkey = ev.key.keysym.scancode;
				gamestation_input_log("SDL_KEYDOWN scancode=%d sym=%d",
				                      ev.key.keysym.scancode, ev.key.keysym.sym);
				if(lastkey == SDL_SCANCODE_HOME)
				{
					gamestation_go_home_key_pressed = 1;
					gamestation_input_log("SDL_KEYDOWN Home maps to the default Exit action.");
				}
				if((keystate[SDL_SCANCODE_LALT] || keystate[SDL_SCANCODE_RALT]) && (lastkey == SDL_SCANCODE_RETURN))
				{
					video_fullscreen_flip();
					keystate[SDL_SCANCODE_RETURN] = 0;
				}
				if(lastkey != SDL_SCANCODE_F10) break;
#else
				lastkey = ev.key.keysym.sym;
				if(lastkey == SDLK_HOME)
				{
					gamestation_go_home_key_pressed = 1;
					gamestation_input_log("SDL_KEYDOWN Home maps to the default Exit action.");
				}
				if((keystate[SDLK_LALT] || keystate[SDLK_RALT]) && (lastkey == SDLK_RETURN))
				{
					video_fullscreen_flip();
					keystate[SDLK_RETURN] = 0;
				}
				if(lastkey != SDLK_F10) break;
#endif
#ifdef ANDROID
			case SDL_FINGERDOWN:
			{
				for(i=0; i<MAX_POINTERS; i++)
				{
					if(touch_info.pstatus[i] == TOUCH_STATUS_UP)
					{
						touch_info.pid[i] = ev.tfinger.fingerId;
						touch_info.px[i] = ev.tfinger.x*nativeWidth;
						touch_info.py[i] = ev.tfinger.y*nativeHeight;
						touch_info.pstatus[i] = TOUCH_STATUS_DOWN;

            // migration for White Dragon's vibration logic from SDLActivity.java
            if (is_touchpad_vibration_enabled() &&
                is_touch_area(touch_info.px[i], touch_info.py[i]))
            {
              jniutils_vibrate_device();
            }

						break;
					}
				}
				control_update_android_touch(&touch_info, MAX_POINTERS, keystate, keystate_def);
			}
				break;
			case SDL_FINGERUP:
			{
				for(i=0; i<MAX_POINTERS; i++)
				{
					if(touch_info.pid[i] == ev.tfinger.fingerId)
					{
						touch_info.pstatus[i] = TOUCH_STATUS_UP;
						break;
					}
				}
				control_update_android_touch(&touch_info, MAX_POINTERS, keystate, keystate_def);
			}
				break;
			case SDL_FINGERMOTION:
			{
				for(i=0; i<MAX_POINTERS; i++)
				{
					if(touch_info.pid[i] == ev.tfinger.fingerId)
					{
						touch_info.px[i] = ev.tfinger.x*nativeWidth;
						touch_info.py[i] = ev.tfinger.y*nativeHeight;
						touch_info.pstatus[i] = TOUCH_STATUS_DOWN;
						break;
					}
				}
				control_update_android_touch(&touch_info, MAX_POINTERS, keystate, keystate_def);
			}
				break;
#endif
#if 0
			// sdl 1.3 pause hack
			// we don't need it in sdl 2.0 in theory
			case SDL_WINDOWEVENT:
				if(ev.window.event==SDL_WINDOWEVENT_MINIMIZED)
				{
					//SDL_PauseAudio(1);
					SDL_PauseAudioDevice(audio_dev, 1);
					while(true)
					{
						if(SDL_PollEvent(&ev))
						{
							if(ev.type==SDL_WINDOWEVENT && ev.window.event==SDL_WINDOWEVENT_RESTORED)
							{
								//SDL_PauseAudio(0);
								SDL_PauseAudioDevice(audio_dev, 0);
								extern s_videomodes videomodes;
								video_set_mode(videomodes);
								//extern SDL_Surface* getSDLScreen();
								//SDL_Surface* s = getSDLScreen();
								//printf("screen %d %d   %d %d\n", s->w, s->h, videomodes.hRes, videomodes.vRes);
								break;
							}
						}
						SDL_Delay(1);
					}
				}
				break;
#endif
			case SDL_QUIT:
				borShutdown(0, DEFAULT_SHUTDOWN_MESSAGE);
				break;

			case SDL_JOYBUTTONUP:
				gamestation_input_log("SDL_JOYBUTTONUP port=%d instance=%d button=b%u state=%u",
				                      gamestation_joystick_port(ev.jbutton.which), ev.jbutton.which, ev.jbutton.button, ev.jbutton.state);
				for(i=0; i<JOY_LIST_TOTAL; i++)
				{
					if(joystick[i] != NULL && SDL_JoystickInstanceID(joystick[i]) == ev.jbutton.which && ev.jbutton.button < JOY_MAX_INPUTS)
					{
						gamestation_go_event_buttons[i] &= ~(1ULL << ev.jbutton.button);
					}
					if(ev.jbutton.which == i)
					{
						if(joysticks[i].Type == JOY_TYPE_GAMEPARK)
						{
							if(ev.jbutton.button == 0 || ev.jbutton.button == 7 || ev.jbutton.button == 1) joysticks[i].Hats &= ~(1ULL << 0);
							if(ev.jbutton.button == 6 || ev.jbutton.button == 5 || ev.jbutton.button == 7) joysticks[i].Hats &= ~(1ULL << 1);
							if(ev.jbutton.button == 4 || ev.jbutton.button == 3 || ev.jbutton.button == 5) joysticks[i].Hats &= ~(1ULL << 2);
							if(ev.jbutton.button == 2 || ev.jbutton.button == 1 || ev.jbutton.button == 3) joysticks[i].Hats &= ~(1ULL << 3);
							if(ev.jbutton.button >= 8 && ev.jbutton.button <= 18) joysticks[i].Buttons &= ~(JoystickBits[ev.jbutton.button - 3]);
						}
						/*else
                        {
                            // add key flag from event
                            #ifdef ANDROID
                            joysticks[i].Buttons &= 0x00 << ev.jbutton.button;
                            #endif
                        }*/
					}
				}
				break;

			case SDL_JOYBUTTONDOWN:
				gamestation_input_log("SDL_JOYBUTTONDOWN port=%d instance=%d button=b%u state=%u",
				                      gamestation_joystick_port(ev.jbutton.which), ev.jbutton.which, ev.jbutton.button, ev.jbutton.state);
				for(i=0; i<JOY_LIST_TOTAL; i++)
				{
					if (SDL_JoystickInstanceID(joystick[i]) == ev.jbutton.which)
					{
						if(ev.jbutton.button < JOY_MAX_INPUTS)
						{
							gamestation_go_event_buttons[i] |= 1ULL << ev.jbutton.button;
						}
						if(gamestation_go_ports & (1U << i))
						{
							printf("GameStation Go input: port %d button b%u (instance %d)\n",
							       i, ev.jbutton.button, ev.jbutton.which);
						}
						lastjoy = 1 + i * JOY_MAX_INPUTS + ev.jbutton.button;

						// add key flag from event
						/*#ifdef ANDROID
						joysticks[i].Buttons |= 0x01 << ev.jbutton.button;
						#endif*/
					}
				}
				break;

			case SDL_JOYHATMOTION:
				gamestation_input_log("SDL_JOYHATMOTION port=%d instance=%d hat=%u value=0x%02X",
				                      gamestation_joystick_port(ev.jhat.which), ev.jhat.which, ev.jhat.hat, ev.jhat.value);
				for(i=0; i<JOY_LIST_TOTAL; i++)
				{
					if (SDL_JoystickInstanceID(joystick[i]) == ev.jhat.which)
					{
						int hatfirst = 1 + i * JOY_MAX_INPUTS + joysticks[i].NumButtons + 2*joysticks[i].NumAxes + 4*ev.jhat.hat;
						x = (joysticks[i].Hats >> (4*ev.jhat.hat)) & 0x0F; // hat's previous state
						if(ev.jhat.value & SDL_HAT_UP       && !(x & SDL_HAT_UP))       lastjoy = hatfirst;
						if(ev.jhat.value & SDL_HAT_RIGHT    && !(x & SDL_HAT_RIGHT))	lastjoy = hatfirst + 1;
						if(ev.jhat.value & SDL_HAT_DOWN     && !(x & SDL_HAT_DOWN))	    lastjoy = hatfirst + 2;
						if(ev.jhat.value & SDL_HAT_LEFT     && !(x & SDL_HAT_LEFT))	    lastjoy = hatfirst + 3;
						//if(lastjoy) fprintf(stderr, "SDL_JOYHATMOTION - Joystick %i Hat %i (Index %i)\n", i, ev.jhat.hat, lastjoy);

						// add key flag from event (0x01 0x02 0x04 0x08)
						#ifdef ANDROID
						if(ev.jhat.value & SDL_HAT_UP)      joysticks[i].Hats |= (u64)SDL_HAT_UP    << (ev.jhat.hat*4);
						if(ev.jhat.value & SDL_HAT_RIGHT)   joysticks[i].Hats |= (u64)SDL_HAT_RIGHT << (ev.jhat.hat*4);
						if(ev.jhat.value & SDL_HAT_DOWN)    joysticks[i].Hats |= (u64)SDL_HAT_DOWN  << (ev.jhat.hat*4);
						if(ev.jhat.value & SDL_HAT_LEFT)    joysticks[i].Hats |= (u64)SDL_HAT_LEFT  << (ev.jhat.hat*4);
						#endif
					}
				}
				break;

			case SDL_JOYAXISMOTION:
				gamestation_input_log("SDL_JOYAXISMOTION port=%d instance=%d axis=%u value=%d",
				                      gamestation_joystick_port(ev.jaxis.which), ev.jaxis.which, ev.jaxis.axis, ev.jaxis.value);
				for(i=0; i<JOY_LIST_TOTAL; i++)
				{
					if (SDL_JoystickInstanceID(joystick[i]) == ev.jaxis.which)
					{
						int axisfirst = 1 + i * JOY_MAX_INPUTS + joysticks[i].NumButtons + 2*ev.jaxis.axis;
						x = (joysticks[i].Axes >> (2*ev.jaxis.axis)) & 0x03; // previous state of axis
						if(ev.jaxis.value <  -1*T_AXIS && !(x & 0x01))		lastjoy = axisfirst;
						if(ev.jaxis.value >     T_AXIS && !(x & 0x02))		lastjoy = axisfirst + 1;
						//if(lastjoy) fprintf(stderr, "SDL_JOYAXISMOTION - Joystick %i Axis %i = Position %i (Index %i)\n", i, ev.jaxis.axis, ev.jaxis.value, lastjoy);

						// add key flag from event
						#ifdef ANDROID
                        if(ev.jaxis.value < -1*T_AXIS)  { joysticks[i].Axes |= 1ULL << (ev.jaxis.axis*2); }
                        if(ev.jaxis.value >    T_AXIS)  { joysticks[i].Axes |= 2ULL << (ev.jaxis.axis*2); }
                        #endif
					}
				}
				break;

#ifdef SDL2
			case SDL_CONTROLLERBUTTONDOWN:
				gamestation_input_log("SDL_CONTROLLERBUTTONDOWN port=%d instance=%d button=%u state=%u",
				                      gamestation_joystick_port(ev.cbutton.which), ev.cbutton.which, ev.cbutton.button, ev.cbutton.state);
				for(i = 0; i < JOY_LIST_TOTAL; i++)
				{
					if(gamestation_gamepad[i] != NULL &&
					   SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamestation_gamepad[i])) == ev.cbutton.which)
					{
						gamestation_gamepad_set_button(i, ev.cbutton.button, 1);
					}
				}
				break;

			case SDL_CONTROLLERBUTTONUP:
				gamestation_input_log("SDL_CONTROLLERBUTTONUP port=%d instance=%d button=%u state=%u",
				                      gamestation_joystick_port(ev.cbutton.which), ev.cbutton.which, ev.cbutton.button, ev.cbutton.state);
				for(i = 0; i < JOY_LIST_TOTAL; i++)
				{
					if(gamestation_gamepad[i] != NULL &&
					   SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamestation_gamepad[i])) == ev.cbutton.which)
					{
						gamestation_gamepad_set_button(i, ev.cbutton.button, 0);
					}
				}
				break;

			case SDL_CONTROLLERAXISMOTION:
				gamestation_input_log("SDL_CONTROLLERAXISMOTION port=%d instance=%d axis=%u value=%d",
				                      gamestation_joystick_port(ev.caxis.which), ev.caxis.which, ev.caxis.axis, ev.caxis.value);
				break;
#endif

            // PLUG AND PLAY
            case SDL_JOYDEVICEADDED:
                if (ev.jdevice.which < JOY_LIST_TOTAL)
                {
                    int i = ev.jdevice.which;
                    char buffer[MAX_BUFFER_LEN];
                    char joy_name[MAX_BUFFER_LEN];
                    open_joystick(i);
                    //get_time_string(buffer, MAX_BUFFER_LEN, (time_t)ev.jdevice.timestamp, TIMESTAMP_PATTERN);
                    get_now_string(buffer, MAX_BUFFER_LEN, TIMESTAMP_PATTERN);
                    numjoy = SDL_NumJoysticks();
                    strcpy(joy_name,get_joystick_name(joysticks[i].Name));
                    printf("Joystick: \"%s\" connected at port: %d at %s\n",joy_name,i,buffer);
                }
                break;

            case SDL_JOYDEVICEREMOVED:
                for(i = 0; i < JOY_LIST_TOTAL; i++)
                {
                    if(joystick[i] != NULL && SDL_JoystickInstanceID(joystick[i]) == ev.jdevice.which)
                    {
                        char buffer[MAX_BUFFER_LEN];
                        char joy_name[MAX_BUFFER_LEN];
                        get_now_string(buffer, MAX_BUFFER_LEN, TIMESTAMP_PATTERN);
                        gamestation_gamepad_close(i);
                        close_joystick(i);
                        numjoy = SDL_NumJoysticks();
                        strcpy(joy_name,get_joystick_name(joysticks[i].Name));
                        printf("Joystick: \"%s\" disconnected from port: %d at %s\n",joy_name,i,buffer);
                        gamestation_input_log("SDL_JOYDEVICEREMOVED instance=%d closed port=%d", ev.jdevice.which, i);
                        break;
                    }
                }
                break;

            default:
                break;
		}

	}

	// Poll each non-GamePark device independently. The GameStation's built-in
	// port 0 is GamePark, but an attached controller still needs generic
	// hat/axis state composed for configured runtime bindings.
	SDL_JoystickUpdate();
	for(i = 0; i < JOY_LIST_TOTAL; i++)
	{
		// reset state
		joysticks[i].Axes = joysticks[i].Hats = joysticks[i].Buttons = 0;
		if (joystick[i] == NULL || joysticks[i].Type == JOY_TYPE_GAMEPARK) continue;

		// check buttons
		for(j = 0; j < joysticks[i].NumButtons; j++)
		{
			if(j < JOY_MAX_INPUTS)
			{
				joysticks[i].Buttons |= (u64)SDL_JoystickGetButton(joystick[i], j) << j;
			}
		}

		// check axes
		for(j = 0; j < joysticks[i].NumAxes; j++)
		{
			axis = SDL_JoystickGetAxis(joystick[i], j);
			if(j * 2 + 1 < JOY_MAX_INPUTS)
			{
				if(axis < -1*T_AXIS)  { joysticks[i].Axes |= 1ULL << (j*2); }
				if(axis >    T_AXIS)  { joysticks[i].Axes |= 2ULL << (j*2); }
			}
		}

		// check hats
		for(j = 0; j < joysticks[i].NumHats; j++)
		{
			//joysticks[i].Hats |= SDL_JoystickGetHat(joystick[i], j) << (j*4);

			Uint8 hat_value = SDL_JoystickGetHat(joystick[i], j);
			if(j * 4 + 3 < JOY_MAX_INPUTS)
			{
				if(hat_value & SDL_HAT_UP)      joysticks[i].Hats |= (u64)SDL_HAT_UP    << (j*4);
				if(hat_value & SDL_HAT_RIGHT)   joysticks[i].Hats |= (u64)SDL_HAT_RIGHT << (j*4);
				if(hat_value & SDL_HAT_DOWN)    joysticks[i].Hats |= (u64)SDL_HAT_DOWN  << (j*4);
				if(hat_value & SDL_HAT_LEFT)    joysticks[i].Hats |= (u64)SDL_HAT_LEFT  << (j*4);
			}
		}

		// combine axis, hat, and button state into a single value
		joysticks[i].Data = joysticks[i].Buttons;
		if(joysticks[i].NumButtons < JOY_MAX_INPUTS)
		{
			joysticks[i].Data |= joysticks[i].Axes << joysticks[i].NumButtons;
		}
		if(joysticks[i].NumButtons + 2 * joysticks[i].NumAxes < JOY_MAX_INPUTS)
		{
			joysticks[i].Data |= joysticks[i].Hats << (joysticks[i].NumButtons + 2 * joysticks[i].NumAxes);
		}
	}

}

/*
Convert binary masked data to indexes
*/
static int flag_to_index(u64 flag)
{
	int index = 0;
	u64 bit = 1;
	while(!((bit<<index)&flag) && index<JOY_MAX_INPUTS-1) ++index;
	return index;
}

char* get_joystick_name(const char* name)
{
    char lname[strlen(name) + 1];

    if (strlen(name) <= 0) return JOY_UNKNOWN_NAME;
    strcpy(lname,name);
    for(int i = 0; lname[i]; i++)
    {
        lname[i] = tolower(lname[i]);
    }
    if ( strstr(lname, "null") == NULL ) return JOY_UNKNOWN_NAME;
    return ( (char*)name );
}

/*
Search for usb joysticks. Set
types, defaults and keynames.
*/
void joystick_scan(int scan)
{
	//Kratus (20-04-21) new joystick scan, avoid accelerometer detection as buttons in Android
	int i;
	int numjoyNoAcc = 0;

	if(!scan) return;

	numjoy = SDL_NumJoysticks();
	numjoyNoAcc = numjoy;

	if (scan != 2)
    {
        for(i = 0; i < numjoy; i++)
        {
            char real_joy_name[MAX_BUFFER_LEN];

            strcpy(real_joy_name,SDL_JoystickNameForIndex(i));
            if (strcmp(real_joy_name, "Android Accelerometer") == 0)
            {
                --numjoyNoAcc;
            }
        }
        if(numjoyNoAcc <= 0)
        {
            printf("No Joystick(s) Found!\n");
            return;
        }
        else
        {
            printf("\n%d joystick(s) found!\n", numjoyNoAcc);
        }
    }

	if (numjoyNoAcc > JOY_LIST_TOTAL) numjoy = JOY_LIST_TOTAL; // avoid overflow bug

	for(i = 0; i < numjoy; i++)
	{
	    int joy_idx = i;
        char real_joy_name[MAX_BUFFER_LEN];

        strcpy(real_joy_name,SDL_JoystickNameForIndex(i));

        if (strcmp(real_joy_name, "Android Accelerometer") == 0)
        {
            continue;
        }

        open_joystick(joy_idx);

        if(scan != 2)
        {
            int is_rumble_support = (joystick_haptic[i] != NULL && SDL_HapticRumbleSupported(joystick_haptic[i])) ? 1 : 0;
            char* rumble_support = (is_rumble_support) ? "yes" : "no";

            // print JOY_MAX_INPUTS (64) spaces for alignment
            if(numjoy == 1)
            {
                printf("%s (%s) - %d axes, %d buttons, %d hat(s), rumble support: %s\n",
                        get_joystick_name(joysticks[joy_idx].Name), SDL_JoystickName(i), joysticks[joy_idx].NumAxes, joysticks[joy_idx].NumButtons, joysticks[joy_idx].NumHats, rumble_support);
            }
            else if(numjoy > 1)
            {
                if(joy_idx) printf("\n");
                printf("%d. %s (%s) - %d axes, %d buttons, %d hat(s), rumble support: %s\n", i + 1,
                        get_joystick_name(joysticks[joy_idx].Name), SDL_JoystickName(i), joysticks[joy_idx].NumAxes, joysticks[joy_idx].NumButtons, joysticks[joy_idx].NumHats, rumble_support);
            }
        }
	}
}

/*
Open a single joystick
*/
void open_joystick(int i)
{
    int j;

    if ( ( joystick[i] = SDL_JoystickOpen(i) ) == NULL )
    {
       printf("\nWarning: Unable to initialize joystick in port: %d! SDL Error: %s\n", i, SDL_GetError());
       return;
    }
    joysticks[i].NumHats = SDL_JoystickNumHats(joystick[i]);
    joysticks[i].NumAxes = SDL_JoystickNumAxes(joystick[i]);
    joysticks[i].NumButtons = SDL_JoystickNumButtons(joystick[i]);

    strcpy(joysticks[i].Name, SDL_JoystickName(i));
    gamestation_external_gamepad_track(i);
    gamestation_gamepad_open(i, i);

    joystick_haptic[i] = SDL_HapticOpenFromJoystick(joystick[i]);
    if (joystick_haptic[i] != NULL)
    {
        //Get initialize rumble
        if( SDL_HapticRumbleInit( joystick_haptic[i] ) < 0 )
        {
            printf("\nWarning: Unable to initialize rumble for joystick: %s in port: %d! SDL Error: %s\n", joysticks[i].Name, i, SDL_GetError());
        }
    }

    #if GP2X
    joysticks[i].Type = JOY_TYPE_GAMEPARK;
    for(j = 0; j < JOY_MAX_INPUTS + 1; j++)
    {
        if(j) joysticks[i].KeyName[j] = GameparkKeyName[j + i * JOY_MAX_INPUTS];
        else joysticks[i].KeyName[j] = GameparkKeyName[j];
    }
    #else
    //SDL_JoystickEventState(SDL_IGNORE); // disable joystick events
    for(j = 1; j < JOY_MAX_INPUTS + 1; j++)
    {
        strcpy(joysticks[i].KeyName[j], PC_GetJoystickKeyName(i, j));
    }
    #endif

    return;
}

void reset_joystick_map(int i)
{
	memset(joysticks[i].Name,0,sizeof(joysticks[i].Name));
	memset(joysticks[i].KeyName,0,sizeof(joysticks[i].KeyName));
	joysticks[i].Type = 0;
	joysticks[i].NumHats = 0;
	joysticks[i].NumAxes = 0;
	joysticks[i].NumButtons = 0;
	joysticks[i].Hats = 0;
	joysticks[i].Axes = 0;
	joysticks[i].Buttons = 0;
	joysticks[i].Data = 0;
    set_default_joystick_keynames(i);
}

/*
Reset All data back to Zero and
destroy all SDL Joystick data.
*/
void control_exit()
{
	int i;
	for(i = 0; i < numjoy; i++)
    {
		close_joystick(i);
	}
	usejoy = 0;
}

/*
Reset single joystick
*/
void close_joystick(int i)
{
	if(joystick[i] != NULL) SDL_JoystickClose(joystick[i]);
	if(joystick_haptic[i] != NULL) SDL_HapticClose(joystick_haptic[i]);
	joystick[i] = NULL;
	joystick_haptic[i] = NULL;
	gamestation_external_gamepad_ports &= ~(1U << i);
	reset_joystick_map(i);
}

/*
Create default values for joysticks if enabled.
Then scan for joysticks and update their data.
*/
void control_init(int joy_enable)
{
	int i;

#ifdef GP2X
	usejoy = joy_enable ? joy_enable : 1;
#else
	usejoy = joy_enable;
#endif

	//memset(joysticks, 0, sizeof(s_joysticks) * JOY_LIST_TOTAL);
	for(i = 0; i < JOY_LIST_TOTAL; i++)
	{
        joystick[i] = NULL;
        joystick_haptic[i] = NULL;
        gamestation_go_event_buttons[i] = 0;
        gamestation_external_gamepad_ports = 0;
#ifdef SDL2
        gamestation_gamepad[i] = NULL;
        gamestation_gamepad_buttons[i] = 0;
        gamestation_gamepad_virtual_buttons[i] = 0;
#endif
		reset_joystick_map(i);
	}
	gamestation_input_log_reset();
	gamestation_go_load_controls();
	gamestation_go_log_resolved_controls();
	joystick_scan(usejoy);
	gamestation_input_log("SDL_NumJoysticks=%d, usejoy=%d", SDL_NumJoysticks(), usejoy);
	for(i = 0; i < JOY_LIST_TOTAL; i++)
	{
		char guid[33] = {""};
		if(joystick[i] == NULL)
		{
			continue;
		}
		SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joystick[i]), guid, sizeof(guid));
		gamestation_input_log("SDL_JOYSTICK port=%d instance=%d name=\"%s\" guid=%s buttons=%d axes=%d hats=%d",
		                      i, SDL_JoystickInstanceID(joystick[i]), joysticks[i].Name, guid,
		                      joysticks[i].NumButtons, joysticks[i].NumAxes, joysticks[i].NumHats);
	}

#ifdef ANDROID
	for(i = 0; i < MAX_POINTERS; i++)
    {
        touch_info.pstatus[i] = TOUCH_STATUS_UP;
    }
#endif
}

void set_default_joystick_keynames(int i)
{
	int j;
	for(j = 0; j < JOY_MAX_INPUTS + 1; j++)
	{
		// Kratus (20-04-21) rename all keys when disconnected
		// Kratus (10-2021) Added constants and automatic translation for some Joystick status
		if(j) strcpy(joysticks[i].KeyName[j], JOY_DISCONNECTED_NAME);
	}
}

char *control_getkeyname(unsigned int keycode)
{
	int i;
	for(i = 0; i < JOY_LIST_TOTAL; i++)
	{
		if((keycode >= (JOY_LIST_FIRST + 1 + (i * JOY_MAX_INPUTS))) && (keycode <= JOY_LIST_FIRST + JOY_MAX_INPUTS + (i * JOY_MAX_INPUTS)))
			return (char*)joysticks[i].KeyName[keycode - (JOY_LIST_FIRST + (i * JOY_MAX_INPUTS))];
	}

	if(keycode > SDLK_FIRST && keycode < SDLK_LAST)
		return JOY_GetKeyName(keycode);
	else
	if(keycode == CONTROL_NONE) // Kratus (20-04-21) value used to clear all keys
		return JOY_NONE_NAME; // Kratus (10-2021) Added constants and automatic translation for some Joystick status
	else
		return "...";
}

/*
Set global variable, which is used for
enabling and disabling all joysticks.
*/
int control_usejoy(int enable)
{
	usejoy = enable;
	return 0;
}

#if ANDROID
/*
Get if touchscreen vibration is active
*/
int is_touchpad_vibration_enabled()
{
	return savedata.is_touchpad_vibration_enabled;
}
#endif

/*
Only used in openbor.c to get current status
of joystick usage.
*/
int control_getjoyenabled()
{
	return usejoy;
}


void control_setkey(s_playercontrols * pcontrols, unsigned int flag, int key)
{
	if(!pcontrols) return;
	pcontrols->settings[flag_to_index(flag)] = key;
	pcontrols->keyflags = pcontrols->newkeyflags = 0;
}

static void gamestation_go_apply_default_mapping(s_playercontrols *pcontrols, unsigned int flag, int button, const char *action)
{
    int setting_index = flag_to_index(flag);
    int key = JOY_LIST_FIRST + button + 1;

    if(pcontrols->settings[setting_index] == default_control.settings[setting_index])
    {
        control_setkey(pcontrols, flag, key);
        savedata.keys[0][setting_index] = key;
        gamestation_input_log("GameStation controls: default %s mapped and saved as raw button b%d.", action, button);
    }
    else
    {
        gamestation_input_log("GameStation controls: preserving user %s binding (%d); raw button b%d does not bypass it.",
                              action, pcontrols->settings[setting_index], button);
    }
}

#ifdef SDL2
static int gamestation_go_uses_default_binding(s_playercontrols *pcontrols, unsigned int flag, int button)
{
    return gamestation_go_default_port >= 0 &&
           pcontrols->settings[flag_to_index(flag)] ==
           JOY_LIST_FIRST + gamestation_go_default_port * JOY_MAX_INPUTS + button + 1;
}

static u64 gamestation_gamepad_default_flags(s_playercontrols *pcontrols)
{
    int port;
    u64 flags = 0;

    /*
     * A named external controller can share the GameStation defaults. This is
     * deliberately conditional: once a user changes an action in Options >
     * Controls, only that saved binding can generate the action.
     */
    for(port = 0; port < JOY_LIST_TOTAL; port++)
    {
        u64 buttons;

        if((gamestation_external_gamepad_ports & (1U << port)) &&
           (gamestation_go_event_buttons[port] & (1ULL << GAMESTATION_GAMEPAD_HOME_BUTTON)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_ESC, gamestation_go_controls.exit)) flags |= FLAG_ESC;

        if(gamestation_gamepad[port] == NULL)
        {
            continue;
        }

        buttons = gamestation_gamepad_buttons[port];
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_DPAD_UP)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_MOVEUP, gamestation_go_controls.up)) flags |= FLAG_MOVEUP;
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_MOVERIGHT, gamestation_go_controls.right)) flags |= FLAG_MOVERIGHT;
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_DPAD_DOWN)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_MOVEDOWN, gamestation_go_controls.down)) flags |= FLAG_MOVEDOWN;
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_DPAD_LEFT)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_MOVELEFT, gamestation_go_controls.left)) flags |= FLAG_MOVELEFT;
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_A)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_ATTACK, gamestation_go_controls.attack)) flags |= FLAG_ATTACK;
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_B)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_JUMP, gamestation_go_controls.jump)) flags |= FLAG_JUMP;
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_X)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_SPECIAL, gamestation_go_controls.special)) flags |= FLAG_SPECIAL;
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_Y)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_ATTACK2, gamestation_go_controls.attack2)) flags |= FLAG_ATTACK2;
        if((buttons & (1ULL << SDL_CONTROLLER_BUTTON_START)) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_START, gamestation_go_controls.start)) flags |= FLAG_START;
        if((buttons & ((1ULL << SDL_CONTROLLER_BUTTON_BACK) | (1ULL << SDL_CONTROLLER_BUTTON_GUIDE))) &&
           gamestation_go_uses_default_binding(pcontrols, FLAG_ESC, gamestation_go_controls.exit)) flags |= FLAG_ESC;

    }

    if(gamestation_go_home_key_pressed &&
       gamestation_go_uses_default_binding(pcontrols, FLAG_ESC, gamestation_go_controls.exit)) flags |= FLAG_ESC;

    return flags;
}
#endif

void control_apply_gamestation_go_mapping(s_playercontrols *pcontrols)
{
    char guid[33];
    int port;
    int first_port = -1;

    if(!pcontrols)
    {
        return;
    }

    gamestation_go_ports = 0;
    gamestation_go_default_port = -1;
    if(gamestation_go_controls.port >= 0)
    {
        if(joystick[gamestation_go_controls.port] == NULL)
        {
            gamestation_input_log("GameStation controls: forced port %d is unavailable; profile disabled.",
                                  gamestation_go_controls.port);
            return;
        }
        gamestation_go_ports = 1U << gamestation_go_controls.port;
        gamestation_input_log("GameStation controls: using forced port %d.", gamestation_go_controls.port);
    }
    else
    {
        for(port = 0; port < JOY_LIST_TOTAL; port++)
        {
            if(joystick[port] == NULL)
            {
                continue;
            }

            memset(guid, 0, sizeof(guid));
            SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joystick[port]), guid, sizeof(guid));
            printf("GameStation Go probe: port %d instance %d name \"%s\" GUID %s, %d buttons, %d axes, %d hats\n",
                   port, SDL_JoystickInstanceID(joystick[port]), joysticks[port].Name, guid,
                   joysticks[port].NumButtons, joysticks[port].NumAxes, joysticks[port].NumHats);
            if(strcmp(guid, "1900e97c010000000100000000010000") == 0)
            {
                gamestation_go_ports = 1U << port;
                break;
            }
        }
    }

    /*
     * The GameStation reports four virtual SDL joystick ports on its stock
     * firmware. Its older SDL stack can omit the stable GUID, so this
     * dedicated device build uses only port 0 for that fallback. The raw IDs
     * are loaded from the bundle's validated configuration file.
     */
    if(gamestation_go_ports == 0 && SDL_NumJoysticks() >= GAMESTATION_GO_BUILTIN_PORTS && joystick[0] != NULL)
    {
        gamestation_go_ports = 1U;
        printf("GameStation Go profile: enabling port-0 fallback for legacy SDL GUID reporting.\n");
    }

    if(gamestation_go_ports == 0)
    {
        printf("GameStation Go profile: not enabled; no matching controller topology.\n");
        return;
    }

    for(port = 0; port < JOY_LIST_TOTAL; port++)
    {
        if(gamestation_go_ports & (1U << port))
        {
            first_port = port;
            break;
        }
    }
    gamestation_go_default_port = first_port;

    /*
     * Preserve an in-engine rebinding. The raw GameStation buttons are
     * normal OpenBOR joystick keys, not an additional action source.
     */
    gamestation_go_apply_default_mapping(pcontrols, FLAG_MOVEUP,    first_port * JOY_MAX_INPUTS + gamestation_go_controls.up, "Move Up");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_MOVERIGHT, first_port * JOY_MAX_INPUTS + gamestation_go_controls.right, "Move Right");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_MOVEDOWN,  first_port * JOY_MAX_INPUTS + gamestation_go_controls.down, "Move Down");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_MOVELEFT,  first_port * JOY_MAX_INPUTS + gamestation_go_controls.left, "Move Left");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_ATTACK,    first_port * JOY_MAX_INPUTS + gamestation_go_controls.attack, "Attack");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_JUMP,      first_port * JOY_MAX_INPUTS + gamestation_go_controls.jump, "Jump");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_SPECIAL,   first_port * JOY_MAX_INPUTS + gamestation_go_controls.special, "Special");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_ATTACK2,   first_port * JOY_MAX_INPUTS + gamestation_go_controls.attack2, "Attack 2");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_START,     first_port * JOY_MAX_INPUTS + gamestation_go_controls.start, "Start");
    gamestation_go_apply_default_mapping(pcontrols, FLAG_ESC,       first_port * JOY_MAX_INPUTS + gamestation_go_controls.exit, "Exit");
    printf("GameStation Go profile: enabled on port mask 0x%X; Start=b%d, Home=b%d.\n",
           gamestation_go_ports, gamestation_go_controls.start, gamestation_go_controls.exit);
}

#if ANDROID
/*
Android touch logic, the rest of the code is in android/jni/video.c,
maybe they'll be merged someday.
*/
extern float bx[MAXTOUCHB];
extern float by[MAXTOUCHB];
extern float br[MAXTOUCHB];
extern unsigned touchstates[MAXTOUCHB];
int hide_t = 5000;
void control_update_android_touch(TouchStatus *touch_info, int maxp, Uint8* keystate, Uint8* keystate_def)
{
	int i, j;
	float tx, ty, tr;
	float r[MAXTOUCHB];
	float dirx, diry, circlea, circleb, tan;

	memset(touchstates, 0, sizeof(touchstates));

	for(j=0; j<MAXTOUCHB; j++)
	{
		r[j] = br[j]*br[j]*(1.5*1.5);
	}
	dirx = (bx[SDID_MOVERIGHT]+bx[SDID_MOVELEFT])/2.0;
	diry = (by[SDID_MOVEUP]+by[SDID_MOVEDOWN])/2.0;
	circlea = bx[SDID_MOVERIGHT]-dirx-br[SDID_MOVEUP];
	circleb = bx[SDID_MOVERIGHT]-dirx+br[SDID_MOVEUP]*1.5;
	circlea *= circlea;
	circleb *= circleb;
	#define tana 0.577350f
	#define tanb 1.732051f
	for (i=0; i<maxp; i++)
	{
		if(touch_info->pstatus[i] == TOUCH_STATUS_UP) continue;
		tx = touch_info->px[i]-dirx;
		ty = touch_info->py[i]-diry;
		tr = tx*tx + ty*ty;
		//direction button logic is different, check a ring instead of individual buttons
		if(tr>circlea && tr<=circleb)
		{
			if(tx<0)
			{
				tan = ty/tx;
				if(tan>=-tana && tan<=tana)
                {
					touchstates[SDID_MOVELEFT] = 1;
				}
				else if(tan<-tanb)
                {
					touchstates[SDID_MOVEDOWN] = 1;
				}
				else if(tan>tanb)
				{
					touchstates[SDID_MOVEUP] = 1;
				}
				else if(ty<0)
				{
					touchstates[SDID_MOVEUP] = touchstates[SDID_MOVELEFT] = 1;
				}
				else
				{
					touchstates[SDID_MOVELEFT] = touchstates[SDID_MOVEDOWN] = 1;
                }
			}
			else if(tx>0)
			{
				tan = ty/tx;
				if(tan>=-tana && tan<=tana)
                {
					touchstates[SDID_MOVERIGHT] = 1;
				}
				else if(tan<-tanb)
				{
					touchstates[SDID_MOVEUP] = 1;
				}
				else if(tan>tanb)
                {
					touchstates[SDID_MOVEDOWN] = 1;
				}
				else if(ty<0)
                {
					touchstates[SDID_MOVEUP] = touchstates[SDID_MOVERIGHT] = 1;
				}
				else
                {
					touchstates[SDID_MOVERIGHT] = touchstates[SDID_MOVEDOWN] = 1;
                }
			}
			else
			{
				if(ty>0)
				{
                    touchstates[SDID_MOVEDOWN] = 1;
				}
				else
				{
				    touchstates[SDID_MOVEUP] = 1;
                }
			}
		}
		//rest buttons
		for(j=0; j<MAXTOUCHB; j++)
		{
			if(j==SDID_MOVERIGHT || j==SDID_MOVEUP ||
				j==SDID_MOVELEFT || j==SDID_MOVEDOWN)
				continue;
			tx = touch_info->px[i]-bx[j];
			ty = touch_info->py[i]-by[j];
			tr = tx*tx + ty*ty;
			if(tr<=r[j])
            {
                touchstates[j] = 1;
            }
		}
	}
	#undef tana
	#undef tanb

	hide_t = timer_gettick() + 5000;

	//map to current user settings
	extern s_savedata savedata;
	#define pc(x) savedata.keys[0][x]
	keystate[pc(SDID_MOVEUP)] = touchstates[SDID_MOVEUP];
	keystate[pc(SDID_MOVEDOWN)] = touchstates[SDID_MOVEDOWN];
	keystate[pc(SDID_MOVELEFT)] = touchstates[SDID_MOVELEFT];
	keystate[pc(SDID_MOVERIGHT)] = touchstates[SDID_MOVERIGHT];
	keystate[pc(SDID_ATTACK)] = touchstates[SDID_ATTACK];
	keystate[pc(SDID_ATTACK2)] = touchstates[SDID_ATTACK2];
	keystate[pc(SDID_ATTACK3)] = touchstates[SDID_ATTACK3];
	keystate[pc(SDID_ATTACK4)] = touchstates[SDID_ATTACK4];
	keystate[pc(SDID_JUMP)] = touchstates[SDID_JUMP];
	keystate[pc(SDID_SPECIAL)] = touchstates[SDID_SPECIAL];
	keystate[pc(SDID_START)] = touchstates[SDID_START];
	keystate[pc(SDID_SCREENSHOT)] = touchstates[SDID_SCREENSHOT];
	#undef pc

	//use default value for touch key mapping
    keystate_def[default_keys[SDID_MOVEUP]]    = touchstates[SDID_MOVEUP];
    keystate_def[default_keys[SDID_MOVEDOWN]]  = touchstates[SDID_MOVEDOWN];
    keystate_def[default_keys[SDID_MOVELEFT]]  = touchstates[SDID_MOVELEFT];
    keystate_def[default_keys[SDID_MOVERIGHT]] = touchstates[SDID_MOVERIGHT];
    keystate_def[default_keys[SDID_ATTACK]]    = touchstates[SDID_ATTACK];
    keystate_def[default_keys[SDID_ATTACK2]]   = touchstates[SDID_ATTACK2];
    keystate_def[default_keys[SDID_ATTACK3]]   = touchstates[SDID_ATTACK3];
    keystate_def[default_keys[SDID_ATTACK4]]   = touchstates[SDID_ATTACK4];
    keystate_def[default_keys[SDID_JUMP]]      = touchstates[SDID_JUMP];
    keystate_def[default_keys[SDID_SPECIAL]]   = touchstates[SDID_SPECIAL];
    keystate_def[default_keys[SDID_START]]     = touchstates[SDID_START];
    keystate_def[default_keys[SDID_SCREENSHOT]] = touchstates[SDID_SCREENSHOT];

    keystate[CONTROL_ESC] = keystate_def[CONTROL_ESC] = touchstates[SDID_ESC];

    return;
}

int is_touch_area(float x, float y)
{
	int j;
	float tx, ty, tr;
	float r[MAXTOUCHB];
	float dirx, diry, circlea, circleb, tan;

	for(j=0; j<MAXTOUCHB; j++)
	{
		r[j] = br[j]*br[j]*(1.5*1.5);
	}
	dirx = (bx[SDID_MOVERIGHT]+bx[SDID_MOVELEFT])/2.0;
	diry = (by[SDID_MOVEUP]+by[SDID_MOVEDOWN])/2.0;
	circlea = bx[SDID_MOVERIGHT]-dirx-br[SDID_MOVEUP];
	circleb = bx[SDID_MOVERIGHT]-dirx+br[SDID_MOVEUP]*1.5;
	circlea *= circlea;
	circleb *= circleb;
	#define tana 0.577350f
	#define tanb 1.732051f
    tx = x-dirx;
    ty = y-diry;
    tr = tx*tx + ty*ty;
    //direction button logic is different, check a ring instead of individual buttons
    if(tr>circlea && tr<=circleb)
    {
        if(tx<0)
        {
            tan = ty/tx;
            if(tan>=-tana && tan<=tana)
            {
                return 1;
            }
            else if(tan<-tanb)
            {
                return 1;
            }
            else if(tan>tanb)
            {
                return 1;
            }
            else if(ty<0)
            {
                return 1;
            }
            else
            {
                return 1;
            }
        }
        else if(tx>0)
        {
            tan = ty/tx;
            if(tan>=-tana && tan<=tana)
            {
                return 1;
            }
            else if(tan<-tanb)
            {
                return 1;
            }
            else if(tan>tanb)
            {
                return 1;
            }
            else if(ty<0)
            {
                return 1;
            }
            else
            {
                return 1;
            }
        }
        else
        {
            if(ty>0)
            {
                return 1;
            }
            else
            {
                return 1;
            }
        }
    }
    //rest buttons
    for(j=0; j<MAXTOUCHB; j++)
    {
        if(j==SDID_MOVERIGHT || j==SDID_MOVEUP ||
            j==SDID_MOVELEFT || j==SDID_MOVEDOWN)
            continue;
        tx = x-bx[j];
        ty = y-by[j];
        tr = tx*tx + ty*ty;
        if(tr<=r[j])
        {
            return 1;
        }
    }
	#undef tana
	#undef tanb

	return 0;
}
#endif

int keyboard_getlastkey()
{
		int i, ret = lastkey;
		lastkey = 0;
		for(i = 0; i < JOY_LIST_TOTAL; i++) joysticks[i].Buttons = 0;
		return ret;
}


// Scan input for newly-pressed keys.
// Return value:
// 0  = no key was pressed
// >0 = key code for pressed key
// <0 = error
int control_scankey()
{
	static unsigned ready = 0;
	unsigned k = 0, j = 0;

	k = keyboard_getlastkey();
	j = lastjoy;
	lastjoy = 0;

#if 0
		 if(joysticks[0].Data) j = 1 + 0 * JOY_MAX_INPUTS + flag_to_index(joysticks[0].Data);
	else if(joysticks[1].Data) j = 1 + 1 * JOY_MAX_INPUTS + flag_to_index(joysticks[1].Data);
	else if(joysticks[2].Data) j = 1 + 2 * JOY_MAX_INPUTS + flag_to_index(joysticks[2].Data);
	else if(joysticks[3].Data) j = 1 + 3 * JOY_MAX_INPUTS + flag_to_index(joysticks[3].Data);
#endif

	if(ready && (k || j))
	{
		ready = 0;
		if(k) return k;
		if(j) return JOY_LIST_FIRST+j;
		else return -1;
	}
	ready = (!k || !j);
	return 0;
}

void control_update(s_playercontrols ** playercontrols, int numplayers)
{
	u64 k;
	unsigned i;
	int player;
	int t;
	s_playercontrols * pcontrols;
	Uint8* keystate = (Uint8*)SDL_GetKeyState(NULL); // Here retrieve keyboard state
	Uint8* keystate_def = (Uint8*)SDL_GetKeyState(NULL); // Here retrieve keyboard state for default

	getPads(keystate,keystate_def);

	for(player = 0; player < numplayers; player++){

		pcontrols = playercontrols[player];

		k = 0;

		for(i = 0; i < JOY_MAX_INPUTS; i++)
		{
			t = pcontrols->settings[i];
			if(t >= SDLK_FIRST && t < SDLK_LAST){
                if(keystate[t]) k |= (1<<i);
			}
		}

        //White Dragon: Set input from default keys overriding previous keys
        //Default keys are available just if no configured keys are pressed!
        if (player <= 0 && !k)
        {
            for(i = 0; i < JOY_MAX_INPUTS; i++)
            {
                t = default_control.settings[i];
                if(t >= SDLK_FIRST && t < SDLK_LAST){
                    if(keystate_def[t]) k |= (1<<i);
                }
            }
        }

		if(usejoy)
		{
			for(i = 0; i < JOY_MAX_INPUTS; i++)
			{
				t = pcontrols->settings[i];
				if(t >= JOY_LIST_FIRST && t <= JOY_LIST_LAST)
				{
					int portnum = (t-JOY_LIST_FIRST-1) / JOY_MAX_INPUTS;
					int shiftby = (t-JOY_LIST_FIRST-1) % JOY_MAX_INPUTS;
					if(portnum >= 0 && portnum <= JOY_LIST_TOTAL-1)
					{
						u64 data = joysticks[portnum].Data;

						/*
						 * Older SDL polling can omit high buttons such as b32.
						 * Every SDL joystick port receives the event latch so
						 * capture and configured-key runtime evaluation agree.
						 */
						data |= gamestation_go_event_buttons[portnum];
#ifdef SDL2
						if(gamestation_gamepad[portnum] != NULL)
						{
							data |= gamestation_gamepad_virtual_buttons[portnum];
						}
#endif
						if((data >> shiftby) & 1) k |= (1<<i);
					}
				}
			}
		}
#ifdef SDL2
		if(player == 0)
		{
			k |= gamestation_gamepad_default_flags(pcontrols);
		}
#endif
		pcontrols->kb_break = 0;
		pcontrols->newkeyflags = k & (~pcontrols->keyflags);
		pcontrols->keyflags = k;

		//if (player <= 0) debug_printf("hats: %d, axes: %d, data: %d",joysticks[0].Hats,joysticks[0].Axes,joysticks[0].Data);
	}
}

void control_rumble(int port, int ratio, int msec)
{
    #if SDL
    if (joystick[port] != NULL && joystick_haptic[port] != NULL) {
        if(SDL_HapticRumblePlay(joystick_haptic[port], ratio, msec) != 0)
        {
            //printf( "Warning: Unable to play rumble! %s\n", SDL_GetError() );
        }
    }
    #endif
}
