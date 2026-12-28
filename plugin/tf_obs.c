/* Twelve Frames plugin: the observation (tf_obs.h). SPDX: GPL-3.0-or-later; written with AI (Claude), directed by the project's owner.
 * The observation fields come from tf_obs_body.inc on
 * OpenSmash's runtime: guest memory through membase, game calls through the host's call, the registers put back after each. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tf_obs.h"

typedef uint64_t __attribute__((may_alias)) reg64;
typedef struct { reg64 x[32]; reg64 v[32][2]; } Ctx;      /* recomp.h's Cpu / hook.h's Ctx: x0-x30, sp, then v0-v31 (more follows) */

static TfHost H;
static uint64_t g_bad;
static char *g_buf; static int g_len, g_cap;
static uint8_t  rd8(uint64_t a)  { return *(const volatile uint8_t *)(uintptr_t)(a + H.membase); }
static uint32_t rd32(uint64_t a) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)(a + H.membase), 4); return v; }
static uint64_t rd64(uint64_t a) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)(a + H.membase), 8); return v; }
static uint64_t hook_address(const char *name) { return H.symbol(name); }
static void call_indirect(Ctx *c, uint64_t a) { H.call(c, a); }
static void say(const char *fmt, ...) {
    char line[400]; va_list a; va_start(a, fmt); vsnprintf(line, sizeof line, fmt, a); va_end(a);
    size_t n = strlen(line); if (n && line[n - 1] == '\n') line[n - 1] = 0;
    if (H.log) H.log(line);
}
static void out(const char *fmt, ...) {
    va_list a; va_start(a, fmt); int n = vsnprintf(g_buf + g_len, (size_t)(g_cap - g_len), fmt, a); va_end(a);
    if (n > 0) g_len += n;
    if (g_len > g_cap - 1) g_len = g_cap - 1;
}
static void num(const char *key, float f) { if (isfinite(f)) out(",\"%s\":%.7g", key, (double)f); else out(",\"%s\":null", key); }

#include "tf_obs_body.inc"

/*

*/
static Fn F_islink = {LB("24LinkModule__is_link_impl" BOMA "i"), 0}, F_lparent = {LB("37LinkModule__get_parent_object_id_impl" BOMA "i"), 0},
          F_lnode = {LB("35LinkModule__get_node_object_id_impl" BOMA "i"), 0};
static uint32_t g_istride; static int g_istate;
static void items_init(void) {
    const char *e = getenv("TF_ITEMS");
    g_istate = -1;
    if (g_wstate <= 0 || (e && e[0] == '0')) return;
    uint64_t a = fn_addr(&F_active); if (!a) return;
    uint32_t bl = rd32(a + 0xc); if ((bl & 0xfc000000u) != 0x94000000u) return;
    uint64_t t = a + 0xc + (uint64_t)((int64_t)((int32_t)((bl & 0x3ffffffu) << 6) >> 6) * 4);
    for (uint64_t p = t; p < t + 0x100 && g_istate < 0; p += 4) {
        if ((rd32(p) & 0x9f00001fu) != 0x90000008u || (rd32(p + 4) & 0xffc003ffu) != 0xf9400108u || rd32(p + 8) != 0xf9401109u) continue;
        for (uint64_t q = p + 12; q < p + 48; q += 4) { uint32_t m = rd32(q); if ((m & 0xffe0001fu) == 0x5280000au) { g_istride = (m >> 5) & 0xffffu; g_istate = 1; break; } }
    }
    say("[tf] items list: %s (slot 0x%x)", g_istate > 0 ? "on" : "off: lookup code not recognised", g_istride);
}
static void obs_items(Ctx *c) {
    if (!g_istate && g_wstate) items_init();
    if (g_istate <= 0) return;
    uint64_t mgr = rd64(g_wholder), pool = gptr(mgr) ? rd64(mgr + 0x20) : 0, base = gptr(pool) ? rd64(pool + 8) : 0;
    unsigned count = gptr(pool) ? rd32(pool + 0x18) : 0, n = 0;
    if (count > 4096) count = 0;
    out(",\"inx_obj\":[");
    for (unsigned i = 0; gptr(base) && i < count && n < 16; i++) {
        uint64_t o = base + (uint64_t)i * g_istride; uint32_t id = rd32(o + 8);
        if (id >> 28 != 4 || ((id >> 16) & 0xfff) != i || rd8(o + 0x3a) <= 3) continue;
        if (!(gcall(c, &F_active, id, 0, 0, NULL) & 0xff)) continue;
        uint64_t m = gcall(c, &F_boma, id, 0, 0, NULL); if (!gptr(m)) continue;
        if (!gptr(rd64(m + 0x38)) || !gptr(rd64(m + 0x40))) continue;         /* no place or no status: not in the game yet */
        int atk = 0; if (gptr(rd64(m + 0xa0))) for (int k = 0; k < 8 && !atk; k++) atk = (int)(gcall(c, &F_isatk, m, (uint64_t)k, 0, NULL) & 0xff);
        out("%s{\"o\":%u,\"cat\":4,\"k\":%d,\"st\":%d,\"atk\":%d", n++ ? "," : "", id, (int)gcall(c, &F_kind, id, 0, 0, NULL), (int)gcall(c, &F_status, m, 0, 0, NULL), atk ? 1 : 0);
        num("x", gfloat(c, &F_x, m, 0)); num("y", gfloat(c, &F_y, m, 0)); num("lr", gfloat(c, &F_lr, m, 0));
        if (gptr(rd64(m + 0x68))) { num("vx", gfloat(c, &F_vx, m, 1)); num("vy", gfloat(c, &F_vy, m, 1)); }
        long long par = -1, nod = -1; uint64_t lm = rd64(m + 0xd0), nl = gptr(lm) ? rd64(lm + 0x10) : 0;
        if (fn_addr(&F_islink)) for (int l = 0; l < (nl > 32 ? 32 : (int)nl); l++)
            if (gcall(c, &F_islink, m, (uint64_t)l, 0, NULL) & 0xff) { par = (uint32_t)gcall(c, &F_lparent, m, (uint64_t)l, 0, NULL); nod = (uint32_t)gcall(c, &F_lnode, m, (uint64_t)l, 0, NULL); break; }
        out(",\"link\":[%lld,%lld]}", par, nod);
    }
    out("]");
}

