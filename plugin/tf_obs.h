/* Twelve Frames plugin: what a fight looks like, read out of the running game (SPDX: GPL-3.0-or-later; written with AI).
 * Reads only: no game state is written, no random number is drawn. Game version 13.0.5. Observation schema 1. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct TfHost {
    uint64_t (*symbol)(const char *name);          /* guest address of an exported name, 0: none (rt_symbol / HookApi.address) */
    void (*call)(void *cpu, uint64_t address);     /* call a game function on this context (rt_call / HookApi.call) */
    uint64_t membase;                              /* host = guest + membase (RT_MEMBASE; 0 but on macOS) */
    void (*log)(const char *line);                 /* may be NULL */
    int (*readable)(uint64_t address, uint64_t size);   /* is that guest memory there? NULL: plain checks only (kernel_read64 will do) */
} TfHost;
typedef struct TfPhase {
    int ready, result;                             /* the fight is on (GO said) / the result screen */
    int stage, remaining, entries;                 /* stage id; the clock in game frames */
    int entry[2], kind[2], stock[2], cpu[2];       /* the first two entries, by entry number; kind -1: none */
    float damage[2];
    int winners, winner;                           /* on the result: how many share first place, the first of them */
} TfPhase;
typedef struct TfPad { uint64_t tag, reads; uint32_t buttons; int lx, ly, rx, ry; unsigned tl, tr, polls, mixed; } TfPad;
typedef struct TfTick {                            /* what the bridge itself knows (the rest is read from the game) */
    uint64_t iteration, episode, fight_frame, run_id, time_ns;
    unsigned sync_ports; int sync_faulted;
    uint64_t sync_timeouts, sync_waits, sync_wait_ns, ep_timeouts, ep_faulted_frames, ep_recoveries;
    uint64_t rejected, send_drops;
    int unpaced, fixed_step;
    TfPad pad[2];
} TfTick;
int  tf_obs_init(const TfHost *host);              /* 1: the game's functions are all there; 0: some are missing (named in the log) */
void tf_obs_phase(void *cpu, TfPhase *out);        /* on the game's thread, after the frame end */
int  tf_obs_json(void *cpu, const TfPhase *phase, const TfTick *tick, char *buf, int cap);   /* one datagram, its length */
#ifdef __cplusplus
}
#endif
