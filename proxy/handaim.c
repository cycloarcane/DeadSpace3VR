/* ---- hand aiming (DS2PCVR-style: drive the game's own aim state from the right controller) ----
 * Static analysis
 *   FUN_00549EA0  look-stick reader, __thiscall(this = owner+0x78, float dt, float *yawDeg, float *pitchDeg), ret 0xC.
 *                 Callers: FUN_00552030 (ground aim mode) and FUN_00679820 (second aim mode); both then add the
 *                 deltas (degrees) to the aim angle struct B = [[owner+0x60]+0x890]+0xC0 (B[0] pitch rad, B[1] yaw),
 *                 clamp pitch to the CMD_SetDSGroundAim{Min,Max}AbsolutePitch settings (-75..60 deg) and turn the
 *                 body / camera from it.
 *   Angle convention: FUN_00A5FEE0 builds forward = (0, -sin p, cos p) -> positive pitch looks DOWN.
 * v1: while aiming, the pitch delta is replaced by (hand pitch - current aim pitch); yaw stays on the stick. */
#define LOOK_FN 0x00549EA0
static const unsigned char look_pristine[6] = { 0x53, 0x8b, 0xdc, 0x83, 0xec, 0x08 };
typedef void (__thiscall *LookFn)(void *, float, float *, float *);
static LookFn look_orig;
static int look_status, look_calls, look_driven, look_skip;
static float look_last_b0, look_last_target;
static int pitch_votes;                          /* runtime cross-check of the sign: B0 vs game camera forward.y */


/* elevation (rad, + = up) of the right-hand aim ray: controller -z tilted by aim_pitch toward its +y */
static int hand_elevation(float *elev, float *world) {
    /* kinesis / stasis held: the aim follows the left hand (stasis_aim 1) */
    /* mode 3: kinesis (left grip) aims from the left hand; the gun stays drawn in the right (free_gun); stasis has its own hook */
    int lh = left_valid && stasis_aim && (stasis_aim < 3 ? left_ability : left_kin);
    if (!lh && !right_valid) return 0;
    float (*m)[4] = lh ? left_pose.mDeviceToAbsoluteTracking.m : right_pose.mDeviceToAbsoluteTracking.m;
    float ca = fcos_(aim_pitch), sa = fsin_(aim_pitch), d[3];
    for (int i = 0; i < 3; i++) d[i] = ca * -m[i][2] + sa * m[i][1];
    float h = sqrtf_(d[0] * d[0] + d[2] * d[2]);
    *elev = atan2f_(d[1], h);
    /* same chain as the head (vr_to_game + apply_head): recentre yaw Q, OpenVR -> camera axes C, then the view base */
    float c = ref_yaw_c, sn = ref_yaw_s;
    float t[3] = { -c * d[0] + sn * d[2], d[1], -sn * d[0] - c * d[2] };
    float g[3] = { -t[0], t[1], -t[2] };
    for (int j = 0; j < 3; j++) world[j] = g[0] * base_world[j] + g[1] * base_world[4 + j] + g[2] * base_world[8 + j];
    return 1;
}

