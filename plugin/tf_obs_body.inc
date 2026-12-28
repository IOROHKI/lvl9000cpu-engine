/**/
/* ---- game calls (lua_bind getters, by mangled name), on the frame end's context, which is put back after each call */
typedef struct { const char *name; uint64_t addr; } Fn;
static uint64_t fn_addr(Fn *f) { if (!f->addr) f->addr = hook_address(f->name); return f->addr; }
static uint64_t gcall(Ctx *c, Fn *f, uint64_t x0, uint64_t x1, uint64_t x2, float *fret) {
    uint64_t a = fn_addr(f); if (!a) { g_bad++; if (fret) *fret = NAN; return 0; }
    Ctx saved = *c; c->x[0] = x0; c->x[1] = x1; c->x[2] = x2; memset(&c->v[0], 0, sizeof c->v[0]);
    call_indirect(c, a);
    uint64_t r = c->x[0]; if (fret) memcpy(fret, &c->v[0], 4);
    *c = saved; return r;
}
#define LB(n) "_ZN3app8lua_bind" n
#define BOMA "EPNS_26BattleObjectModuleAccessorE"
static Fn F_inst = {"_ZN3lib9SingletonIN3app14FighterManagerEE9instance_E"};
static Fn F_count = {LB("32FighterManager__entry_count_implEPNS_14FighterManagerE")}, F_eid = {LB("33FighterManager__get_entry_id_implEPNS_14FighterManagerEi")},
          F_entry = {LB("38FighterManager__get_fighter_entry_implEPNS_14FighterManagerENS_14FighterEntryIDE")},
          F_info = {LB("44FighterManager__get_fighter_information_implEPNS_14FighterManagerENS_14FighterEntryIDE")},
          F_cur = {LB("37FighterEntry__current_fighter_id_implEPNS_12FighterEntryE")}, F_num = {LB("30FighterEntry__fighter_num_implEPNS_12FighterEntryE")},
          F_idat = {LB("33FighterEntry__get_fighter_id_implEPNS_12FighterEntryEib")},
          F_ready = {LB("32FighterManager__is_ready_go_implEPNS_14FighterManagerE")}, F_result = {LB("35FighterManager__is_result_mode_implEPNS_14FighterManagerE")},
          F_topn = {LB("44FighterManager__get_top_rank_player_num_implEPNS_14FighterManagerE")}, F_top = {LB("40FighterManager__get_top_rank_player_implEPNS_14FighterManagerEi")},
          F_stock = {LB("36FighterInformation__stock_count_implEPNS_18FighterInformationE")}, F_cpu = {LB("41FighterInformation__is_operation_cpu_implEPNS_18FighterInformationE")},
          F_boma = {"_ZN3app16sv_battle_object15module_accessorEj"}, F_active = {"_ZN3app16sv_battle_object9is_activeEj"}, F_kind = {"_ZN3app16sv_battle_object4kindEj"},
          F_stage = {"_ZN3app14sv_information8stage_idEv"}, F_remain = {"_ZN3app14sv_information27get_remaining_time_as_frameEv"},
          F_status = {LB("30StatusModule__status_kind_impl" BOMA)}, F_sit = {LB("33StatusModule__situation_kind_impl" BOMA)}, F_stop = {LB("24StopModule__is_stop_impl" BOMA)},
          F_x = {LB("25PostureModule__pos_x_impl" BOMA)}, F_y = {LB("25PostureModule__pos_y_impl" BOMA)}, F_lr = {LB("22PostureModule__lr_impl" BOMA)},
          F_dmg = {LB("25DamageModule__damage_impl" BOMA "i")}, F_mframe = {LB("24MotionModule__frame_impl" BOMA)}, F_motion = {LB("30MotionModule__motion_kind_impl" BOMA)},
          F_sx = {LB("31ControlModule__get_stick_x_impl" BOMA)}, F_sy = {LB("31ControlModule__get_stick_y_impl" BOMA)},
          F_btn = {LB("35ControlModule__check_button_on_impl" BOMA "i")},
          F_vx = {LB("35KineticModule__get_sum_speed_x_impl" BOMA "i")}, F_vy = {LB("35KineticModule__get_sum_speed_y_impl" BOMA "i")},
          F_wint = {LB("24WorkModule__get_int_impl" BOMA "i")};

