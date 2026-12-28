/* Twelve Frames plugin: transport, CHN1 chunk scheduling, HID pad injection, state.json, online guard.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Written with AI (Gemini), directed by the project's owner.
 *
 * Build modes from this single source set (tf_obs.c + tf_bridge.c):
 *   1. Standalone library / unit test:   cc -O2 tf_obs.c tf_bridge.c test.c
 *   2. Native mod (hook.h DLL/.dylib):   cc -O2 -DTF_NATIVE_MOD -shared tf_obs.c tf_bridge.c -o tf_bridge.dylib/.dll
 *   3. OpenSmash runtime patch:          compiled inside runtime/ with -DTF_RUNTIME_BUILTIN (via hle_tf_bridge.c)
 */
#ifdef _WIN32
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
#else
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#endif

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tf_bridge.h"

/* ---- platform shims ------------------------------------------------------------------ */
#ifdef _WIN32
typedef SOCKET tf_sock_t;
typedef int tf_socklen_t;
#define TF_INVALID_SOCK INVALID_SOCKET
#define TF_WOULDBLOCK() (WSAGetLastError() == WSAEWOULDBLOCK)
#define TF_SELECT_NFDS(s) 0
#define TF_CLOSE_SOCK(s) closesocket(s)
typedef CRITICAL_SECTION tf_mutex_t;
static void tf_mutex_init(tf_mutex_t *m) { InitializeCriticalSection(m); }
static void tf_mutex_destroy(tf_mutex_t *m) { DeleteCriticalSection(m); }
static void tf_mutex_lock(tf_mutex_t *m) { EnterCriticalSection(m); }
static void tf_mutex_unlock(tf_mutex_t *m) { LeaveCriticalSection(m); }
static uint64_t tf_now_ns(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER t;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return (uint64_t)((double)t.QuadPart * 1e9 / (double)freq.QuadPart);
}
static int tf_pid(void) { return (int)GetCurrentProcessId(); }
static int tf_file_exists(const char *path) {
    return path && *path && GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}
static void tf_sleep_ms(unsigned ms) { Sleep(ms); }
static int tf_atomic_rename(const char *tmp, const char *dst) {
    return MoveFileExA(tmp, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}
#else
typedef int tf_sock_t;
typedef socklen_t tf_socklen_t;
#define TF_INVALID_SOCK (-1)
#define TF_WOULDBLOCK() (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
#define TF_SELECT_NFDS(s) ((s) + 1)
#define TF_CLOSE_SOCK(s) close(s)
typedef pthread_mutex_t tf_mutex_t;
static void tf_mutex_init(tf_mutex_t *m) { pthread_mutex_init(m, NULL); }
static void tf_mutex_destroy(tf_mutex_t *m) { pthread_mutex_destroy(m); }
static void tf_mutex_lock(tf_mutex_t *m) { pthread_mutex_lock(m); }
static void tf_mutex_unlock(tf_mutex_t *m) { pthread_mutex_unlock(m); }
static uint64_t tf_now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static int tf_pid(void) { return (int)getpid(); }
static int tf_file_exists(const char *path) {
    struct stat st;
    return path && *path && stat(path, &st) == 0;
}
static void tf_sleep_ms(unsigned ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)((ms % 1000u) * 1000000u);
    nanosleep(&ts, NULL);
}
static int tf_atomic_rename(const char *tmp, const char *dst) {
    return rename(tmp, dst) == 0;
}
#endif

/* Minimal guest register view matching recomp.h Cpu / hook.h Ctx: x[0..30], sp as x[31], v[0..31]. */
typedef struct { uint64_t x[32]; uint64_t v[32][2]; } TfCpu;

/**/
typedef struct {
    char magic[4];
    uint32_t reserved;
    uint64_t episode, based_on, sequence;
    uint32_t port, buttons;
    int16_t lx, ly, rx, ry;
} tf_ai_command;

typedef struct {
    uint32_t buttons;
    int16_t lx, ly, rx, ry;
} tf_ai_step;

typedef struct {
    char magic[4];
    uint32_t reserved;
    uint64_t episode, based_on, sequence;
    uint32_t port, count;
    tf_ai_step steps[TF_AI_CHUNK];
} tf_ai_chunk;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(tf_ai_command) == 48, "tf_ai_command must be 48 bytes");
_Static_assert(sizeof(tf_ai_step) == 12, "tf_ai_step must be 12 bytes");
_Static_assert(sizeof(tf_ai_chunk) == 40 + 12 * TF_AI_CHUNK, "tf_ai_chunk must be 64 bytes");
#endif

/**/
#ifdef TF_WITH_GUARD
int tf_guard_online_detected(void);
void tf_guard_note_fight(int in_fight, int entries, int p0_cpu, int p1_cpu);
#endif

static int (*g_guard_fn)(void);
static void (*g_fight_obs_fn)(int in_fight, int entries, int p0_cpu, int p1_cpu);
static int (*g_pad_present_fn)(uint32_t phys_slot);
static int (*g_ra_predicting_fn)(void);
static int (*g_refresh_mult_fn)(void);
static int (*g_paused_probe_fn)(void);
static TfWindowHooks g_win;

/* ---- core bridge state --------------------------------------------------------------- */
static TfHost g_host;
static volatile int g_on;
static volatile int g_online_silent;
static tf_sock_t g_sock = TF_INVALID_SOCK;
static uint16_t g_bound_port;
static struct sockaddr_in g_peer;
static int g_peer_set;
static uint64_t g_last_contact_ns;

/* Owned ports mask (default 1 = port 1 / id 0 is bot, port 2 / id 1 is human). */
static unsigned g_owned = 1u;
static unsigned g_sync_ports = 0u;
static unsigned g_wait_ms = 2u;    /* default <= 2 ms in game thread; TF_WAIT_MS overrides up to 50 ms */
static unsigned g_cfg_mode = 0u;

static uint64_t g_iteration, g_episode, g_fight_frame, g_run_id;
static uint64_t g_last_seq, g_bad, g_send_drops, g_late_chunks, g_held_frames;
static uint64_t g_sync_waits, g_sync_timeouts, g_sync_wait_ns;
static uint64_t g_sync_episode = (uint64_t)-1;
static uint64_t g_ep_timeouts, g_ep_faulted_frames, g_ep_recoveries, g_sync_recoveries;
static int g_sync_faulted, g_sync_recovering;
static volatile int g_was_ready, g_was_result, g_fight_on;

/* LR captured in tf_bridge_frame_before(), used in tf_bridge_frame(). */
static uint64_t g_frame_lr;
static int g_frame_lr_valid;

/* Logic-pass indicator for 120/240 Hz (rt_refresh_mult > 1): set when player 1 pad is polled. */
static volatile int g_p0_polled;

/* Chunks scheduled by CHN1, accessed only on the game's frame-end thread. */
static struct {
    int count, next;
    uint64_t episode, based_on, sequence;
    tf_ai_step steps[TF_AI_CHUNK];
} g_chunks[TF_AI_PORTS];

/* Pad state shared between frame-end thread and HID poll thread(s). */
static tf_mutex_t g_pad_lock;
static int g_pad_lock_init;

static struct {
    int on;
    int hold_left;   /* ticks remaining to hold last step after a plan runs out (up to 2 ticks, then neutral) */
    uint64_t tag;
    uint32_t buttons;
    int32_t lx, ly, rx, ry;
    uint64_t read_tag, reads;
} g_pad[TF_AI_PORTS];

static struct {
    int on;
    uint32_t buttons;
    int32_t lx, ly, rx, ry;
} g_menu_pad[TF_AI_PORTS];

static struct {
    uint32_t buttons;
    int32_t lx, ly, rx, ry;
    uint32_t tl, tr;
    uint32_t polls, mixed;
} g_padseen[TF_AI_PORTS];

/**/
#define TF_MAX_FRAME_CBS 8
static TfFrameCb g_frame_cbs[TF_MAX_FRAME_CBS];
static int g_frame_cb_count;
static int g_external_hold;
static int g_external_result;