static void __fastcall look_hook(void *self, void *edx_unused, float dt, float *yaw_deg, float *pitch_deg) {
    look_orig(self, dt, yaw_deg, pitch_deg);
    look_calls++; look_frame = frame;
    rig_place(rig_skel);
    /* body follows head: turn the game camera toward where the head looks (body_follow_pre keeps the view still) */
    bf_inj = 0;
    if (body_follow && !menu_open && !UI_CAM && frame - cinema_frame > 2 && fp_mode && vr_state == 1 && frame - bf_frame <= 2 && yaw_deg) {
        float d = bf_g * (kin_yaw_now ? kin_yaw_rate : body_follow_rate), cap = kin_yaw_now ? 0.2f : 0.1f;
        if (d > cap) d = cap; else if (d < -cap) d = -cap;      /* at most ~6 deg per update */
        if (d > 0.0005f || d < -0.0005f) { bf_inj = d; *yaw_deg += (bf_svotes < -20 ? -1.0f : 1.0f) * d / 0.0174533f; bf_pending += d; }
    }
    if (hand_aim < 1 || !fp_mode || vr_state != 1 || frame - eye_frame > 2 || UI_CAM) { look_skip = 1; return; }
    DWORD owner = (DWORD)self - 0x78;
    if (!readable(owner + 0x60, 4)) { look_skip = 2; return; }
    DWORD pl = *(DWORD *)(owner + 0x60);
    if (!pl || pl != local_player || !readable(pl + 0x890, 4)) { look_skip = 3; return; }
    DWORD obj = *(DWORD *)(pl + 0x890);
    if (!obj || !readable(obj + 0xc0, 0xa0)) { look_skip = 4; return; }
    float *B = (float *)(obj + 0xc0);
    float e, W[3]; if (!hand_elevation(&e, W)) { look_skip = 5; return; }
    /* sign cross-check: in aim mode the game camera follows B; down-positive means B0 and forward.y disagree */
    if ((B[0] > 0.15f || B[0] < -0.15f) && (game_fwd_y > 0.15f || game_fwd_y < -0.15f)) {
        int v = (B[0] > 0) == (game_fwd_y > 0) ? 1 : -1;
        if (pitch_votes > -500 && pitch_votes < 500) pitch_votes += v;
    }
    float dir = pitch_votes > 60 ? -1.0f : 1.0f;      /* static analysis says +1 (down-positive); evidence can flip it */
    float target = -e * dir;
    float d = (target - B[0]) / 0.0174533f;
    if (d > 45) d = 45; else if (d < -45) d = -45;    /* rate limit: 45 deg per call */
    *pitch_deg = d;
    look_last_b0 = B[0]; look_last_target = target; look_driven++; look_skip = 0;
}

static void install_look_hook(void) {
    unsigned char *t = (unsigned char *)LOOK_FN; DWORD old;
    for (int i = 0; i < 6; i++) if (t[i] != look_pristine[i]) { look_status = -1; return; }
    unsigned char *tr = VirtualAlloc(0, 4096, 0x3000, 0x40);
    if (!tr) { look_status = -2; return; }
    for (int i = 0; i < 6; i++) tr[i] = t[i];
    tr[6] = 0xe9; *(DWORD *)(tr + 7) = (DWORD)(t + 6) - (DWORD)(tr + 11);
    look_orig = (LookFn)tr;
    VirtualProtect(t, 6, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)look_hook - (DWORD)(t + 5); t[5] = 0x90;
    VirtualProtect(t, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 6);
    look_status = 1;
}

/* ---- hand yaw at the weapon's own call site (DS2PCVR-style matrix swap) ----
 * FUN_006D71A0 (fastcall, ecx = held weapon; callers FUN_005D19B0, FUN_006D89D0) is the weapon's per-frame transform
 * update: it copies the owner's aim struct B ([player+0x890]+0xC0) and blends the gun matrix toward it. For the duration of
 * that one call B gets the hand's body-relative yaw; the original B is restored afterwards, so the body/camera never see it
 * (feeding yaw through the look input instead made the body spin). */
#define WPN_FN 0x006D71A0
typedef void (__fastcall *WpnFn)(void *);
static WpnFn wpn_orig;

/* hand_aim=3: the gun is placed at the controller. Its world matrix (4x4 rows, position row 3; current one at weapon+0xD0)
 * is set through weapon->vf[0x30] (what FUN_006D71A0 itself calls last). The gun-vs-controller offset is captured on the
 * first frame (and again after a recenter): hold the controller the way the gun is pointing when switching on. */
static int gun_shown_frame = -100;
static float gun_O[3][3], gun_poff[3];
/* only the local player's gun: same owner lookup FUN_006D71A0 does (component at weapon+0x318, query 0x383225A1) */
static int gun_is_mine(void *w) {
    if (!readable((DWORD)w, 0x320)) return 0;
    DWORD comp = ((DWORD *)w)[0xc6];
    if (!comp || !readable(comp - 0x10, 4)) return 0;
    int *c = (int *)(comp - 0x10); DWORD owner = 0;
    if (!readable(*(DWORD *)c, 4) || !readable(*(DWORD *)c + 0x10, 4)) return 0;
    char ok = ((char (__thiscall *)(void *, DWORD, DWORD *))(*(DWORD *)(*(DWORD *)c + 0x10)))(c, 0x383225a1, &owner);
    return ok && owner && owner == local_player;
}
static void hand_world(float N[3][3], float P[3]) {
    Pose h; vr_to_game(right_pose.mDeviceToAbsoluteTracking.m, &h);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { N[i][j] = 0; for (int k = 0; k < 3; k++) N[i][j] += h.r[i][k] * base_world[4 * k + j]; }
    for (int j = 0; j < 3; j++) { P[j] = base_world[12 + j]; for (int k = 0; k < 3; k++) P[j] += h.t[k] * base_world[4 * k + j]; }
}
static void *gun_fix_w; static int gun_fix_frame = -100;
/* render_hook: the gun was aimed with the left hand for this update -> back into the right hand for drawing */
/* put the gun back in the right hand after the left-hand stasis / kinesis aim. Called from the camera update (before
 * the scene copies transforms for drawing) and again from render_hook; only the render call ends it. */
