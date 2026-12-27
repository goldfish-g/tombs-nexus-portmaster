// What src/settings.c needs of SDL, for the tests: the system's languages.
#pragma once
#include <stddef.h>

typedef struct {
    const char *language;
    const char *country;
} SDL_Locale;

static inline SDL_Locale *SDL_GetPreferredLocales(void) { return NULL; }
static inline void SDL_free(void *const mem) { (void)mem; }