/* Environment paths (Contract B). */
static char g_state_path[1024];
static char g_go_path[1024];
static char g_order_path[1024];

/* Result tracking across a match for state.json (Contract B). */
static struct {
    int active;
    int bot_idx, player_idx;
    int prev_valid;
    int prev_stock[2];
    float prev_dmg[2];
    int bot_stocks, player_stocks;
    double bot_dmg_dealt, player_dmg_dealt;
    uint64_t fight_ticks;
    char winner[16];     /* "player", "bot", "none" */
    int result_emitted;
} g_res;

/**/
static double g_last_tick_us, g_max_tick_us;

/* Observation JSON buffer (24 KB: holds full fight obs + weapons + floors + items). */
static char g_obs_buf[24576];

/* ---- state.json background writer (zero disk I/O on the game's fight thread) --------- */
typedef struct {
    char phase[24];
    double progress;
    uint64_t tick;
    int pid;
    char winner[16];
    int player_stocks, bot_stocks;
    double player_damage_dealt, bot_damage_dealt, seconds;
    uint64_t seq;
} TfStateSnap;

static tf_mutex_t g_state_lock;
static int g_state_lock_init;
static TfStateSnap g_state_snap;
static volatile int g_state_run;
static uint64_t g_state_written_seq;
#ifdef _WIN32
static HANDLE g_state_ev;
static HANDLE g_state_thr;
#else
static pthread_cond_t g_state_cv;
static pthread_t g_state_thr;
static int g_state_thr_started;
#endif

static void tf_logf(const char *fmt, ...) {
    char line[400];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    if (g_host.log) g_host.log(line);
    else { fprintf(stderr, "%s\n", line); fflush(stderr); }
}

static void state_write_file(const TfStateSnap *s) {
    if (!g_state_path[0]) return;
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp.%d", g_state_path, s->pid);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    fprintf(f,
        "{\"phase\":\"%s\",\"progress\":%.4f,\"tick\":%llu,\"pid\":%d,\"paused\":%s,"
        "\"result\":{\"winner\":\"%s\",\"player_stocks\":%d,\"bot_stocks\":%d,"
        "\"player_damage_dealt\":%.2f,\"bot_damage_dealt\":%.2f,\"seconds\":%.2f}}\n",
        s->phase, s->progress, (unsigned long long)s->tick, s->pid,
        g_paused_probe_fn && g_paused_probe_fn() ? "true" : "false",   /* our pause sheet is open: the tick stands still on purpose */
        s->winner, s->player_stocks, s->bot_stocks,
        s->player_damage_dealt, s->bot_damage_dealt, s->seconds);
    fclose(f);
    if (!tf_atomic_rename(tmp, g_state_path)) remove(tmp);
}

static void state_publish(const char *phase, double progress, int force_wake) {
    if (!g_state_lock_init) return;
    int changed = 0;
    tf_mutex_lock(&g_state_lock);
    if (phase && *phase && strcmp(g_state_snap.phase, phase) != 0) {
        snprintf(g_state_snap.phase, sizeof g_state_snap.phase, "%s", phase);
        changed = 1;
    }
    if (progress >= 0.0) {
        double clamped = progress > 1.0 ? 1.0 : progress;
        if (fabs(g_state_snap.progress - clamped) > 1e-4) {
            g_state_snap.progress = clamped;
            changed = 1;
        }
    }
    g_state_snap.tick = g_iteration;
    g_state_snap.pid = tf_pid();
    snprintf(g_state_snap.winner, sizeof g_state_snap.winner, "%s", g_res.winner[0] ? g_res.winner : "none");
    g_state_snap.player_stocks = g_res.player_stocks;
    g_state_snap.bot_stocks = g_res.bot_stocks;
    g_state_snap.player_damage_dealt = g_res.player_dmg_dealt;
    g_state_snap.bot_damage_dealt = g_res.bot_dmg_dealt;
    g_state_snap.seconds = (double)g_res.fight_ticks / 60.0;
    if (changed || force_wake) {
        g_state_snap.seq++;
#ifdef _WIN32
        if (g_state_ev) SetEvent(g_state_ev);
#else
        if (g_state_thr_started) pthread_cond_signal(&g_state_cv);
#endif
    }
    tf_mutex_unlock(&g_state_lock);
    if (changed && g_win.on_phase) g_win.on_phase(g_state_snap.phase);
}

#ifdef _WIN32
static unsigned __stdcall state_writer_thread(void *unused) {
    (void)unused;
    while (g_state_run) {
        TfStateSnap snap;
        tf_mutex_lock(&g_state_lock);
        snap = g_state_snap;
        tf_mutex_unlock(&g_state_lock);
        state_write_file(&snap);
        g_state_written_seq = snap.seq;
        WaitForSingleObject(g_state_ev, 950);
    }
    /* Final flush before exiting. */
    TfStateSnap snap;
    tf_mutex_lock(&g_state_lock);
    snap = g_state_snap;
    tf_mutex_unlock(&g_state_lock);
    if (snap.seq != g_state_written_seq) state_write_file(&snap);
    return 0;
}
#else
static void *state_writer_thread(void *unused) {
    (void)unused;
    while (g_state_run) {
        TfStateSnap snap;
        tf_mutex_lock(&g_state_lock);
        snap = g_state_snap;
        tf_mutex_unlock(&g_state_lock);
        state_write_file(&snap);
        g_state_written_seq = snap.seq;

        tf_mutex_lock(&g_state_lock);
        if (g_state_run && g_state_snap.seq == g_state_written_seq) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 950000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&g_state_cv, &g_state_lock, &ts);
        }
        tf_mutex_unlock(&g_state_lock);
    }
    TfStateSnap snap;
    tf_mutex_lock(&g_state_lock);
    snap = g_state_snap;
    tf_mutex_unlock(&g_state_lock);
    if (snap.seq != g_state_written_seq) state_write_file(&snap);
    return NULL;
}
#endif

static void state_writer_start(void) {
    if (!g_state_path[0]) return;
    g_state_run = 1;
#ifdef _WIN32
    g_state_ev = CreateEventA(NULL, FALSE, TRUE, NULL);
    g_state_thr = (HANDLE)_beginthreadex(NULL, 0, state_writer_thread, NULL, 0, NULL);
#else
    pthread_cond_init(&g_state_cv, NULL);
    if (pthread_create(&g_state_thr, NULL, state_writer_thread, NULL) == 0)
        g_state_thr_started = 1;
#endif
}

static void state_writer_stop(void) {
    if (!g_state_run) return;
    g_state_run = 0;
#ifdef _WIN32
    if (g_state_ev) SetEvent(g_state_ev);
    if (g_state_thr) { WaitForSingleObject(g_state_thr, 2000); CloseHandle(g_state_thr); g_state_thr = NULL; }
    if (g_state_ev) { CloseHandle(g_state_ev); g_state_ev = NULL; }
#else
    if (g_state_thr_started) {
        tf_mutex_lock(&g_state_lock);
        pthread_cond_signal(&g_state_cv);
        tf_mutex_unlock(&g_state_lock);
        pthread_join(g_state_thr, NULL);
        pthread_cond_destroy(&g_state_cv);
        g_state_thr_started = 0;
    }
#endif
}

/* ---- online guard check -------------------------------------------------------------- */
static int env_nonempty(const char *name) {
    const char *v = getenv(name);
    return v && *v && strcmp(v, "0") != 0;
}

static int check_online_now(void) {
    if (g_guard_fn && g_guard_fn()) return 1;
#ifdef TF_WITH_GUARD
    if (tf_guard_online_detected()) return 1;
#endif
    /**/
    if (env_nonempty("SSBU_NET_HOST") || env_nonempty("SSBU_NET_RELAY") ||
        env_nonempty("SSBU_PRIVATE_PLAY") || env_nonempty("SSBU_RB_NET"))
        return 1;
    return 0;
}

