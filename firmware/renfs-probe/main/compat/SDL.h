#pragma once
#include <stdlib.h>
#define SDL_getenv getenv
#define SDL_free free
#define SDL_MESSAGEBOX_ERROR 0
static inline char *SDL_GetBasePath(void) { return NULL; }
static inline int SDL_ShowSimpleMessageBox(unsigned flags, const char *title, const char *text, void *window) {
    return 0;
}