static void gun_fix_apply(int last) {
    if (gun_fix_frame != frame || !gun_fix_w || !readable((DWORD)gun_fix_w, 0x320) || !readable(*(DWORD *)gun_fix_w + 0x30, 4)) return;
    __attribute__((aligned(16))) float M[16];
    for (int i = 0; i < 16; i++) M[i] = gunM_last[i];
    (*(void (__thiscall **)(void *, float *))(*(DWORD *)gun_fix_w + 0x30))(gun_fix_w, M);
    if (last) gun_fix_frame = -100;
}
static void gun_fix_for_render(void) { gun_fix_apply(1); }
static void gun_fix_early(void) { gun_fix_apply(0); }
/* the gun/hand calibration is saved to vr_calib.bin and reused next launch, so the gun points down the hand ray
 * from the first frame (recentre still recalibrates and overwrites it) */
typedef struct { DWORD magic; float gun_O[3][3], gun_poff[3], armK1[3][3], armO[3], armKL[3][3], armOL[3]; } CalibFile;
static int calib_loaded;
static void calib_save(void) {
    CalibFile c; c.magic = 0x32424c43;
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) { c.gun_O[i][j] = gun_O[i][j]; c.armK1[i][j] = armK[1][i][j]; } c.gun_poff[i] = gun_poff[i]; c.armO[i] = armO[i]; c.armOL[i] = armOL[i]; for (int j = 0; j < 3; j++) c.armKL[i][j] = armKL[i][j]; }
    char p[300]; path(p, "vr_calib.bin");
    HANDLE f = CreateFileA(p, 0x40000000, 0, 0, 2, 0x80, 0);
    if (f == (HANDLE)-1) return;
    DWORD wr; WriteFile(f, &c, sizeof c, &wr, 0); CloseHandle(f);
}
static int calib_load(void) {
    CalibFile c; DWORD got = 0; char p[300]; path(p, "vr_calib.bin");
    HANDLE f = CreateFileA(p, 0x80000000, 1, 0, 3, 0x80, 0);
    if (f == (HANDLE)-1) return 0;
    ReadFile(f, &c, sizeof c, &got, 0); CloseHandle(f);
    if (got != sizeof c || c.magic != 0x32424c43) return 0;
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) { gun_O[i][j] = c.gun_O[i][j]; armK[1][i][j] = c.armK1[i][j]; } gun_poff[i] = c.gun_poff[i]; armO[i] = c.armO[i]; armOL[i] = c.armOL[i]; for (int j = 0; j < 3; j++) armKL[i][j] = c.armKL[i][j]; }
    armL_have = 1;
    /* left wrist: mirror of the right (only used when arm_left_abs is off) */
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) armK[0][i][j] = armK[1][i][j] * ((i == 0) != (j == 0) ? -1 : 1);
    return 1;
}
static void free_gun(void *w) {
    if (!readable((DWORD)w, 0x320) || !readable(*(DWORD *)w + 0x30, 4)) return;
    if (!gun_is_mine(w)) { gun_skip_owner++; return; }
    float *G = (float *)((DWORD)w + 0xd0), N[3][3], P[3];
    hand_world(N, P);
    if (!calib_loaded) {
        calib_loaded = 1;
        if (calib_load()) { gun_have_calib = 1; arm_calibrated = 1; gun_calib_need = 0; calib_from_file = 1; }
    }
    if (vr_recenter) gun_calib_need = 1;
    /* calibrate once the weapon has been raised for ~0.5 s (the animated gun then points down the hand ray);
       the very first time immediately so the gun has a matrix at all */
    if (gun_calib_need && (!gun_have_calib || (aim_held_frames > 30 && !left_ability))) {
        gun_have_calib = 1;
        arms_calibrate(G);
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { gun_O[i][j] = 0; for (int k = 0; k < 3; k++) gun_O[i][j] += G[4 * i + k] * N[j][k]; }
        for (int k = 0; k < 3; k++) { gun_poff[k] = 0; for (int j = 0; j < 3; j++) gun_poff[k] += (G[12 + j] - P[j]) * N[k][j]; }
        gun_calib_need = 0;
        calib_save(); calib_from_file = 0;
    }
    __attribute__((aligned(16))) float M[16];   /* the engine uses movaps/mulps on it */
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) { M[4 * i + j] = 0; for (int k = 0; k < 3; k++) M[4 * i + j] += gun_O[i][k] * N[k][j]; } M[4 * i + 3] = 0; }
    /* gun origin at the controller (calibrated offset only if gun_pos_calib=1); gun_up/gun_fwd nudge it along the hand */
    for (int j = 0; j < 3; j++) {
        M[12 + j] = P[j] + gun_up * N[1][j] + gun_fwd * N[2][j] + (j == 1 ? arm_hand_up : 0);
        if (gun_pos_calib) for (int k = 0; k < 3; k++) M[12 + j] += gun_poff[k] * N[k][j];
    }
    M[15] = 1;
    void (__thiscall *set)(void *, float *) = *(void (__thiscall **)(void *, float *))(*(DWORD *)w + 0x30);
    for (int i = 0; i < 16; i++) gunM_last[i] = M[i]; gunM_frame = frame;
    if (stasis_aim && stasis_aim < 3 && left_ability && left_valid) {
        /* kinesis / stasis aim along the gun's laser: during the game update the gun matrix is the left hand's;
           render_hook puts the gun back in the right hand before drawing (gun_fix_*) */
        float NL[3][3], PL[3];
        ctl_world(&left_pose, NL, PL);
        __attribute__((aligned(16))) float ML[16];
        for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) { ML[4 * i + j] = 0; for (int k = 0; k < 3; k++) ML[4 * i + j] += gun_O[i][k] * NL[k][j]; } ML[4 * i + 3] = 0; }
        for (int j = 0; j < 3; j++) ML[12 + j] = PL[j] + gun_up * NL[1][j] + gun_fwd * NL[2][j];
        ML[15] = 1;
        set(w, ML);
        gun_fix_w = w; gun_fix_frame = frame; gun_left_frames++;
        return;
    }
    set(w, M);
    gun_free_frames++;
}