/* ---- guest memory helpers (using H.membase, 0 on Win/Linux, 1 TiB on macOS) ---------- */
static uint32_t tf_rd32(uint64_t a) {
    uint32_t v;
    memcpy(&v, (const void *)(uintptr_t)(a + g_host.membase), 4);
    return v;
}
static uint64_t tf_rd64(uint64_t a) {
    uint64_t v;
    memcpy(&v, (const void *)(uintptr_t)(a + g_host.membase), 8);
    return v;
}
static void tf_wr32(uint64_t a, uint32_t v) {
    memcpy((void *)(uintptr_t)(a + g_host.membase), &v, 4);
}
static void tf_wr64(uint64_t a, uint64_t v) {
    memcpy((void *)(uintptr_t)(a + g_host.membase), &v, 8);
}

/* Clear FRAME_END's dropped-refresh report (args[2] count, args[0] result) so one tick = one logic frame. */
static void clear_dropped_refreshes(const uint64_t args[8]) {
    if (!args) return;
    uint64_t p1 = args[0], p3 = args[2];
    if (!p3) return;
    uint64_t n = tf_rd64(p3);
    if (!n) return;
    tf_wr64(p3, 0);
    if (p1) {
        uint32_t r = tf_rd32(p1);
        if (r == 0xF0044007u || r == 0xF0044005u) tf_wr32(p1, 0);
    }
}

/* ---- chunk scheduling & UDP command processing --------------------------------------- */
static void release_inputs(void) {
    memset(g_chunks, 0, sizeof g_chunks);
    tf_mutex_lock(&g_pad_lock);
    for (int p = 0; p < TF_AI_PORTS; p++) { g_pad[p].on = 0; g_pad[p].hold_left = 0; }
    tf_mutex_unlock(&g_pad_lock);
}

static int accept_chunk(const tf_ai_chunk *c, int ready) {
    /* Accept a 1-tick-late chunk from its second step both when recovering AND in non-sync live play,
     * so a 1-frame jitter never drops two full ticks to neutral. */
    int late_skip = ((g_sync_recovering || !g_sync_ports) && c->based_on + 1 == g_iteration);
    if (!ready || c->reserved || c->episode != g_episode ||
        (c->based_on != g_iteration && !late_skip) ||
        c->count != TF_AI_CHUNK || c->port >= TF_AI_PORTS ||
        !((g_owned >> c->port) & 1u) ||
        (g_sync_ports && (g_sync_faulted || !((g_sync_ports >> c->port) & 1u))) ||
        c->sequence <= g_last_seq || c->sequence - g_last_seq > 1000000ull)
        return 0;
    if (g_chunks[c->port].count && g_iteration < g_chunks[c->port].based_on + TF_AI_CHUNK)
        return 0;
    for (int i = 0; i < TF_AI_CHUNK; i++) {
        const tf_ai_step *s = &c->steps[i];
        if ((s->buttons & ~0xffffu) != 0 ||
            s->lx < -32767 || s->ly < -32767 || s->rx < -32767 || s->ry < -32767)
            return 0;
    }
    g_chunks[c->port].episode = c->episode;
    g_chunks[c->port].based_on = c->based_on;
    g_chunks[c->port].sequence = c->sequence;
    g_chunks[c->port].count = TF_AI_CHUNK;
    g_chunks[c->port].next = late_skip;
    memcpy(g_chunks[c->port].steps, c->steps, sizeof c->steps);
    g_last_seq = c->sequence + TF_AI_CHUNK - 1;
    if (late_skip && !g_sync_recovering) g_late_chunks++;
    g_sync_recovering = 0;
    return 1;
}

static void apply_chunks(void) {
    tf_mutex_lock(&g_pad_lock);
    for (int p = 0; p < TF_AI_PORTS; p++) {
        if (!g_chunks[p].count) {
            /* No active chunk: if a previous plan recently ran out in live play, hold its last step
             * for up to 2 ticks so a 3 ms hiccup never drops a held shield or charged move; then neutral. */
            if (g_pad[p].on) {
                if (!g_sync_ports && g_pad[p].hold_left > 0) {
                    g_pad[p].hold_left--;
                    g_held_frames++;
                } else {
                    g_pad[p].on = 0;
                    g_pad[p].hold_left = 0;
                }
            }
            continue;
        }
        uint64_t index = g_iteration - g_chunks[p].based_on;
        if (g_chunks[p].episode != g_episode || index >= TF_AI_CHUNK || index > (uint64_t)g_chunks[p].next) {
            if (index < TF_AI_CHUNK && index > (uint64_t)g_chunks[p].next) g_bad++;
            memset(&g_chunks[p], 0, sizeof g_chunks[p]);
            if (g_pad[p].on && !g_sync_ports && g_pad[p].hold_left > 0) {
                g_pad[p].hold_left--;
                g_held_frames++;
            } else {
                g_pad[p].on = 0;
                g_pad[p].hold_left = 0;
            }
            continue;
        }
        if (index < (uint64_t)g_chunks[p].next) continue;
        const tf_ai_step *s = &g_chunks[p].steps[index];
        g_pad[p].on = 1;
        g_pad[p].hold_left = 2;   /* allow up to 2 held ticks if next plan arrives slightly late */
        g_pad[p].tag = g_chunks[p].sequence + index;
        g_pad[p].buttons = s->buttons & 0xffffu;
        g_pad[p].lx = s->lx;
        g_pad[p].ly = s->ly;
        g_pad[p].rx = s->rx;
        g_pad[p].ry = s->ry;
        g_chunks[p].next++;
    }
    tf_mutex_unlock(&g_pad_lock);
}

static void drain_sub_only(void) {
    uint64_t now = tf_now_ns();
    for (int k = 0; k < 16; k++) {
        unsigned char raw[sizeof(tf_ai_chunk) + 1];
        struct sockaddr_in from;
        tf_socklen_t len = (tf_socklen_t)sizeof from;
        int n = (int)recvfrom(g_sock, (char *)raw, sizeof raw, 0, (struct sockaddr *)&from, &len);
        if (n < 0) break;
        if (n == (int)sizeof(tf_ai_command)) {
            tf_ai_command c;
            memcpy(&c, raw, sizeof c);
            if (!c.reserved && !memcmp(c.magic, "SUB1", 4)) {
                int same = g_peer_set && from.sin_port == g_peer.sin_port && from.sin_addr.s_addr == g_peer.sin_addr.s_addr;
                if (!same) { release_inputs(); g_last_seq = 0; g_sync_faulted = 0; }
                g_peer = from;
                g_peer_set = 1;
                g_last_contact_ns = now;
            }
        }
    }
}

