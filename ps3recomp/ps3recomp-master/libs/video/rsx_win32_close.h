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
 *
 * [NHL local patch #366] The threaded dialog had the game window as its OWNER. Over
 * the borderless fullscreen window it could open behind the game (a background
 * thread may not take the foreground) while already having disabled its owner, and
 * every later X / Alt+F4 / Escape was dropped as "a dialog is up": no popup, no way
 * out but Task Manager. Now the threaded dialog has no owner and is MB_TOPMOST (above
 * the fullscreen window, the game window stays enabled), the window thread grants it
 * the foreground first, and a repeated close request brings a dialog that is already
 * up to the front instead of being ignored.
 *
 * [NHL local patch] In fullscreen the backend hides the pointer over its window, and
 * the small dialog was the only place where it showed; a click beside it gave the
 * keyboard back to the game. While the dialog is up the pointer stays visible
 * (rsx_win32_close_asking) and a click on the game goes to the dialog
 * (rsx_win32_close_click).
 */
#ifndef PS3RECOMP_RSX_WIN32_CLOSE_H
#define PS3RECOMP_RSX_WIN32_CLOSE_H

#ifdef _WIN32
#include <windows.h>

/* Posted to the game window when the player confirmed: close it now. */
#define RSX_WM_CLOSE_CONFIRMED (WM_APP + 0x347)

static volatile LONG s_rsx_close_asking = 0;   /* a dialog is up (one per backend) */
static volatile DWORD s_rsx_close_tid = 0;     /* #366: the thread showing it */

static int rsx_win32_close_asking(void) { return s_rsx_close_asking != 0; }

/* The pointer may rest over the game: have the window choose it anew without a move. */
static void rsx_win32_close_pointer(HWND hwnd)
{
    PostMessageA(hwnd, WM_SETCURSOR, (WPARAM)hwnd, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
}

static int rsx_win32_close_dialog(HWND owner)
{
    /* Cancel, Escape, closing the dialog, or an API failure keeps the game open.
     * #366: owner NULL (threaded) -> topmost, so it is never under the game. */
    return MessageBoxA(owner,
        "Quit the game?\n\nAny unsaved progress will be lost.",
        "Confirm exit",
        MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2 | MB_SETFOREGROUND |
        (owner ? 0u : (MB_TOPMOST))) == IDOK;
}

static DWORD WINAPI rsx_win32_close_thread(LPVOID arg)
{
    HWND hwnd = (HWND)arg;
    s_rsx_close_tid = GetCurrentThreadId();
    if (rsx_win32_close_dialog(NULL))
        PostMessageA(hwnd, RSX_WM_CLOSE_CONFIRMED, 0, 0);
    s_rsx_close_tid = 0;
    InterlockedExchange(&s_rsx_close_asking, 0);
    rsx_win32_close_pointer(hwnd);
    return 0;
}

/* #366: the dialog thread's visible top-level window -> front */
static BOOL CALLBACK rsx_win32_close_raise(HWND w, LPARAM unused)
{
    (void)unused;
    if (!IsWindowVisible(w)) return TRUE;
    SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(w);
    return FALSE;
}

/* WM_MOUSEACTIVATE: 1 = the click belongs to the dialog, answer MA_NOACTIVATEANDEAT. */
static int rsx_win32_close_click(void)
{
    const DWORD tid = s_rsx_close_tid;
    if (!rsx_win32_close_asking() || !tid) return 0;
    EnumThreadWindows(tid, rsx_win32_close_raise, 0);
    return 1;
}

/* WM_CLOSE / Escape: ask, without blocking the caller. A second request while
 * the dialog is up brings it to the front (#366: it used to be ignored). */
static void rsx_win32_request_close(HWND hwnd)
{
    HANDLE t;
    if (InterlockedCompareExchange(&s_rsx_close_asking, 1, 0) != 0) {
        const DWORD tid = s_rsx_close_tid;
        if (tid) EnumThreadWindows(tid, rsx_win32_close_raise, 0);
        return;
    }
    AllowSetForegroundWindow(ASFW_ANY);   /* #366: this (foreground) thread lets the dialog take it */
    t = CreateThread(NULL, 64u * 1024, rsx_win32_close_thread, (LPVOID)hwnd, 0, NULL);
    if (t) { CloseHandle(t); rsx_win32_close_pointer(hwnd); return; }
    /* No thread: ask in place (blocks the pump while open, but still asks). */
    if (rsx_win32_close_dialog(hwnd))
        PostMessageA(hwnd, RSX_WM_CLOSE_CONFIRMED, 0, 0);
    InterlockedExchange(&s_rsx_close_asking, 0);
}
#endif
#endif