#define SCRIPT_RNG_ROOT 0x71052c35b0ull                   /* 13.0.5 (OpenSmash: game_addr.h) */
static void script_rng(void) {
    uint64_t holder = rd64(SCRIPT_RNG_ROOT), vec = holder ? rd64(holder) : 0, b = vec ? rd64(vec) : 0, e = vec ? rd64(vec + 8) : 0;
    if (!b || e - b != 9 * 20) return;
    out(",\"script_rng\":[");
    for (int i = 0; i < 45; i++) out("%s%u", i ? "," : "", rd32(b + 4 * (uint64_t)i));
    out("]");
}

int tf_obs_init(const TfHost *host) {
    H = *host;
    static Fn *const need[] = {&F_inst, &F_count, &F_eid, &F_entry, &F_info, &F_cur, &F_num, &F_idat, &F_ready, &F_result, &F_topn, &F_top,
        &F_stock, &F_cpu, &F_boma, &F_active, &F_kind, &F_stage, &F_remain, &F_status, &F_sit, &F_stop, &F_x, &F_y, &F_lr, &F_dmg, &F_mframe,
        &F_motion, &F_sx, &F_sy, &F_btn, &F_vx, &F_vy, &F_wint, &F_wfloat, &F_wflag, &F_hitst, &F_hitstop, &F_energy, &F_esx, &F_esy,
        &F_clatter, &F_cliffid, &F_catch, &F_capture, &F_isatk, &F_atkdata, &F_entryid, &F_founder, &F_dead, &F_camr};
    int missing = 0;
    for (size_t i = 0; i < sizeof need / sizeof need[0]; i++)
        if (!fn_addr(need[i])) { missing++; say("[tf] the game exports no %s", need[i]->name); }
    say("[tf] observation: %d of %d game functions found", (int)(sizeof need / sizeof need[0]) - missing, (int)(sizeof need / sizeof need[0]));
    return !missing;
}

static uint64_t manager(void) { uint64_t inst = fn_addr(&F_inst); return inst ? rd64(inst) : 0; }

