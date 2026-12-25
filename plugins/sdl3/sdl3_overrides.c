// Horizon OS overrides for SDL3 entry points.
// - Report "Linux" from SDL_GetPlatform() so applications take POSIX path.
// - Provide a plain "/switch/<app>/" preference path
//   (not sdmc:/ prefix because System.IO treats "sdmc:/..." as a relative path).
// - Report Nintendo Switch Pro Controller VID/PID (0x057E / 0x2009).
#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void yatsu_mkdirs(const char* path)
{
    char tmp[256];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) return;

    memcpy(tmp, path, len + 1);
    for (char* p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
}

const char* yatsu_SDL_GetPlatform(void) { return "Linux"; }

char* yatsu_SDL_GetPrefPath(const char* org, const char* app)
{
    (void)org;
    const char* name = (app && app[0]) ? app : "unknown";
    char* ret        = NULL;
    // SDL3-CS releases the returned buffer with SDL_free().
    if (SDL_asprintf(&ret, "/switch/%s/", name) < 0 || !ret) return NULL;

    yatsu_mkdirs(ret);
    return ret;
}

Uint16 yatsu_SDL_GetJoystickVendor(SDL_Joystick* joystick)
{
    (void)joystick;
    return 0x057E;
}

Uint16 yatsu_SDL_GetJoystickProduct(SDL_Joystick* joystick)
{
    (void)joystick;
    return 0x2009;
}

Uint16 yatsu_SDL_GetGamepadVendor(SDL_Gamepad* gamepad)
{
    (void)gamepad;
    return 0x057E;
}

Uint16 yatsu_SDL_GetGamepadProduct(SDL_Gamepad* gamepad)
{
    (void)gamepad;
    return 0x2009;
}
