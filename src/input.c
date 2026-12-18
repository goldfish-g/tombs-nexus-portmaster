#include "input.h"

#include "util.h"

#include <stdlib.h>
#include <string.h>

#define REPEAT_DELAY_MS 400
#define REPEAT_EVERY_MS 110
#define STICK_THRESHOLD 16000

static SDL_GameController *m_Controller = NULL;

static ACTION m_Held = ACTION_NONE;
static Uint32 m_HeldSince = 0;
static Uint32 m_LastRepeat = 0;
static ACTION m_StickX = ACTION_NONE;
static ACTION m_StickY = ACTION_NONE;

static void open_first_controller(void)
{
    if (m_Controller != NULL) {
        return;
    }
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (SDL_IsGameController(i)) {
            m_Controller = SDL_GameControllerOpen(i);
            if (m_Controller != NULL) {
                log_info("controller: %s", SDL_GameControllerName(m_Controller));
                return;
            }
        }
    }
}

void Input_Init(void)
{
    open_first_controller();
}

void Input_Shutdown(void)
{
    if (m_Controller != NULL) {
        SDL_GameControllerClose(m_Controller);
        m_Controller = NULL;
    }
}

static bool is_direction(const ACTION action)
{
    return action == ACTION_UP || action == ACTION_DOWN
        || action == ACTION_LEFT || action == ACTION_RIGHT;
}

static ACTION press(const ACTION action)
{
    if (is_direction(action)) {
        m_Held = action;
        m_HeldSince = SDL_GetTicks();
        m_LastRepeat = m_HeldSince;
    }
    return action;
}

static void release(const ACTION action)
{
    if (m_Held == action) {
        m_Held = ACTION_NONE;
    }
}

static ACTION from_button(const Uint8 button)
{
    switch (button) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP:
        return ACTION_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
        return ACTION_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
        return ACTION_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
        return ACTION_RIGHT;
    case SDL_CONTROLLER_BUTTON_A:
        return ACTION_CONFIRM;
    case SDL_CONTROLLER_BUTTON_B:
        return ACTION_BACK;
    case SDL_CONTROLLER_BUTTON_X:
        return ACTION_ACCOUNT;
    case SDL_CONTROLLER_BUTTON_Y:
        return ACTION_OTHER;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
        return ACTION_TAB_LEFT;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
        return ACTION_TAB_RIGHT;
    case SDL_CONTROLLER_BUTTON_START:
        return ACTION_START;
    default:
        return ACTION_NONE;
    }
}

static ACTION from_key(const SDL_Keycode key)
{
    switch (key) {
    case SDLK_UP:
        return ACTION_UP;
    case SDLK_DOWN:
        return ACTION_DOWN;
    case SDLK_LEFT:
        return ACTION_LEFT;
    case SDLK_RIGHT:
        return ACTION_RIGHT;
    case SDLK_RETURN:
    case SDLK_SPACE:
        return ACTION_CONFIRM;
    case SDLK_ESCAPE:
    case SDLK_BACKSPACE:
        return ACTION_BACK;
    case SDLK_x:
        return ACTION_ACCOUNT;
    case SDLK_y:
        return ACTION_OTHER;
    case SDLK_q:
    case SDLK_PAGEUP:
        return ACTION_TAB_LEFT;
    case SDLK_e:
    case SDLK_PAGEDOWN:
        return ACTION_TAB_RIGHT;
    case SDLK_TAB:
        return ACTION_START;
    default:
        return ACTION_NONE;
    }
}

// A stick pushed past the threshold acts as the d-pad.
static ACTION from_axis(const SDL_ControllerAxisEvent *const event)
{
    ACTION *state;
    ACTION negative, positive;
    if (event->axis == SDL_CONTROLLER_AXIS_LEFTX) {
        state = &m_StickX;
        negative = ACTION_LEFT;
        positive = ACTION_RIGHT;
    } else if (event->axis == SDL_CONTROLLER_AXIS_LEFTY) {
        state = &m_StickY;
        negative = ACTION_UP;
        positive = ACTION_DOWN;
    } else {
        return ACTION_NONE;
    }
    const ACTION now = event->value < -STICK_THRESHOLD ? negative
        : event->value > STICK_THRESHOLD               ? positive
                                                       : ACTION_NONE;
    if (now == *state) {
        return ACTION_NONE;
    }
    release(*state);
    *state = now;
    return now == ACTION_NONE ? ACTION_NONE : press(now);
}

ACTION Input_FromEvent(const SDL_Event *const event)
{
    switch (event->type) {
    case SDL_QUIT:
        return ACTION_QUIT;
    case SDL_CONTROLLERDEVICEADDED:
        open_first_controller();
        return ACTION_NONE;
    case SDL_CONTROLLERDEVICEREMOVED:
        if (m_Controller != NULL
            && event->cdevice.which
                == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(m_Controller))) {
            SDL_GameControllerClose(m_Controller);
            m_Controller = NULL;
            open_first_controller();
        }
        return ACTION_NONE;
    case SDL_CONTROLLERBUTTONDOWN:
        return press(from_button(event->cbutton.button));
    case SDL_CONTROLLERBUTTONUP:
        release(from_button(event->cbutton.button));
        return ACTION_NONE;
    case SDL_CONTROLLERAXISMOTION:
        return from_axis(&event->caxis);
    case SDL_KEYDOWN:
        if (event->key.repeat) {
            return ACTION_NONE;
        }
        return press(from_key(event->key.keysym.sym));
    case SDL_KEYUP:
        release(from_key(event->key.keysym.sym));
        return ACTION_NONE;
    default:
        return ACTION_NONE;
    }
}

ACTION Input_Repeat(void)
{
    if (m_Held == ACTION_NONE) {
        return ACTION_NONE;
    }
    const Uint32 now = SDL_GetTicks();
    if (now - m_HeldSince < REPEAT_DELAY_MS || now - m_LastRepeat < REPEAT_EVERY_MS) {
        return ACTION_NONE;
    }
    m_LastRepeat = now;
    return m_Held;
}

const char *Input_Label(const ACTION action)
{
    switch (action) {
    case ACTION_CONFIRM:
        return "A";
    case ACTION_BACK:
        return "B";
    case ACTION_ACCOUNT:
        return "X";
    case ACTION_OTHER:
        return "Y";
    case ACTION_TAB_LEFT:
        return "L1";
    case ACTION_TAB_RIGHT:
        return "R1";
    case ACTION_START:
        return "Start";
    default:
        return "";
    }
}