static void __fastcall wpn_hook(void *w) {
    wpn_calls++;
    DWORD pl = local_player, obj;
    float *B = 0, saved[40], e, W[3];
    int why = 0;
    if (hand_aim < 2) why = 1;
    else if (!fp_mode || vr_state != 1 || frame - eye_frame > 2) why = 2;
    else if (UI_CAM) why = 8;
    else if (!pl || !readable(pl + 0x890, 4)) why = 3;
    else if (!(obj = *(DWORD *)(pl + 0x890)) || !readable(obj + 0xc0, 0xa0)) why = 4;
    else if (!readable(pl + 0xd0, 0x30)) why = 5;
    else if (!hand_elevation(&e, W)) why = 6;
    else {
        float *r0 = (float *)(pl + 0xd0), *r2 = (float *)(pl + 0xf0);
        float x = W[0] * r0[0] + W[2] * r0[2], z = W[0] * r2[0] + W[2] * r2[2];
        wpn_xz[0] = x; wpn_xz[1] = z;
        if (x * x + z * z <= 0.01f) why = 7;
        else {
            B = (float *)(obj + 0xc0);
            for (int i = 0; i < 40; i++) saved[i] = B[i];
            float ty = atan2f_(x, z);
            look_last_yaw_t = ty;
            ((void (__thiscall *)(float *, float, float, float, int))0x00721BD0)(B, 0, ty - B[1], 0, 0);   /* rebuilds B's matrix */
            wpn_swapped++;
        }
    }
    wpn_why = why;
    if (gun_is_mine(w)) wpn_obj = (DWORD)w;
    wpn_orig(w);
    if (B) for (int i = 0; i < 40; i++) B[i] = saved[i];
    /* the gun inherits Isaac's hide (hide_body): show it again (FUN_00AE00C0 = entity base show), every ~0.5 s */
    if (body_hidden_mode && frame - gun_shown_frame > 30 && gun_is_mine(w)) { ((void (__thiscall *)(void *))0x00AE00C0)(w); gun_shown_frame = frame; gun_shows++; }
    if (hand_aim >= 3 && why == 0) free_gun(w);
}

