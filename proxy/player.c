/* Player-entity probe (first person groundwork). Triggered by the file probe.now; runs once on the game thread in
 * head_post. Walks pointers from the CameraView object and its per-camera instance blocks (0x350 bytes each) up to
 * depth 3, collects "entities": objects whose vtable (in .rdata) has >= 234 code pointers (slot 0x3A4 = the
 * animation-component getter used by FUN_0047cb50). For each, calls the same API FUN_0047cb50 uses:
 *   anim = ent->vf[0x3A4/4]();  anim->vf[0x98/4](&bone, "m_neck2");  anim->vf[0xA8/4](&out, &bone);
 * and logs the neck position and its distance to the game camera. Output: trace/player_probe.txt.
 * #included by ds3trace.c after headpose.c / vr.c. */

#define TEXT_LO 0x00401000u
#define TEXT_HI 0x00d1b0b5u
#define RDATA_LO 0x00d1c000u
#define RDATA_HI 0x00ea4fe4u
#define NECK_NAME ((const char *)0x00d1fbcc)   /* "m_neck2" */


static DWORD rc_lo, rc_hi;   /* cached readable region */
static int readable(DWORD p, DWORD n) {
    if (p < 0x10000 || p > 0x7fff0000) return 0;
    if (p >= rc_lo && p + n <= rc_hi) return 1;
    MBI m;
    if (!VirtualQuery((void *)p, &m, sizeof m)) return 0;
    if (m.State != 0x1000 || (m.Protect & 0x101) || !(m.Protect & 0xee)) { rc_lo = rc_hi = 0; return 0; }   /* committed, not NOACCESS/GUARD */
    DWORD end = (DWORD)m.BaseAddress + (DWORD)m.RegionSize;
    rc_lo = (DWORD)m.BaseAddress; rc_hi = end;
    return p + n <= end;
}

static int is_entity(DWORD o) {
    if (!readable(o, 8)) return 0;
    DWORD vt = *(DWORD *)o;
    if (vt < RDATA_LO || vt >= RDATA_HI || !readable(vt, 0x3a8)) return 0;
    for (int i = 0; i <= 0x3a4 / 4; i++) { DWORD f = ((DWORD *)vt)[i]; if (f < TEXT_LO || f >= TEXT_HI) return 0; }
    return 1;
}

typedef DWORD (__thiscall *vf_get_t)(void *);
typedef DWORD (__thiscall *vf_find_t)(void *, DWORD *, const char *);
typedef DWORD (__thiscall *vf_xf_t)(void *, float *, DWORD *);

static DWORD probe_ents[256], probe_from[256]; static int probe_n;
static DWORD probe_seen[65536]; static int probe_seen_n;

static int seen(DWORD p) {   /* open-addressing hash set, 64k slots */
    DWORD h = (p >> 2) * 2654435761u;
    for (int k = 0; k < 65536; k++) {
        DWORD i = (h + k) & 65535;
        if (probe_seen[i] == p) return 1;
        if (!probe_seen[i]) { if (probe_seen_n < 60000) { probe_seen[i] = p; probe_seen_n++; } return 0; }
    }
    return 0;
}

static void walk(DWORD obj, int depth, DWORD span) {
    if (depth > 3 || probe_n >= 256 || !readable(obj, span)) return;
    for (DWORD off = 0; off < span; off += 4) {
        DWORD v = *(DWORD *)(obj + off);
        if (v < 0x10000 || (v >= 0x400000 && v < 0x1800000) || (v & 3)) continue;   /* skip image addresses */
        if (seen(v)) continue;
        if (is_entity(v)) { if (probe_n < 256) { probe_from[probe_n] = obj + off; probe_ents[probe_n++] = v; } }
        else walk(v, depth + 1, 0x200);
    }
}

/* FUN_00436170(i) = GetLocalPlayer(i) (cdecl): players[i]->vf[3](), validated; entity world position at +0x100.
 * Found via the Lua bindings GetPlayerDistanceTo/GetDoorStateData. */
#define GET_LOCAL_PLAYER 0x00436170
static DWORD get_player(void) { return ((DWORD (__cdecl *)(int))GET_LOCAL_PLAYER)(0); }

