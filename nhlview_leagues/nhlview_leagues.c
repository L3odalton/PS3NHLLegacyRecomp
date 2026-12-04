/*
 * nhlview_leagues -- lets NHLView NG show and edit leagues 16-31 in NHL 14-era / NHL Legacy rosters.
 *
 * NHLView NG (artemkh, build of 2022-11-12) keeps a list of leagues for each game version, stored at
 * list position = league id. The newest list (the one used for Legacy rosters) stops at 15 (EASHL), so
 * a roster with a team in league 16 or higher crashes it on open:
 *     "Access violation at address ... in module 'nhlviewng.exe'. Read of address 00000010."
 *
 * This file builds a proxy "version.dll". Put it next to nhlviewng.exe and Windows loads it in place of
 * the system version.dll (every version.dll function is passed through to the real one). Once NHLView's
 * code is in memory, it adds one call to the end of that league list builder; the call appends leagues
 * 16-31, each set up exactly like the stock "User Custom" league (one conference, one division).
 * League names, conferences and divisions come from nhlview_leagues.ini next to the exe.
 * nhlviewng.exe itself is never changed.
 *
 * Timing: nhlviewng.exe is UPX-packed, and version.dll is loaded before UPX unpacks the program, so the
 * code to patch does not exist yet when DllMain runs. UPX then looks up NHLView's real imports with
 * GetProcAddress. We catch that lookup for user32!CreateWindowExW and hand back our own wrapper; NHLView
 * calls CreateWindowExW once it runs (its application window is created at startup, long before a roster
 * is opened), and the first such call applies the patch. If the exe is already unpacked, the code is
 * there in DllMain and the patch goes in right away.
 *
 * What happened is written to nhlview_leagues.log next to the exe.
 * Build: build.cmd (32-bit MSVC). License: MIT (see LICENSE).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>

/* ---------------------------------------------------------------------------------------------------
 * Addresses inside nhlviewng.exe (unpacked image, preferred base 0x400000). Only offsets from the image
 * base are used at run time, so Windows may load NHLView anywhere.
 * ------------------------------------------------------------------------------------------------- */
#define RVA(va) ((DWORD)(va) - 0x400000u)

/* end of the Legacy-era league list builder:  mov edx,0Fh ; call TList.Insert   (inserts EASHL, id 15) */
#define SITE_EASHL_INSERT   RVA(0x896D59)
/* the stock "User Custom" (id 13) league:      mov cl,0Dh ; mov dl,1 ; mov eax,[CLS_LEAGUE] ; call LEAGUE_CREATE */
#define SITE_USER_CUSTOM    RVA(0x896A41)

#define FN_LIST_INSERT      RVA(0x4EDF6C)  /* Insert(eax = inner list, edx = index, ecx = &item)           */
#define FN_LIST_ADD         RVA(0x4ECDCC)  /* Add(eax = inner list, edx = &item)                           */
#define FN_CONFLIST_CREATE  RVA(0x774620)  /* conference list constructor (eax = class, dl = 1)           */
#define FN_DIVLIST_CREATE   RVA(0x773A1C)  /* division list constructor   (eax = class, dl = 1)           */
#define FN_DIV_CREATE       RVA(0x76DD74)  /* division   (eax = class, dl = 1, cl = id; stack: name, 5)   */
#define FN_CONF_CREATE      RVA(0x76DDF8)  /* conference (eax = class, dl = 1, cl = id; stack: name, 4, divisions) */
#define FN_LEAGUE_CREATE    RVA(0x76DEE8)  /* league     (eax = class, dl = 1, cl = id; stack: 30h, name, 4, conferences) */
/* the class references the stock code loads with "mov eax, [slot]" */
#define CLS_CONFLIST        RVA(0x761888)
#define CLS_DIVLIST         RVA(0x760114)
#define CLS_DIV             RVA(0x755AD8)
#define CLS_CONF            RVA(0x755CC4)
#define CLS_LEAGUE          RVA(0x755F40)
#define OWNER_LEAGUE_LIST   0x28           /* the builder keeps its owner in edi; [edi+28h] = league list */