/* ---- observation level 2 fields (SSBU_AI_OBS, default 1 = on; 0 = the original observation byte for byte; 2 = also the
 * attack boxes). Appended keys only; every call is a getter (WorkModule get_*, HitModule / StopModule / KineticModule /
 * ControlModule / GroundModule getters) or a plain read of guest memory: no game state is written, no RNG is drawn.
 * Constants: lua_const values of 13.0.x (FIGHTER_INSTANCE_WORK_ID_*, FIGHTER_KINETIC_ENERGY_ID_DAMAGE = 4, ...). */
static int g_obs = 1;
static Fn F_wfloat = {LB("26WorkModule__get_float_impl" BOMA "i")}, F_wflag = {LB("24WorkModule__is_flag_impl" BOMA "i")},
          F_hitst = {LB("32HitModule__get_total_status_impl" BOMA "i")}, F_hitstop = {LB("40StopModule__get_hit_stop_real_frame_impl" BOMA)},
          F_energy = {LB("30KineticModule__get_energy_impl" BOMA "i")}, F_esx = {LB("31KineticEnergy__get_speed_x_implEPNS_13KineticEnergyE")},
          F_esy = {LB("31KineticEnergy__get_speed_y_implEPNS_13KineticEnergyE")}, F_clatter = {LB("36ControlModule__get_clatter_time_impl" BOMA "i")},
          F_cliffid = {LB("38GroundModule__get_cliff_id_uint32_impl" BOMA)},
          F_catch = {LB("26CatchModule__is_catch_impl" BOMA)}, F_capture = {LB("30CaptureModule__is_capture_impl" BOMA)},
          F_isatk = {LB("28AttackModule__is_attack_impl" BOMA "ib")}, F_atkdata = {LB("30AttackModule__attack_data_impl" BOMA "ib")},
          F_entryid = {"_ZN3app16sv_battle_object8entry_idEj"}, F_founder = {"_ZN3app16sv_battle_object14get_founder_idEj"},
          F_dead = {"_ZN3app17sv_camera_manager10dead_rangeEP9lua_State"}, F_camr = {"_ZN3app17sv_camera_manager12camera_rangeEv"};
static uint64_t g_fight_frame;                       /* observations since this episode's fight began (ready) */
static void num4(Ctx *c, const char *key, Fn *f) {   /* a getter returning a Vector4f in s0..s3 (HFA) */
    uint64_t a = fn_addr(f); if (!a) { g_bad++; return; }
    Ctx saved = *c; c->x[0] = 0; memset(&c->v[0], 0, 4 * sizeof c->v[0]);
    call_indirect(c, a);
    float v[4]; for (int i = 0; i < 4; i++) memcpy(&v[i], &c->v[i], 4);
    *c = saved;
    out(",\"%s\":[", key);
    for (int i = 0; i < 4; i++) { if (isfinite(v[i])) out("%s%.7g", i ? "," : "", (double)v[i]); else out("%snull", i ? "," : ""); }
    out("]");
}
static float rdf(uint64_t a) { uint32_t u = rd32(a); float f; memcpy(&f, &u, 4); return f; }
static float gfloat(Ctx *c, Fn *f, uint64_t x0, uint64_t x1) { float r = NAN; gcall(c, f, x0, x1, 0, &r); return r; }
/* the attack boxes (SSBU_AI_OBS=2), at most 4: AttackModule::is_attack(id, false), then the AttackData it keeps
 * (attack_data(id, false), read only): offset / offset2 (f32 x, y, z at +0x00 / +0x10: the capsule ends, relative to the
 * bone, not world positions), f32 +0x20 damage, f32 +0x24 radius, u32 +0x28 angle (361: the Sakurai angle), +0x2c knockback
 * growth, +0x30 fixed, +0x34 base, u64 +0x48 the bone (hash40). The world position is not exposed by a plain getter
 * (AttackModule::center_pos is not one); offsets are in the bone's frame, scaled by the fighter. */