void tf_obs_phase(void *cpu, TfPhase *p) {
    Ctx *c = (Ctx *)cpu;
    memset(p, 0, sizeof *p);
    p->stage = p->remaining = p->winner = -1; p->kind[0] = p->kind[1] = -1;
    uint64_t mgr = manager();
    if (!mgr) return;
    p->ready = (int)(gcall(c, &F_ready, mgr, 0, 0, NULL) & 0xff) != 0;
    p->result = (int)(gcall(c, &F_result, mgr, 0, 0, NULL) & 0xff) != 0;
    if (!p->ready && !p->result) return;
    int n = (int)gcall(c, &F_count, mgr, 0, 0, NULL); if (n < 0 || n > 8) n = 0;
    p->entries = n;
    if (p->ready) { p->stage = (int)gcall(c, &F_stage, 0, 0, 0, NULL); p->remaining = (int)gcall(c, &F_remain, 0, 0, 0, NULL); }
    for (int i = 0; i < n; i++) {
        int id = (int)gcall(c, &F_eid, mgr, (uint64_t)i, 0, NULL); if (id < 0 || id >= 2) continue;
        uint64_t info = gcall(c, &F_info, mgr, (uint64_t)id, 0, NULL); if (!info) continue;
        p->entry[id] = 1;
        p->stock[id] = (int)gcall(c, &F_stock, info, 0, 0, NULL);
        p->cpu[id] = (gcall(c, &F_cpu, info, 0, 0, NULL) & 0xff) != 0;
        uint64_t entry = p->ready ? gcall(c, &F_entry, mgr, (uint64_t)id, 0, NULL) : 0; if (!entry) continue;
        unsigned object = (unsigned)gcall(c, &F_cur, entry, 0, 0, NULL);
        if (object == 0x50000000u || !(gcall(c, &F_active, object, 0, 0, NULL) & 0xff)) continue;
        uint64_t ma = gcall(c, &F_boma, object, 0, 0, NULL); if (!ma) continue;
        p->kind[id] = (int)gcall(c, &F_kind, object, 0, 0, NULL);
        gcall(c, &F_dmg, ma, 0, 0, &p->damage[id]);
    }
    if (p->result) {
        p->winners = (int)gcall(c, &F_topn, mgr, 0, 0, NULL); if (p->winners < 0 || p->winners > 8) p->winners = 0;
        if (p->winners) p->winner = (int)gcall(c, &F_top, mgr, 0, 0, NULL);
    }
}