#define FIRST_NEW_LEAGUE    16
#define LAST_NEW_LEAGUE     31
#define NAME_MAX            40

static BYTE *g_base;             /* nhlviewng.exe in memory */
static DWORD g_fn_list_insert;   /* absolute address of FN_LIST_INSERT, used by hook_entry */
static BOOL g_patched;
static WCHAR g_dir[MAX_PATH];    /* folder of nhlviewng.exe, ends with '\' */

/* ---------------------------------------------------------------------------------------------------
 * Log file
 * ------------------------------------------------------------------------------------------------- */
static void log_line(const char *fmt, ...)
{
    char buf[512];
    WCHAR path[MAX_PATH];
    va_list ap;
    SYSTEMTIME t;
    int n;
    HANDLE f;
    DWORD w;

    GetLocalTime(&t);
    n = _snprintf_s(buf, sizeof buf, _TRUNCATE, "%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_start(ap, fmt);
    n += _vsnprintf_s(buf + n, sizeof buf - n, _TRUNCATE, fmt, ap);
    va_end(ap);
    n += _snprintf_s(buf + n, sizeof buf - n, _TRUNCATE, "\r\n");

    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%snhlview_leagues.log", g_dir);
    f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        WriteFile(f, buf, (DWORD)n, &w, NULL);
        CloseHandle(f);
    }
}

/* ---------------------------------------------------------------------------------------------------
 * League names as Delphi string constants
 *
 * NHLView is a Delphi program. A Delphi string points at its first character, with a 12-byte header in
 * front: code page, character size, reference count, length. A reference count of -1 marks a constant
 * that Delphi never changes or frees, which is what these are.
 * ------------------------------------------------------------------------------------------------- */
typedef struct {
    WORD code_page;    /* 1200 = UTF-16 */
    WORD char_size;    /* 2 */
    LONG ref_count;    /* -1 = constant */
    LONG length;       /* characters, without the terminating 0 */
    WCHAR text[NAME_MAX + 1];
} DelphiString;

/* Delphi string constants are never freed, so these come from the heap and stay for good */
static WCHAR *new_delphi_string(const WCHAR *text)
{
    DelphiString *s = (DelphiString *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *s);
    if (!s)
        return NULL;
    lstrcpynW(s->text, text, NAME_MAX + 1);
    s->code_page = 1200;
    s->char_size = 2;
    s->ref_count = -1;
    s->length = lstrlenW(s->text);
    return s->text;
}

/* ---------------------------------------------------------------------------------------------------
 * League setup from nhlview_leagues.ini
 *
 *   [leagues]
 *   22 = KHL                         name shown in the League box (16-31; defaults below)
 *
 *   [league 22]                      optional: the conferences and divisions of league 22
 *   conference 50 = Western          conference id (the roster team's conference field) = name
 *   division 51 = Bobrov             division id (the team's division field) = name; a division belongs
 *   division 52 = Tarasov            to the nearest conference line above it
 *
 * Ids are 0-63. A league without its own section gets one conference and one division, id 48 (30h),
 * both named after the league -- the same setup the stock "User Custom" league has.
 * ------------------------------------------------------------------------------------------------- */
#define MAX_PARTS 64

typedef struct {
    BOOL is_conference;
    int id;
    const WCHAR *name;          /* a Delphi string */
} LeaguePart;

typedef struct {
    const WCHAR *name;          /* a Delphi string */
    int part_count;
    LeaguePart parts[MAX_PARTS];
} LeagueSetup;

static LeagueSetup g_leagues[LAST_NEW_LEAGUE - FIRST_NEW_LEAGUE + 1];

static WCHAR *trim(WCHAR *s)
{
    WCHAR *e;
    while (*s == L' ' || *s == L'\t')
        s++;
    e = s + lstrlenW(s);
    while (e > s && (e[-1] == L' ' || e[-1] == L'\t' || e[-1] == L'\r'))
        *--e = 0;
    return s;
}

