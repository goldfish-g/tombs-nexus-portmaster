#pragma once

// Controller and keyboard input, as the menu's actions.
//
// SDL names face buttons by position: A is the south button. Handhelds that
// print their labels the Nintendo way round put A on the east button, so by
// default Confirm is the east button and Back the south one, and prompts show
// the labels printed on the buttons. NEXUS_FACE_BUTTONS=xbox swaps them back.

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