static void commands(int ready) {
    uint64_t now = tf_now_ns(), wait_started = 0, deadline = 0;
    int first = ready && g_sync_episode != g_episode, subscribed = 0;
    if (first) { g_sync_episode = g_episode; g_sync_faulted = 0; g_sync_recovering = 0; }
    if (!ready) release_inputs();
    for (;;) {
        for (int k = 0; k < 64; k++) {
            unsigned char raw[sizeof(tf_ai_chunk) + 1];
            struct sockaddr_in from;
            tf_socklen_t len = (tf_socklen_t)sizeof from;
            int n = (int)recvfrom(g_sock, (char *)raw, sizeof raw, 0, (struct sockaddr *)&from, &len);
            if (n < 0) {
                if (!TF_WOULDBLOCK()) g_bad++;
                break;
            }
            int same = g_peer_set && from.sin_port == g_peer.sin_port && from.sin_addr.s_addr == g_peer.sin_addr.s_addr;
            if (n == (int)sizeof(tf_ai_chunk) && !memcmp(raw, "CHN1", 4)) {
                tf_ai_chunk c;
                memcpy(&c, raw, sizeof c);
                if (same && ready && g_sync_faulted && g_sync_ports && c.port < TF_AI_PORTS &&
                    ((g_sync_ports >> c.port) & 1u) && c.episode == g_episode) {
                    g_sync_faulted = 0;
                    g_sync_recovering = 1;
                    g_sync_recoveries++;
                    g_ep_recoveries++;
                }
                if (!same || !accept_chunk(&c, ready)) g_bad++;
                continue;
            }
            if (n != (int)sizeof(tf_ai_command)) { g_bad++; continue; }
            tf_ai_command c;
            memcpy(&c, raw, sizeof c);
            if (c.reserved) { g_bad++; continue; }
            if (!memcmp(c.magic, "SUB1", 4)) {
                if (!same) { release_inputs(); g_last_seq = 0; g_sync_faulted = 0; subscribed = 1; }
                g_peer = from;
                g_peer_set = 1;
                g_last_contact_ns = now;
                continue;
            }
            if (!same) { g_bad++; continue; }
            if (!memcmp(c.magic, "REL1", 4)) {
                release_inputs();
                if (ready && g_sync_ports) g_sync_faulted = 1;
                continue;
            }
            if (!memcmp(c.magic, "CFG1", 4)) {
                if (c.episode != g_episode || c.based_on > g_iteration || g_iteration - c.based_on > 8 ||
                    c.buttons > 127u || c.sequence <= g_last_seq) {
                    g_bad++;
                    continue;
                }
                g_cfg_mode = c.buttons;
                g_last_seq = c.sequence;
                continue;
            }
            /* SAV1 / LOD1 and unknown opcodes are explicitly refused on OpenSmash. */
            g_bad++;
        }
        if (!(ready && g_sync_ports && g_peer_set && !g_sync_faulted && !first && !subscribed))
            break;
        unsigned have = 0;
        for (int p = 0; p < TF_AI_PORTS; p++) {
            if (g_chunks[p].count && g_chunks[p].episode == g_episode &&
                g_chunks[p].based_on <= g_iteration && g_iteration - g_chunks[p].based_on < TF_AI_CHUNK)
                have |= 1u << p;
        }
        if ((have & g_sync_ports) == g_sync_ports) break;
        now = tf_now_ns();
        if (!wait_started) {
            wait_started = now;
            deadline = now + (uint64_t)g_wait_ms * 1000000ull;
            g_sync_waits++;
        }
        if (now >= deadline) {
            g_sync_timeouts++;
            g_ep_timeouts++;
            g_sync_faulted = 1;
            release_inputs();
            break;
        }
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(g_sock, &rs);
        uint64_t left = deadline - now;
        struct timeval tv;
        tv.tv_sec = (long)(left / 1000000000ull);
        tv.tv_usec = (long)((left % 1000000000ull) / 1000ull);
        if (tv.tv_sec == 0 && tv.tv_usec == 0) tv.tv_usec = 100;
        select(TF_SELECT_NFDS(g_sock), &rs, NULL, NULL, &tv);
    }
    if (wait_started) g_sync_wait_ns += tf_now_ns() - wait_started;
    if (ready) apply_chunks();
}

/* ---- match result tracking for state.json (Contract B) ------------------------------- */
static void result_reset_episode(void) {
    memset(&g_res, 0, sizeof g_res);
    g_res.active = 1;
    g_res.bot_idx = (g_owned == 2u) ? 1 : 0;
    g_res.player_idx = 1 - g_res.bot_idx;
    snprintf(g_res.winner, sizeof g_res.winner, "none");
}

static void result_update_fight(const TfPhase *ph) {
    if (!g_res.active) result_reset_episode();
    g_res.fight_ticks++;
    int b = g_res.bot_idx, p = g_res.player_idx;
    if (ph->entry[b]) g_res.bot_stocks = ph->stock[b];
    if (ph->entry[p]) g_res.player_stocks = ph->stock[p];
    if (ph->entry[0] && ph->entry[1]) {
        if (g_res.prev_valid) {
            for (int e = 0; e < 2; e++) {
                if (ph->stock[e] == g_res.prev_stock[e] && isfinite(ph->damage[e]) &&
                    isfinite(g_res.prev_dmg[e]) && ph->damage[e] > g_res.prev_dmg[e]) {
                    double delta = (double)ph->damage[e] - (double)g_res.prev_dmg[e];
                    if (e == p) g_res.bot_dmg_dealt += delta;
                    else g_res.player_dmg_dealt += delta;
                }
            }
        }
        g_res.prev_stock[0] = ph->stock[0];
        g_res.prev_stock[1] = ph->stock[1];
        g_res.prev_dmg[0] = ph->damage[0];
        g_res.prev_dmg[1] = ph->damage[1];
        g_res.prev_valid = 1;
    }
}

static void result_finalize(const TfPhase *ph) {
    int b = g_res.bot_idx, p = g_res.player_idx;
    if (ph->entry[b]) g_res.bot_stocks = ph->stock[b];
    if (ph->entry[p]) g_res.player_stocks = ph->stock[p];

    const char *w = "none";
    if (ph->result && ph->winners == 1) {
        if (ph->winner == b) w = "bot";
        else if (ph->winner == p) w = "player";
    } else if (ph->result) {
        if (g_res.bot_stocks > g_res.player_stocks) w = "bot";
        else if (g_res.player_stocks > g_res.bot_stocks) w = "player";
    } else {
        /* Fight left ready without result screen (e.g. No Contest / user quit):
         * only declare a winner if one side actually hit 0 stocks. */
        if (g_res.bot_stocks > 0 && g_res.player_stocks <= 0) w = "bot";
        else if (g_res.player_stocks > 0 && g_res.bot_stocks <= 0) w = "player";
    }
    snprintf(g_res.winner, sizeof g_res.winner, "%s", w);
    g_res.result_emitted = 1;
}

/**/
static void hold_until_go(void) {
    if (!g_go_path[0] || g_external_hold || tf_file_exists(g_go_path)) return;
    state_publish("ready", 1.0, 1);
    /* Write once immediately while hidden so tf-host sees "ready" with zero delay. */
    {
        TfStateSnap snap;
        tf_mutex_lock(&g_state_lock);
        snap = g_state_snap;
        tf_mutex_unlock(&g_state_lock);
        state_write_file(&snap);
    }
    while (g_on && !tf_file_exists(g_go_path)) {
        if (check_online_now()) { g_online_silent = 1; break; }
        drain_sub_only();
        tf_sleep_ms(2);
    }
}