static const WCHAR *default_name(int id, WCHAR *buf)
{
    /* 16-21 are the game's own groups; 22-31 are free for modders */
    static const WCHAR *const game[] = { L"CHL", L"United States", L"Russia", L"ROW", L"HUT", L"Legends" };
    if (id <= 21)
        return game[id - 16];
    _snwprintf_s(buf, NAME_MAX + 1, _TRUNCATE, L"League %d", id);
    return buf;
}

static void load_setup(void)
{
    static WCHAR section[16384];
    WCHAR ini[MAX_PATH], key[16], def[NAME_MAX + 1], name[NAME_MAX + 1];
    int id;

    _snwprintf_s(ini, MAX_PATH, _TRUNCATE, L"%snhlview_leagues.ini", g_dir);
    for (id = FIRST_NEW_LEAGUE; id <= LAST_NEW_LEAGUE; id++) {
        LeagueSetup *lg = &g_leagues[id - FIRST_NEW_LEAGUE];
        WCHAR *line;
        BOOL have_conference = FALSE;

        _snwprintf_s(key, 16, _TRUNCATE, L"%d", id);
        GetPrivateProfileStringW(L"leagues", key, default_name(id, def), name, NAME_MAX + 1, ini);
        lg->name = new_delphi_string(*trim(name) ? trim(name) : default_name(id, def));

        _snwprintf_s(key, 16, _TRUNCATE, L"league %d", id);
        section[0] = section[1] = 0;
        GetPrivateProfileSectionW(key, section, sizeof section / sizeof section[0], ini);
        for (line = section; *line; line += lstrlenW(line) + 1) {          /* "key=value\0key=value\0\0" */
            WCHAR buf[128], *eq, *k, *v, *num;
            BOOL is_conf;
            int part_id;

            lstrcpynW(buf, line, 128);
            if (buf[0] == L';' || buf[0] == L'#' || !(eq = wcschr(buf, L'=')))
                continue;
            *eq = 0;
            k = trim(buf);
            v = trim(eq + 1);
            if (wcschr(v, L';'))                                                /* comment after the name */
                *wcschr(v, L';') = 0, v = trim(v);
            if (!_wcsnicmp(k, L"conference", 10))
                is_conf = TRUE, num = k + 10;
            else if (!_wcsnicmp(k, L"division", 8))
                is_conf = FALSE, num = k + 8;
            else {
                log_line("[league %d] unknown line \"%ls\" - ignored", id, line);
                continue;
            }
            part_id = _wtoi(num);
            if (!*trim(num) || part_id < 0 || part_id > 63 || !*v) {
                log_line("[league %d] \"%ls\": needs an id 0-63 and a name - ignored", id, line);
                continue;
            }
            if (!is_conf && !have_conference) {
                log_line("[league %d] division %d comes before any conference - ignored", id, part_id);
                continue;
            }
            if (lg->part_count == MAX_PARTS) {
                log_line("[league %d] more than %d conferences + divisions - the rest ignored", id, MAX_PARTS);
                break;
            }
            have_conference |= is_conf;
            lg->parts[lg->part_count].is_conference = is_conf;
            lg->parts[lg->part_count].id = part_id;
            lg->parts[lg->part_count].name = new_delphi_string(v);
            lg->part_count++;
        }
        if (!lg->part_count) {                      /* the stock "User Custom" setup */
            lg->parts[0].is_conference = TRUE;
            lg->parts[1].is_conference = FALSE;
            lg->parts[0].id = lg->parts[1].id = 0x30;
            lg->parts[0].name = lg->parts[1].name = lg->name;
            lg->part_count = 2;
        } else {
            log_line("league %d \"%ls\": %d conference/division lines from the ini", id, lg->name, lg->part_count);
        }
    }
}

/* ---------------------------------------------------------------------------------------------------
 * Calling NHLView's own functions
 *
 * Delphi's "register" convention: the first three arguments go in EAX, EDX, ECX; any further ones are
 * pushed in order (first one first) and the called function removes them. Constructors take the class
 * in EAX and 1 in DL ("allocate a new object").
 * ------------------------------------------------------------------------------------------------- */
