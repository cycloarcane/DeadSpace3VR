/* Left-wrist health / stasis gauges (DS2PCVR wrist HUD style).
 * Values: the RIG HUD update FUN_0054BD70 reads a health object at hud+0x1C: +F4 max health, +F8 health,
 * +FC health fraction, +100 stasis, +104 max stasis (also in TheyCallMeTim13's DS3 CE table). We find that object from
 * the player by its signature (pointers in the player struct, one or two levels deep) and re-validate it every frame.
 * Drawing: two bars cleared into the backbuffer of each eye pass, at the left forearm projected with that eye's view.
 * #included by ds3trace.c after arms.c. */
static DWORD hp_scan_frame = 0;

static int hp_sig(DWORD o) {
    if (!readable(o + 0xF0, 0x18)) return 0;
    float mx = *(float *)(o + 0xF4), h = *(float *)(o + 0xF8), f = *(float *)(o + 0xFC), s = *(float *)(o + 0x100), smx = *(float *)(o + 0x104);
    if (!(mx > 1 && mx < 100000) || !(h >= 0 && h <= mx * 1.001f)) return 0;
    float r = h / mx - f; if (r < -0.01f || r > 0.01f) return 0;
    if (!(smx > 0.5f && smx < 100000) || !(s >= 0 && s <= smx * 1.001f)) return 0;
    return 1;
}
/* exact source: hook the RIG HUD update FUN_0054BD70 (fastcall, ecx = hud; prologue 55 8b ec 83 ec 20) and take
 * its health object *(hud+0x1C) - the same one the suit's spine display shows */
#define RIG_FN 0x0054bd70
static const unsigned char rig_pristine[6] = { 0x55, 0x8b, 0xec, 0x83, 0xec, 0x20 };
typedef void (__fastcall *RigFn)(DWORD, DWORD);
static RigFn rig_orig; static DWORD rig_obj;
static void __fastcall rig_hook(DWORD hud, DWORD edx) {
    rig_calls++;
    if (readable(hud + 0x1c, 4)) { DWORD o = *(DWORD *)(hud + 0x1c); if (o && readable(o + 0xF0, 0x18)) rig_obj = o; }
    rig_place(rig_skel);
    rig_orig(hud, edx);
    rig_place(rig_skel);
    rig_placed_n++;
}
static void install_rig_hook(void) {
    unsigned char *t = (unsigned char *)RIG_FN; DWORD old;
    for (int i = 0; i < 6; i++) if (t[i] != rig_pristine[i]) { rig_status = -1; return; }
    unsigned char *tr = VirtualAlloc(0, 4096, 0x3000, 0x40);
    if (!tr) { rig_status = -2; return; }
    for (int i = 0; i < 6; i++) tr[i] = t[i];
    tr[6] = 0xe9; *(DWORD *)(tr + 7) = (DWORD)(t + 6) - (DWORD)(tr + 11);
    rig_orig = (RigFn)tr;
    VirtualProtect(t, 6, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)rig_hook - (DWORD)(t + 5); t[5] = 0x90;
    VirtualProtect(t, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 6);
    rig_status = 1;
}
static void hp_find(void) {
    if (rig_obj && readable(rig_obj + 0xF0, 0x18)) { hp_obj = rig_obj; return; }
    if (hp_obj && hp_sig(hp_obj)) return;
    hp_obj = 0;
    if (!local_player || frame - hp_scan_frame < 120) return;
    hp_scan_frame = frame;
    DWORD pl = local_player;
    if (!readable(pl, 0x6000)) return;
    if (hp_sig(pl)) { hp_obj = pl; hp_found++; return; }
    for (DWORD o = 0; o < 0x6000; o += 4) {
        DWORD v = *(DWORD *)(pl + o);
        if (v < 0x01000000 || v > 0x7fff0000 || (v & 3) || !readable(v, 0x200)) continue;
        if (hp_sig(v)) { hp_obj = v; hp_found++; return; }
    }
    for (DWORD o = 0; o < 0x6000; o += 4) {
        DWORD v = *(DWORD *)(pl + o);
        if (v < 0x01000000 || v > 0x7fff0000 || (v & 3) || !readable(v, 0x200)) continue;
        for (DWORD k = 0; k < 0x200; k += 4) {
            DWORD w = *(DWORD *)(v + k);
            if (w < 0x01000000 || w > 0x7fff0000 || (w & 3)) continue;
            if (hp_sig(w)) { hp_obj = w; hp_found++; return; }
        }
    }
}

static void hud_bar(void *dev, void *bb, float cx, float cy, float w, float h, float frac, DWORD col, int bw, int bh) {
    if (frac < 0) frac = 0; if (frac > 1) frac = 1;
    long r[2][4];
    long x0 = (long)(cx - w / 2), y0 = (long)(cy - h / 2), x1 = (long)(cx + w / 2), y1 = (long)(cy + h / 2), xf = (long)(cx - w / 2 + w * frac);
    long c[2][4] = { { x0, y0, xf, y1 }, { xf, y0, x1, y1 } };
    for (int i = 0; i < 2; i++) {
        for (int k = 0; k < 4; k++) r[i][k] = c[i][k];
        if (r[i][0] < 0) r[i][0] = 0; if (r[i][1] < 0) r[i][1] = 0; if (r[i][2] > bw) r[i][2] = bw; if (r[i][3] > bh) r[i][3] = bh;
        if (r[i][2] <= r[i][0] || r[i][3] <= r[i][1]) continue;
        ((HRESULT (WINAPI *)(void *, void *, const long *, DWORD))VFN(dev, 35))(dev, bb, r[i], i == 0 ? col : 0xff141414);   /* ColorFill on the backbuffer */
    }
}