/* ---- stasis from the left hand (stasis_aim 3) ----
 * FUN_0044C6D0 builds the stasis shot's spawn matrix from the weapon's world matrix (weapon+0xD0: rotation rows) with
 * the position at the l_weapon bone, then calls FUN_0044C2C0(player, &matrix, super, alt) (cdecl) to spawn it. We swap
 * the matrix's rotation for the left controller's, oriented by the same gun calibration (gun_O) the right hand uses,
 * so the shot goes where the left hand points and the gun never moves. */
#define STASIS_FN 0x0044C2C0
typedef char (__cdecl *StasisFn)(void *, float *, int, int);
static StasisFn stasis_orig;
static char __cdecl stasis_hook(void *pl, float *m, int a, int b) {
    stasis_calls++;
    if (stasis_aim >= 3 && left_valid && m && fp_mode && vr_state == 1 && gun_have_calib) {
        float NL[3][3], PL[3];
        ctl_world(&left_pose, NL, PL);
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { float v = 0; for (int k = 0; k < 3; k++) v += gun_O[i][k] * NL[k][j]; m[4 * i + j] = v; }
        stasis_redirected++;
    }
    return stasis_orig(pl, m, a, b);
}
/* ---- kinesis from the left hand (stasis_aim 3) ----
 * FUN_0044D750 (fastcall, TK object) builds the kinesis ray from the weapon matrix: origin +0x80, end +0x90 (origin +
 * forward * range), direction +0xA0 (= weapon row 2). FUN_0044DDC0 (thiscall, out 4x4) hands out the weapon matrix as
 * the TK aim. Both outputs are rewritten to the left controller (rotation gun_O * controller, as for stasis). */
#define TKRAY_FN 0x0044D750
#define TKMAT_FN 0x0044DDC0
static const unsigned char tkmat_pristine[6] = { 0x55, 0x8b, 0xec, 0x8b, 0x49, 0x60 };
typedef void (__fastcall *TkRayFn)(void *);
typedef void (__fastcall *TkMatFn)(void *, void *, float *);
static TkRayFn tkray_orig; static TkMatFn tkmat_orig;
/* the left hand as a weapon matrix, exactly as the old gun swap built it (rotation gun_O * controller, grip offsets) */
static int left_aim_matrix(float *ML) {
    if (stasis_aim < 3 || !left_ability || !left_valid || !fp_mode || vr_state != 1 || !gun_have_calib) return 0;
    float NL[3][3], PL[3];
    ctl_world(&left_pose, NL, PL);
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) { float v = 0; for (int k = 0; k < 3; k++) v += gun_O[i][k] * NL[k][j]; ML[4 * i + j] = v; } ML[4 * i + 3] = 0; }
    for (int j = 0; j < 3; j++) ML[12 + j] = PL[j] + gun_up * NL[1][j] + gun_fwd * NL[2][j];
    ML[15] = 1;
    return 1;
}
/* while the kinesis functions run, the weapon's matrix (weapon+0xD0) in memory is the left hand's; restored right after,
 * so nothing else (drawing, the right-hand aim) ever sees it. Only while kinesis is held (left grip). */

