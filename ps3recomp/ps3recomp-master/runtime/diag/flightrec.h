/* Flight recorder: the last seconds of the events a hang is made of, kept in memory
 * all the time and written to logs/flightrec_*.log when the game stops presenting or
 * reports a GPU failure.
 *
 * A hang only shows where something waits; what went wrong happened before. Probes
 * written for one suspicion at a time each needed their own build and their own test
 * run. This keeps the history that every such probe was after (RSX command ring, labels,
 * fence waits, SPU jobs and DMA) so each hang brings its own.
 *
 * Every thread writes its own ring (no locks, no shared counters on the hot path). An
 * event that repeats one of the eight before it in the same ring is counted there instead
 * of taking a new slot, so a polling or spinning thread cannot push out its own history.
 *
 * NHL_FLIGHTREC=0 turns it off. NHL_FLIGHTREC_DUMP=<s> also writes one file <s> seconds
 * after start (to check the output). */
#ifndef FLIGHTREC_H
#define FLIGHTREC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern volatile int g_frec_on;

void frec_add_slow(const char* what, const char* note,
                   uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t x);

/* `what` and `note` must be string literals or other strings that live for the whole run. */
static inline void frec_add(const char* what, const char* note,
                            uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t x)
{
    if (g_frec_on) frec_add_slow(what, note, a, b, c, d, x);
}

/* Name the calling thread's ring in the output ("rsx", "spu", ...). */
void frec_thread_name(const char* name);

/* Called once per presented frame. A watcher thread takes a snapshot after 0.7 s without a
 * new frame and writes it once the stall has lasted 3 s (only after the first frame). */
void frec_present(void);

/* Write the history now (e.g. the game reported a GPU failure). Uses the snapshot of a
 * stall in progress when there is one, since that one reaches further back. */
void frec_trigger(const char* reason);
/* Like frec_trigger, but the watcher thread takes the snapshot and writes the file (within
 * ~10 ms), so the caller is not held up. For threads that must keep running, like the drain. */
void frec_request(const char* reason);

#ifdef __cplusplus
}
#endif

#endif /* FLIGHTREC_H */