/* ---- public API ---------------------------------------------------------------------- */
int tf_bridge_init(const TfHost *host) {
    if (g_on) return 1;
    const char *port_s = getenv("TF_PORT");
    if (!port_s || !*port_s) return 0;

    if (!host || !host->symbol || !host->call) return 0;
    g_host = *host;

    int port = atoi(port_s);
    if (port < 0 || port > 65535) {
        tf_logf("[tf] invalid TF_PORT=%s: bridge off", port_s);
        return 0;
    }

    /* Reset state (allows clean re-init in unit tests). */
    g_peer_set = 0;
    g_online_silent = 0;
    g_iteration = g_episode = g_fight_frame = 0;
    g_last_seq = g_bad = g_send_drops = g_late_chunks = g_held_frames = 0;
    g_sync_waits = g_sync_timeouts = g_sync_wait_ns = 0;
    g_sync_episode = (uint64_t)-1;
    g_ep_timeouts = g_ep_faulted_frames = g_ep_recoveries = g_sync_recoveries = 0;
    g_sync_faulted = g_sync_recovering = 0;
    g_was_ready = g_was_result = g_fight_on = 0;
    g_frame_lr = 0; g_frame_lr_valid = 0;
    g_p0_polled = 0;
    g_last_tick_us = g_max_tick_us = 0.0;
    memset(g_chunks, 0, sizeof g_chunks);
    memset(g_pad, 0, sizeof g_pad);
    memset(g_menu_pad, 0, sizeof g_menu_pad);
    memset(g_padseen, 0, sizeof g_padseen);
    memset(&g_res, 0, sizeof g_res);
    snprintf(g_res.winner, sizeof g_res.winner, "none");

    if (!g_pad_lock_init) { tf_mutex_init(&g_pad_lock); g_pad_lock_init = 1; }
    if (!g_state_lock_init) { tf_mutex_init(&g_state_lock); g_state_lock_init = 1; }

    /* Env switches (Contract B). */
    const char *own_s = getenv("TF_PORTS");
    g_owned = (own_s && *own_s) ? ((unsigned)atoi(own_s) & 3u) : 1u;   /* default 1: port 1 = bot, port 2 = person */
    if (!g_owned) g_owned = 1u;

    const char *sync_s = getenv("TF_SYNC");
    g_sync_ports = (sync_s && *sync_s) ? ((unsigned)atoi(sync_s) & 3u) : 0u;
    g_sync_ports &= g_owned;

    const char *wait_s = getenv("TF_WAIT_MS");
    g_wait_ms = 2u;   /* <= 2 ms default per frame-time budget */
    if (wait_s && *wait_s) {
        int v = atoi(wait_s);
        if (v < 1) v = 1;
        if (v > 50) v = 50;   /* never 2000 ms */
        g_wait_ms = (unsigned)v;
    }

    const char *sp = getenv("TF_STATE");
    snprintf(g_state_path, sizeof g_state_path, "%s", (sp && *sp) ? sp : "");
    const char *gp = getenv("TF_GO");
    snprintf(g_go_path, sizeof g_go_path, "%s", (gp && *gp) ? gp : "");
    const char *op = getenv("TF_ORDER");
    snprintf(g_order_path, sizeof g_order_path, "%s", (op && *op) ? op : "");

    /* Bind UDP socket on 127.0.0.1:<TF_PORT>. On failure: log once and stay off (never exit!). */
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        tf_logf("[tf] WSAStartup failed: bridge off");
        return 0;
    }
    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    u_long nb = 1;
    if (g_sock == TF_INVALID_SOCK || bind(g_sock, (struct sockaddr *)&a, (int)sizeof a) != 0 ||
        ioctlsocket(g_sock, FIONBIO, &nb) != 0) {
        tf_logf("[tf] cannot bind udp 127.0.0.1:%d (err %d): bridge off", port, WSAGetLastError());
        if (g_sock != TF_INVALID_SOCK) { TF_CLOSE_SOCK(g_sock); g_sock = TF_INVALID_SOCK; }
        return 0;
    }
    {
        BOOL off = FALSE;
        DWORD got = 0;
        WSAIoctl(g_sock, _WSAIOW(IOC_VENDOR, 12) /* SIO_UDP_CONNRESET */, &off, sizeof off, NULL, 0, &got, NULL, NULL);
    }
#else
#ifdef SOCK_CLOEXEC
    g_sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
#else
    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_sock >= 0) fcntl(g_sock, F_SETFD, FD_CLOEXEC);
#endif
    int fl = g_sock >= 0 ? fcntl(g_sock, F_GETFL, 0) : -1;
    if (g_sock < 0 || bind(g_sock, (struct sockaddr *)&a, sizeof a) != 0 ||
        fl < 0 || fcntl(g_sock, F_SETFL, fl | O_NONBLOCK) < 0) {
        tf_logf("[tf] cannot bind udp 127.0.0.1:%d (%s): bridge off", port, strerror(errno));
        if (g_sock >= 0) { TF_CLOSE_SOCK(g_sock); g_sock = TF_INVALID_SOCK; }
        return 0;
    }
#endif

    /* Critical on macOS: default net.inet.udp.maxdgram is 9216 bytes; 256 KB SO_SNDBUF allows full observations. */
    {
        int buf = 256 * 1024;
        setsockopt(g_sock, SOL_SOCKET, SO_SNDBUF, (const char *)&buf, sizeof buf);
        setsockopt(g_sock, SOL_SOCKET, SO_RCVBUF, (const char *)&buf, sizeof buf);
    }

    {
        struct sockaddr_in bound;
        tf_socklen_t blen = (tf_socklen_t)sizeof bound;
        if (getsockname(g_sock, (struct sockaddr *)&bound, &blen) == 0)
            g_bound_port = ntohs(bound.sin_port);
        else
            g_bound_port = (uint16_t)port;
    }

    g_run_id = tf_now_ns();
    if (!g_run_id) g_run_id = 1;

    tf_obs_init(&g_host);

    g_on = 1;
    g_online_silent = check_online_now();

    /* Initialize state.json snapshot and start background writer thread. */
    memset(&g_state_snap, 0, sizeof g_state_snap);
    snprintf(g_state_snap.phase, sizeof g_state_snap.phase, "%s", g_online_silent ? "online" : "booting");
    g_state_snap.progress = 0.0;
    g_state_snap.pid = tf_pid();
    snprintf(g_state_snap.winner, sizeof g_state_snap.winner, "none");
    g_state_snap.seq = 1;
    state_writer_start();

    tf_logf("[tf] bridge ready on udp 127.0.0.1:%u (owned=%u sync=%u wait=%ums online=%d)",
            (unsigned)g_bound_port, g_owned, g_sync_ports, g_wait_ms, g_online_silent);
    return 1;
}

int tf_bridge_active(void) { return g_on && !g_online_silent; }
int tf_bridge_online(void) { return g_on && g_online_silent; }

void tf_bridge_frame_before(void *cpu, const uint64_t args[8]) {
    (void)args;
    if (!g_on || !cpu) return;
    const TfCpu *c = (const TfCpu *)cpu;
    g_frame_lr = c->x[30];
    g_frame_lr_valid = 1;
}