static int tk_swap_begin(float *save) {
    float ML[16];
    if (!wpn_obj || !readable(wpn_obj + 0xD0, 0x40) || !left_aim_matrix(ML)) return 0;
    float *m = (float *)(wpn_obj + 0xD0);
    for (int i = 0; i < 16; i++) { save[i] = m[i]; m[i] = ML[i]; }
    tk_redirected++;
    return 1;
}
static void tk_swap_end(float *save) { float *m = (float *)(wpn_obj + 0xD0); for (int i = 0; i < 16; i++) m[i] = save[i]; }
static void __fastcall tkray_hook(void *self) {
    float save[16]; int sw = tk_swap_begin(save);
    tkray_orig(self);
    if (sw) tk_swap_end(save);
    /* the ray starts at the player's aim origin (near the right shoulder / gun): with kinesis in the left hand, start it
     * at the left hand instead, so a held object hangs in front of that hand and flies from there */
    if (sw && tk_from_hand && readable((DWORD)self + 0x80, 0x20)) {
        float ML[16];
        if (left_aim_matrix(ML)) {
            float *o = (float *)((DWORD)self + 0x80), *e = (float *)((DWORD)self + 0x90), d[3];
            for (int j = 0; j < 3; j++) { d[j] = ML[12 + j] - o[j]; }
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 4.0f) { for (int j = 0; j < 3; j++) { o[j] += d[j]; e[j] += d[j]; } tk_moved++; }
        }
    }
    /* hold distance = |end (+0x90) - origin (+0x80)|; origin = the player's aim origin (vf 0x288). Objects meant to be
       pulled all the way in (air tanks?) - tk_pull: anything held closer than this many metres goes onto the origin */
    DWORD t = (DWORD)self;
    if (readable(t + 0x80, 0x20)) {
        float *o = (float *)(t + 0x80), *e = (float *)(t + 0x90);
        float dx = e[0] - o[0], dy = e[1] - o[1], dz = e[2] - o[2], len = sqrtf_(dx * dx + dy * dy + dz * dz);
        tk_len = (int)(len * 1000); tk_len_frame = frame;
        if (len < tk_len_min || frame - tk_len_minf > 600) { tk_len_min = len; tk_len_minf = frame; }
        if (tk_pull > 0 && len < tk_pull) { for (int j = 0; j < 3; j++) e[j] = o[j] + (e[j] - o[j]) * tk_pull_k; tk_pulled++; }
    }
}
static void __fastcall tkmat_hook(void *self, void *edx, float *out) {
    float save[16]; int sw = tk_swap_begin(save);
    tkmat_orig(self, edx, out);
    if (sw) tk_swap_end(save);
}
static void *hook6(DWORD fn, const unsigned char *pristine, void *hook, int *status) {
    unsigned char *t = (unsigned char *)fn; DWORD old;
    for (int i = 0; i < 6; i++) if (t[i] != pristine[i]) { *status = -1; return 0; }
    unsigned char *tr = VirtualAlloc(0, 4096, 0x3000, 0x40);
    if (!tr) { *status = -2; return 0; }
    for (int i = 0; i < 6; i++) tr[i] = t[i];
    tr[6] = 0xe9; *(DWORD *)(tr + 7) = (DWORD)(t + 6) - (DWORD)(tr + 11);
    VirtualProtect(t, 6, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)hook - (DWORD)(t + 5); t[5] = 0x90;
    VirtualProtect(t, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 6);
    *status = 1;
    return tr;
}
static void install_tk_hooks(void) {
    int s1 = 0, s2 = 0;
    tkray_orig = (TkRayFn)hook6(TKRAY_FN, look_pristine, (void *)tkray_hook, &s1);
    tkmat_orig = (TkMatFn)hook6(TKMAT_FN, tkmat_pristine, (void *)tkmat_hook, &s2);
    tk_status = s1 * 10 + s2; if (!tk_status) tk_status = -9;
}

static void install_stasis_hook(void) {
    unsigned char *t = (unsigned char *)STASIS_FN; DWORD old;
    for (int i = 0; i < 6; i++) if (t[i] != look_pristine[i]) { stasis_status = -1; return; }
    unsigned char *tr = VirtualAlloc(0, 4096, 0x3000, 0x40);
    if (!tr) { stasis_status = -2; return; }
    for (int i = 0; i < 6; i++) tr[i] = t[i];
    tr[6] = 0xe9; *(DWORD *)(tr + 7) = (DWORD)(t + 6) - (DWORD)(tr + 11);
    stasis_orig = (StasisFn)tr;
    VirtualProtect(t, 6, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)stasis_hook - (DWORD)(t + 5); t[5] = 0x90;
    VirtualProtect(t, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 6);
    stasis_status = 1;
}