static DWORD neck_anim, neck_bone; static int neck_ok;
/* neck bone world position through the entity animation API used by FUN_0047cb50 */
static int neck_pos(DWORD p, float *out) {
    if (!is_entity(p)) return 0;
    DWORD vt = *(DWORD *)p;
    DWORD anim = ((vf_get_t)((DWORD *)vt)[0x3a4 / 4])((void *)p);
    if (!readable(anim, 8)) return 0;
    DWORD avt = *(DWORD *)anim;
    if (avt < RDATA_LO || avt >= RDATA_HI || !readable(avt, 0xac)) return 0;
    if (anim != neck_anim) { neck_bone = 0; ((vf_find_t)((DWORD *)avt)[0x98 / 4])((void *)anim, &neck_bone, NECK_NAME); neck_anim = anim; }
    float xf[16] = { 0 };
    ((vf_xf_t)((DWORD *)avt)[0xa8 / 4])((void *)anim, xf, &neck_bone);
    out[0] = xf[0]; out[1] = xf[1]; out[2] = xf[2];
    return 1;
}

static char *fmtv(char *o, const char *tag, const float *v, int n) {
    o += wsprintfA(o, "%s", tag); for (int i = 0; i < n; i++) o = fmtf(o, v[i]); o += wsprintfA(o, "\r\n"); return o;
}

static void player_probe(DWORD camview) {
    (void)camview;
    HANDLE keep = out; flush(); out = create("trace\\player_probe.txt");
    if (out == (HANDLE)-1) { out = keep; return; }
    static char b[2000]; char *o = b;
    DWORD p = get_player();
    o += wsprintfA(o, "frame %d player %08x\r\n", frame, p);
    if (p && readable(p, 0x200)) {
        DWORD vt = *(DWORD *)p;
        o += wsprintfA(o, "vt %08x is_entity %d vf3a4 %08x\r\n", vt, is_entity(p), is_entity(p) ? ((DWORD *)vt)[0x3a4 / 4] : 0);
        o = fmtv(o, "pos+100: ", (float *)(p + 0x100), 4);
        o = fmtv(o, "m+c0 r0: ", (float *)(p + 0xc0), 4); o = fmtv(o, "m+c0 r1: ", (float *)(p + 0xd0), 4);
        o = fmtv(o, "m+c0 r2: ", (float *)(p + 0xe0), 4); o = fmtv(o, "m+c0 r3: ", (float *)(p + 0xf0), 4);
    }
    float *cw = base_world;
    o = fmtv(o, "cam r0: ", cw, 4); o = fmtv(o, "cam r1: ", cw + 4, 4); o = fmtv(o, "cam r2: ", cw + 8, 4); o = fmtv(o, "cam r3: ", cw + 12, 4);
    put(b); flush();
    if (probe_call && p) {
        float n[3];
        int ok = neck_pos(p, n);
        o = b; o += wsprintfA(o, "neck api ok %d bone %08x anim %08x: ", ok, neck_bone, neck_anim); o = fmtv(o, "", n, 3);
        put(b); neck_ok = ok;
    }
    flush(); CloseHandle(out); out = keep;
}

/* First person: replace the game camera's base transform with a level, yaw-only frame at Isaac's neck (or, as a
 * fallback, at the entity position + fp_height). Head tracking is applied on top by cam_set_eye. "Level" means
 * relative to Isaac's own up (entity row +0xE0), not world Y: gravity can turn (chapter 2, the ship rolls and Isaac
 * runs on the windows) and a world-level camera then makes "forward" point into the wall. */
