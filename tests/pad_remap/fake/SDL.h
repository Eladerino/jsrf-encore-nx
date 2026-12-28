/* The few SDL calls src/input/xinput_device.c makes, answered by the test
 * (test_main.c) with a pad that has no hands on it. */
#ifndef FAKE_SDL_H
#define FAKE_SDL_H
#include <stdint.h>
typedef uint32_t Uint32;
typedef int16_t Sint16;
typedef uint16_t Uint16;
typedef int32_t SDL_JoystickID;
typedef struct SDL_GameController SDL_GameController;
typedef struct SDL_Joystick SDL_Joystick;
typedef enum {
    SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y,
    SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_GUIDE, SDL_CONTROLLER_BUTTON_START,
    SDL_CONTROLLER_BUTTON_LEFTSTICK, SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
    SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
    SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_MAX
} SDL_GameControllerButton;
typedef enum {
    SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY, SDL_CONTROLLER_AXIS_RIGHTX,
    SDL_CONTROLLER_AXIS_RIGHTY, SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT,
    SDL_CONTROLLER_AXIS_MAX
} SDL_GameControllerAxis;
#define SDL_INIT_GAMECONTROLLER 0x2000u
/* The Windows build's one extra call (xbox_InputInit keeps SDL's
 * joystick thread of its own there); declared here so the input layer
 * compiles with _WIN32 too (tests/win_keys), answered by that test. */
#define SDL_HINT_JOYSTICK_THREAD "SDL_JOYSTICK_THREAD"
int SDL_SetHint(const char *name, const char *value);
int SDL_NumJoysticks(void);
const char *SDL_JoystickNameForIndex(int i);
Uint16 SDL_JoystickGetDeviceVendor(int i);
Uint16 SDL_JoystickGetDeviceProduct(int i);
int SDL_IsGameController(int i);
SDL_JoystickID SDL_JoystickGetDeviceInstanceID(int i);
SDL_JoystickID SDL_JoystickInstanceID(SDL_Joystick *j);
SDL_Joystick *SDL_GameControllerGetJoystick(SDL_GameController *c);
SDL_GameController *SDL_GameControllerOpen(int i);
void SDL_GameControllerClose(SDL_GameController *c);
const char *SDL_GameControllerName(SDL_GameController *c);
int SDL_GameControllerGetAttached(SDL_GameController *c);
void SDL_GameControllerUpdate(void);
uint8_t SDL_GameControllerGetButton(SDL_GameController *c, SDL_GameControllerButton b);
Sint16 SDL_GameControllerGetAxis(SDL_GameController *c, SDL_GameControllerAxis a);
int SDL_GameControllerRumble(SDL_GameController *c, Uint16 lo, Uint16 hi, Uint32 ms);
Uint32 SDL_WasInit(Uint32 f);
int SDL_InitSubSystem(Uint32 f);
const char *SDL_GetError(void);
Uint32 SDL_GetTicks(void);
#endif