static void hud_rect(void *dev, void *bb, long *r0, DWORD col, int bw, int bh) {
    long r[4] = { r0[0], r0[1], r0[2], r0[3] };
    if (r[0] < 0) r[0] = 0; if (r[1] < 0) r[1] = 0; if (r[2] > bw) r[2] = bw; if (r[3] > bh) r[3] = bh;
    if (r[2] <= r[0] || r[3] <= r[1]) return;
    ((HRESULT (WINAPI *)(void *, void *, const long *, DWORD))VFN(dev, 35))(dev, bb, r, col);
}

/* eye 0/1: called just before that pass's backbuffer is copied / presented */
static int hud3d_draw(void *dev, int eye, float hf, float sf, float af, int show_air);
static void wrist_hud_draw(void *dev, int eye) {
    hud_status = 0;
    if (!wrist_hud || hide_body != 3 || !left_valid || frame - arm_lw_frame > 2) { hud_status = 1; return; }
    hp_find();
    if (!hp_obj) { hud_status = 2; return; }
    float mx = *(float *)(hp_obj + 0xF4), h = *(float *)(hp_obj + 0xF8), s = *(float *)(hp_obj + 0x100), smx = *(float *)(hp_obj + 0x104);
    /* point on top of the forearm, a third of the way from the wrist to the elbow */
    float P[3];
    for (int j = 0; j < 3; j++) P[j] = arm_lw_w[j] + (arm_le_w[j] - arm_lw_w[j]) * 0.33f;
    P[1] += 0.035f;
    const float *V = eye_view_g[eye];
    float vx = P[0] * V[0] + P[1] * V[4] + P[2] * V[8] + V[12];
    float vy = P[0] * V[1] + P[1] * V[5] + P[2] * V[9] + V[13];
    float vz = P[0] * V[2] + P[1] * V[6] + P[2] * V[10] + V[14];
    if (vz < 0.08f) { hud_status = 3; return; }
    float tx = fsin_(vr_fov * 0.5f) / fcos_(vr_fov * 0.5f), ty = tx / (vr_aspect > 0.1f ? vr_aspect : 1);
    DWORD dsc[8] = { 0 }; void *bb = 0;
    if (((HRESULT (WINAPI *)(void *, UINT, UINT, int, void **))VFN(dev, 18))(dev, 0, 0, 0, &bb) < 0) return;
    ((HRESULT (WINAPI *)(void *, DWORD *))VFN(bb, 12))(bb, dsc);
    int bw = dsc[6], bh = dsc[7];
    if (!bw || !bh) { ((Rel_t)VFN(bb, 2))(bb); return; }
    float u = hud_flipx * vx / (vz * tx), v = vy / (vz * ty);
    float px = (u + 1) * 0.5f * bw, py = (1 - v) * 0.5f * bh, ppm = bw / (2 * tx * vz);   /* pixels per metre at that depth */
    /* RIG style, shrunk onto the forearm: the spine's segmented health bar laid along the arm, and the stasis
     * half-circle beside it (DS3 manual: full bar = healthy, red below a quarter; stasis arc blue when full) */
    float hf = mx > 0 ? h / mx : 0, sf = smx > 0 ? s / smx : 0;
    if (hf < 0) hf = 0; if (hf > 1) hf = 1; if (sf < 0) sf = 0; if (sf > 1) sf = 1;
    if (wrist_hud == 2) {   /* 3D RIG-style meter on the forearm */
        float af3 = 1; int air3 = 0;
        if (local_player && readable(local_player + 0x4C78, 4)) {
            static float am3, ap3; static int ac3 = -1000;
            float a = *(float *)(local_player + 0x4C78);
            if (a >= 0 && a < 100000.0f) {
                if (a > am3) am3 = a;
                if (a != ap3) { ac3 = frame; ap3 = a; }
                air_dbg = (int)(a * 100); air_dbg_max = (int)(am3 * 100);
                if (am3 > 0 && (a < am3 * 0.999f || frame - ac3 < 180)) { air3 = 1; af3 = a / am3; }
            }
        }
        ((Rel_t)VFN(bb, 2))(bb);
        hud_status = hud3d_draw(dev, eye, hf, sf, af3, air3) ? 5 : 6;
        if (hud_status == 5) hud_drawn++;
        return;
    }
    float u1 = hud_size * ppm;                                   /* pixels per metre, scaled */
    DWORD hc = hf > 0.5f ? 0xff3cdc78 : hf > 0.25f ? 0xffe8c030 : 0xffe83a2a;
    const int NS = 10;
    float segw = 0.0065f * u1, segh = 0.012f * u1, gapw = 0.0018f * u1, total = NS * segw + (NS - 1) * gapw;
    float x0 = px - total / 2 - 0.012f * u1, y0 = py - segh / 2;
    long fr[4] = { (long)(x0 - 0.002f * u1), (long)(y0 - 0.002f * u1), (long)(x0 + total + 0.002f * u1), (long)(y0 + segh + 0.002f * u1) };
    if (rig_mesh < 2) {
    hud_rect(dev, bb, fr, 0xff0a0c0e, bw, bh);                   /* dark housing */
    int lit = (int)(hf * NS + 0.999f); if (hf <= 0) lit = 0;
    for (int i = 0; i < NS; i++) {
        float sx = x0 + i * (segw + gapw);
        long r[4] = { (long)sx, (long)y0, (long)(sx + segw), (long)(y0 + segh) };
        hud_rect(dev, bb, r, i < lit ? hc : 0xff1c2024, bw, bh);
    }
    /* stasis: half-circle of dots, opening towards the bar, filled clockwise from the bottom */
    float cxs = x0 + total + 0.004f * u1, R = 0.012f * u1, dot = 0.0034f * u1;
    const int ND = 11;
    int slit = (int)(sf * ND + 0.5f);
    DWORD scol = sf > 0.5f ? 0xff38b4ff : sf > 0.2f ? 0xff2a78c8 : 0xff6a3ad0;
    for (int i = 0; i < ND; i++) {
        float a = -1.5708f + 3.14159f * i / (ND - 1);           /* -90 deg (bottom) .. +90 deg (top) */
        float dx = fcos_(a) * R, dy = -fsin_(a) * R;
        long r[4] = { (long)(cxs + dx - dot / 2), (long)(py + dy - dot / 2), (long)(cxs + dx + dot / 2), (long)(py + dy + dot / 2) };
        hud_rect(dev, bb, r, i < slit ? scol : 0xff1c2024, bw, bh);
    }
    }
    /* oxygen (player+0x4C78, the value the game's GetPlayerAirValue script call returns): a thin white bar under the
     * health bar, only while it's below the most seen (in vacuum) or changed in the last 3 s. Max = highest seen. */
    if (local_player && readable(local_player + 0x4C78, 4)) {
        static float air_max, air_prev; static int air_chg = -1000;
        float a = *(float *)(local_player + 0x4C78);
        if (a >= 0 && a < 100000.0f) {
            if (a > air_max) air_max = a;
            if (a != air_prev) { air_chg = frame; air_prev = a; }
            air_dbg = (int)(a * 100); air_dbg_max = (int)(air_max * 100);
            if (air_max > 0 && (a < air_max * 0.999f || frame - air_chg < 180)) {
                float af = a / air_max, ah = 0.004f * u1, ay = y0 + segh + 0.006f * u1;
                long fr2[4] = { (long)(x0 - 0.002f * u1), (long)(ay - 0.002f * u1), (long)(x0 + total + 0.002f * u1), (long)(ay + ah + 0.002f * u1) };
                hud_rect(dev, bb, fr2, 0xff0a0c0e, bw, bh);
                long r2[4] = { (long)x0, (long)ay, (long)(x0 + total * af), (long)(ay + ah) };
                hud_rect(dev, bb, r2, af > 0.25f ? 0xffe8f0f4 : 0xffe83a2a, bw, bh);
            }
        }
    }
    ((Rel_t)VFN(bb, 2))(bb);
    hud_px = (int)px; hud_py = (int)py;
    hud_status = 4; hud_drawn++;
}

