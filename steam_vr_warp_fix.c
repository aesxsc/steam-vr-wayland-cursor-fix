#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef void *(*pfn_XOpenDisplay)(const char *);
typedef int (*pfn_XFlush)(void *);
typedef int (*pfn_XTestQueryExtension)(void *, int *, int *, int *, int *);
typedef int (*pfn_XTestFakeMotionEvent)(void *, int, int, int, unsigned long);
typedef bool (*pfn_SDL_WarpMouseGlobal)(float, float);
typedef uint32_t (*pfn_SDL_GetGlobalMouseState)(float *, float *);

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_init_state = 0; /* 0 = uninit, 1 = xtest ready, -1 = fallback */
static void *g_dpy = NULL;
static pfn_XFlush g_XFlush = NULL;
static pfn_XTestFakeMotionEvent g_XTestFakeMotionEvent = NULL;
static pfn_SDL_WarpMouseGlobal g_real_warp = NULL;
static pfn_SDL_GetGlobalMouseState g_real_get_state = NULL;

static bool g_warp_active = false;
static float g_last_warp_x = 0.0f;
static float g_last_warp_y = 0.0f;
static bool g_has_prev_real = false;
static float g_prev_real_x = 0.0f;
static float g_prev_real_y = 0.0f;

static float absf(float v) {
    return v < 0.0f ? -v : v;
}

static bool is_target_process(void) {
    char buf[512];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return false;
    buf[n] = '\0';
    const char *base = strrchr(buf, '/');
    base = base ? base + 1 : buf;
    return strcmp(base, "steam") == 0 || getenv("STEAM_VR_WARP_FIX_FORCE") != NULL;
}

static void resolve_real_sdl_locked(void) {
    void *libsdl = NULL;
    if (!g_real_warp) {
        g_real_warp = (pfn_SDL_WarpMouseGlobal)dlvsym(RTLD_NEXT, "SDL_WarpMouseGlobal", "SDL3_0.0.0");
        if (!g_real_warp) g_real_warp = (pfn_SDL_WarpMouseGlobal)dlsym(RTLD_NEXT, "SDL_WarpMouseGlobal");
        if (!g_real_warp) {
            libsdl = dlopen("libSDL3.so.0", RTLD_LAZY | RTLD_NOLOAD);
            if (libsdl) {
                g_real_warp = (pfn_SDL_WarpMouseGlobal)dlvsym(libsdl, "SDL_WarpMouseGlobal", "SDL3_0.0.0");
                if (!g_real_warp) g_real_warp = (pfn_SDL_WarpMouseGlobal)dlsym(libsdl, "SDL_WarpMouseGlobal");
            }
        }
    }
    if (!g_real_get_state) {
        g_real_get_state = (pfn_SDL_GetGlobalMouseState)dlvsym(RTLD_NEXT, "SDL_GetGlobalMouseState", "SDL3_0.0.0");
        if (!g_real_get_state) g_real_get_state = (pfn_SDL_GetGlobalMouseState)dlsym(RTLD_NEXT, "SDL_GetGlobalMouseState");
        if (!g_real_get_state) {
            if (!libsdl) libsdl = dlopen("libSDL3.so.0", RTLD_LAZY | RTLD_NOLOAD);
            if (libsdl) {
                g_real_get_state = (pfn_SDL_GetGlobalMouseState)dlvsym(libsdl, "SDL_GetGlobalMouseState", "SDL3_0.0.0");
                if (!g_real_get_state) g_real_get_state = (pfn_SDL_GetGlobalMouseState)dlsym(libsdl, "SDL_GetGlobalMouseState");
            }
        }
    }
}

static void init_xtest_locked(void) {
    if (g_init_state != 0) return;
    resolve_real_sdl_locked();

    if (!getenv("WAYLAND_DISPLAY") || !is_target_process()) {
        g_init_state = -1;
        return;
    }

    void *libx11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
    if (!libx11) libx11 = dlopen("libX11.so.6", RTLD_LAZY);
    void *libxtst = dlopen("libXtst.so.6", RTLD_LAZY | RTLD_NOLOAD);
    if (!libxtst) libxtst = dlopen("libXtst.so.6", RTLD_LAZY);
    if (!libx11 || !libxtst) {
        g_init_state = -1;
        return;
    }

    pfn_XOpenDisplay fn_XOpenDisplay = (pfn_XOpenDisplay)dlsym(libx11, "XOpenDisplay");
    g_XFlush = (pfn_XFlush)dlsym(libx11, "XFlush");
    pfn_XTestQueryExtension fn_XTestQueryExtension =
        (pfn_XTestQueryExtension)dlsym(libxtst, "XTestQueryExtension");
    g_XTestFakeMotionEvent =
        (pfn_XTestFakeMotionEvent)dlsym(libxtst, "XTestFakeMotionEvent");

    if (!fn_XOpenDisplay || !g_XFlush || !fn_XTestQueryExtension || !g_XTestFakeMotionEvent) {
        g_init_state = -1;
        return;
    }

    g_dpy = fn_XOpenDisplay(NULL);
    if (!g_dpy) {
        g_init_state = -1;
        return;
    }

    int ev, err, maj, min;
    if (!fn_XTestQueryExtension(g_dpy, &ev, &err, &maj, &min)) {
        g_init_state = -1;
        return;
    }

    g_init_state = 1;
}

bool SDL_WarpMouseGlobal(float x, float y) {
    pthread_mutex_lock(&g_lock);
    if (g_init_state == 0) {
        init_xtest_locked();
    }
    if (g_init_state == 1) {
        int ix = (int)(x >= 0.0f ? (x + 0.5f) : (x - 0.5f));
        int iy = (int)(y >= 0.0f ? (y + 0.5f) : (y - 0.5f));
        g_XTestFakeMotionEvent(g_dpy, -1, ix, iy, 0UL);
        g_XFlush(g_dpy);
        g_last_warp_x = (float)ix;
        g_last_warp_y = (float)iy;
        g_warp_active = true;
        pthread_mutex_unlock(&g_lock);
        return true;
    }
    pfn_SDL_WarpMouseGlobal real_fn = g_real_warp;
    pthread_mutex_unlock(&g_lock);
    return real_fn ? real_fn(x, y) : false;
}

uint32_t SDL_GetGlobalMouseState(float *x, float *y) {
    pthread_mutex_lock(&g_lock);
    if (g_init_state == 0) {
        init_xtest_locked();
    }
    int state = g_init_state;
    pfn_SDL_GetGlobalMouseState real_fn = g_real_get_state;
    pthread_mutex_unlock(&g_lock);

    float rx = 0.0f, ry = 0.0f;
    uint32_t buttons = real_fn ? real_fn(&rx, &ry) : 0;

    if (state == 1) {
        pthread_mutex_lock(&g_lock);
        if (g_warp_active) {
            bool moved_from_prev = g_has_prev_real &&
                (absf(rx - g_prev_real_x) > 2.0f || absf(ry - g_prev_real_y) > 2.0f);
            bool far_from_warp =
                (absf(rx - g_last_warp_x) > 32.0f || absf(ry - g_last_warp_y) > 32.0f);
            g_prev_real_x = rx;
            g_prev_real_y = ry;
            g_has_prev_real = true;

            if (moved_from_prev && far_from_warp) {
                g_warp_active = false;
            } else {
                rx = g_last_warp_x;
                ry = g_last_warp_y;
            }
        } else {
            g_prev_real_x = rx;
            g_prev_real_y = ry;
            g_has_prev_real = true;
        }
        pthread_mutex_unlock(&g_lock);
    }

    if (x) *x = rx;
    if (y) *y = ry;
    return buttons;
}