void tf_bridge_frame(void *cpu, const uint64_t args[8]) {
    if (!g_on || !cpu) return;

    /* Trap 1a: only the main loop's call of FRAME_END (13.0.5 LR = 0x710374812c, captured before orig). */
    const TfCpu *c = (const TfCpu *)cpu;
    uint64_t lr = g_frame_lr_valid ? g_frame_lr : c->x[30];
    g_frame_lr_valid = 0;
    if (lr != TF_FRAME_END_LR) return;

    /* Trap 1b: skip rollback run-ahead predicted frames. */
    if (g_ra_predicting_fn && g_ra_predicting_fn()) return;

    /* Trap 1c: at 120/240 Hz (rt_refresh_mult > 1), only count passes that ran logic (P1 pad polled). */
    {
        int polled = __atomic_exchange_n(&g_p0_polled, 0, __ATOMIC_ACQ_REL);
        int mult = g_refresh_mult_fn ? g_refresh_mult_fn() : 1;
        if (mult > 1 && !polled) return;
    }

    /* Online guard: checked every tick; non-zero = completely silent (no UDP, no pad injection, phase="online"). */
    if (check_online_now()) {
        if (!g_online_silent) {
            g_online_silent = 1;
            release_inputs();
            state_publish("online", 0.0, 1);
            tf_logf("[tf] online mode detected: bridge silenced");
        }
        return;
    } else if (g_online_silent) {
        g_online_silent = 0;
        state_publish("idle", 0.0, 1);
        tf_logf("[tf] offline again: bridge active");
    }

    /**/
    if (g_win.paused && g_win.paused()) return;

    uint64_t started = tf_now_ns();

    /* Trap 2: clear dropped-refresh report so one tick = one logic frame (fixed_step=true). */
    clear_dropped_refreshes(args);

    /* 1. Read phase from the game. */
    TfPhase ph;
    tf_obs_phase(cpu, &ph);

    /* Track episode transitions, fight_frame, and match result stats. */
    int fight_now = ph.ready && !ph.result;
    if (g_fight_obs_fn)
        g_fight_obs_fn(fight_now, ph.entries, ph.cpu[0], ph.cpu[1]);
#ifdef TF_WITH_GUARD
    tf_guard_note_fight(fight_now, ph.entries, ph.cpu[0], ph.cpu[1]);
#endif
    /* Re-check online guard after notifying it of the live fight shape (catches spectate/online mid-fight). */
    if (check_online_now()) {
        if (!g_online_silent) {
            g_online_silent = 1;
            release_inputs();
            state_publish("online", 0.0, 1);
            tf_logf("[tf] online mode detected during fight: bridge silenced");
        }
        return;
    }
    if (ph.ready && !g_was_ready) {
        g_episode++;
        g_fight_frame = 0;
        g_ep_timeouts = g_ep_faulted_frames = g_ep_recoveries = 0;
        result_reset_episode();
    }
    if (fight_now) {
        g_fight_frame++;
        result_update_fight(&ph);
    }
    if (!g_external_result && ph.result && !g_was_result) {
        result_finalize(&ph);
        state_publish("result", 1.0, 1);
    }

    /**/
    for (int i = 0; i < g_frame_cb_count; i++) {
        if (g_frame_cbs[i]) g_frame_cbs[i](cpu, &ph);
    }

    /**/
    if (!g_external_hold && ph.ready && !g_was_ready && fight_now) {
        hold_until_go();
        if (g_online_silent) return;
        state_publish("fight", 1.0, 1);
        started = tf_now_ns();   /* exclude TF_GO wait from per-tick latency measurement */
    }

    g_was_ready = ph.ready;
    g_was_result = ph.result;
    g_fight_on = fight_now;

    /* 2. Receive commands and apply scheduled CHN1 chunks. */
    commands(fight_now);
    if (fight_now && g_sync_ports && g_sync_faulted) g_ep_faulted_frames++;

    /* 3. Advance iteration counter. */
    ++g_iteration;

    /* 4. Build TfTick with atomic snapshot + reset of pad receipts. */
    TfTick tk;
    memset(&tk, 0, sizeof tk);
    tk.iteration = g_iteration;
    tk.episode = g_episode;
    tk.fight_frame = g_fight_frame;
    tk.run_id = g_run_id;
    tk.time_ns = started;
    tk.sync_ports = g_sync_ports;
    tk.sync_faulted = g_sync_faulted;
    tk.sync_timeouts = g_sync_timeouts;
    tk.sync_waits = g_sync_waits;
    tk.sync_wait_ns = g_sync_wait_ns;
    tk.ep_timeouts = g_ep_timeouts;
    tk.ep_faulted_frames = g_ep_faulted_frames;
    tk.ep_recoveries = g_ep_recoveries;
    tk.rejected = g_bad;
    tk.send_drops = g_send_drops;
    {
        const char *sp = getenv("SSBU_SPEED");
        tk.unpaced = (sp && sp[0] && sp[0] != '1') ? 1 : 0;
        tk.fixed_step = 1;
    }

    tf_mutex_lock(&g_pad_lock);
    for (int p = 0; p < TF_AI_PORTS; p++) {
        tk.pad[p].tag = g_pad[p].read_tag;
        tk.pad[p].reads = g_pad[p].reads;
        tk.pad[p].buttons = g_padseen[p].buttons;
        tk.pad[p].lx = g_padseen[p].lx;
        tk.pad[p].ly = g_padseen[p].ly;
        tk.pad[p].rx = g_padseen[p].rx;
        tk.pad[p].ry = g_padseen[p].ry;
        tk.pad[p].tl = g_padseen[p].tl;
        tk.pad[p].tr = g_padseen[p].tr;
        tk.pad[p].polls = g_padseen[p].polls;
        tk.pad[p].mixed = g_padseen[p].mixed;
        g_padseen[p].polls = 0;
        g_padseen[p].mixed = 0;
    }
    tf_mutex_unlock(&g_pad_lock);

    /* 5. Format observation JSON and send UDP datagram to subscribed bot. */
    int len = tf_obs_json(cpu, &ph, &tk, g_obs_buf, (int)sizeof g_obs_buf);
    if (g_peer_set && len > 0) {
        if (sendto(g_sock, g_obs_buf, (size_t)len, 0, (struct sockaddr *)&g_peer, (tf_socklen_t)sizeof g_peer) < 0)
            g_send_drops++;
    }

    /* Update tick counter in state snapshot (writer thread flushes on change or at 1 Hz). */
    state_publish(NULL, -1.0, 0);

    double elapsed_us = (double)(tf_now_ns() - started) / 1000.0;
    g_last_tick_us = elapsed_us;
    if (elapsed_us > g_max_tick_us) g_max_tick_us = elapsed_us;
}

/* ---- HID / pad interface ------------------------------------------------------------- */
int tf_bridge_owns(uint32_t id) {
    if (!g_on || g_online_silent || id >= TF_AI_PORTS) return 0;
    if ((g_owned >> id) & 1u) return 1;
    if (!g_fight_on && __atomic_load_n(&g_menu_pad[id].on, __ATOMIC_ACQUIRE)) return 1;
    return 0;
}

uint32_t tf_bridge_phys(uint32_t id) {
    if (!g_on || g_online_silent) return id;
    /* Bot-owned slot never touches any physical controller (prevents bot rumble on human pad). */
    if (id < TF_AI_PORTS && ((g_owned >> id) & 1u)) return 8u;
    /* Default layout: port 1 (id 0) = bot, port 2 (id 1) = human.
     * If no physical pad is on slot 1, route game slot 1 -> physical slot 0 (1-controller seamless play). */
    if (id == 1u && g_owned == 1u) {
        if (g_pad_present_fn && g_pad_present_fn(1u)) return 1u;
        return 0u;
    }
    return id;
}

int tf_bridge_pad(uint32_t id, uint64_t *buttons, int32_t *lx, int32_t *ly,
                  int32_t *rx, int32_t *ry, int32_t *lt, int32_t *rt) {
    if (!g_on || g_online_silent) return 0;
    if (id == 0u) __atomic_store_n(&g_p0_polled, 1, __ATOMIC_RELEASE);
    if (id >= TF_AI_PORTS) return 0;

    int owned = (g_owned >> id) & 1u;
    int drove = 0;

    tf_mutex_lock(&g_pad_lock);
    if (owned) {
        drove = 1;
        if (g_menu_pad[id].on) {
            /**/
            *buttons = (uint64_t)(g_menu_pad[id].buttons & 0xffffu);
            *lx = g_menu_pad[id].lx;
            *ly = g_menu_pad[id].ly;
            *rx = g_menu_pad[id].rx;
            *ry = g_menu_pad[id].ry;
        } else if (g_fight_on) {
            if (g_pad[id].on) {
                *buttons = (uint64_t)(g_pad[id].buttons & 0xffffu);
                *lx = g_pad[id].lx;
                *ly = g_pad[id].ly;
                *rx = g_pad[id].rx;
                *ry = g_pad[id].ry;
                g_pad[id].read_tag = g_pad[id].tag;
                g_pad[id].reads++;
            } else {
                *buttons = 0;
                *lx = *ly = *rx = *ry = 0;
            }
        } else {
            *buttons = 0;
            *lx = *ly = *rx = *ry = 0;
        }
        if (lt) *lt = 0;
        if (rt) *rt = 0;
    } else if (g_menu_pad[id].on) {
        /**/
        drove = 1;
        *buttons = (uint64_t)(g_menu_pad[id].buttons & 0xffffu);
        *lx = g_menu_pad[id].lx;
        *ly = g_menu_pad[id].ly;
        *rx = g_menu_pad[id].rx;
        *ry = g_menu_pad[id].ry;
        if (lt) *lt = 0;
        if (rt) *rt = 0;
    } else {
        /**/
        if (g_win.filter_human_buttons && g_fight_on) g_win.filter_human_buttons(buttons);
    }

    /* Record pad telemetry ("pads" in observation, matching nnhid.c ai_bridge_pad_seen). */
    uint32_t b32 = (uint32_t)(*buttons & 0xffffu);
    uint32_t tlv = lt ? (uint32_t)*lt : 0u;
    uint32_t trv = rt ? (uint32_t)*rt : 0u;
    if (!g_padseen[id].polls) {
        g_padseen[id].buttons = b32;
        g_padseen[id].lx = *lx;
        g_padseen[id].ly = *ly;
        g_padseen[id].rx = *rx;
        g_padseen[id].ry = *ry;
        g_padseen[id].tl = tlv;
        g_padseen[id].tr = trv;
    } else if (g_padseen[id].buttons != b32 || g_padseen[id].lx != *lx || g_padseen[id].ly != *ly ||
               g_padseen[id].rx != *rx || g_padseen[id].ry != *ry ||
               g_padseen[id].tl != tlv || g_padseen[id].tr != trv) {
        g_padseen[id].mixed = 1;
    }
    g_padseen[id].polls++;
    tf_mutex_unlock(&g_pad_lock);
    return drove;
}

