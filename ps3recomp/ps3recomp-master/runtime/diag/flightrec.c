/* Flight recorder, see flightrec.h. */
#include "flightrec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>

volatile int g_frec_on = 1;

#define FREC_RING   131072u         /* events per thread, power of two (SPU threads: ~3 s in a match) */
#define FREC_MASK   (FREC_RING - 1u)
#define FREC_RINGS  32              /* threads that get a ring; later ones are not recorded */
#define FREC_DEDUP  8               /* a repeat of one of the last N events is only counted */
#define FREC_WINDOW_MS 8000.0       /* how far back a file reaches */
#define FREC_FILES  4               /* files per run */

typedef struct {
    uint64_t t, t_last;             /* TSC of the first and the last repeat */
    const char* what;
    const char* note;
    uint32_t a, b, c, d, x, rep;
} frec_ev;

typedef struct {
    frec_ev ev[FREC_RING];
    volatile uint64_t n;            /* events written; ev[(n-1) & FREC_MASK] is the newest */
    uint32_t tid;
    const char* name;
} frec_ring;

static frec_ring* volatile s_rings[FREC_RINGS];
static volatile LONG s_nrings;
static __declspec(thread) frec_ring* t_ring;
static __declspec(thread) int t_ring_none;      /* 1 = this thread came after the last ring */

static uint64_t s_tsc0, s_qpc0;
static LARGE_INTEGER s_qpf;
static volatile LONG s_init_state;              /* 0 none, 1 running, 2 done */
static volatile LONG s_frames;                  /* frames presented (frec_present) */
static DWORD WINAPI frec_watch(LPVOID arg);

static void frec_init(void)
{
    if (s_init_state == 2) return;
    if (InterlockedCompareExchange(&s_init_state, 1, 0) == 0) {
        const char* e = getenv("NHL_FLIGHTREC");
        if (e && *e == '0') g_frec_on = 0;
        QueryPerformanceFrequency(&s_qpf);
        LARGE_INTEGER q; QueryPerformanceCounter(&q);
        s_qpc0 = (uint64_t)q.QuadPart; s_tsc0 = __rdtsc();
        InterlockedExchange(&s_init_state, 2);
        if (g_frec_on) CreateThread(NULL, 256u * 1024, frec_watch, NULL, 0, NULL);
    } else {
        while (s_init_state != 2) YieldProcessor();
    }
}

/* TSC ticks per millisecond, measured against QPC over the run so far. */
static double frec_tsc_per_ms(void)
{
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    const uint64_t tsc = __rdtsc();
    const double ms = (double)((uint64_t)q.QuadPart - s_qpc0) * 1000.0 / (double)s_qpf.QuadPart;
    if (ms < 1.0) return 3.0e6;      /* too early to measure: assume 3 GHz */
    return (double)(tsc - s_tsc0) / ms;
}

static frec_ring* frec_my_ring(void)
{
    if (t_ring) return t_ring;
    if (t_ring_none) return NULL;
    frec_init();
    if (!g_frec_on) return NULL;
    const LONG i = InterlockedIncrement(&s_nrings) - 1;
    if (i >= FREC_RINGS) { t_ring_none = 1; return NULL; }
    frec_ring* r = (frec_ring*)VirtualAlloc(NULL, sizeof(frec_ring), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!r) { t_ring_none = 1; return NULL; }
    r->tid = GetCurrentThreadId();
    s_rings[i] = r;
    t_ring = r;
    return r;
}

void frec_thread_name(const char* name)
{
    frec_ring* r = frec_my_ring();
    if (r) r->name = name;
}

void frec_add_slow(const char* what, const char* note,
                   uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t x)
{
    frec_ring* r = frec_my_ring();
    if (!r) return;
    const uint64_t now = __rdtsc();
    const uint64_t n = r->n;
    for (uint64_t k = 1; k <= FREC_DEDUP && k <= n; k++) {
        frec_ev* p = &r->ev[(n - k) & FREC_MASK];
        if (p->what == what && p->note == note && p->a == a && p->b == b &&
            p->c == c && p->d == d && p->x == x) {
            p->rep++; p->t_last = now;
            return;
        }
    }
    frec_ev* e = &r->ev[n & FREC_MASK];
    e->t = now; e->t_last = now; e->what = what; e->note = note;
    e->a = a; e->b = b; e->c = c; e->d = d; e->x = x; e->rep = 0;
    r->n = n + 1;
}