static void install_wpn_hook(void) {
    unsigned char *t = (unsigned char *)WPN_FN; DWORD old;
    for (int i = 0; i < 6; i++) if (t[i] != look_pristine[i]) { wpn_status = -1; return; }
    unsigned char *tr = VirtualAlloc(0, 4096, 0x3000, 0x40);
    if (!tr) { wpn_status = -2; return; }
    for (int i = 0; i < 6; i++) tr[i] = t[i];
    tr[6] = 0xe9; *(DWORD *)(tr + 7) = (DWORD)(t + 6) - (DWORD)(tr + 11);
    wpn_orig = (WpnFn)tr;
    VirtualProtect(t, 6, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)wpn_hook - (DWORD)(t + 5); t[5] = 0x90;
    VirtualProtect(t, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 6);
    wpn_status = 1;
}

/* ---- body follows head ----
 * The game camera (and Isaac) turn toward the head's yaw through the look input (look_hook). Whatever part of a camera
 * turn we asked for is taken back out of the head pose by rotating the recentre reference by the same angle, so the
 * world stays still in the headset; stick turns are not compensated and turn the view as before. All game-space yaws
 * use atan2(x, z) of horizontal forward vectors. */
static float wrapf(float a) { while (a > 3.14159265f) a -= 6.2831853f; while (a < -3.14159265f) a += 6.2831853f; return a; }
static void body_follow_pre(const float *gw) {
    float x = gw[8], z = gw[10];
    if (x * x + z * z < 0.04f) { bf_cy_prev = 1000; return; }
    float cy = atan2f_(x, z);
    if (bf_cy_prev > 100) { bf_cy_prev = cy; bf_pending = 0; return; }
    float dc = wrapf(cy - bf_cy_prev); bf_cy_prev = cy;
    if (!body_follow) { bf_pending = 0; return; }
    /* sign check of the look input: the camera should move toward the pending request */
    if ((bf_pending > 0.01f || bf_pending < -0.01f) && (dc > 0.002f || dc < -0.002f) && bf_svotes > -200 && bf_svotes < 200)
        bf_svotes += (dc > 0) == (bf_pending > 0) ? 1 : -1;
    float part = 0;
    if (bf_pending > 0 && dc > 0) part = dc < bf_pending ? dc : bf_pending;
    else if (bf_pending < 0 && dc < 0) part = dc > bf_pending ? dc : bf_pending;
    bf_pending = (bf_pending - part) * 0.8f;           /* requests the game didn't act on fade out */
    if (part != 0 && bf_kvotes != 0) {
        /* head yaw in game space g = k * (head - ref) in tracking space -> the view keeps still when ref moves by k*part */
        float r = atan2f_(ref_yaw_s, ref_yaw_c) + (bf_kvotes > 0 ? part : -part);
        ref_yaw_s = fsin_(r); ref_yaw_c = fcos_(r);
    }
}
static void body_follow_post(void) {
    /* head yaw relative to the camera in game space */
    bf_g = wrapf(atan2f_(hm_vf[0], hm_vf[1]) - atan2f_(hm_cf[0], hm_cf[1]));
    /* the same angle in tracking space, to learn how the two spaces' yaw signs relate */
    float (*m)[4] = hmd_pose.mDeviceToAbsoluteTracking.m;
    float fx = -m[0][2], fz = -m[2][2];
    if (fx * fx + fz * fz > 0.04f) {
        float h = wrapf(atan2f_(fx, fz) - atan2f_(ref_yaw_s, ref_yaw_c));
        if ((h > 0.15f || h < -0.15f) && (bf_g > 0.15f || bf_g < -0.15f) && bf_kvotes > -100 && bf_kvotes < 100)
            bf_kvotes += (h > 0) == (bf_g > 0) ? 1 : -1;
    }
    /* kinesis from the left hand: the game picks TK targets along its own aim, whose yaw is the camera's. While the left
     * grip holds kinesis, turn the camera (and Isaac) toward the hand instead of the head; the view stays still as above */
    kin_yaw_now = 0;
    if (kin_yaw && left_kin && left_valid && stasis_aim >= 3 && !UI_CAM) {
        float e, W[3];
        if (hand_elevation(&e, W) && W[0] * W[0] + W[2] * W[2] > 0.01f && hm_cf[0] * hm_cf[0] + hm_cf[1] * hm_cf[1] > 0.01f) {
            bf_g = wrapf(atan2f_(W[0], W[2]) - atan2f_(hm_cf[0], hm_cf[1])); kin_yaw_now = 1; kin_yaw_frames++;
        }
    }
    /* follow only once the sign relation is known */
    if (bf_kvotes >= 5 || bf_kvotes <= -5) bf_frame = frame;
}
