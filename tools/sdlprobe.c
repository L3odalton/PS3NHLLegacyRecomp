/* sdlprobe: which SDL3 driver owns each gamepad, how long SDL_UpdateGamepads
 * takes, and (if a button is pressed) SDL South vs XInput A edge timing.
 * Passive: opens pads, never writes rumble/LEDs. Usage: sdlprobe [seconds] [sdl3.dll path]
 * Same thread model as cellPad.c's sdl_thread (events off, UpdateGamepads every 4 ms). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>
#include <stdio.h>
#include <stdlib.h>
#pragma comment(lib, "xinput.lib")

typedef struct { unsigned char d[16]; } G;
typedef int  (__cdecl *PInit)(unsigned);
typedef int  (__cdecl *PSetHint)(const char*, const char*);
typedef void (__cdecl *PEv)(int);
typedef void (__cdecl *PUpd)(void);
typedef unsigned* (__cdecl *PGet)(int*);
typedef void (__cdecl *PFree)(void*);
typedef const char* (__cdecl *PName)(unsigned);
typedef G    (__cdecl *PGuid)(unsigned);
typedef void* (__cdecl *POpen)(unsigned);
typedef int  (__cdecl *PBtn)(void*, int);
typedef int  (__cdecl *PType)(unsigned);
typedef const char* (__cdecl *PPath)(unsigned);

static double now_ms(void) { static LARGE_INTEGER f; LARGE_INTEGER c; if (!f.QuadPart) QueryPerformanceFrequency(&f);
                             QueryPerformanceCounter(&c); return (double)c.QuadPart * 1000.0 / (double)f.QuadPart; }

int main(int argc, char** argv)
{
    int secs = argc > 1 ? atoi(argv[1]) : 10;
    const char* dll = argc > 2 ? argv[2] : "SDL3.dll";
    HMODULE m = LoadLibraryA(dll);
    if (!m) { printf("cannot load %s\n", dll); return 1; }
#define P(t, n) t n = (t)(void*)GetProcAddress(m, "SDL_" #n)
    P(PInit, Init); P(PSetHint, SetHint); P(PEv, SetGamepadEventsEnabled); P(PUpd, UpdateGamepads);
    P(PGet, GetGamepads); P(PFree, free); P(PName, GetGamepadNameForID); P(PGuid, GetGamepadGUIDForID);
    P(POpen, OpenGamepad); P(PBtn, GetGamepadButton); P(PType, GetGamepadTypeForID); P(PPath, GetGamepadPathForID);
    PName Name = GetGamepadNameForID; PType GetType = GetGamepadTypeForID; PPath GetPath = GetGamepadPathForID;
    PBtn Btn = GetGamepadButton; PFree Free = free;
    int (__cdecl *GetVersion)(void) = (int (__cdecl*)(void))(void*)GetProcAddress(m, "SDL_GetVersion");
    if (GetVersion) { int v = GetVersion(); printf("SDL %d.%d.%d\n", v / 1000000, v / 1000 % 1000, v % 1000); }
    SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
    double t0 = now_ms();
    if (!Init(0x2000u)) { printf("SDL_Init failed\n"); return 1; }
    printf("SDL_Init %.1f ms\n", now_ms() - t0);
    SetGamepadEventsEnabled(0);
    UpdateGamepads();
    int cnt = 0; unsigned* ids = GetGamepads(&cnt);
    void* gp[8] = { 0 };
    for (int k = 0; ids && k < cnt && k < 8; k++) {
        G g = GetGamepadGUIDForID(ids[k]);
        printf("pad %u: %s type %d driver '%c' (0x%02X) vid %02X%02X pid %02X%02X path %s\n", ids[k],
               Name(ids[k]) ? Name(ids[k]) : "?", GetType(ids[k]), g.d[14] >= 32 ? g.d[14] : '?', g.d[14],
               g.d[5], g.d[4], g.d[9], g.d[8], GetPath && GetPath(ids[k]) ? GetPath(ids[k]) : "-");
        gp[k] = OpenGamepad(ids[k]);
    }
    if (ids) Free(ids);
    if (!cnt) printf("no gamepads seen by SDL\n");

    HANDLE tm = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    double start = now_ms(), sec_t = start, upd_max = 0, upd_sum = 0; unsigned upd_n = 0;
    int last_sdl = 0, last_xi = 0;
    while (now_ms() - start < secs * 1000.0) {
        LARGE_INTEGER due; due.QuadPart = -40000; SetWaitableTimer(tm, &due, 0, NULL, NULL, FALSE);
        WaitForSingleObject(tm, 50);
        double a = now_ms(); UpdateGamepads(); double b = now_ms() - a;
        upd_sum += b; upd_n++; if (b > upd_max) upd_max = b;
        int s = gp[0] ? Btn(gp[0], 0) : 0;
        XINPUT_STATE xs; int x = 0;
        for (DWORD i = 0; i < 4; i++) if (XInputGetState(i, &xs) == ERROR_SUCCESS && (xs.Gamepad.wButtons & XINPUT_GAMEPAD_A)) x = 1;
        double t = now_ms() - start;
        if (s != last_sdl) { printf("%9.1f ms  SDL South %s\n", t, s ? "DOWN" : "up"); last_sdl = s; }
        if (x != last_xi)  { printf("%9.1f ms  XInput A  %s\n", t, x ? "DOWN" : "up"); last_xi = x; }
        if (a - sec_t >= 1000.0) {
            printf("  [%2.0f s] UpdateGamepads avg %.2f ms max %.2f ms (%u calls)\n",
                   (a - start) / 1000.0, upd_sum / upd_n, upd_max, upd_n);
            fflush(stdout); sec_t = a; upd_max = upd_sum = 0; upd_n = 0;
        }
    }
    return 0;
}