/* ---- snapshot and output ------------------------------------------------- */

static SRWLOCK s_out_lock = SRWLOCK_INIT;
static frec_ev* s_snap;                         /* s_snap_cap * FREC_RING events */
static int s_snap_cap;
static uint64_t s_snap_n[FREC_RINGS];
static uint32_t s_snap_tid[FREC_RINGS];
static const char* s_snap_name[FREC_RINGS];
static int s_snap_nr;
static uint64_t s_snap_tsc;
static int s_files;
static uint64_t s_trigger_tsc;                  /* when frec_trigger asked for the file */

/* Caller holds s_out_lock. */
static void frec_snapshot(void)
{
    LONG nr = s_nrings; if (nr > FREC_RINGS) nr = FREC_RINGS;
    if (!s_snap || s_snap_cap < nr) {   /* room for the rings that exist, plus a few */
        if (s_snap) VirtualFree(s_snap, 0, MEM_RELEASE);
        s_snap_cap = nr + 4 > FREC_RINGS ? FREC_RINGS : nr + 4;
        s_snap = (frec_ev*)VirtualAlloc(NULL, sizeof(frec_ev) * FREC_RING * (size_t)s_snap_cap,
                                        MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!s_snap) { s_snap_cap = 0; s_snap_nr = 0; return; }
    }
    s_snap_tsc = __rdtsc();
    s_snap_nr = 0;
    /* Pause recording while copying: on a slow machine the SPU threads lapped their rings
     * during the copy, and the oldest part of the snapshot was newer events. */
    const int was_on = g_frec_on;
    g_frec_on = 0;
    Sleep(1);   /* let writers that already passed the check finish their slot */
    for (LONG i = 0; i < nr; i++) {
        frec_ring* r = s_rings[i];
        if (!r) continue;
        const int k = s_snap_nr++;
        s_snap_n[k] = r->n;
        s_snap_tid[k] = r->tid;
        s_snap_name[k] = r->name;
        memcpy(&s_snap[(size_t)k * FREC_RING], r->ev, sizeof r->ev);
    }
    g_frec_on = was_on;
}

static const char* const s_legend =
    "# Times are ms before the snapshot. T = host thread (named where known). xN = the event\n"
    "# happened N times in a row (or alternating with the line before), the last time at 'last'.\n"
    "# present        a=frames presented so far\n"
    "# drain          note=why the pass stopped  a=get before  b=get after  c=put\n"
    "# jump/call      a=from io  b=to io  c=put\n"
    "# ret            a=from io  b=back to io  c=put\n"
    "# call0-wait     a=io of an unfilled CALL slot (CALL 0)  b=put  (the drain waits there)\n"
    "# call0-filled   a=io of the slot  b=its target now  c=ms waited\n"
    "# flipword       a=io  b=word  c=put\n"
    "# posflip        note=late or -  a=queued io  b=put  c=buffer\n"
    "# label          a=label offset  b=value  c=get io  d=method/path\n"
    "# sema-acq-early a=label ea  b=wanted  c=value it had  d=get io  (ACQUIRE passed before its value was written)\n"
    "# resync         note=why  a=get  b=put\n"
    "# ring-wrap      a=begin ea  b=current ea  c=put  d=get\n"
    "# fence-wait     a=label ea  b=wanted  c=value it has  d=guest lr  (PPU polls a label)\n"
    "# gfxerr         a=get  b=put  c=label 64  (the game declared the GPU failed)\n"
    "# dma-get/put    a=ea  b=ls address  c=size  d=pc<<8|cmd  x=spu\n"
    "# getllar/putllc/putlluc  a=ea  b=ls address  c=first word (memory for getllar, LS for puts)  d=pc  x=spu\n"
    "# job            a=code image  b=ls address  c=image source ea  x=spu  (job entered at +0x30)\n";

