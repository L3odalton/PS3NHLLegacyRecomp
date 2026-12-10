/* [NHL local patch #367] Microsoft's HLSL compiler under Wine / Proton.
 *
 * The backend turns every RSX program into HLSL and compiles it with D3DCompile. On Windows that
 * is Microsoft's d3dcompiler_47.dll. Under Wine / Proton (Steam Deck) the same import resolves
 * to Wine's builtin, which compiles with vkd3d-shader's HLSL front end, and that compiler gets
 * some of the game's shaders wrong. NHL 15 on the Deck: the jersey name / number glyph shaders
 * drew nothing (#364 / #365 only worked around parts of it). With Microsoft's compiler on the
 * Deck (Steam launch option WINEDLLOVERRIDES="d3dcompiler_47=n" and the DLL beside the exe)
 * the names and numbers show.
 *
 * So the game ships the Windows SDK's redistributable compiler (Redist\D3D\x64) beside the exe
 * as nhl_d3dcompiler_47.dll and loads it by full path. Wine has no builtin of that name, so it
 * always loads the real one: no launch option needed. If the file is missing (or
 * NHL_D3DCOMPILER=system), the linked import is used as before.
 *
 * Include after <d3dcompiler.h>. D3DCompile / D3DCreateBlob below this header go through the
 * loaded DLL. rsx_d3dc_native() = 1 when Microsoft's compiler is in use (always on Windows).
 * The backend keeps that compiler's cache in fxc_cache_ms.bin under Wine, so a Deck's old
 * fxc_cache.bin (vkd3d-shader output, same keys) is never reused.
 */
#ifndef RSX_D3DCOMPILER_LOAD_H
#define RSX_D3DCOMPILER_LOAD_H

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <d3dcompiler.h>

typedef HRESULT (WINAPI *rsx_pfn_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
                                              ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT,
                                              ID3DBlob**, ID3DBlob**);
typedef HRESULT (WINAPI *rsx_pfn_D3DCreateBlob)(SIZE_T, ID3DBlob**);

static rsx_pfn_D3DCompile    s_rsx_d3dc_compile;
static rsx_pfn_D3DCreateBlob s_rsx_d3dc_blob;
static int                   s_rsx_d3dc_native, s_rsx_d3dc_wine;
static INIT_ONCE             s_rsx_d3dc_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK rsx_d3dc_init(PINIT_ONCE once, PVOID param, PVOID* ctx)
{
    (void)once; (void)param; (void)ctx;
    s_rsx_d3dc_compile = D3DCompile;   /* the linked import: Microsoft's on Windows, Wine's builtin under Wine */
    s_rsx_d3dc_blob = D3DCreateBlob;
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    const int wine = nt && GetProcAddress(nt, "wine_get_version");
    s_rsx_d3dc_native = !wine;
    s_rsx_d3dc_wine = wine;
    const char* e = getenv("NHL_D3DCOMPILER");
    if (!(e && !_stricmp(e, "system"))) {
        wchar_t p[MAX_PATH + 32];
        DWORD n = GetModuleFileNameW(NULL, p, MAX_PATH);
        while (n > 0 && p[n - 1] != L'\\' && p[n - 1] != L'/') n--;
        if (n > 0) {
            wcscpy(p + n, L"nhl_d3dcompiler_47.dll");
            HMODULE m = LoadLibraryW(p);
            rsx_pfn_D3DCompile c = m ? (rsx_pfn_D3DCompile)(void*)GetProcAddress(m, "D3DCompile") : NULL;
            rsx_pfn_D3DCreateBlob b = m ? (rsx_pfn_D3DCreateBlob)(void*)GetProcAddress(m, "D3DCreateBlob") : NULL;
            if (c && b) {
                s_rsx_d3dc_compile = c;
                s_rsx_d3dc_blob = b;
                s_rsx_d3dc_native = 1;
                fprintf(stderr, "[D3DC] HLSL compiler: nhl_d3dcompiler_47.dll (Microsoft)%s (#367)\n",
                        wine ? ", under Wine" : "");
            } else {
                fprintf(stderr, "[D3DC] HLSL compiler: %s (nhl_d3dcompiler_47.dll %s) (#367)\n",
                        wine ? "Wine builtin (vkd3d-shader)" : "system d3dcompiler_47",
                        m ? "has no D3DCompile" : "not found");
            }
        }
    } else {
        fprintf(stderr, "[D3DC] HLSL compiler: %s (NHL_D3DCOMPILER=system) (#367)\n",
                wine ? "Wine builtin (vkd3d-shader)" : "system d3dcompiler_47");
    }
    fflush(stderr);
    return TRUE;
}

static inline void rsx_d3dc_load(void) { InitOnceExecuteOnce(&s_rsx_d3dc_once, rsx_d3dc_init, NULL, NULL); }
static inline int rsx_d3dc_native(void) { rsx_d3dc_load(); return s_rsx_d3dc_native; }
/* Microsoft's compiler running under Wine: its bytecode must not share a cache file with what
 * Wine's builtin compiled before (the cache is keyed by HLSL text, not by compiler). */
static inline int rsx_d3dc_ms_under_wine(void) { rsx_d3dc_load(); return s_rsx_d3dc_wine && s_rsx_d3dc_native; }

static inline HRESULT WINAPI rsx_D3DCompile(LPCVOID src, SIZE_T len, LPCSTR name, const D3D_SHADER_MACRO* defs,
                                     ID3DInclude* inc, LPCSTR entry, LPCSTR target, UINT f1, UINT f2,
                                     ID3DBlob** code, ID3DBlob** err)
{
    rsx_d3dc_load();
    return s_rsx_d3dc_compile(src, len, name, defs, inc, entry, target, f1, f2, code, err);
}

static inline HRESULT WINAPI rsx_D3DCreateBlob(SIZE_T size, ID3DBlob** blob)
{
    rsx_d3dc_load();
    return s_rsx_d3dc_blob(size, blob);
}

#define D3DCompile rsx_D3DCompile
#define D3DCreateBlob rsx_D3DCreateBlob

#endif
