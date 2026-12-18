#pragma once

// Controller and keyboard input, as the menu's actions.
//
// A confirms and B goes back, by the labels printed on the buttons: SDL names
// a handheld's face buttons by those labels, so its A is the button marked A
// wherever the device puts it.

#include <SDL.h>
#include <stdbool.h>

typedef enum {
    ACTION_NONE,
    ACTION_UP,
    ACTION_DOWN,
    ACTION_LEFT,
    ACTION_RIGHT,
    ACTION_CONFIRM, // labelled A
    ACTION_BACK, // labelled B
    ACTION_ACCOUNT, // labelled X
    ACTION_OTHER, // labelled Y
    ACTION_TAB_LEFT, // L1
    ACTION_TAB_RIGHT, // R1
    ACTION_START, // Start
    ACTION_QUIT,
} ACTION;

void Input_Init(void);
void Input_Shutdown(void);
// The action an event stands for, if any.
ACTION Input_FromEvent(const SDL_Event *event);
// A held direction repeating; call once a frame.
ACTION Input_Repeat(void);
// The label printed on the button for an action, such as "A".
const char *Input_Label(ACTION action);