static void attack_boxes(Ctx *c, uint64_t ma) {
    int n = 0;
    out(",\"hitboxes\":[");
    for (int i = 0; i < 8 && n < 4; i++) {
        if (!(gcall(c, &F_isatk, ma, (uint64_t)i, 0, NULL) & 0xff)) continue;
        uint64_t d = gcall(c, &F_atkdata, ma, (uint64_t)i, 0, NULL); if (!d) continue;
        out("%s{\"id\":%d", n++ ? "," : "", i);
        num("damage", rdf(d + 0x20)); num("size", rdf(d + 0x24));
        out(",\"angle\":%d,\"kbg\":%d,\"fkb\":%d,\"bkb\":%d", (int)rd32(d + 0x28), (int)rd32(d + 0x2c), (int)rd32(d + 0x30), (int)rd32(d + 0x34));
        num("ox", rdf(d)); num("oy", rdf(d + 4)); num("oz", rdf(d + 8)); num("ox2", rdf(d + 0x10)); num("oy2", rdf(d + 0x14)); num("oz2", rdf(d + 0x18));
        out(",\"bone\":%llu}", (unsigned long long)rd64(d + 0x48));
    }
    out("]");
}
static void obs_fighter(Ctx *c, uint64_t ma, int kind) {
    if (!g_obs) return;
    float kx = NAN, ky = NAN;
    num("shield", gfloat(c, &F_wfloat, ma, 0x6)); num("shield_max", gfloat(c, &F_wfloat, ma, 0x8));
    num("hitstun", gfloat(c, &F_wfloat, ma, 0x13));
    out(",\"hitlag\":%d,\"hit_status\":%d", (int)gcall(c, &F_hitstop, ma, 0, 0, NULL), (int)gcall(c, &F_hitst, ma, 0, 0, NULL));
    out(",\"airdodge_used\":%s,\"cliff_count\":%d,\"cliff_id\":%d",
        (gcall(c, &F_wflag, ma, 0x20000099, 0, NULL) & 0xff) ? "true" : "false", (int)gcall(c, &F_wint, ma, 0x100000AB, 0, NULL),
        (int)gcall(c, &F_cliffid, ma, 0, 0, NULL));
    uint64_t e = gcall(c, &F_energy, ma, 4, 0, NULL);          /* FIGHTER_KINETIC_ENERGY_ID_DAMAGE: the launch (knockback) speed */
    if (e) { kx = gfloat(c, &F_esx, e, 0); ky = gfloat(c, &F_esy, e, 0); }
    num("kb_x", kx); num("kb_y", ky);
    out(",\"catching\":%s,\"captured\":%s", (gcall(c, &F_catch, ma, 0, 0, NULL) & 0xff) ? "true" : "false",
        (gcall(c, &F_capture, ma, 0, 0, NULL) & 0xff) ? "true" : "false");
    num("clatter", gfloat(c, &F_clatter, ma, 0));
    if (kind == 0x5c)                                     /* FIGHTER_KIND_DEMON (Kazuya): FIGHTER_DEMON_INSTANCE_WORK_ID_* */
        out(",\"demon\":{\"rage_enabled\":%s,\"rage_done\":%s,\"rage_frame\":%d,\"rage_count\":%d,\"no_air_hi\":%s,\"no_air_s\":%s}",
            (gcall(c, &F_wflag, ma, 0x200000E3, 0, NULL) & 0xff) ? "true" : "false", (gcall(c, &F_wflag, ma, 0x200000E4, 0, NULL) & 0xff) ? "true" : "false",
            (int)gcall(c, &F_wint, ma, 0x100000C9, 0, NULL), (int)gcall(c, &F_wint, ma, 0x100000CA, 0, NULL),
            (gcall(c, &F_wflag, ma, 0x200000EB, 0, NULL) & 0xff) ? "true" : "false", (gcall(c, &F_wflag, ma, 0x200000EA, 0, NULL) & 0xff) ? "true" : "false");
    if (g_obs >= 2) attack_boxes(c, ma);
}
/*


*/
static uint64_t g_wholder; static uint32_t g_wstride; static int g_wstate;
static void weapons_init(void) {
    g_wstate = -1;
    uint64_t a = fn_addr(&F_active); if (!a) return;
    uint32_t bl = rd32(a + 0xc); if ((bl & 0xfc000000u) != 0x94000000u) return;
    int64_t off = (int64_t)((int32_t)((bl & 0x3ffffffu) << 6) >> 6) * 4;
    uint64_t t = a + 0xc + (uint64_t)off;
    if (rd32(t) != 0x531c7c08u) return;                   /* lsr w8, w0, #28 */
    for (uint64_t p = t; p < t + 0x100; p += 4) {
        uint32_t i0 = rd32(p), i1 = rd32(p + 4), i2 = rd32(p + 8);
        if ((i0 & 0x9f00001fu) != 0x90000008u || (i1 & 0xffc003ffu) != 0xf9400108u || i2 != 0xf9400509u) continue;   /**/
        int64_t imm = (int64_t)((((i0 >> 5) & 0x7ffffu) << 2) | ((i0 >> 29) & 3)); if (imm & (1ll << 20)) imm -= 1ll << 21;
        uint64_t holder = (p & ~0xfffull) + (uint64_t)(imm << 12) + 8ull * ((i1 >> 10) & 0xfffu);
        for (uint64_t q = p + 12; q < p + 48; q += 4) {
            uint32_t m = rd32(q);
            if ((m & 0xffe0001fu) == 0x5280000au) { g_wstride = (m >> 5) & 0xffffu; g_wholder = holder; g_wstate = 1; break; }
        }
        break;
    }
    say("[ai] weapons list: %s (holder %llx, slot 0x%x)\n", g_wstate > 0 ? "on" : "off: lookup code not recognised",
           (unsigned long long)g_wholder, g_wstride);
}
/* Stage floors (ledges, platforms, moving platforms), every frame: the ground-collision manager the game's own queries
 * walk (app::ground::is_valid reads its holder; ray_check_for_ground_trace FUN 0x71015cd030 in 13.0.4 walks it): groups
 * at manager + 0x30 + 8 bit for the bits of [+0x134] & [+0x138]; each group a ring of collisions (head at group + 8, next
 * at +0); each collision: active byte +0xe0, a ring of lines at +0x80; each line: valid byte +0x100, attributes +0xc4
 * (0x800 floor, 0x2000 drop-through), left / right point pointers +0x88 / +0x90 with the current position at point + 0x10.
 * Floor lines that share a point are joined into one surface: [left x, left y, right x, right y, drop-through, collision].
 * Plain reads; a pattern mismatch turns it off. */