static float fp_height = 1.62f, fp_fwd = 0.25f, fp_rise = 0.10f;
static int player_up(float *U) {
    U[0] = 0; U[1] = 1; U[2] = 0;
    DWORD p = get_player();
    if (!p || !readable(p + 0xD0, 0x40)) return 0;
    float *u = (float *)(p + 0xE0), l = sqrtf_(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (l < 0.5f || l > 2.0f) return 0;
    for (int i = 0; i < 3; i++) U[i] = u[i] / l;
    return 1;
}
/* cutscene first person: eyes at the animated neck, facing where the body faces (shoulder line x up). The sign of
 * that cross product is learnt in normal play against the entity's forward row (+0xF0); the left-axis sign against the
 * game camera's row 0, as fp_adjust does. Smoothed so animation jitter doesn't shake the view. */
static int cin_fvotes, cin_lflip;
static int fp_shoulder_fwd(DWORD p, const float *U, float *f) {
    float ls[3], rs[3];
    if (!fp_bone_world(p, 0xe4540033, ls) || !fp_bone_world(p, 0x0c5c8dad, rs)) return 0;   /* l_shoulder, r_shoulder */
    float s[3] = { rs[0] - ls[0], rs[1] - ls[1], rs[2] - ls[2] };
    f[0] = U[1] * s[2] - U[2] * s[1]; f[1] = U[2] * s[0] - U[0] * s[2]; f[2] = U[0] * s[1] - U[1] * s[0];
    float d = f[0] * U[0] + f[1] * U[1] + f[2] * U[2]; for (int i = 0; i < 3; i++) f[i] -= d * U[i];
    float l = sqrtf_(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]); if (l < 0.05f) return 0;
    for (int i = 0; i < 3; i++) f[i] /= l;
    return 1;
}
static void fp_cinema_learn(DWORD p, const float *U) {
    float f[3]; if (!readable(p + 0xF0, 12) || !fp_shoulder_fwd(p, U, f)) return;
    float *e = (float *)(p + 0xF0), d = f[0] * e[0] + f[1] * e[1] + f[2] * e[2];
    if (d > 0.3f && cin_fvotes < 200) cin_fvotes++; else if (d < -0.3f && cin_fvotes > -200) cin_fvotes--;
}
static void fp_cinema(DWORD p, const float *U, float *w) {
    static float cf[3], cp[3]; static int cframe = -100;
    float f[3], nk[3];
    if (!fp_bone_world(p, 0x26abea81, nk)) return;                  /* m_neck2 */
    if (!fp_shoulder_fwd(p, U, f)) return;
    int flip = cin_fvotes < 0;
    if (cin_fvotes > -20 && cin_fvotes < 20 && readable(p + 0xF0, 12)) { float *e = (float *)(p + 0xF0); flip = f[0] * e[0] + f[1] * e[1] + f[2] * e[2] < 0; }   /* not learnt yet */
    if (flip) for (int i = 0; i < 3; i++) f[i] = -f[i];
    int fresh = frame - cframe > 30; cframe = frame;
    for (int i = 0; i < 3; i++) {
        float pos = nk[i] + U[i] * fp_rise + f[i] * fp_neck_ahead;
        cf[i] = fresh ? f[i] : cf[i] + (f[i] - cf[i]) * 0.15f;
        cp[i] = fresh ? pos : cp[i] + (pos - cp[i]) * 0.3f;
    }
    float l = sqrtf_(cf[0] * cf[0] + cf[1] * cf[1] + cf[2] * cf[2]); if (l < 1e-3f) return;
    float F[3] = { cf[0] / l, cf[1] / l, cf[2] / l }, L[3];
    L[0] = U[1] * F[2] - U[2] * F[1]; L[1] = U[2] * F[0] - U[0] * F[2]; L[2] = U[0] * F[1] - U[1] * F[0];
    if (cin_lflip) for (int i = 0; i < 3; i++) L[i] = -L[i];
    for (int i = 0; i < 3; i++) { w[i] = L[i]; w[4 + i] = U[i]; w[8 + i] = F[i]; w[12 + i] = cp[i]; }
    w[3] = w[7] = w[11] = 0; w[15] = 1;
}
/* the game's active input context (manager DAT_011D1EEC, FUN_00ACCA20): the top non-empty layer's top entry, else the
 * base context +0x18. Ids from FUN_00417A10: 0 HumanPlayer, 4 UIInventory, 6 UIObjectives, 8 UIPlayerBench, 0x10 SuitKiosk... */