/* Native RIG on the wrist, DS2PCVR-style: the suit's health bar (42-vertex mesh, ps993) and stasis meter (24-vertex
 * mesh, ps992) are rigid meshes drawn with their object matrix in VS c4..c7. At draw time that matrix is replaced so
 * the pair is drawn, scaled by rig_scale, on top of the left forearm: p' = (p - A) s R + B, where A = the spine
 * anchor, R = back frame -> forearm frame, B = the forearm anchor. The render world may be camera-relative; the
 * origin C (0 or the eye position) that puts the mesh on Isaac's back is picked by measuring. */
static void m4mul(const float *a, const float *b, float *c) {
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { float t = 0; for (int k = 0; k < 4; k++) t += a[4 * i + k] * b[4 * k + j]; c[4 * i + j] = t; }
}
/* inverse of a row-vector affine matrix [R 0; t 1] (R any invertible 3x3) */
static int m4inv_affine(const float *m, float *o) {
    float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], k = m[10];
    float det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
    if (det > -1e-12f && det < 1e-12f) return 0;
    float id = 1 / det;
    o[0] = (e * k - f * h) * id; o[1] = (c * h - b * k) * id; o[2] = (b * f - c * e) * id;
    o[4] = (f * g - d * k) * id; o[5] = (a * k - c * g) * id; o[6] = (c * d - a * f) * id;
    o[8] = (d * h - e * g) * id; o[9] = (b * g - a * h) * id; o[10] = (a * e - b * d) * id;
    o[3] = o[7] = o[11] = 0; o[15] = 1;
    for (int j = 0; j < 3; j++) o[12 + j] = -(m[12] * o[j] + m[13] * o[4 + j] + m[14] * o[8 + j]);
    return 1;
}
/* rig_mesh 3: the meters are rigid VFX draws, c4 = object -> this eye's view. Object -> world W = c4 V^-1 (V = whichever
 * eye view puts the object nearest Isaac's back), moved in world: W' = W X with X = back frame (Isaac's up / back) ->
 * forearm frame (facing the head), scaled rig_scale about the spine anchor A. c4' = W' V, c8' = c4' c4^-1 c8. */