/* Caller holds s_out_lock. */
static void frec_write(const char* reason)
{
    if (!s_snap || !s_snap_nr || s_files >= FREC_FILES) return;
    s_files++;

    char dir[MAX_PATH]; DWORD len = GetModuleFileNameA(NULL, dir, MAX_PATH);
    while (len && dir[len - 1] != '\\' && dir[len - 1] != '/') len--;
    dir[len] = 0;
    strncat(dir, "logs", MAX_PATH - strlen(dir) - 1);
    CreateDirectoryA(dir, NULL);
    SYSTEMTIME st; GetLocalTime(&st);
    char path[MAX_PATH + 64];
    snprintf(path, sizeof path, "%s\\flightrec_%04u%02u%02u_%02u%02u%02u_%s.log", dir,
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, reason);
    FILE* f = fopen(path, "w");
    if (!f) { fprintf(stderr, "[FLIGHTREC] cannot write %s%c", path, 10); return; }
    setvbuf(f, NULL, _IOFBF, 1 << 20);

    const double per_ms = frec_tsc_per_ms();
    const uint64_t window = (uint64_t)(FREC_WINDOW_MS * per_ms);
    const uint64_t t_min = s_snap_tsc > window ? s_snap_tsc - window : 0;

    fprintf(f, "# flight recorder: %s, %d threads, last %.0f ms before the snapshot\n",
            reason, s_snap_nr, FREC_WINDOW_MS);
    if (s_trigger_tsc > s_snap_tsc)
        fprintf(f, "# the snapshot is from a stall in progress; '%s' came %.1f ms after it\n",
                reason, (double)(s_trigger_tsc - s_snap_tsc) / per_ms);
    fputs(s_legend, f);
    for (int k = 0; k < s_snap_nr; k++) {
        const uint64_t n = s_snap_n[k];
        fprintf(f, "# T%-2d tid %5u %-6s %llu events%s\n", k, s_snap_tid[k],
                s_snap_name[k] ? s_snap_name[k] : "", (unsigned long long)n,
                n > FREC_RING ? " (ring full: older ones are gone)" : "");
    }

    /* Merge the rings oldest first. Each ring is in time order except for the repeat
     * counting, which keeps an entry's first time. */
    uint64_t pos[FREC_RINGS], end[FREC_RINGS];
    for (int k = 0; k < s_snap_nr; k++) {
        end[k] = s_snap_n[k];
        pos[k] = end[k] > FREC_RING ? end[k] - FREC_RING : 0;
        /* the oldest slots may have been overwritten while the ring was copied */
        if (end[k] > FREC_RING) pos[k] += 64;
        while (pos[k] < end[k] && s_snap[(size_t)k * FREC_RING + (pos[k] & FREC_MASK)].t < t_min) pos[k]++;
    }
    unsigned long long lines = 0;
    for (;;) {
        int best = -1; uint64_t bt = 0;
        for (int k = 0; k < s_snap_nr; k++) {
            if (pos[k] >= end[k]) continue;
            const uint64_t t = s_snap[(size_t)k * FREC_RING + (pos[k] & FREC_MASK)].t;
            if (best < 0 || t < bt) { best = k; bt = t; }
        }
        if (best < 0) break;
        const frec_ev* e = &s_snap[(size_t)best * FREC_RING + (pos[best] & FREC_MASK)];
        pos[best]++;
        if (!e->what) continue;
        const double ms = -((double)(int64_t)(s_snap_tsc - e->t)) / per_ms;
        char tn[24];
        if (s_snap_name[best]) snprintf(tn, sizeof tn, "%s", s_snap_name[best]);
        else snprintf(tn, sizeof tn, "T%d", best);
        fprintf(f, "%11.3f %-6s %-14s a=%08X b=%08X c=%08X d=%08X x=%04X", ms, tn, e->what,
                e->a, e->b, e->c, e->d, e->x);
        if (e->note) fprintf(f, " %s", e->note);
        if (e->rep) fprintf(f, "  x%u last %.3f", e->rep + 1,
                            -((double)(int64_t)(s_snap_tsc - e->t_last)) / per_ms);
        fputc('\n', f);
        lines++;
    }
    fclose(f);
    fprintf(stderr, "[FLIGHTREC] %s: %llu events written to %s%c", reason, lines, path, 10);
    fflush(stderr);
}