static DWORD delphi_call(DWORD fn, DWORD arg_eax, DWORD arg_edx, DWORD arg_ecx, const DWORD *stack_args, int count)
{
    DWORD result;
    __asm {
        mov     esi, stack_args
        mov     edi, count
        test    edi, edi
        jz      args_done
    push_next:
        push    dword ptr [esi]
        add     esi, 4
        dec     edi
        jnz     push_next
    args_done:
        mov     ebx, fn
        mov     eax, arg_eax
        mov     edx, arg_edx
        mov     ecx, arg_ecx
        call    ebx
        mov     result, eax
    }
    return result;
}

#define AT(rva)    ((DWORD)(g_base + (rva)))
#define CLASS(rva) (*(DWORD *)(g_base + (rva)))   /* read the class reference the stock code reads */

/* Adds league `id` the way the stock code adds "User Custom": for each conference, a division list
 * with its divisions, then the conference (type 4) built on that list; then the league (type 4) built
 * on the conference list, inserted at list position = id. The type numbers are the ones the stock
 * code passes for User Custom (division 5, conference 4, league 4 with extra value 30h). */
static void add_league(BYTE *owner, int id, const LeagueSetup *lg)
{
    DWORD conferences, obj;
    int i, j;

    conferences = delphi_call(AT(FN_CONFLIST_CREATE), CLASS(CLS_CONFLIST), 1, 0, NULL, 0);
    for (i = 0; i < lg->part_count; i = j) {
        const LeaguePart *conf = &lg->parts[i];
        DWORD divisions = delphi_call(AT(FN_DIVLIST_CREATE), CLASS(CLS_DIVLIST), 1, 0, NULL, 0);
        for (j = i + 1; j < lg->part_count && !lg->parts[j].is_conference; j++) {   /* its divisions */
            DWORD args[] = { (DWORD)lg->parts[j].name, 5 };
            obj = delphi_call(AT(FN_DIV_CREATE), CLASS(CLS_DIV), 1, (DWORD)lg->parts[j].id, args, 2);
            delphi_call(AT(FN_LIST_ADD), divisions + 4, (DWORD)&obj, 0, NULL, 0);
        }
        {
            DWORD args[] = { (DWORD)conf->name, 4, divisions };
            obj = delphi_call(AT(FN_CONF_CREATE), CLASS(CLS_CONF), 1, (DWORD)conf->id, args, 3);
            delphi_call(AT(FN_LIST_ADD), conferences + 4, (DWORD)&obj, 0, NULL, 0);
        }
    }
    {
        DWORD args[] = { 0x30, (DWORD)lg->name, 4, conferences };
        DWORD league_list = *(DWORD *)(owner + OWNER_LEAGUE_LIST);
        obj = delphi_call(AT(FN_LEAGUE_CREATE), CLASS(CLS_LEAGUE), 1, (DWORD)id, args, 4);
        delphi_call(AT(FN_LIST_INSERT), league_list + 4, (DWORD)id, (DWORD)&obj, NULL, 0); /* at position = id */
    }
}

static int g_builds;

static void __cdecl add_new_leagues(BYTE *owner)
{
    int id;
    for (id = FIRST_NEW_LEAGUE; id <= LAST_NEW_LEAGUE; id++)
        add_league(owner, id, &g_leagues[id - FIRST_NEW_LEAGUE]);
    if (++g_builds <= 3)
        log_line("league list built: added leagues %d-%d", FIRST_NEW_LEAGUE, LAST_NEW_LEAGUE);
}

/* Replaces the stock "call TList.Insert" that adds EASHL: do that insert, then add ours.
 * The builder's registers are kept as they were (EDI = owner of the league list). */
static __declspec(naked) void hook_entry(void)
{
    __asm {
        call    dword ptr [g_fn_list_insert]
        pushad
        push    edi
        call    add_new_leagues
        add     esp, 4
        popad
        ret
    }
}

