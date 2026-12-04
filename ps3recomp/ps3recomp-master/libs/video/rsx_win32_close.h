/* Shared close confirmation for the Win32 RSX backends.
 *
 * Contributed by tanji (PR #10, issue #8): Escape, Alt+F4 and the window's X all
 * ask "Quit the game?" before closing, defaulting to Cancel.
 *
 * [NHL local patch #347] The dialog runs on its own thread instead of inside the
 * window procedure. A MessageBox in the wndproc runs a modal loop on the thread
 * that pumps the window -- in the ports that is the main ticker, which also
 * drains the guest's GCM FIFO and writes the RSX fence labels the game waits on
 * every frame. Holding the dialog open for a few seconds stopped those fences and
 * tripped the game's GPU fence watchdog (GFXERR / DumpGraphicsError). Now the
 * ticker keeps running under the dialog; OK posts RSX_WM_CLOSE_CONFIRMED back to
 * the window, which then closes the way it always did.
 */
#ifndef PS3RECOMP_RSX_WIN32_CLOSE_H
#define PS3RECOMP_RSX_WIN32_CLOSE_H

#ifdef _WIN32
#include <windows.h>

/* Posted to the game window when the player confirmed: close it now. */
#define RSX_WM_CLOSE_CONFIRMED (WM_APP + 0x347)

static volatile LONG s_rsx_close_asking = 0;   /* a dialog is up (one per backend) */

static int rsx_win32_close_dialog(HWND hwnd)
{
    /* Cancel, Escape, closing the dialog, or an API failure keeps the game open. */
    return MessageBoxA(hwnd,
        "Quit the game?\n\nAny unsaved progress will be lost.",
        "Confirm exit",
        MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2 | MB_SETFOREGROUND) == IDOK;
}

static DWORD WINAPI rsx_win32_close_thread(LPVOID arg)
{
    HWND hwnd = (HWND)arg;
    if (rsx_win32_close_dialog(hwnd))
        PostMessageA(hwnd, RSX_WM_CLOSE_CONFIRMED, 0, 0);
    InterlockedExchange(&s_rsx_close_asking, 0);
    return 0;
}

/* WM_CLOSE / Escape: ask, without blocking the caller. A second request while
 * the dialog is up is ignored (the dialog owns the input then anyway). */
static void rsx_win32_request_close(HWND hwnd)
{
    HANDLE t;
    if (InterlockedCompareExchange(&s_rsx_close_asking, 1, 0) != 0) return;
    t = CreateThread(NULL, 64u * 1024, rsx_win32_close_thread, (LPVOID)hwnd, 0, NULL);
    if (t) { CloseHandle(t); return; }
    /* No thread: ask in place (blocks the pump while open, but still asks). */
    if (rsx_win32_close_dialog(hwnd))
        PostMessageA(hwnd, RSX_WM_CLOSE_CONFIRMED, 0, 0);
    InterlockedExchange(&s_rsx_close_asking, 0);
}
#endif

#endif /* PS3RECOMP_RSX_WIN32_CLOSE_H */