static uint32_t s_poll_frames;
static uint64_t s_poll_change;      /* TSC of the last new frame */
static int s_episode_snap, s_episode_written;

static const char* volatile s_request;   /* reason handed over by frec_request */

static void frec_poll(uint32_t frames)
{
    if (!g_frec_on || s_init_state != 2) return;
    { const char* rq = s_request;
      if (rq) { s_request = NULL; frec_trigger(rq); } }
    const uint64_t now = __rdtsc();
    static double per_ms = 0; static uint64_t per_ms_at = 0;
    if (!per_ms || now - per_ms_at > (uint64_t)(per_ms * 10000.0)) { per_ms = frec_tsc_per_ms(); per_ms_at = now; }

    { static int dump_at = -2; static int done = 0;
      if (dump_at == -2) { const char* e = getenv("NHL_FLIGHTREC_DUMP"); dump_at = e ? atoi(e) : -1; }
      if (dump_at >= 0 && !done && (double)(now - s_tsc0) / per_ms >= dump_at * 1000.0) {
          done = 1;
          AcquireSRWLockExclusive(&s_out_lock);
          frec_snapshot(); frec_write("manual");
          ReleaseSRWLockExclusive(&s_out_lock);
      } }

    if (frames != s_poll_frames || !s_poll_change) {
        s_poll_frames = frames; s_poll_change = now;
        s_episode_snap = 0; s_episode_written = 0;
        return;
    }
    if (!frames) return;                          /* nothing shown yet: still booting */
    const double still = (double)(now - s_poll_change) / per_ms;
    if (still >= 700.0 && !s_episode_snap) {
        AcquireSRWLockExclusive(&s_out_lock);
        if (!s_episode_snap) { frec_snapshot(); s_episode_snap = 1; }
        ReleaseSRWLockExclusive(&s_out_lock);
    }
    if (still >= 3000.0 && s_episode_snap && !s_episode_written) {
        AcquireSRWLockExclusive(&s_out_lock);
        if (!s_episode_written) { s_episode_written = 1; frec_write("stall"); }
        ReleaseSRWLockExclusive(&s_out_lock);
    }
}

void frec_present(void)
{
    const LONG n = InterlockedIncrement(&s_frames);
    frec_add("present", NULL, (uint32_t)n, 0, 0, 0, 0);
}

static DWORD WINAPI frec_watch(LPVOID arg)
{
    (void)arg;
    for (;;) { Sleep(10); frec_poll((uint32_t)s_frames); }
    return 0;
}

void frec_trigger(const char* reason)
{
    if (!g_frec_on) return;
    frec_init();
    const uint64_t now = __rdtsc();
    AcquireSRWLockExclusive(&s_out_lock);
    if (s_episode_snap && !s_episode_written) s_episode_written = 1;   /* the stall's snapshot reaches further back */
    else frec_snapshot();
    s_trigger_tsc = now;
    frec_write(reason);
    s_trigger_tsc = 0;
    ReleaseSRWLockExclusive(&s_out_lock);
}

void frec_request(const char* reason)
{
    if (!g_frec_on) return;
    frec_init();
    s_request = reason;
}

#else  /* !_WIN32: recording is Windows only for now */

volatile int g_frec_on = 0;
void frec_add_slow(const char* what, const char* note,
                   uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t x)
{ (void)what; (void)note; (void)a; (void)b; (void)c; (void)d; (void)x; }
void frec_thread_name(const char* name) { (void)name; }
void frec_present(void) {}
void frec_trigger(const char* reason) { (void)reason; }
void frec_request(const char* reason) { (void)reason; }

#endif