static uint64_t g_gholder; static int g_gstate;
static void floors_init(void) {
    static Fn F_gvalid = {"_ZN3app6ground8is_validEPKNS_19GroundCollisionLineE"};
    g_gstate = -1;
    uint64_t a = fn_addr(&F_gvalid); if (!a) return;
    for (uint64_t p = a; p < a + 0x40; p += 4) {
        uint32_t i0 = rd32(p), i1 = rd32(p + 4), i2 = rd32(p + 8);
        if ((i0 & 0x9f00001fu) != 0x9000000au || (i1 & 0xffc003ffu) != 0xf940014au || i2 != 0xb941394au) continue;   /**/
        int64_t imm = (int64_t)((((i0 >> 5) & 0x7ffffu) << 2) | ((i0 >> 29) & 3)); if (imm & (1ll << 20)) imm -= 1ll << 21;
        g_gholder = (p & ~0xfffull) + (uint64_t)(imm << 12) + 8ull * ((i1 >> 10) & 0xfffu); g_gstate = 1; break;
    }
    say("[ai] stage floors: %s (holder %llx)\n", g_gstate > 0 ? "on" : "off: code not recognised", (unsigned long long)g_gholder);
}
static int gptr(uint64_t p) { return p && !(p & 7) && p >= 0x10000ull && p < (1ull << 48); }
static void obs_floors(void) {
    if (!g_gstate) floors_init();
    if (g_gstate < 0) return;
    enum { MAXS = 128 };
    struct { uint64_t l, r; float lx, ly, rx, ry; int pass, col, used; } s[MAXS]; int ns = 0, ncol = 0;
    uint64_t mgr = rd64(g_gholder); if (!gptr(mgr)) return;
    uint32_t mask = rd32(mgr + 0x134) & rd32(mgr + 0x138);
    for (int bit = 0; bit < 32; bit++) {
        if (!(mask >> bit & 1)) continue;
        uint64_t grp = rd64(mgr + 0x30 + 8ull * (unsigned)bit); if (!gptr(grp)) continue;
        uint64_t head = grp + 8; int gc = 0;
        for (uint64_t col = rd64(head); gptr(col) && col != head && gc < 256; col = rd64(col), gc++, ncol++) {
            if (!rd8(col + 0xe0)) continue;
            uint64_t lh = col + 0x80; int lc = 0;
            for (uint64_t ln = rd64(lh); gptr(ln) && ln != lh && lc < 4096; ln = rd64(ln), lc++) {
                uint32_t at = rd32(ln + 0xc4);
                if (!rd8(ln + 0x100) || !(at & 0x800) || ns >= MAXS) continue;
                uint64_t lp = rd64(ln + 0x88), rp = rd64(ln + 0x90); if (!gptr(lp) || !gptr(rp)) continue;
                s[ns].l = lp; s[ns].r = rp; s[ns].lx = rdf(lp + 0x10); s[ns].ly = rdf(lp + 0x14); s[ns].rx = rdf(rp + 0x10); s[ns].ry = rdf(rp + 0x14);
                s[ns].pass = (at & 0x2000) != 0; s[ns].col = ncol; s[ns].used = 0; ns++;
            }
        }
    }
    out(",\"floors\":[");
    int nout = 0;
    for (int i = 0; i < ns; i++) {                       /* a surface starts at a segment no other segment ends at */
        int starts = 1; for (int j = 0; j < ns; j++) if (j != i && s[j].r == s[i].l && s[j].col == s[i].col) { starts = 0; break; }
        if (!starts || s[i].used) continue;
        int k = i, guard = 0; s[k].used = 1;
        for (;;) {
            int nx = -1; for (int j = 0; j < ns; j++) if (!s[j].used && s[j].l == s[k].r && s[j].col == s[k].col) { nx = j; break; }
            if (nx < 0 || ++guard > MAXS) break;
            k = nx; s[k].used = 1;
        }
        if (nout < 24 && isfinite(s[i].lx) && isfinite(s[k].rx))
            out("%s[%.6g,%.6g,%.6g,%.6g,%d,%d]", nout++ ? "," : "", (double)s[i].lx, (double)s[i].ly, (double)s[k].rx, (double)s[k].ry, s[i].pass, s[i].col);
    }
    out("]");
}
static void obs_world(Ctx *c, int ready) {
    if (!g_obs) return;
    out(",\"fight_frame\":%llu", (unsigned long long)g_fight_frame);
    if (!ready) return;
    num4(c, "blast", &F_dead); num4(c, "camera_range", &F_camr);
    obs_floors();
    if (!g_wstate) weapons_init();
    if (g_wstate < 0) return;
    out(",\"weapons\":[");
    uint64_t mgr = rd64(g_wholder), pool = mgr ? rd64(mgr + 8) : 0, base = pool ? rd64(pool + 8) : 0;
    unsigned count = pool ? rd32(pool + 0x18) : 0, n = 0;
    if (count > 4096) count = 0;
    for (unsigned i = 0; base && i < count && n < 8; i++) {
        uint64_t o = base + (uint64_t)i * g_wstride; uint32_t id = rd32(o + 8);
        if (id >> 28 != 1 || ((id >> 16) & 0xfff) != i || rd8(o + 0x3a) <= 3) continue;
        if (!(gcall(c, &F_active, id, 0, 0, NULL) & 0xff)) continue;
        uint64_t ma = gcall(c, &F_boma, id, 0, 0, NULL); if (!ma) continue;
        unsigned founder = (unsigned)gcall(c, &F_founder, id, 0, 0, NULL);
        int atk = 0; for (int k = 0; k < 4 && !atk; k++) atk = (int)(gcall(c, &F_isatk, ma, (uint64_t)k, 0, NULL) & 0xff);
        out("%s{\"object\":%u,\"kind\":%d,\"entry\":%d,\"founder\":%u,\"status\":%d,\"attack\":%s", n++ ? "," : "", id,
            (int)gcall(c, &F_kind, id, 0, 0, NULL), (int)gcall(c, &F_entryid, id, 0, 0, NULL), founder,
            (int)gcall(c, &F_status, ma, 0, 0, NULL), atk ? "true" : "false");
        num("x", gfloat(c, &F_x, ma, 0)); num("y", gfloat(c, &F_y, ma, 0)); num("facing", gfloat(c, &F_lr, ma, 0));
        num("speed_x", gfloat(c, &F_vx, ma, 1)); num("speed_y", gfloat(c, &F_vy, ma, 1));
        out(",\"owner_link\":%d}", (int)gcall(c, &F_wint, ma, 0x10000000, 0, NULL));   /* WEAPON_INSTANCE_WORK_ID_INT_LINK_OWNER */
    }
    out("]");
}