/* ---------------------------------------------------------------------------------------------------
 * Finding and patching the code
 * ------------------------------------------------------------------------------------------------- */
static BOOL readable(const BYTE *p, SIZE_T n)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
        return FALSE;
    return (const BYTE *)mi.BaseAddress + mi.RegionSize >= p + n;
}

static DWORD call_target(const BYTE *call)      /* E8 rel32 -> absolute target */
{
    return (DWORD)(call + 5) + *(const LONG *)(call + 1);
}

/* TRUE when the unpacked (and relocated) NHLView code we expect is in memory */
static BOOL code_ready(void)
{
    const BYTE *site = g_base + SITE_EASHL_INSERT, *uc = g_base + SITE_USER_CUSTOM;
    if (!readable(site, 10) || !readable(uc, 14))
        return FALSE;
    if (site[0] != 0xBA || *(const DWORD *)(site + 1) != 0x0F || site[5] != 0xE8 || call_target(site + 5) != AT(FN_LIST_INSERT))
        return FALSE;
    return uc[0] == 0xB1 && uc[1] == 0x0D && uc[2] == 0xB2 && uc[3] == 0x01 && uc[4] == 0xA1 &&
           *(const DWORD *)(uc + 5) == AT(CLS_LEAGUE) && uc[9] == 0xE8 && call_target(uc + 9) == AT(FN_LEAGUE_CREATE);
}

static BOOL already_hooked(void)
{
    const BYTE *call = g_base + SITE_EASHL_INSERT + 5;
    return readable(call, 5) && call[0] == 0xE8 && call_target(call) == (DWORD)hook_entry;
}

static void try_patch(const char *when)
{
    BYTE *call = g_base + SITE_EASHL_INSERT + 5;
    DWORD old;

    if (g_patched)
        return;
    if (already_hooked()) {
        g_patched = TRUE;
        return;
    }
    if (!code_ready()) {
        log_line("%s: this nhlviewng.exe is not the build this patch knows (2022-11-12) - left unchanged", when);
        g_patched = TRUE;   /* don't try again */
        return;
    }
    g_fn_list_insert = AT(FN_LIST_INSERT);
    VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old);
    *(LONG *)(call + 1) = (LONG)((DWORD)hook_entry - (DWORD)(call + 5));
    VirtualProtect(call, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    g_patched = TRUE;
    log_line("%s: patched (nhlviewng.exe at %p); leagues %d-%d will be added", when, g_base,
             FIRST_NEW_LEAGUE, LAST_NEW_LEAGUE);
}

/* ---------------------------------------------------------------------------------------------------
 * Waiting for UPX: catch its lookup of CreateWindowExW
 * ------------------------------------------------------------------------------------------------- */
typedef FARPROC (WINAPI *GetProcAddress_t)(HMODULE, LPCSTR);
typedef HWND (WINAPI *CreateWindowExW_t)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static GetProcAddress_t g_real_GetProcAddress;
static CreateWindowExW_t g_real_CreateWindowExW;

static HWND WINAPI my_CreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR title, DWORD style, int x, int y, int w, int h,
                                      HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    if (!g_patched)
        try_patch("first window");
    return g_real_CreateWindowExW(ex, cls, title, style, x, y, w, h, parent, menu, inst, param);
}

static FARPROC WINAPI my_GetProcAddress(HMODULE module, LPCSTR name)
{
    FARPROC fn = g_real_GetProcAddress(module, name);
    if (fn && HIWORD((DWORD)name) && !g_real_CreateWindowExW && lstrcmpA(name, "CreateWindowExW") == 0) {
        g_real_CreateWindowExW = (CreateWindowExW_t)fn;
        return (FARPROC)my_CreateWindowExW;
    }
    return fn;
}