static int input_ctx(void) {
    if (!readable(0x011D1EEC, 4)) return -2;
    DWORD m = *(DWORD *)0x011D1EEC;
    if (!m || !readable(m, 0x24)) return -2;
    DWORD layers = *(DWORD *)(m + 0x10), nl = *(DWORD *)(m + 0x14), tab = *(DWORD *)(m + 0x1C), nt = *(DWORD *)(m + 0x20);
    if (nl > 64 || nt > 256 || !tab) return -3;
    for (int i = (int)nl - 1; i >= 0; i--) {
        DWORD L = layers + i * 16;
        if (!readable(L, 16)) return -4;
        int cnt = *(int *)(L + 0xC);
        if (cnt > 0 && cnt < 1000) {
            DWORD arr = *(DWORD *)(L + 4);
            if (!readable(arr + cnt * 8 - 4, 4)) return -5;
            DWORD e = *(DWORD *)(arr + cnt * 8 - 4);
            if (e < tab || (e - tab) % 12 || (e - tab) / 12 >= nt) return -6;
            return (int)((e - tab) / 12);
        }
    }
    DWORD c = *(DWORD *)(m + 0x18);
    return c < nt ? (int)c : -1;
}
static void fp_adjust(float *w) {
    ui_ctx = input_ctx();
    {   /* log control-mode changes (trace/ctx_log.txt) to find scenes that need the game's camera */
        static int last = -100;
        if (ui_ctx != last) {
            char p[300], line[96]; path(p, "trace\\ctx_log.txt");
            HANDLE f = CreateFileA(p, 4 /* FILE_APPEND_DATA */, 1, 0, 4 /* OPEN_ALWAYS */, 0x80, 0);
            if (f != (HANDLE)-1) { DWORD w; int l = wsprintfA(line, "frame %d ctx %x -> %x pelvis %d\r\n", frame, last, ui_ctx, fp_dbg_raw); WriteFile(f, line, l, &w, 0); CloseHandle(f); }
            last = ui_ctx;
        }
    }
    if (bench_cam) for (int i = 0; i < gcam_n; i++) if ((DWORD)ui_ctx == gcam_ctx[i]) { bench_frame = frame; return; }
    /* scripted moments (the game stops updating the player's look, e.g. finding the scavenger bot): look_stall 2 = the
     * game's own camera (third person, like the benches); 1 = first-person cutscene view (below) */
    if (look_stall == 2 && ui_ctx >= 0 && ui_ctx <= 1 && look_frame > 0 && frame - look_frame > 15 && !game_paused()) { look_stalls++; bench_frame = frame; return; }   /* bench, hacking...: keep the game's own camera (game_cam_ctx) */
    DWORD p = get_player();
    if (!p || !readable(p, 0x110)) return;
    float pos[3], U[3], f[3], L[3];
    float cam0[3] = { w[12], w[13], w[14] };
    player_up(U);
    if (fp_mode == 2 && neck_ok && neck_pos(p, pos)) { for (int i = 0; i < 3; i++) pos[i] += U[i] * fp_rise; }
    else {
        float *q = (float *)(p + 0x100), pv[3];
        for (int i = 0; i < 3; i++) pos[i] = q[i] + U[i] * fp_height;
        /* cutscenes move the animated body away from the entity position: follow the pelvis bone sideways (in Isaac's
         * floor plane; height stays fp_height). In normal play the pelvis sits over the origin, so this is ~0. */
        if (fp_follow_body && fp_bone_world(p, 0x4387877b, pv)) {   /* m_pelvis */
            float d[3], a; for (int i = 0; i < 3; i++) d[i] = pv[i] - q[i];
            a = d[0] * U[0] + d[1] * U[1] + d[2] * U[2];
            for (int i = 0; i < 3; i++) d[i] -= a * U[i];
            /* cutscene: the animated body is far from the entity (6+ m seen) -> leave the game's own cutscene camera
             * (head look still applied), Isaac fully visible, hands not driven (cinema). Hysteresis: in > 1 m, out < 0.4 m. */
            float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            fp_dbg_raw = (int)(sqrtf_(dd) * 1000);   /* zero-G flight stretches the body ~1-1.5 m from the entity: not a cutscene */
            /* scripted moments that barely move Isaac (finding the scavenger bot): the game stops calling the player's look
             * update while a script drives the camera -> same first-person cutscene view, facing where his body faces */
            int stall = look_stall == 1 && ui_ctx >= 0 && ui_ctx <= 1 && look_frame > 0 && frame - look_frame > 15 && !game_paused();
            if (stall) look_stalls++;
            if (cutscene_cam && ((dd > cutscene_in * cutscene_in && dd < 400.0f) || stall)) cinema = 1; else if (!cutscene_cam || (dd < cutscene_out * cutscene_out && !stall)) cinema = 0;
            if (cinema) { cinema_frame = frame; fp_cinema(p, U, w); return; }
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 100.0f) {   /* ignore junk (>10 m); smoothed (~0.3 s) so animation sway doesn't jolt the view */
                static float sd[3]; static int sd_frame = -100;
                for (int i = 0; i < 3; i++) { sd[i] = frame - sd_frame > 30 ? d[i] : sd[i] + (d[i] - sd[i]) * 0.06f; pos[i] += sd[i]; }
                sd_frame = frame; fp_dbg_pelvis = (int)(sqrtf_(sd[0] * sd[0] + sd[1] * sd[1] + sd[2] * sd[2]) * 1000);
            }
        }
    }
    float d = w[8] * U[0] + w[9] * U[1] + w[10] * U[2];       /* camera forward, flattened onto Isaac's floor plane */
    for (int i = 0; i < 3; i++) f[i] = w[8 + i] - d * U[i];
    float l = sqrtf_(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l < 1e-3f) return;
    for (int i = 0; i < 3; i++) f[i] /= l;
    L[0] = U[1] * f[2] - U[2] * f[1]; L[1] = U[2] * f[0] - U[0] * f[2]; L[2] = U[0] * f[1] - U[1] * f[0];   /* U x f (Y-up: (fz,0,-fx)) */
    if (L[0] * w[0] + L[1] * w[1] + L[2] * w[2] < 0) { for (int i = 0; i < 3; i++) L[i] = -L[i]; cin_lflip = 1; } else cin_lflip = 0;   /* sign matched to the game's row 0 */
    fp_cinema_learn(p, U);
    /* never sit behind Isaac's head: when he leans forward (zero-G float pose, neck ~0.37 m ahead of the hips vs ~0.12
     * walking) move the eyes forward to fp_neck_ahead in front of the neck. Walking: neck + 0.10 < fp_fwd, no change. */
    float fwd = fp_fwd, nk[3];
    if (fp_follow_body && fp_bone_world(p, 0x26abea81, nk)) {   /* m_neck2 */
        float *q = (float *)(p + 0x100), a = 0;
        for (int i = 0; i < 3; i++) a += (nk[i] - q[i]) * f[i];
        static float sfwd; static int sf_frame = -100;
        float want = (a < 3.0f && a + fp_neck_ahead > fp_fwd) ? a + fp_neck_ahead : fp_fwd;
        sfwd = frame - sf_frame > 30 ? want : sfwd + (want - sfwd) * 0.06f; sf_frame = frame;
        fwd = sfwd; fp_dbg_neck = (int)(a * 1000);
    }
    /* seats and vehicles (skiff = SpaceTaxi 0x12, turret = MDSCannon 0x16): Isaac sits low and back, so put the eyes at
     * his neck instead of the standing height in front of the entity (that put the view in the skiff's roof) */
    float ep[3]; for (int i = 0; i < 3; i++) ep[i] = pos[i] + f[i] * fwd;
    if (fp_follow_body && fp_bone_world(p, 0x26abea81, nk)) {
        float *q = (float *)(p + 0x100), h = 0; for (int i = 0; i < 3; i++) h += (nk[i] - q[i]) * U[i];
        fp_dbg_nkh = (int)(h * 1000);
        if (seat_neck && (ui_ctx == 0x12 || ui_ctx == 0x16)) {
            /* seat_neck 2: the game's own camera position (the skiff's travel backdrop is a flat movie screen outside
             * the windscreen, sized for that viewpoint), kept level; 1: Isaac's neck. Plus seat_fwd / seat_up. */
            static float sp[3]; static int spf = -100;
            for (int i = 0; i < 3; i++) { float want = (seat_neck == 2 ? cam0[i] : nk[i] + U[i] * fp_rise + f[i] * fp_neck_ahead) + f[i] * seat_fwd + U[i] * seat_up; sp[i] = frame - spf > 30 ? want : sp[i] + (want - sp[i]) * 0.15f; ep[i] = sp[i]; }
            spf = frame; seat_on = frame;
        }
    }
    for (int i = 0; i < 3; i++) { w[i] = L[i]; w[4 + i] = U[i]; w[8 + i] = f[i]; w[12 + i] = ep[i]; }
    w[3] = w[7] = w[11] = 0; w[15] = 1;
}