static int rig_draw_fix3(void *d, int ps, UINT nv) {
    if (rig_mesh != 3 || !fp_mode || hide_body != 3 || frame - arm_lik > 1 || !local_player) return 0;
    if (!((ps == rig_ps_h && nv == 42) || (ps == rig_ps_s && nv == 24))) return 0;
    float Rp[3][3], Tp[3];
    if (!arm_player_frame(Rp, Tp)) return 0;
    /* anchor on the back: the meters' own origin, remembered per frame from the first meter draw, else the player
       position raised by rig_dy */
    static float A[3]; static int A_frame = -100;
    float Vi[2][16], W[2][16], best = 1e9f; int be = -1;
    for (int e = 0; e < 2; e++) {
        if (!m4inv_affine(eye_view_g[e], Vi[e])) continue;
        m4mul(vs_c4, Vi[e], W[e]);
        float q = 0; for (int j = 0; j < 3; j++) { float t = W[e][12 + j] - (Tp[j] + Rp[1][j] * 1.2f); q += t * t; }
        if (q < best) { best = q; be = e; }
    }
    if (be < 0) return 0;
    rig3_dbg[0] = (int)(sqrtf_(best) * 1000); rig3_dbg[1] = be; rig3_dbg[2] = stereo_pass_now();
    if (best > 1.5f * 1.5f) return 0;    /* not near Isaac: leave it */
    /* the meters' object origin is Isaac's feet (the mesh sits ~1.2 m up in object space): anchor on the RIG's
       exo-spine bones instead (animated, saved before the collapse; model -> world) */
    if (frame != A_frame) {
        float Am[3] = { 0, 0, 0 };
        if (rig_skel) { for (int k = 0; k < 6; k++) for (int j = 0; j < 3; j++) Am[j] += arm_save[rig_sl[k]][12 + j] / 6; }
        else Am[1] = 1.2f;
        v3mul(Am, Rp, A); for (int j = 0; j < 3; j++) A[j] += Tp[j];
        A_frame = frame;
    }
    /* frames in world: back (up = Isaac up, normal = Isaac's back = -forward), forearm (IK, model -> world) */
    float Fa[3][3], Fb[3][3];
    for (int j = 0; j < 3; j++) { Fa[0][j] = Rp[1][j]; Fa[1][j] = -Rp[2][j]; }
    Fa[2][0] = Fa[0][1] * Fa[1][2] - Fa[0][2] * Fa[1][1]; Fa[2][1] = Fa[0][2] * Fa[1][0] - Fa[0][0] * Fa[1][2]; Fa[2][2] = Fa[0][0] * Fa[1][1] - Fa[0][1] * Fa[1][0];
    float Ew[3], Ww[3]; v3mul(arm_En[0], Rp, Ew); v3mul(arm_lTn, Rp, Ww);
    for (int j = 0; j < 3; j++) { Ew[j] += Tp[j]; Ww[j] += Tp[j]; Fb[0][j] = (Ew[j] - Ww[j]) * (rig_flip ? -1.0f : 1.0f); }
    if (v3norm(Fb[0]) < 1e-3f) return 0;
    float Mid[3], Hw[3], nv3[3];
    for (int j = 0; j < 3; j++) { Mid[j] = Ww[j] + (Ew[j] - Ww[j]) * rig_along; Hw[j] = base_world[12 + j]; for (int k = 0; k < 3; k++) Hw[j] += head_pose.t[k] * base_world[4 * k + j]; nv3[j] = Hw[j] - Mid[j]; }
    float dd = v3dot(nv3, Fb[0]);
    for (int j = 0; j < 3; j++) Fb[1][j] = nv3[j] - dd * Fb[0][j];
    if (v3norm(Fb[1]) < 1e-3f) return 0;
    Fb[2][0] = Fb[0][1] * Fb[1][2] - Fb[0][2] * Fb[1][1]; Fb[2][1] = Fb[0][2] * Fb[1][0] - Fb[0][0] * Fb[1][2]; Fb[2][2] = Fb[0][0] * Fb[1][1] - Fb[0][1] * Fb[1][0];
    { float c = fcos_(rig_roll * 0.0174533f), sn = fsin_(rig_roll * 0.0174533f), x[3];
      for (int j = 0; j < 3; j++) { x[j] = c * Fb[1][j] + sn * Fb[2][j]; Fb[2][j] = -sn * Fb[1][j] + c * Fb[2][j]; Fb[1][j] = x[j]; } }
    float FaT[3][3], R[3][3]; m3T(Fa, FaT); m3mul(FaT, Fb, R);
    float B[3], X[16];
    for (int j = 0; j < 3; j++) B[j] = Mid[j] + Fb[1][j] * rig_out + Fb[0][j] * rig_dy + Fb[2][j] * rig_dx;
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) X[4 * i + j] = R[i][j] * rig_scale; X[4 * i + 3] = 0; }
    for (int j = 0; j < 3; j++) X[12 + j] = B[j] - rig_scale * (A[0] * R[0][j] + A[1] * R[1][j] + A[2] * R[2][j]);
    X[15] = 1;
    float Wn[16], N8[32], c4i[16], P[16];
    if (!m4inv_affine(vs_c4, c4i)) return 0;
    m4mul(c4i, vs_c8, P);
    m4mul(W[be], X, Wn);
    m4mul(Wn, eye_view_g[be], N8);
    m4mul(N8, P, N8 + 16);
    for (int j = 0; j < 3; j++) { rig3_v[j] = (int)(N8[12 + j] * 1000); rig3_mid[j] = (int)((Wn[12 + j] - Mid[j]) * 1000); rig3_a[j] = (int)((A[j] - Tp[j]) * 1000); }
    o_SetVSConstF(d, 4, N8, 8);
    rig_mesh_n++; rig3_dbg[3]++;
    return 1;
}
static int rig_draw_fix(void *d, int ps, UINT nv) {
    if (rig_mesh == 3) return rig_draw_fix3(d, ps, nv);
    if (rig_mesh != 1 || !fp_mode || hide_body != 3 || !rig_skel || frame - rig_frame > 1 || frame - arm_lik > 1) return 0;
    if (!((ps == rig_ps_h && nv == 42) || (ps == rig_ps_s && nv == 24))) return 0;
    int eye = stereo_pass_now(); if (eye < 0) eye = 0;
    float Rp[3][3], Tp[3];
    if (!arm_player_frame(Rp, Tp)) return 0;
    /* model-space frames (as rig_place), from the animated spine (saved before the collapse) and the IK'd forearm */
    float *s1 = arm_save[rig_sl[0]] + 12, *s6 = arm_save[rig_sl[5]] + 12, Fa[3][3], Fb[3][3], Am[3] = { 0, 0, 0 };
    for (int k = 0; k < 6; k++) for (int j = 0; j < 3; j++) Am[j] += arm_save[rig_sl[k]][12 + j] / 6;
    Am[0] += rig_dx; Am[1] += rig_dy; Am[2] += rig_dz;   /* meter centre relative to the exo-spine (model axes) */
    for (int j = 0; j < 3; j++) Fa[0][j] = s6[j] - s1[j];
    if (v3norm(Fa[0]) < 1e-4f) return 0;
    /* rig_fa_model: use Isaac's fixed body axes for the back frame (the exo-spine direction sways with the
       animation, which made the meter swing on the arm) */
    if (rig_fa_model) { Fa[0][0] = 0; Fa[0][1] = 1; Fa[0][2] = 0; }
    float zb[3] = { 0, 0, -1 }, dd = v3dot(zb, Fa[0]);
    for (int j = 0; j < 3; j++) Fa[1][j] = zb[j] - dd * Fa[0][j];
    v3norm(Fa[1]);
    Fa[2][0] = Fa[0][1] * Fa[1][2] - Fa[0][2] * Fa[1][1]; Fa[2][1] = Fa[0][2] * Fa[1][0] - Fa[0][0] * Fa[1][2]; Fa[2][2] = Fa[0][0] * Fa[1][1] - Fa[0][1] * Fa[1][0];
    for (int j = 0; j < 3; j++) Fb[0][j] = arm_En[0][j] - arm_lTn[j];
    float fl = v3norm(Fb[0]);
    if (fl < 1e-4f) return 0;
    float ob[3] = { arm_lNm[0][0], arm_lNm[0][1], arm_lNm[0][2] }; dd = v3dot(ob, Fb[0]);
    for (int j = 0; j < 3; j++) Fb[1][j] = ob[j] - dd * Fb[0][j];
    v3norm(Fb[1]);
    Fb[2][0] = Fb[0][1] * Fb[1][2] - Fb[0][2] * Fb[1][1]; Fb[2][1] = Fb[0][2] * Fb[1][0] - Fb[0][0] * Fb[1][2]; Fb[2][2] = Fb[0][0] * Fb[1][1] - Fb[0][1] * Fb[1][0];
    /* spin the meter about the forearm axis (rig_roll degrees) */
    { float c = fcos_(rig_roll * 0.0174533f), sn = fsin_(rig_roll * 0.0174533f);
      for (int j = 0; j < 3; j++) { float y = Fb[1][j], z = Fb[2][j]; Fb[1][j] = c * y + sn * z; Fb[2][j] = -sn * y + c * z; } }
    float Bm[3];
    for (int j = 0; j < 3; j++) Bm[j] = arm_lTn[j] + Fb[0][j] * fl * rig_along + Fb[1][j] * rig_out;
    /* to world: v_w = v_m * Rp, p_w = p_m * Rp + Tp */
    float Faw[3][3], Fbw[3][3], A[3], B[3];
    m3mul(Fa, Rp, Faw); m3mul(Fb, Rp, Fbw);
    v3mul(Am, Rp, A); v3mul(Bm, Rp, B);
    for (int j = 0; j < 3; j++) { A[j] += Tp[j]; B[j] += Tp[j]; }
    float FawT[3][3], R[3][3]; m3T(Faw, FawT); m3mul(FawT, Fbw, R);
    /* c4..c7 is object -> VIEW (c4^-1 c8 is a pure projection), so the world move X is conjugated with this eye's
       view matrix V: c4' = c4 V^-1 X V, c8' = (c4' c4^-1) c8 */
    const float *V = eye_view_g[eye];
    float Vi[16], X[16], t1[16], t2[16], M[16];
    if (!m4inv_affine(V, Vi)) return 0;
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) X[4 * i + j] = R[i][j] * rig_scale; X[4 * i + 3] = 0; }
    for (int j = 0; j < 3; j++) X[12 + j] = B[j] - rig_scale * (A[0] * R[0][j] + A[1] * R[1][j] + A[2] * R[2][j]);
    X[15] = 1;
    /* the meter's object frame is Isaac's model frame (its origin is exactly the player position), but its c4 can
       come from another camera (the update-time one). So rebuild both from scratch for this eye:
       c4' = Wm X V (object -> world -> moved -> this eye's view), c8' = c4' P with P = c4^-1 c8 (projection) */
    float Wm[16], P[16], Wi[16], N8[32];
    float *r = (float *)(local_player + 0xD0);
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) Wm[4 * i + j] = r[4 * i + j]; Wm[4 * i + 3] = 0; }
    for (int j = 0; j < 3; j++) Wm[12 + j] = Tp[j];
    Wm[15] = 1;
    if (!m4inv_affine(vs_c4, Wi)) return 0;
    m4mul(Wi, vs_c8, P);
    if (rig_mode == 1) {
        m4mul(Wm, X, t2); m4mul(t2, V, M);
        m4mul(M, P, N8 + 16);
        for (int i = 0; i < 16; i++) N8[i] = M[i];
    } else {
        /* rig_mode 2: purely in object space, keeping the game's own camera for this draw:
           v' = v T with T = Wm X Wm^-1, so c4' = T c4 and c8' = T c8 */
        float Wmi[16], T2[16];
        if (!m4inv_affine(Wm, Wmi)) return 0;
        m4mul(Wm, X, t2); m4mul(t2, Wmi, T2);
        m4mul(T2, vs_c4, N8); m4mul(T2, vs_c8, N8 + 16);
        for (int i = 0; i < 16; i++) M[i] = N8[i];
    }
    m4mul(Wm, Vi, t1);   /* (debug only) */
    { float e = 0; for (int j = 0; j < 3; j++) { float q = Wm[12 + j] - A[j]; e += q * q; } rig_err1 = (int)(sqrtf_(e) * 1000); rig_rel = 3; }
    if (ps == rig_ps_h) for (int j = 0; j < 3; j++) {
        rig_dbg[0][j] = (int)(Wm[12 + j] * 1000); rig_dbg[1][j] = (int)(A[j] * 1000); rig_dbg[2][j] = (int)(B[j] * 1000);
        rig_dbg[3][j] = (int)(Vi[12 + j] * 1000); rig_dbg[4][j] = (int)(Tp[j] * 1000);
        rig_dbg[5][j] = (int)(t2[12 + j] * 1000); rig_dbg[6][j] = (int)(M[12 + j] * 1000);
    }
    if (rig_dump_req && ps == rig_ps_h) {
        rig_dump_req = 0;
        HANDLE h = create("trace\\rigdump.txt");
        if (h != (HANDLE)-1) {
            static char buf[4096]; char *q = buf;
            const float *mats[9] = { vs_c4, vs_c8, V, Wm, X, M, N8 + 16, P, Vi };
            const char *nm[9] = { "c4", "c8", "V", "Wm", "X", "M", "c8new", "P", "Vi" };
            for (int k = 0; k < 9; k++) { q += wsprintfA(q, "%s", nm[k]); for (int i = 0; i < 16; i++) q += wsprintfA(q, " %d", (int)(mats[k][i] * 1000000)); q += wsprintfA(q, "\r\n"); }
            q += wsprintfA(q, "A"); for (int j = 0; j < 3; j++) q = fmtf(q, A[j]);
            q += wsprintfA(q, "\r\nB"); for (int j = 0; j < 3; j++) q = fmtf(q, B[j]);
            q += wsprintfA(q, "\r\nTp"); for (int j = 0; j < 3; j++) q = fmtf(q, Tp[j]);
            q += wsprintfA(q, "\r\neye %d fp %d mode %d\r\n", eye, fp_mode, rig_mode);
            DWORD w; WriteFile(h, buf, (DWORD)(q - buf), &w, 0); CloseHandle(h);
        }
    }
    o_SetVSConstF(d, 4, N8, 8);
    rig_mesh_n++;
    return 1;
}