/* ---- registration & hooks ------------------------------------------------------------ */
void tf_bridge_set_pad_present(int (*fn)(uint32_t phys_slot)) { g_pad_present_fn = fn; }

void tf_bridge_set_runtime_probes(int (*ra_predicting)(void), int (*refresh_mult)(void)) {
    g_ra_predicting_fn = ra_predicting;
    g_refresh_mult_fn = refresh_mult;
}

void tf_bridge_set_phase(const char *phase, double progress) {
    if (!g_on) return;
    if (g_online_silent) phase = "online";
    state_publish(phase, progress, 1);
}

int tf_bridge_on_frame(TfFrameCb fn) {
    if (!fn || g_frame_cb_count >= TF_MAX_FRAME_CBS) return 0;
    for (int i = 0; i < g_frame_cb_count; i++)
        if (g_frame_cbs[i] == fn) return 1;
    g_frame_cbs[g_frame_cb_count++] = fn;
    return 1;
}

void tf_bridge_set_menu_pad(uint32_t id, int on, uint32_t buttons,
                            int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    if (!g_pad_lock_init || id >= TF_AI_PORTS) return;
    tf_mutex_lock(&g_pad_lock);
    g_menu_pad[id].buttons = buttons & 0xffffu;
    g_menu_pad[id].lx = lx;
    g_menu_pad[id].ly = ly;
    g_menu_pad[id].rx = rx;
    g_menu_pad[id].ry = ry;
    __atomic_store_n(&g_menu_pad[id].on, on ? 1 : 0, __ATOMIC_RELEASE);
    tf_mutex_unlock(&g_pad_lock);
}

void tf_bridge_set_hold_owner(int external_holds_ready) { g_external_hold = external_holds_ready ? 1 : 0; }
void tf_bridge_set_result_owner(int external_owns_result) { g_external_result = external_owns_result ? 1 : 0; }
void tf_bridge_set_result(const char *winner, int player_stocks, int bot_stocks,
                          double player_damage_dealt, double bot_damage_dealt, double seconds) {
    if (!g_on) return;
    snprintf(g_res.winner, sizeof g_res.winner, "%s", (winner && *winner) ? winner : "none");
    g_res.player_stocks = player_stocks;
    g_res.bot_stocks = bot_stocks;
    g_res.player_dmg_dealt = player_damage_dealt;
    g_res.bot_dmg_dealt = bot_damage_dealt;
    g_res.fight_ticks = (uint64_t)(seconds > 0.0 ? seconds * 60.0 + 0.5 : 0.0);
    g_res.result_emitted = 1;
    state_publish(NULL, -1.0, 1);
}
void tf_bridge_set_guard(int (*fn)(void)) { g_guard_fn = fn; }
void tf_bridge_set_fight_observer(void (*fn)(int in_fight, int entries, int p0_cpu, int p1_cpu)) { g_fight_obs_fn = fn; }
void tf_bridge_set_paused_probe(int (*fn)(void)) { g_paused_probe_fn = fn; }
void tf_bridge_set_window_hooks(const TfWindowHooks *hooks) {
    if (hooks) g_win = *hooks;
    else memset(&g_win, 0, sizeof g_win);
}

void tf_bridge_stats(TfBridgeStats *out) {
    if (!out) return;
    out->ticks = g_iteration;
    out->rejected = g_bad;
    out->send_drops = g_send_drops;
    out->late_chunks = g_late_chunks;
    out->held_frames = g_held_frames;
    out->last_tick_us = g_last_tick_us;
    out->max_tick_us = g_max_tick_us;
    out->bound_port = g_bound_port;
}

void tf_bridge_shutdown(void) {
    if (!g_on) return;
    g_on = 0;
    state_writer_stop();
    if (g_sock != TF_INVALID_SOCK) {
        TF_CLOSE_SOCK(g_sock);
        g_sock = TF_INVALID_SOCK;
    }
    g_bound_port = 0;
    g_peer_set = 0;
    g_frame_cb_count = 0;
    if (g_pad_lock_init) { tf_mutex_destroy(&g_pad_lock); g_pad_lock_init = 0; }
    if (g_state_lock_init) { tf_mutex_destroy(&g_state_lock); g_state_lock_init = 0; }
}

/* ======================================================================================
 * MODE (A): NATIVE MOD ENTRYPOINT (fighter_sdk/include/hook.h)
 * Compile tf_obs.c + tf_bridge.c with -DTF_NATIVE_MOD to produce tf_bridge.dll / .dylib / .so
 * ====================================================================================== */
#ifdef TF_NATIVE_MOD

#ifdef _WIN32
#define TF_MOD_EXPORT __declspec(dllexport)
#else
#define TF_MOD_EXPORT __attribute__((visibility("default")))
#endif

typedef struct Ctx {
    uint64_t x[32];
    struct { uint64_t d[2]; } v[32];
} Ctx;
typedef void (*HookFn)(Ctx *c, void *user);
typedef void (*HookOrig)(Ctx *c);
typedef struct HookApi {
    uint32_t size, version;
    int (*install)(uint64_t address, HookFn replacement, void *user, HookOrig *orig);
    int (*install_name)(const char *name, HookFn replacement, void *user, HookOrig *orig);
    int (*remove)(int id);
    int (*enable)(int id);
    long long (*calls)(int id);
    uint64_t (*address)(const char *name);
    void (*call)(Ctx *c, uint64_t address);
    void (*log)(const char *text);
    const char *(*error)(void);
} HookApi;

#ifdef __APPLE__
#define TF_MOD_MEMBASE 0x10000000000ull
#else
#define TF_MOD_MEMBASE 0ull
#endif

static const HookApi *g_api;
static HookOrig g_orig_frame_end;
static HookOrig g_orig_style_set;
static HookOrig g_orig_npad_full;
static HookOrig g_orig_npad_gc;
static HookOrig g_orig_color1;
static HookOrig g_orig_color2;
static HookOrig g_orig_vib;
static HookOrig g_orig_vib_gc;

static void mod_call(void *cpu, uint64_t addr) { g_api->call((Ctx *)cpu, addr); }

static void mod_frame_end(Ctx *c, void *user) {
    (void)user;
    uint64_t args[8];
    memcpy(args, c->x, sizeof args);
    tf_bridge_frame_before(c, args);
    g_orig_frame_end(c);
    tf_bridge_frame(c, args);
}

/* Add nn::hid::NpadButton stick-direction bits (16..23) as hle_hid.c npad_state does. */
static uint64_t add_stick_dir_bits(uint64_t buttons, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    buttons &= 0xffffull;
    if (lx < -16384) buttons |= 1ull << 16;
    if (ly >  16384) buttons |= 1ull << 17;
    if (lx >  16384) buttons |= 1ull << 18;
    if (ly < -16384) buttons |= 1ull << 19;
    if (rx < -16384) buttons |= 1ull << 20;
    if (ry >  16384) buttons |= 1ull << 21;
    if (rx >  16384) buttons |= 1ull << 22;
    if (ry < -16384) buttons |= 1ull << 23;
    return buttons;
}