int tf_obs_json(void *cpu, const TfPhase *ph, const TfTick *t, char *buf, int cap) {
    Ctx *c = (Ctx *)cpu;
    int ready = ph->ready, result = ph->result, n = ph->entries;
    uint64_t mgr = manager();
    g_buf = buf; g_cap = cap; g_len = 0; g_fight_frame = t->fight_frame;
    out("{\"schema\":1,\"iteration\":%llu,\"episode\":%llu,\"time_ns\":%llu,\"ready\":%s,\"result\":%s,\"stage\":%d,\"remaining\":%d,\"entries\":%d,\"fighters\":[",
        (unsigned long long)t->iteration, (unsigned long long)t->episode, (unsigned long long)t->time_ns, ready ? "true" : "false",
        result ? "true" : "false", ready ? ph->stage : -1, ready ? ph->remaining : -1, n);
    int emitted = 0;
    if (ready) for (int i = 0; i < n; i++) {
        int id = (int)gcall(c, &F_eid, mgr, (uint64_t)i, 0, NULL); if (id < 0 || id >= 8) continue;
        uint64_t entry = gcall(c, &F_entry, mgr, (uint64_t)id, 0, NULL), info = gcall(c, &F_info, mgr, (uint64_t)id, 0, NULL);
        if (!entry || !info) continue;
        unsigned current = (unsigned)gcall(c, &F_cur, entry, 0, 0, NULL), count = (unsigned)gcall(c, &F_num, entry, 0, 0, NULL);
        if (count > 8) continue;
        for (unsigned sub = 0; sub < count; sub++) {
            unsigned object = (unsigned)gcall(c, &F_idat, entry, sub, 0, NULL);
            if (object == 0x50000000u || !(gcall(c, &F_active, object, 0, 0, NULL) & 0xff)) continue;
            uint64_t ma = gcall(c, &F_boma, object, 0, 0, NULL); if (!ma) continue;
            unsigned buttons = 0; for (int b = 0; b < 18; b++) if (gcall(c, &F_btn, ma, (uint64_t)b, 0, NULL) & 0xff) buttons |= 1u << b;
            int kind = (int)gcall(c, &F_kind, object, 0, 0, NULL);
            float f = 0;
            out("%s{\"entry\":%d,\"sub\":%u,\"object\":%u,\"current\":%s,\"kind\":%d,\"cpu\":%s,\"stock\":%d,\"status\":%d,\"situation\":%d,\"stopped\":%s,\"motion\":%llu,\"control_buttons\":%u",
                emitted++ ? "," : "", id, sub, object, object == current ? "true" : "false", kind,
                (gcall(c, &F_cpu, info, 0, 0, NULL) & 0xff) ? "true" : "false", (int)gcall(c, &F_stock, info, 0, 0, NULL),
                (int)gcall(c, &F_status, ma, 0, 0, NULL), (int)gcall(c, &F_sit, ma, 0, 0, NULL),
                (gcall(c, &F_stop, ma, 0, 0, NULL) & 0xff) ? "true" : "false", (unsigned long long)gcall(c, &F_motion, ma, 0, 0, NULL), buttons);
            gcall(c, &F_x, ma, 0, 0, &f); num("x", f); gcall(c, &F_y, ma, 0, 0, &f); num("y", f); gcall(c, &F_lr, ma, 0, 0, &f); num("facing", f);
            gcall(c, &F_dmg, ma, 0, 0, &f); num("damage", f); gcall(c, &F_mframe, ma, 0, 0, &f); num("motion_frame", f);
            gcall(c, &F_sx, ma, 0, 0, &f); num("stick_x", f); gcall(c, &F_sy, ma, 0, 0, &f); num("stick_y", f);
            gcall(c, &F_vx, ma, 1, 0, &f); num("speed_x", f); gcall(c, &F_vy, ma, 1, 0, &f); num("speed_y", f);
            out(",\"jumps_used\":%d,\"jumps_max\":%d", (int)gcall(c, &F_wint, ma, 0x10000002, 0, NULL), (int)gcall(c, &F_wint, ma, 0x10000003, 0, NULL));
            obs_fighter(c, ma, kind);
            out("}");
        }
    }
    out("],\"run_id\":\"%016llx\",\"players\":[", (unsigned long long)t->run_id);
    int players = 0;
    if (ready || result) for (int i = 0; i < n; i++) {
        int id = (int)gcall(c, &F_eid, mgr, (uint64_t)i, 0, NULL); if (id < 0 || id >= 8) continue;
        uint64_t info = gcall(c, &F_info, mgr, (uint64_t)id, 0, NULL); if (!info) continue;
        out("%s{\"entry\":%d,\"stock\":%d,\"cpu\":%s}", players++ ? "," : "", id, (int)gcall(c, &F_stock, info, 0, 0, NULL),
            (gcall(c, &F_cpu, info, 0, 0, NULL) & 0xff) ? "true" : "false");
    }
    out("],\"top_entries\":[");
    for (int i = 0; result && i < ph->winners; i++) out("%s%d", i ? "," : "", (int)gcall(c, &F_top, mgr, (uint64_t)i, 0, NULL));
    out("],\"trace_drops\":0,\"hid\":[");
    for (int p = 0; p < 2; p++) out("%s{\"port\":%d,\"tag\":%llu,\"reads\":%llu}", p ? "," : "", p, (unsigned long long)t->pad[p].tag, (unsigned long long)t->pad[p].reads);
    out("],\"chunk_sync\":%s,\"chunk_sync_ports\":%u,\"chunk_sync_timeouts\":%llu,\"chunk_sync_waits\":%llu,\"chunk_sync_wait_us\":%.3f",
        t->sync_ports ? "true" : "false", t->sync_ports, (unsigned long long)t->sync_timeouts, (unsigned long long)t->sync_waits, t->sync_wait_ns / 1000.0);
    out(",\"sync_timeouts\":%llu,\"sync_faulted_frames\":%llu,\"sync_recoveries\":%llu,\"sync_faulted\":%s",
        (unsigned long long)t->ep_timeouts, (unsigned long long)t->ep_faulted_frames, (unsigned long long)t->ep_recoveries,
        t->sync_ports && t->sync_faulted ? "true" : "false");
    if (ready) script_rng();
    out(",\"pads\":[");
    for (int p = 0; p < 2; p++) { const TfPad *q = &t->pad[p];
        out("%s{\"port\":%d,\"buttons\":%u,\"lx\":%d,\"ly\":%d,\"rx\":%d,\"ry\":%d,\"tl\":%u,\"tr\":%u,\"polls\":%u,\"mixed\":%u}", p ? "," : "", p,
            q->buttons, q->lx, q->ly, q->rx, q->ry, q->tl, q->tr, q->polls, q->mixed); }
    out("]");
    obs_world(c, ready && !result);
    if (ready && !result) obs_items(c);
    out(",\"host\":\"opensmash\",\"action_chunk_size\":2,\"observation_stride\":1,\"checked_timer_intervals\":0,\"bad_timer_intervals\":0,"
        "\"cpu_ablation\":0,\"cpu_requested\":0,\"maintenance_frames\":0,\"unpaced\":%s,\"skip_draws\":false,\"fixed_step\":%s,"
        "\"suppressed_refreshes\":0,\"rejected_commands\":%llu,\"send_drops\":%llu,\"lite\":0,\"lite_skips\":[0,0,0,0],\"missing_calls\":%llu}\n",
        t->unpaced ? "true" : "false", t->fixed_step ? "true" : "false", (unsigned long long)t->rejected, (unsigned long long)t->send_drops, (unsigned long long)g_bad);
    return g_len;
}