/* Point every import slot of nhlviewng.exe that holds kernel32!GetProcAddress at my_GetProcAddress. */
static int hook_get_proc_address(void)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(g_base + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *imp;
    DWORD real = (DWORD)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcAddress");
    int hooked = 0;

    g_real_GetProcAddress = (GetProcAddress_t)real;
    if (!dir->VirtualAddress)
        return 0;
    for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(g_base + dir->VirtualAddress); imp->Name; imp++) {
        DWORD *slot;
        for (slot = (DWORD *)(g_base + imp->FirstThunk); *slot; slot++) {
            if (*slot == real) {
                DWORD old;
                VirtualProtect(slot, 4, PAGE_READWRITE, &old);
                *slot = (DWORD)my_GetProcAddress;
                VirtualProtect(slot, 4, old, &old);
                hooked++;
            }
        }
    }
    return hooked;
}

/* ---------------------------------------------------------------------------------------------------
 * version.dll pass-through: every export jumps to the same function in the real system version.dll
 * ------------------------------------------------------------------------------------------------- */
static const char *const g_export_names[] = {
    "GetFileVersionInfoA", "GetFileVersionInfoByHandle", "GetFileVersionInfoExA", "GetFileVersionInfoExW",
    "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeExA", "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW",
    "GetFileVersionInfoW", "VerFindFileA", "VerFindFileW", "VerInstallFileA", "VerInstallFileW",
    "VerLanguageNameA", "VerLanguageNameW", "VerQueryValueA", "VerQueryValueW",
};
#define EXPORT_COUNT (sizeof g_export_names / sizeof g_export_names[0])
static FARPROC g_real[EXPORT_COUNT];

static void load_real_version_dll(void)
{
    WCHAR path[MAX_PATH];
    HMODULE real;
    UINT n = GetSystemDirectoryW(path, MAX_PATH);   /* SysWOW64 for this 32-bit program */
    int i;

    _snwprintf_s(path + n, MAX_PATH - n, _TRUNCATE, L"\\version.dll");
    real = LoadLibraryW(path);
    if (!real) {
        log_line("could not load the system version.dll (%lu)", GetLastError());
        return;
    }
    for (i = 0; i < (int)EXPORT_COUNT; i++)
        g_real[i] = GetProcAddress(real, g_export_names[i]);
}

#define PASS(i, name) __declspec(naked) void pass_##name(void) { __asm { jmp dword ptr [g_real + i * 4] } }
PASS(0, GetFileVersionInfoA)       PASS(1, GetFileVersionInfoByHandle) PASS(2, GetFileVersionInfoExA)
PASS(3, GetFileVersionInfoExW)     PASS(4, GetFileVersionInfoSizeA)    PASS(5, GetFileVersionInfoSizeExA)
PASS(6, GetFileVersionInfoSizeExW) PASS(7, GetFileVersionInfoSizeW)    PASS(8, GetFileVersionInfoW)
PASS(9, VerFindFileA)              PASS(10, VerFindFileW)              PASS(11, VerInstallFileA)
PASS(12, VerInstallFileW)          PASS(13, VerLanguageNameA)          PASS(14, VerLanguageNameW)
PASS(15, VerQueryValueA)           PASS(16, VerQueryValueW)

/* ---------------------------------------------------------------------------------------------------
 * Entry
 * ------------------------------------------------------------------------------------------------- */
BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        WCHAR exe[MAX_PATH], *slash;
        DisableThreadLibraryCalls(self);
        g_base = (BYTE *)GetModuleHandleW(NULL);
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        lstrcpynW(g_dir, exe, MAX_PATH);
        slash = wcsrchr(g_dir, L'\\');
        if (slash)
            slash[1] = 0;
        load_real_version_dll();
        load_setup();
        log_line("nhlview_leagues loaded into %ls", exe);
        if (code_ready()) {
            try_patch("startup (unpacked exe)");
        } else {
            int n = hook_get_proc_address();
            log_line("program still packed: waiting for it to start (%d import slot%s watched)", n, n == 1 ? "" : "s");
            if (!n)
                log_line("no GetProcAddress import found - leagues 16-31 will NOT be added");
        }
    }
    return TRUE;
}
