/* xiprobe: print every change of each XInput slot's raw state (buttons, packet,
 * sticks, triggers) for N seconds. Passive, read-only. Usage: xiprobe [seconds] */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>
#include <stdio.h>
#include <stdlib.h>
#pragma comment(lib, "xinput.lib")

int main(int argc, char** argv)
{
    int secs = argc > 1 ? atoi(argv[1]) : 10;
    XINPUT_STATE last[4]; DWORD lres[4]; unsigned pk[4] = { 0 };
    for (int i = 0; i < 4; i++) { lres[i] = 0xFFFFFFFF; memset(&last[i], 0xFF, sizeof last[i]); }
    for (DWORD i = 0; i < 4; i++) {
        XINPUT_CAPABILITIES c;
        if (XInputGetCapabilities(i, 0, &c) == ERROR_SUCCESS)
            printf("slot %lu: type %u subtype %u flags 0x%X\n", i, c.Type, c.SubType, c.Flags);
    }
    ULONGLONG start = GetTickCount64(), sec_t = start;
    while (GetTickCount64() - start < (ULONGLONG)secs * 1000) {
        for (DWORD i = 0; i < 4; i++) {
            XINPUT_STATE s; memset(&s, 0, sizeof s);
            DWORD r = XInputGetState(i, &s);
            if (r != lres[i]) { printf("%6llu ms slot %lu %s\n", GetTickCount64() - start, i, r == ERROR_SUCCESS ? "present" : "absent"); lres[i] = r; }
            if (r != ERROR_SUCCESS) continue;
            if (s.dwPacketNumber != last[i].dwPacketNumber) pk[i]++;
            if (s.Gamepad.wButtons != last[i].Gamepad.wButtons || s.Gamepad.bLeftTrigger != last[i].Gamepad.bLeftTrigger ||
                s.Gamepad.bRightTrigger != last[i].Gamepad.bRightTrigger)
                printf("%6llu ms slot %lu buttons 0x%04X LT %3u RT %3u  L(%6d,%6d) R(%6d,%6d) pkt %lu\n",
                       GetTickCount64() - start, i, s.Gamepad.wButtons, s.Gamepad.bLeftTrigger, s.Gamepad.bRightTrigger,
                       s.Gamepad.sThumbLX, s.Gamepad.sThumbLY, s.Gamepad.sThumbRX, s.Gamepad.sThumbRY, s.dwPacketNumber);
            last[i] = s;
        }
        if (GetTickCount64() - sec_t >= 2000) {
            sec_t = GetTickCount64();
            for (int i = 0; i < 4; i++) if (lres[i] == ERROR_SUCCESS)
                printf("   slot %d: %u packet changes / 2 s, now buttons 0x%04X\n", i, pk[i], last[i].Gamepad.wButtons);
            memset(pk, 0, sizeof pk);
            fflush(stdout);
        }
        Sleep(1);
    }
    return 0;
}
