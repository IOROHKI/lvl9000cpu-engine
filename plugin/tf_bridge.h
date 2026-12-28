/* Twelve Frames plugin: UDP bridge, chunked bot inputs, pad injection, state.json, online guard.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Written with AI (Gemini), directed by the project's owner.
 *
 * One source set (tf_obs.c + tf_bridge.c) builds both:
 *   (a) as a native mod DLL/.dylib/.so against fighter_sdk/include/hook.h (-DTF_NATIVE_MOD), and
 *   (b) as a built-in runtime patch on OpenSmash v0.6.3 (-DTF_RUNTIME_BUILTIN).
 *
 * Without TF_PORT in the environment, the plugin does nothing at all. */
#pragma once
#include <stdint.h>
#include "tf_obs.h"

#ifdef __cplusplus
extern "C" {
#endif

/**/
#define TF_FRAME_END_ADDR 0x71038701e0ull
#define TF_FRAME_END_LR   0x710374812cull

/**/
#define TF_AI_CHUNK 2
#define TF_AI_PORTS 2

/* Initialize the bridge once. Without TF_PORT set and non-empty, returns 0 and does nothing.
 * On UDP bind failure: logs one line and returns 0 (never exits the game). */
int tf_bridge_init(const TfHost *host);

/* 1 when TF_PORT is configured, UDP socket is bound, and online guard is not active. */
int tf_bridge_active(void);

/* 1 when online guard currently silences the bridge. */
int tf_bridge_online(void);

/* Capture LR (c->x[30]) BEFORE FRAME_END runs (FRAME_HOOK_END `before`, or before orig in native mod). */
void tf_bridge_frame_before(void *cpu, const uint64_t args[8]);

/*


*/
void tf_bridge_frame(void *cpu, const uint64_t args[8]);

/*


*/
int tf_bridge_pad(uint32_t id, uint64_t *buttons, int32_t *lx, int32_t *ly,
                  int32_t *rx, int32_t *ry, int32_t *lt, int32_t *rt);

/*
*/
int tf_bridge_owns(uint32_t id);

/* Maps game npad slot `id` to physical controller slot (0..7) for hle_hid.c rb_slot_phys().
 * When port 1 (id 0) is bot-owned and port 2 (id 1) is human-owned and no physical pad is on slot 1,
 * game slot 1 maps to physical slot 0 so a single plugged-in controller + keyboard seamlessly drives player 2.
 * Returns >= 8 (invalid) for bot-owned slots so rumble never leaks onto the human's controller. */
uint32_t tf_bridge_phys(uint32_t id);

/* Optional runtime probes (wired by built-in runtime glue). */
void tf_bridge_set_pad_present(int (*fn)(uint32_t phys_slot));
void tf_bridge_set_runtime_probes(int (*ra_predicting)(void), int (*refresh_mult)(void));

/**/
/* Update phase ("booting"|"menus"|"loading"|"ready"|"fight"|"result"|"idle"|"online") and progress (0..1)
 * for state.json. Triggers an immediate atomic state.json write on the background writer thread. */
void tf_bridge_set_phase(const char *phase, double progress);

/* Register a per-tick callback invoked on the game's thread right after tf_obs_phase(). Returns 1 on success. */
typedef void (*TfFrameCb)(void *cpu, const TfPhase *phase);
int tf_bridge_on_frame(TfFrameCb fn);

/*
*/
void tf_bridge_set_menu_pad(uint32_t id, int on, uint32_t buttons,
                            int32_t lx, int32_t ly, int32_t rx, int32_t ry);

/*
*/
void tf_bridge_set_hold_owner(int external_holds_ready);

/**/
void tf_bridge_set_result_owner(int external_owns_result);
void tf_bridge_set_result(const char *winner, int player_stocks, int bot_stocks,
                          double player_damage_dealt, double bot_damage_dealt, double seconds);

/**/
/* Online guard: non-zero means online/LAN/quickplay/ranked/arena/spectating -> bridge goes completely silent
 * and reports phase="online". Wired via tf_bridge_set_guard() (or directly when built with -DTF_WITH_GUARD). */
void tf_bridge_set_guard(int (*fn)(void));
void tf_bridge_set_fight_observer(void (*fn)(int in_fight, int entries, int p0_cpu, int p1_cpu));

/**/
typedef struct TfWindowHooks {
    void (*on_phase)(const char *phase);
    int  (*paused)(void);
    void (*filter_human_buttons)(uint64_t *buttons);
} TfWindowHooks;
void tf_bridge_set_window_hooks(const TfWindowHooks *hooks);
/* Not 0 while the person has paused: state.json says "paused":true (asked once a second by the writer thread), so that nobody takes
 * the standing tick for a hang. */
void tf_bridge_set_paused_probe(int (*fn)(void));

/* ---- Diagnostics / testing ------------------------------------------------------------ */
typedef struct TfBridgeStats {
    uint64_t ticks;
    uint64_t rejected;
    uint64_t send_drops;
    uint64_t late_chunks;
    uint64_t held_frames;
    double last_tick_us;
    double max_tick_us;
    uint16_t bound_port;
} TfBridgeStats;
void tf_bridge_stats(TfBridgeStats *out);

/* Clean shutdown: stops background state.json thread, closes UDP socket, resets state (safe to call in tests). */
void tf_bridge_shutdown(void);

#ifdef __cplusplus
}
#endif
