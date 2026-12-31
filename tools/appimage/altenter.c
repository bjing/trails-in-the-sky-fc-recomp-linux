/* Alt+Enter switches full screen, for the AppImage's program as released:
 * loaded ahead of SDL (LD_PRELOAD, by AppRun), so nothing is rebuilt. With
 * TRAILS_FULLSCREEN_FILE set, the choice is kept there for the next start. */
#define _GNU_SOURCE
#include <SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

/* The choice kept: 1, 0, or -1 for none yet. */
static int kept(void) {
    const char *path = getenv("TRAILS_FULLSCREEN_FILE");
    FILE *f = path ? fopen(path, "r") : NULL;
    int c = f ? fgetc(f) : EOF;
    if (f) fclose(f);
    return c == '1' ? 1 : c == '0' ? 0 : -1;
}

static void toggle(SDL_Window *w) {
    if (!w) return;
    int on = !(SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN);
    if (SDL_SetWindowFullscreen(w, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) != 0) return;
    const char *path = getenv("TRAILS_FULLSCREEN_FILE");
    FILE *f = path ? fopen(path, "w") : NULL;
    if (f) fputs(on ? "1\n" : "0\n", f), fclose(f);
}

SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, Uint32 flags) {
    static SDL_Window *(*real)(const char *, int, int, int, int, Uint32);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "SDL_CreateWindow");
    int k = kept();
    if (k >= 0) flags &= ~(Uint32)SDL_WINDOW_FULLSCREEN_DESKTOP;
    if (k == 1) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    return real(title, x, y, w, h, flags);
}

int SDL_PollEvent(SDL_Event *e) {
    static int (*real)(SDL_Event *);
    static int held;            /* an Enter taken here: its release is too */
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "SDL_PollEvent");
    while (real(e)) {
        if (!e || (e->type != SDL_KEYDOWN && e->type != SDL_KEYUP)) return 1;
        SDL_Scancode s = e->key.keysym.scancode;
        if (s != SDL_SCANCODE_RETURN && s != SDL_SCANCODE_KP_ENTER) return 1;
        if (e->type == SDL_KEYDOWN && (e->key.keysym.mod & KMOD_ALT)) {
            if (!e->key.repeat) toggle(SDL_GetWindowFromID(e->key.windowID));
            held = 1;
        } else if (held && e->type == SDL_KEYUP) {
            held = 0;
        } else if (!held) {
            return 1;
        }
    }
    return 0;
}