/* ---- 3D RIG-style meter (wrist_hud 2): original geometry, styled after the suit's spine meter ----
 * A dark housing on top of the left forearm with a segmented health column along the arm, a stasis arc at the elbow
 * end and an air strip beside it in vacuum. Boxes in a forearm frame (along wrist -> elbow, "up" turned about the
 * forearm toward the eye), projected on the CPU exactly as the flat gauges were, drawn as pre-transformed triangles
 * (fixed function, no depth) inside a captured/applied state block, so the game's state is untouched. */
typedef struct { float x, y, z, rhw; DWORD c; } HudV;
static HudV hud_v[2400]; static int hud_nv;
static void *hud_sb;

static DWORD hud_shade(DWORD c, float k) {
    if (k < 0) k = 0; if (k > 1) k = 1;
    DWORD r = (DWORD)(((c >> 16) & 255) * k), g = (DWORD)(((c >> 8) & 255) * k), b = (DWORD)((c & 255) * k);
    return 0xff000000 | r << 16 | g << 8 | b;
}
typedef struct { float o[3], a[3], b[3], n[3], pe[3]; const float *V; float tx, ty; int bw, bh; } HudFrame;
static int hud_proj(const HudFrame *F, const float *p, HudV *v) {
    const float *V = F->V;
    float vx = p[0] * V[0] + p[1] * V[4] + p[2] * V[8] + V[12];
    float vy = p[0] * V[1] + p[1] * V[5] + p[2] * V[9] + V[13];
    float vz = p[0] * V[2] + p[1] * V[6] + p[2] * V[10] + V[14];
    if (vz < 0.05f) return 0;
    float u = hud_flipx * vx / (vz * F->tx), w = vy / (vz * F->ty);
    v->x = (u + 1) * 0.5f * F->bw; v->y = (1 - w) * 0.5f * F->bh; v->z = 0.5f; v->rhw = 1 / vz;
    return 1;
}
/* box centred at local (x, y, z) (along, across, up; metres, scaled by hud_size) with half sizes (hx, hy, hz) */
static void hud_box(const HudFrame *F, float x, float y, float z, float hx, float hy, float hz, DWORD col) {
    float s = hud_size, c[3], ax[3][3];
    for (int j = 0; j < 3; j++) { c[j] = F->o[j] + (F->a[j] * x + F->b[j] * y + F->n[j] * z) * s; ax[0][j] = F->a[j] * hx * s; ax[1][j] = F->b[j] * hy * s; ax[2][j] = F->n[j] * hz * s; }
    for (int f = 0; f < 6; f++) {
        int k = f >> 1; float sg = (f & 1) ? -1.0f : 1.0f;
        int k1 = (k + 1) % 3, k2 = (k + 2) % 3;
        float fc[3], N[3], ev[3];
        for (int j = 0; j < 3; j++) { fc[j] = c[j] + sg * ax[k][j]; N[j] = sg * (k == 0 ? F->a[j] : k == 1 ? F->b[j] : F->n[j]); ev[j] = F->pe[j] - fc[j]; }
        if (N[0] * ev[0] + N[1] * ev[1] + N[2] * ev[2] <= 0) continue;          /* back face */
        float lit = 0.42f + 0.58f * (N[0] * F->n[0] + N[1] * F->n[1] + N[2] * F->n[2]) + 0.08f * (N[0] * F->a[0] + N[1] * F->a[1] + N[2] * F->a[2]);
        DWORD fcol = hud_shade(col, lit);
        float q[4][3]; static const float cs[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
        HudV pv[4]; int ok = 1;
        for (int i = 0; i < 4; i++) { for (int j = 0; j < 3; j++) q[i][j] = fc[j] + cs[i][0] * ax[k1][j] + cs[i][1] * ax[k2][j]; if (!hud_proj(F, q[i], &pv[i])) ok = 0; pv[i].c = fcol; }
        if (!ok || hud_nv + 6 > 2400) continue;
        static const int tri[6] = { 0, 1, 2, 0, 2, 3 };
        for (int i = 0; i < 6; i++) hud_v[hud_nv++] = pv[tri[i]];
    }
}
/* draw pre-transformed XYZRHW|DIFFUSE triangles into the backbuffer bb, the device state saved / restored around it */
static int hud_submit(void *dev, void *bb, const HudV *v, int nv) {
    if (!hud_sb) ((HRESULT (WINAPI *)(void *, int, void **))VFN(dev, 59))(dev, 1 /* D3DSBT_ALL */, &hud_sb);
    if (!hud_sb) return 0;
    ((HRESULT (WINAPI *)(void *))VFN(hud_sb, 4))(hud_sb);                                    /* Capture */
    void *rt0 = 0; ((HRESULT (WINAPI *)(void *, DWORD, void **))VFN(dev, 38))(dev, 0, &rt0);
    o_SetRT(dev, 0, bb);
    int scene = o_BeginScene(dev) >= 0;
    typedef HRESULT (WINAPI *SRS)(void *, int, DWORD); typedef HRESULT (WINAPI *STSS)(void *, DWORD, int, DWORD);
    SRS rs = (SRS)VFN(dev, 57); STSS tss = (STSS)VFN(dev, 67);
    rs(dev, 7, 0); rs(dev, 14, 0); rs(dev, 27, 0); rs(dev, 15, 0); rs(dev, 22, 1); rs(dev, 8, 3); rs(dev, 52, 0);
    rs(dev, 174, 0); rs(dev, 168, 0xF); rs(dev, 194, 0); rs(dev, 28, 0); rs(dev, 137, 0);
    ((HRESULT (WINAPI *)(void *, DWORD, void *))VFN(dev, 65))(dev, 0, 0);
    tss(dev, 0, 1, 2); tss(dev, 0, 2, 0); tss(dev, 0, 4, 2); tss(dev, 0, 5, 0); tss(dev, 1, 1, 1); tss(dev, 1, 4, 1);
    o_SetVS(dev, 0); o_SetPS(dev, 0);
    ((HRESULT (WINAPI *)(void *, DWORD))VFN(dev, 89))(dev, 0x44 /* XYZRHW | DIFFUSE */);
    for (int i = 0; i < nv; i += 12000) {
        int n = nv - i < 12000 ? nv - i : 12000;
        ((HRESULT (WINAPI *)(void *, int, UINT, const void *, UINT))VFN(dev, 83))(dev, 4 /* TRIANGLELIST */, n / 3, v + i, sizeof(HudV));
    }
    if (scene) o_EndScene(dev);
    if (rt0) { o_SetRT(dev, 0, rt0); ((Rel_t)VFN(rt0, 2))(rt0); }
    ((HRESULT (WINAPI *)(void *))VFN(hud_sb, 5))(hud_sb);                                    /* Apply */
    return 1;
}
static int hud3d_draw(void *dev, int eye, float hf, float sf, float af, int show_air) {
    HudFrame F; float Vi[16];
    F.V = eye_view_g[eye];
    if (!m4inv_affine(F.V, Vi)) return 0;
    for (int j = 0; j < 3; j++) { F.pe[j] = Vi[12 + j]; F.a[j] = arm_le_w[j] - arm_lw_w[j]; }
    if (v3norm(F.a) < 0.05f) return 0;
    float P0[3], te[3];
    for (int j = 0; j < 3; j++) { P0[j] = arm_lw_w[j] + (arm_le_w[j] - arm_lw_w[j]) * hud3_along; te[j] = F.pe[j] - P0[j]; }
    /* "up" of the meter: hud_face 1 = the back of the left wrist (controller -x, like a watch), 2 = controller +x,
       3 = controller up, 0 = always turned toward the eye */
    float nn[3];
    if (hud_face >= 1 && hud_face <= 3 && left_valid) {
        float N[3][3], PL[3]; ctl_world(&left_pose, N, PL);
        for (int j = 0; j < 3; j++) nn[j] = hud_face == 1 ? -N[0][j] : hud_face == 2 ? N[0][j] : N[1][j];
    } else for (int j = 0; j < 3; j++) nn[j] = te[j];
    float d = v3dot(nn, F.a);
    for (int j = 0; j < 3; j++) F.n[j] = nn[j] - d * F.a[j];
    if (v3norm(F.n) < 1e-3f) return 0;
    F.b[0] = F.n[1] * F.a[2] - F.n[2] * F.a[1]; F.b[1] = F.n[2] * F.a[0] - F.n[0] * F.a[2]; F.b[2] = F.n[0] * F.a[1] - F.n[1] * F.a[0];
    for (int j = 0; j < 3; j++) F.o[j] = P0[j] + F.n[j] * hud3_lift;
    F.tx = fsin_(vr_fov * 0.5f) / fcos_(vr_fov * 0.5f); F.ty = F.tx / (vr_aspect > 0.1f ? vr_aspect : 1);
    void *bb = 0; DWORD dsc[8] = { 0 };
    if (((HRESULT (WINAPI *)(void *, UINT, UINT, int, void **))VFN(dev, 18))(dev, 0, 0, 0, &bb) < 0 || !bb) return 0;
    ((HRESULT (WINAPI *)(void *, DWORD *))VFN(bb, 12))(bb, dsc);
    F.bw = dsc[6]; F.bh = dsc[7];
    if (!F.bw || !F.bh) { ((Rel_t)VFN(bb, 2))(bb); return 0; }
    /* geometry: housing, plate, health column (10 segments), stasis arc (9 blocks), air strip */
    hud_nv = 0;
    hud_box(&F, 0, 0, 0.005f, 0.074f, 0.022f, 0.005f, 0xff0a0c0f);                 /* base block, 1 cm thick */
    hud_box(&F, 0, 0, 0.0125f, 0.070f, 0.018f, 0.0025f, 0xff2a3138);               /* top plate */
    hud_box(&F, 0, 0.0195f, 0.0125f, 0.066f, 0.0015f, 0.0045f, 0xff3a434c);          /* side rails */
    hud_box(&F, 0, -0.0195f, 0.0125f, 0.066f, 0.0015f, 0.0045f, 0xff3a434c);
    hud_box(&F, -0.016f, 0, 0.0155f, 0.048f, 0.011f, 0.0008f, 0xff0c0f12);         /* recess under the column */
    DWORD hc = hf > 0.5f ? 0xff3ce0a0 : hf > 0.25f ? 0xffe8c030 : 0xffe83a2a;
    const int NS = 10; int lit = (int)(hf * NS + 0.999f); if (hf <= 0) lit = 0;
    for (int i = 0; i < NS; i++) {
        float x = -0.060f + i * 0.0092f + 0.0037f;
        hud_box(&F, x, 0, 0.019f, 0.0037f, 0.0085f, i < lit ? 0.003f : 0.0015f, i < lit ? hc : 0xff20262c);
    }
    DWORD sc = sf > 0.5f ? 0xff38b4ff : sf > 0.2f ? 0xff2a78c8 : 0xff6a3ad0;
    const int ND = 9; int slit = (int)(sf * ND + 0.5f);
    for (int i = 0; i < ND; i++) {
        float t = -1.5708f + 3.14159f * i / (ND - 1);
        hud_box(&F, 0.046f + fcos_(t) * 0.0145f, fsin_(t) * 0.0145f, 0.018f, 0.0026f, 0.0026f, i < slit ? 0.003f : 0.0015f, i < slit ? sc : 0xff20262c);
    }
    if (show_air) {
        if (af < 0) af = 0; if (af > 1) af = 1;
        hud_box(&F, -0.016f, -0.027f, 0.004f, 0.050f, 0.003f, 0.0015f, 0xff07080a);
        if (af > 0.01f) hud_box(&F, -0.066f + 0.050f * af, -0.027f, 0.0058f, 0.050f * af, 0.0022f, 0.0012f, af > 0.25f ? 0xffe8f0f4 : 0xffe83a2a);
    }
    if (!hud_nv) { ((Rel_t)VFN(bb, 2))(bb); return 0; }
    if (!hud_submit(dev, bb, hud_v, hud_nv)) { ((Rel_t)VFN(bb, 2))(bb); return 0; }
    ((Rel_t)VFN(bb, 2))(bb);
    return 1;
}