static void mod_style_set(Ctx *c, void *user) {
    (void)user;
    uint32_t id = tf_rd32(c->x[0]);
    if (tf_bridge_owns(id)) {
        c->x[0] = 1u; /* STYLE_FULLKEY */
        return;
    }
    uint64_t id_ptr = c->x[0];
    g_orig_style_set(c);
    /* Seamless 1-controller routing: if port 2 has no controller and port 1 is bot-owned, query phys slot 0. */
    if (c->x[0] == 0 && id == 1u && tf_bridge_owns(0u)) {
        uint64_t sp = c->x[31];
        uint64_t scratch = (sp - 16u) & ~15ull;
        uint32_t saved_word = tf_rd32(scratch);
        tf_wr32(scratch, 0u);
        c->x[0] = scratch;
        g_orig_style_set(c);
        tf_wr32(scratch, saved_word);
        (void)id_ptr;
    }
}

static void mod_npad_common(Ctx *c, HookOrig orig, int is_gc) {
    uint64_t out = c->x[0], id_ptr = c->x[1];
    uint32_t id = tf_rd32(id_ptr);

    if (tf_bridge_owns(id)) {
        /* Bot owns this port as STYLE_FULLKEY; run orig for sampling counter, then replace fields. */
        orig(c);
        if (is_gc) {
            tf_wr64(out + 8, 0);
            tf_wr32(out + 16, 0); tf_wr32(out + 20, 0);
            tf_wr32(out + 24, 0); tf_wr32(out + 28, 0);
            tf_wr32(out + 32, 0); tf_wr32(out + 36, 0); tf_wr32(out + 40, 0);
            return;
        }
        uint64_t buttons = 0;
        int32_t lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;
        tf_bridge_pad(id, &buttons, &lx, &ly, &rx, &ry, &lt, &rt);
        buttons = add_stick_dir_bits(buttons, lx, ly, rx, ry);
        tf_wr64(out + 8, buttons);
        tf_wr32(out + 16, (uint32_t)lx); tf_wr32(out + 20, (uint32_t)ly);
        tf_wr32(out + 24, (uint32_t)rx); tf_wr32(out + 28, (uint32_t)ry);
        tf_wr32(out + 32, 3u); /* ATTR_CONNECTED | ATTR_WIRED */
        tf_wr32(out + 36, 0u);
        return;
    }

    orig(c);
    /* Seamless 1-controller routing for human on port 2 when slot 1 has no controller. */
    if (id == 1u && tf_bridge_owns(0u) && tf_rd32(out + 32) == 0u) {
        uint64_t sp = c->x[31];
        uint64_t scratch = (sp - 16u) & ~15ull;
        uint32_t saved_word = tf_rd32(scratch);
        tf_wr32(scratch, 0u);
        c->x[0] = out;
        c->x[1] = scratch;
        orig(c);
        tf_wr32(scratch, saved_word);
    }

    if (id < TF_AI_PORTS && tf_rd32(out + 32) != 0u) {
        uint64_t raw_b = tf_rd64(out + 8);
        uint64_t buttons = raw_b & 0xffffull;
        int32_t lx = (int32_t)tf_rd32(out + 16), ly = (int32_t)tf_rd32(out + 20);
        int32_t rx = (int32_t)tf_rd32(out + 24), ry = (int32_t)tf_rd32(out + 28);
        int32_t lt = is_gc ? (int32_t)tf_rd32(out + 36) : 0;
        int32_t rt = is_gc ? (int32_t)tf_rd32(out + 40) : 0;
        uint64_t before_b = buttons;
        tf_bridge_pad(id, &buttons, &lx, &ly, &rx, &ry, &lt, &rt);
        if (buttons != before_b)
            tf_wr64(out + 8, add_stick_dir_bits(buttons, lx, ly, rx, ry));
    }
}

static void mod_npad_full(Ctx *c, void *user) { (void)user; mod_npad_common(c, g_orig_npad_full, 0); }
static void mod_npad_gc(Ctx *c, void *user)   { (void)user; mod_npad_common(c, g_orig_npad_gc, 1); }

static void mod_color1(Ctx *c, void *user) {
    (void)user;
    uint32_t id = tf_rd32(c->x[1]);
    if (tf_bridge_owns(id)) {
        tf_wr32(c->x[0], 0xFF2D2D2Du); tf_wr32(c->x[0] + 4, 0xFFE6E6E6u);
        c->x[0] = 0;
        return;
    }
    g_orig_color1(c);
}

static void mod_color2(Ctx *c, void *user) {
    (void)user;
    uint32_t id = tf_rd32(c->x[2]);
    if (tf_bridge_owns(id)) {
        tf_wr32(c->x[0], 0xFF2D2D2Du); tf_wr32(c->x[0] + 4, 0xFFE6E6E6u);
        tf_wr32(c->x[1], 0xFF2D2D2Du); tf_wr32(c->x[1] + 4, 0xFFE6E6E6u);
        c->x[0] = 0;
        return;
    }
    g_orig_color2(c);
}

static void mod_vib(Ctx *c, void *user) {
    (void)user;
    uint32_t handle = tf_rd32(c->x[0]);
    uint32_t id = (handle >> 8) & 0xffu;
    if (tf_bridge_owns(id)) return;
    g_orig_vib(c);
}

static void mod_vib_gc(Ctx *c, void *user) {
    (void)user;
    uint32_t handle = tf_rd32(c->x[0]);
    uint32_t id = (handle >> 8) & 0xffu;
    if (tf_bridge_owns(id)) return;
    g_orig_vib_gc(c);
}

TF_MOD_EXPORT void mod_init(const HookApi *api) {
    const char *port = getenv("TF_PORT");
    if (!port || !*port || !api) return;   /* without TF_PORT: nothing at all */
    g_api = api;

    TfHost host = {0};
    host.symbol = api->address;
    host.call = mod_call;
    host.membase = TF_MOD_MEMBASE;
    host.log = api->log;
    host.readable = NULL;

    if (!tf_bridge_init(&host)) return;

    int id_fe = api->install(TF_FRAME_END_ADDR, mod_frame_end, NULL, &g_orig_frame_end);
    int id_st = api->install_name("_ZN2nn3hid15GetNpadStyleSetERKj", mod_style_set, NULL, &g_orig_style_set);
    int id_fk = api->install_name("_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj", mod_npad_full, NULL, &g_orig_npad_full);
    int id_gc = api->install_name("_ZN2nn3hid12GetNpadStateEPNS0_11NpadGcStateERKj", mod_npad_gc, NULL, &g_orig_npad_gc);
    api->install_name("_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorERKj", mod_color1, NULL, &g_orig_color1);
    api->install_name("_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorES2_RKj", mod_color2, NULL, &g_orig_color2);
    api->install_name("_ZN2nn3hid18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE", mod_vib, NULL, &g_orig_vib);
    api->install_name("_ZN2nn3hid25SendVibrationGcErmCommandERKNS0_21VibrationDeviceHandleERKNS0_21VibrationGcErmCommandE", mod_vib_gc, NULL, &g_orig_vib_gc);

    tf_logf("[tf] native mod hooks: frame_end=%d style=%d fullkey=%d gc=%d", id_fe, id_st, id_fk, id_gc);
    if (!id_fe || !id_fk) {
        tf_logf("[tf] hook error: %s", api->error ? api->error() : "unknown");
    }

    /**/
    {
        typedef void (*TfMatchModInitFn)(const void *hook_api, const TfHost *tf_host);
        TfMatchModInitFn mfn = NULL;
#ifdef TF_WITH_MATCH
        extern void tf_match_mod_init(const void *hook_api, const TfHost *tf_host);
        mfn = tf_match_mod_init;
#elif defined(_WIN32)
        mfn = (TfMatchModInitFn)(void *)GetProcAddress(GetModuleHandleA(NULL), "tf_match_mod_init");
#else
        mfn = (TfMatchModInitFn)dlsym(RTLD_DEFAULT, "tf_match_mod_init");
#endif
        if (mfn) mfn(api, &host);
    }
}
#endif /* TF_NATIVE_MOD */
