/* Head pose injection into the DS3 main camera (Steam build 10351566). #included by ds3trace.c.
 *
 * FUN_00aa54c0 = CameraView::Update(this, idx, const Vec3 *pos, const Vec3 *euler, float fov, float near, float far)
 *   __thiscall, ret 0x18. It picks the camera (this+0x174 ? this->cams[idx] (this+0x20) : GetCurrentCamera()),
 *   sets its world matrix (+0x40), view (+0x00), fov/aspect (+0x14C/+0x150), near/far, refreshing the frustum.
 * We run it, then for the main camera (0x129E1C0) replace world = head * world, view = inverse(world) and
 * refresh the frustum (FUN_00a81a30, this in ECX). Culling then sees the head-tracked camera too.
 *
 * Matrices are row-major, row-vector convention: rows 0..2 = camera axes in world, row 3 = position. */

#define CAM_UPDATE   0x00aa54c0
#define CAM_FRUSTUM  0x00a81a30
#define CAM_GETCUR   0x00a817e0
#define MAIN_CAM     0x0129e1c0
static const unsigned char upd_pristine[6] = { 0x53, 0x8b, 0xdc, 0x83, 0xec, 0x08 };

void *upd_tramp; DWORD hk_this;
static DWORD post_thread;
static int eye_frame = -10;   /* frame number when the main camera last got a per-eye pose */
__declspec(dllimport) DWORD WINAPI GetTickCount(void); __declspec(dllimport) int WINAPI QueryPerformanceCounter(long long *); __declspec(dllimport) int WINAPI QueryPerformanceFrequency(long long *); static int vr_recenter;
static int head_status, head_test, head_calls, vr_flat, swap_eyes;

/* Pose of the head relative to the game camera, in the camera's own axes (metres = engine units). */
typedef struct { float r[3][3]; float t[3]; } Pose;
static Pose head_pose = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, { 0, 0, 0 } };

static float fsin_(float x) { float r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
static float fcos_(float x) { float r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
static float atan2f_(float y, float x) { float r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }

/* rotation from yaw (about up = row 1), pitch (about right = row 0), roll (about forward = row 2), radians */
static void pose_from_ypr(Pose *p, float yaw, float pitch, float roll) {
    float cy = fcos_(yaw), sy = fsin_(yaw), cp = fcos_(pitch), sp = fsin_(pitch), cr = fcos_(roll), sr = fsin_(roll);
    float Ry[3][3] = { { cy, 0, -sy }, { 0, 1, 0 }, { sy, 0, cy } };
    float Rx[3][3] = { { 1, 0, 0 }, { 0, cp, sp }, { 0, -sp, cp } };
    float Rz[3][3] = { { cr, sr, 0 }, { -sr, cr, 0 }, { 0, 0, 1 } };
    float a[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { a[i][j] = 0; for (int k = 0; k < 3; k++) a[i][j] += Rz[i][k] * Rx[k][j]; }
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { p->r[i][j] = 0; for (int k = 0; k < 3; k++) p->r[i][j] += a[i][k] * Ry[k][j]; }
}

static void apply_head(float *cam) {
    float *W = cam + 16, *V = cam;               /* +0x40 world, +0x00 view */
    float R[3][3], P[3], N[3][3], NP[3];
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) R[i][j] = W[4 * i + j]; P[i] = W[12 + i]; }
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { N[i][j] = 0; for (int k = 0; k < 3; k++) N[i][j] += head_pose.r[i][k] * R[k][j]; }
    for (int j = 0; j < 3; j++) { NP[j] = P[j]; for (int k = 0; k < 3; k++) NP[j] += head_pose.t[k] * R[k][j]; }
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) W[4 * i + j] = N[i][j]; W[4 * i + 3] = 0; W[12 + i] = NP[i]; }
    W[15] = 1;
    /* view = rigid inverse: rotation transposed, translation -P * R^T */
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) V[4 * i + j] = N[j][i]; V[4 * i + 3] = 0; }
    for (int j = 0; j < 3; j++) { V[12 + j] = 0; for (int k = 0; k < 3; k++) V[12 + j] -= NP[k] * N[j][k]; }
    V[15] = 1;
}

static int cur_eye; static float vr_fov, vr_aspect; static float eye_view_g[2][16];
static int vr_update_pose(void);
static void pose_for_eye(int e);
static int player_frame = -10, mono_why;
static DWORD local_player; static float game_fwd_y;
static float sqrtf_(float x);
static float rig_dx, rig_dy, rig_dz, rig_roll; static int rig_mode = 2, rig_dump_req, rig_kept, rig_fa_model = 1; static DWORD rig_keep_h[64]; static int rig_keep_n = -1; static float rig_keep_r = 0.2f, rig_keep_tmax = 1.05f; static int arm_left_gun = 0, arm_left_on_gun; static int rig_err0, rig_err1, rig_dbg[7][3]; static int rig_mesh = 1, rig_mesh_n, rig_rel = -1, rig_ps_h = 993, rig_ps_s = 992; static int rig_status, rig_calls, rig_wrist = 1, rig_moved, rig_placed_n; static float rig_scale = 0.3f, rig_along = 0.15f, rig_out = 0.045f; static DWORD hp_obj; static int hp_found, hud_status, hud_drawn, hud_px, hud_py; static float arm_hand_up; static float hud_flipx = -1, hud_size = 1.0f; static int wrist_hud = 1; static float flat_size = 0.42f, arm_left_roll = 0, arm_left_yaw = 0, arm_left_pitch = 0; static int arm_left_abs = 1, arm_extent = 1, arm_fingers; static int left_ability, aim_held_frames, stasis_aim = 1, gun_have_calib; static int hps_on, arm_ik = 1, arm_calibrated, arm_ik_frames, arm_ik_why; static float arm_wrist_back = 0.07f, arm_pole[3] = { 0.5f, -1.0f, -0.3f }; static int gun_shows, arm_status, arm_kept, arm_dropped; static int left_frame = -10, left_presents, pair_bad, render_seq;   /* stereo pairing check (stereo.c / vrsubmit.c) */
static int last_draws = 1 << 30, mono_draws, draws_min = 1 << 30, draws_max;   /* draw calls in the last scene render */
static int menu_mode = 1, menu_open; static int menu_fix = 1, menu_session = -100, menu_have_A, menu_mods, menu_pmode, menu_Pok[2] = { -100, -100 }; static float menu_P[2][16], menu_Pi[2][16], menu_A, menu_dist_max = 4.0f, menu_yaw = -80, menu_pitch, menu_face = 50, menu_dist = 1.5f, menu_hv[2], menu_hsign = -1;   /* RIG inventory / codex on screen (menu_ps / menu_last in ds3trace.c) */
static int body_follow = 1, bf_frame = -10, bf_kvotes, bf_svotes, bf_fixed; static float body_follow_rate = 0.15f, bf_g, bf_pending, bf_cy_prev = 1000, bf_inj;   /* body follows head yaw */
static void body_follow_pre(const float *gw); static void body_follow_post(void);
static int head_move, hm_frame = -10; static float hm_cf[2], hm_cl[2], hm_vf[2], hm_vl[2];   /* head-relative movement bases (x,z) */
static int look_status, look_calls, look_driven, look_skip, pitch_votes, wpn_status, wpn_calls, wpn_swapped, wpn_why, gun_calib_need = 1, gun_free_frames, gun_skip_owner; static float wpn_xz[2], gun_up, gun_fwd; static int gun_pos_calib, calib_from_file; static float look_last_b0, look_last_target, look_last_yaw_t;   /* handaim.c */
static DWORD camview_self, camview_idx;   /* CameraView object and camera index from the last main-camera update */
static DWORD get_player_c(void) { return ((DWORD (__cdecl *)(int))0x00436170)(0); }
static int probe_req, probe_call, fp_mode;   /* fp_mode: 0 off, 1 entity position + height, 2 neck bone */
static int scr_dbg[5], vrm_drawn, play_mode, vrm_open, vrm_sel, vrm_toggle, seat_neck = 1, seat_on = -100, fp_dbg_nkh; static float seat_lean = 0.05f; static float stand_eye, seat_fwd, seat_up, kin_yaw_rate = 0.4f; static int kin_yaw = 1, kin_yaw_now, kin_yaw_frames, tk_from_hand = 1, tk_moved, tk_release = 1, tk_releases, swap_kinesis = 1, look_stall = 0, look_frame, look_stalls, alt_on_b = 1, corpse_limit = 0, stale_hold = 75, stale_held; static float menu_fwd = 0.35f; static int menu_frame3d = 1; static DWORD pad_seen; static float ui_anchor = 1, ui_anchor_ysign = 1, ui_anchor_yaw = 0.6f, ui_anchor_pitch = 0.45f; static DWORD btn_seen[2]; static int menu_btn_seen, chord_pause, pause_any = 1; static unsigned long long pause_mask = 1; static int game_paused(void); static int game_menu_screen(void); static void vrmenu_draw(void *dev); static void corpse_tick(void); static int corpse_dbg[3]; extern int corpse_lim_g, corpse_raised_g; static void install_corpse_hook(void);
static void gun_fix_early(void); static void fp_adjust(float *w); static int player_up(float *U); static int fp_bone_world(DWORD pl, DWORD hash, float *out); static int tk_len, tk_len_frame = -100, tk_len_minf = -1000, tk_pulled; static float tk_len_min = 99, tk_pull, tk_pull_k; static int ft_avg, ft_max, ft_wait, ft_slow; static int unlock_fps = 1, force_windowed = 1; static int hud_face = 1; static float hud3_lift = 0.03f, hud3_along = 0.4f; static int rig_face = 1, rig_flip, rig_bone_n, rig3_dbg[4], rig3_v[3], rig3_mid[3], rig3_a[3];
static int left_kin, ui_ctx = -9, bench_cam = 1, bench_frame = -100; static DWORD gcam_ctx[16] = { 8, 0xF }; static int gcam_n = 2;
#define UI_CAM (frame - bench_frame <= 2)   /* at a bench: the game's own bench camera, Isaac whole */
static DWORD wpn_obj; static int tk_status, tk_redirected, stasis_status, stasis_calls, stasis_redirected, air_dbg, air_dbg_max; static float fp_neck_ahead = 0.10f; static int cutscene_cam = 1, cinema, cinema_frame = -100, fp_dbg_raw; static float cutscene_in = 3.0f, cutscene_out = 1.0f; static int hide_attached = 1, att_hid, gun_left_frames; static int auto_recenter = 1, auto_recenters, vr_ev_last, vr_ev_n; static int fp_dbg_pelvis, fp_dbg_neck, arm_why0; static int fp_follow_body = 1;
static void player_probe(DWORD camview);
static float base_world[16];          /* game's own camera->world for the main camera this frame */
static int stereo_mode;               /* 1 = same-frame stereo (render twice), 0 = alternate eyes per frame */

static void frustum_refresh(DWORD cam) {
    __asm__ volatile("movl %0, %%ecx\n\tcall *%1" :: "r"(cam), "r"(CAM_FRUSTUM) : "eax", "ecx", "edx", "memory");
}

/* put the main camera at the given eye (head pose from this frame + eye offset), VR fov, refresh frustum */
static float near_clip, near_game, near_set = -1;
static void cam_set_eye(int e) {
    float *cam = (float *)MAIN_CAM;
    for (int i = 0; i < 16; i++) cam[16 + i] = base_world[i];
    pose_for_eye(e);
    if (vr_fov > 0.1f) { cam[0x14C / 4] = vr_fov; cam[0x150 / 4] = vr_aspect; }
    /* near plane (+0x144, far +0x148; FUN_00a81980): in first person clip Isaac's own face just in front of the eyes */
    if (cam[0x144 / 4] != near_set) near_game = cam[0x144 / 4];
    near_set = fp_mode && near_clip > near_game ? near_clip : near_game;
    cam[0x144 / 4] = near_set;
    apply_head(cam);
    for (int i = 0; i < 16; i++) eye_view_g[e & 1][i] = cam[i];
    frustum_refresh(MAIN_CAM);
}

/* hand aiming: outside rendering the main camera is left at the right controller's pose, so game logic that aims along
 * the camera (aim raycast) follows the hand. Rendering re-sets the eyes (render_hook). */
static int hand_aim = 1, aim_active;
static int vr_hand_pose(Pose *outp);
static void cam_set_aim(void) {
    aim_active = 0;
    if (hand_aim != 9 || !fp_mode || eye_frame != frame || player_frame != frame) return;   /* old experiment, kept as hand_aim=9 */
    Pose h; if (!vr_hand_pose(&h)) return;
    float *cam = (float *)MAIN_CAM;
    for (int i = 0; i < 16; i++) cam[16 + i] = base_world[i];
    Pose keep = head_pose; head_pose = h;
    apply_head(cam);
    head_pose = keep;
    frustum_refresh(MAIN_CAM);
    aim_active = 1;
}

/* first person: hide Isaac's model. Entity hide = FUN_00AE0100 (sets flags +0x168 bit 0x8000, calls vf[0x134](0)),
 * show = FUN_00AE00C0. The player's own vf[0x70]/[0x74] (FUN_004367D0/00436810) also hide the attachments at
 * +0x4BDC and +0x1008 (helmet? flashlight?) -> hide_body 1 = base only, 2 = full player hide. */
static int hide_body, body_hidden_mode; static DWORD body_hidden_pl;
static int readable(DWORD a, DWORD n);
/* the player's two attached entities (player+0x4BDC, +0x1008; FUN_004367D0 hides them with the player) - test whether one
 * is the helmet: vr.ini hide_attached bit 1 / bit 2 hides it in first person (vf 0x70 hide, 0x74 show) */
static void attached_visibility(DWORD pl) {
    static int shown_mask; static DWORD att_pl;
    int want = (fp_mode && pl && frame - eye_frame <= 3 && !vr_flat && hide_body == 3 && !UI_CAM) ? hide_attached : 0;
    static const int offs[2] = { 0x4BDC, 0x1008 };
    for (int k = 0; k < 2; k++) {
        if (!pl || !readable(pl + offs[k], 4)) continue;
        DWORD a = *(DWORD *)(pl + offs[k]);
        if (!a || !readable(a - 0x10, 4)) continue;
        DWORD o = a - 0x10, vt = *(DWORD *)o;
        if (!vt || !readable(vt + 0x74, 4)) continue;
        if (want & (1 << k)) { if (frame % 30 == 7 || !(shown_mask & (1 << k))) { ((void (__thiscall *)(void *))*(DWORD *)(vt + 0x70))((void *)o); shown_mask |= 1 << k; att_hid++; } }
        else if (shown_mask & (1 << k)) { ((void (__thiscall *)(void *))*(DWORD *)(vt + 0x74))((void *)o); shown_mask &= ~(1 << k); }
    }
    att_pl = pl;
}
static void body_visibility(DWORD pl) {
    attached_visibility(pl);
    int want = (fp_mode && pl && frame - eye_frame <= 3 && !vr_flat && hide_body <= 2) ? hide_body : 0;   /* VR camera live */
    if (body_hidden_pl && (body_hidden_pl != pl || want != body_hidden_mode)) {      /* undo */
        if (body_hidden_pl == pl && readable(pl + 0x16c, 4)) {
            if (body_hidden_mode == 2) ((void (__thiscall *)(DWORD))(*(DWORD *)(*(DWORD *)pl + 0x74)))(pl);
            else ((void (__thiscall *)(DWORD))0x00AE00C0)(pl);
        }
        body_hidden_pl = 0; body_hidden_mode = 0;
    }
    if (!want || !readable(pl + 0x16c, 4)) return;
    if (*(DWORD *)(pl + 0x168) & 0x8000) { if (body_hidden_pl == pl) return; }        /* already hidden (by us or the game) */
    if (want == 2) ((void (__thiscall *)(DWORD))(*(DWORD *)(*(DWORD *)pl + 0x70)))(pl);
    else ((void (__thiscall *)(DWORD))0x00AE0100)(pl);
    body_hidden_pl = pl; body_hidden_mode = want;
}

void __cdecl head_post(DWORD self, DWORD idx) {
    DWORD cam = *(DWORD *)(self + 0x174) ? *(DWORD *)(self + 0x20 + idx * 4) : ((DWORD (*)(void))CAM_GETCUR)();
    head_calls++;
    post_thread = GetCurrentThreadId();
    if (cam != MAIN_CAM) return;
    { DWORD lp = get_player_c(); if (lp) player_frame = frame; local_player = lp; }
    body_visibility(local_player);
    game_fwd_y = ((float *)cam)[16 + 9];   /* game camera forward.y before our changes (hand-aim sign check) */
    camview_self = self; camview_idx = idx;
    if (probe_req) { probe_req = 0; player_probe(self); }
    if (head_test) {
        float t = frame / 60.0f;
        pose_from_ypr(&head_pose, 0.26f * fsin_(t * 0.7f), 0, 0.35f);   /* yaw sway +-15 deg, roll 20 deg */
        apply_head((float *)cam);
        frustum_refresh(cam);
        return;
    }
    if (vr_flat) return;
    gun_fix_early();
    body_follow_pre((float *)cam + 16);
    /* gameplay resumes after loading / menus / pause (no camera update for 2 s): forward = where you look now */
    { static int last_live = -1000; if (auto_recenter && frame - last_live > 120 && frame > 300) { vr_recenter = 1; auto_recenters++; } last_live = frame; }
    if (!vr_update_pose()) return;
    for (int i = 0; i < 16; i++) base_world[i] = ((float *)cam)[16 + i];
    float gw[16]; for (int i = 0; i < 16; i++) gw[i] = base_world[i];
    if (fp_mode) fp_adjust(base_world);
    /* front-end menus (ctx 0xC): the monitors dim with camera distance, so sit closer to them (menu_fwd metres along view) */
    fe_ctx = ui_ctx;
    if (ui_ctx == 0xC && menu_fwd != 0) for (int j = 0; j < 3; j++) base_world[12 + j] += menu_fwd * base_world[8 + j];
    {   /* horizontal bases for head-relative movement: game camera (left = row 0, forward = row 2) and the tracked view */
        float vf[3] = {0}, vl[3] = {0};
        for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) { vl[j] += head_pose.r[0][k] * base_world[4 * k + j]; vf[j] += head_pose.r[2][k] * base_world[4 * k + j]; }
        float *in[4] = { gw + 8, gw + 0, vf, vl }, *out[4] = { hm_cf, hm_cl, hm_vf, hm_vl }; int ok = 1;
        /* 2D coordinates in Isaac's floor plane (basis e1, e2 = e1 x U; with Y up that is plain x, z) */
        float U[3], e1[3], e2[3]; player_up(U);
        { float a = base_world[0] * U[0] + base_world[1] * U[1] + base_world[2] * U[2], l1;
          for (int j = 0; j < 3; j++) e1[j] = base_world[j] - a * U[j];
          l1 = sqrtf_(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]); if (l1 < 1e-3f) { e1[0] = 1; e1[1] = e1[2] = 0; l1 = 1; }
          for (int j = 0; j < 3; j++) e1[j] /= l1;
          if (U[1] > 0.999f) { e1[0] = 1; e1[1] = e1[2] = 0; }   /* normal gravity: exactly the old x, z behaviour */
          e2[0] = e1[1] * U[2] - e1[2] * U[1]; e2[1] = e1[2] * U[0] - e1[0] * U[2]; e2[2] = e1[0] * U[1] - e1[1] * U[0]; }
        for (int i = 0; i < 4; i++) {
            float x = in[i][0] * e1[0] + in[i][1] * e1[1] + in[i][2] * e1[2], z = in[i][0] * e2[0] + in[i][1] * e2[1] + in[i][2] * e2[2], l = sqrtf_(x * x + z * z);
            if (l < 0.2f) { ok = 0; break; }
            out[i][0] = x / l; out[i][1] = z / l;
        }
        if (ok) { hm_frame = frame; body_follow_post(); }
    }
    eye_frame = frame;
    cur_eye = stereo_mode ? 0 : (frame & 1);      /* stereo: the render wrapper moves to eye 1 for the second pass */
    cam_set_eye(cur_eye);
    cam_set_aim();          /* no-op unless first person + hand aim; render_hook moves to the eyes before drawing */
}

__attribute__((naked)) void upd_hook(void) {
    __asm__("movl %ecx, _hk_this\n\t"
            "pushl 0x18(%esp)\n\t" "pushl 0x18(%esp)\n\t" "pushl 0x18(%esp)\n\t"
            "pushl 0x18(%esp)\n\t" "pushl 0x18(%esp)\n\t" "pushl 0x18(%esp)\n\t"
            "call *_upd_tramp\n\t"               /* original pops its 6 args */
            "pushl 4(%esp)\n\t"                  /* idx */
            "pushl _hk_this\n\t"
            "call _head_post\n\t"
            "addl $8, %esp\n\t"
            "ret $0x18");
}

static void install_head_hook(void) {
    unsigned char *t = (unsigned char *)CAM_UPDATE; DWORD old;
    for (int i = 0; i < 6; i++) if (t[i] != upd_pristine[i]) { head_status = -1; return; }
    unsigned char *tr = VirtualAlloc(0, 4096, 0x3000, 0x40);
    if (!tr) { head_status = -2; return; }
    for (int i = 0; i < 6; i++) tr[i] = t[i];
    tr[6] = 0xe9; *(DWORD *)(tr + 7) = (DWORD)(t + 6) - (DWORD)(tr + 11);
    upd_tramp = tr;
    VirtualProtect(t, 6, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)upd_hook - (DWORD)(t + 5); t[5] = 0x90;
    VirtualProtect(t, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 6);
    head_status = 1;
}

static int vr_update_pose(void);
static void vr_frame(void);
static int vr_recenter, xin_status;
static void install_xinput_hook(void);
/* vr.ini (game folder), re-read about once a second: key = value floats */
static int mcmp(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return 1; return 0; }
static float fp_height, fp_fwd, fp_rise, aim_pitch, ipd_scale;
/* "key = h1 h2 ..." hex list -> out[], returns count */
static int ini_hexlist(const char *buf, const char *key, DWORD *out, int max) {
    int kl = 0; while (key[kl]) kl++;
    for (const char *p = buf; *p; p++) {
        if ((p == buf || p[-1] == '\n') && !mcmp(p, key, kl) && (p[kl] == ' ' || p[kl] == '=')) {
            const char *q = p + kl; while (*q == ' ' || *q == '=') q++;
            int n = 0;
            while (*q && *q != '\n' && *q != '\r' && n < max) {
                while (*q == ' ' || *q == ',') q++;
                DWORD x = 0; int any = 0;
                for (;; q++) {
                    int c = *q, d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                    if (d < 0) break; x = x * 16 + d; any = 1;
                }
                if (any) out[n++] = x; else if (*q && *q != '\n' && *q != '\r') q++;
            }
            return n;
        }
    }
    return -1;
}
static int ini_get(const char *buf, const char *key, float *v) {
    int kl = 0; while (key[kl]) kl++;
    for (const char *p = buf; *p; p++) {
        if ((p == buf || p[-1] == '\n') && !mcmp(p, key, kl) && (p[kl] == ' ' || p[kl] == '=')) {
            const char *q = p + kl; while (*q == ' ' || *q == '=') q++;
            float sign = 1, x = 0, sc = 0; if (*q == '-') { sign = -1; q++; }
            while ((*q >= '0' && *q <= '9') || *q == '.') { if (*q == '.') sc = 1; else if (sc) { sc *= 0.1f; x += (*q - '0') * sc; } else x = x * 10 + (*q - '0'); q++; }
            *v = sign * x; return 1;
        }
    }
    return 0;
}
static void read_ini(void) {
    char p[300]; static char buf[16384]; DWORD got = 0;
    path(p, "vr.ini");
    HANDLE f = CreateFileA(p, 0x80000000, 1, 0, 3, 0x80, 0);
    if (f == (HANDLE)-1) return;
    ReadFile(f, buf, sizeof buf - 1, &got, 0); CloseHandle(f); buf[got] = 0;
    float v;
    if (ini_get(buf, "fp_height", &v)) fp_height = v;
    if (ini_get(buf, "tk_pull", &v)) tk_pull = v;
    if (ini_get(buf, "tk_pull_k", &v)) tk_pull_k = v;
    if (ini_get(buf, "play_mode", &v)) play_mode = (int)v;
    if (ini_get(buf, "stand_eye", &v)) stand_eye = v;
    if (ini_get(buf, "seat_neck", &v)) seat_neck = (int)v;
    if (ini_get(buf, "seat_fwd", &v)) seat_fwd = v;
    if (ini_get(buf, "seat_up", &v)) seat_up = v;
    if (ini_get(buf, "seat_lean", &v)) seat_lean = v;
    if (ini_get(buf, "kin_yaw", &v)) kin_yaw = (int)v;
    if (ini_get(buf, "tk_from_hand", &v)) tk_from_hand = (int)v;
    if (ini_get(buf, "tk_release", &v)) tk_release = (int)v;
    if (ini_get(buf, "swap_kinesis", &v)) swap_kinesis = (int)v;
    if (ini_get(buf, "look_stall", &v)) look_stall = (int)v;
    if (ini_get(buf, "alt_on_b", &v)) alt_on_b = (int)v;
    if (ini_get(buf, "corpse_limit", &v)) corpse_limit = (int)v;
    if (ini_get(buf, "stale_hold", &v)) stale_hold = (int)v;
    if (ini_get(buf, "menu_fwd", &v)) menu_fwd = v;
    if (ini_get(buf, "menu_frame3d", &v)) menu_frame3d = (int)v;
    if (ini_get(buf, "menu_hide_copy", &v)) fe_hide_copy = (int)v;
    { static float last_as = -1; if (ini_get(buf, "auto_snap", &v) && v != last_as) { last_as = v; auto_snap = (int)v; } }
    if (ini_get(buf, "ui_anchor", &v)) ui_anchor = v;
    if (ini_get(buf, "ui_anchor_ysign", &v)) ui_anchor_ysign = v;
    if (ini_get(buf, "ui_anchor_yaw", &v)) ui_anchor_yaw = v;
    if (ini_get(buf, "ui_anchor_pitch", &v)) ui_anchor_pitch = v;
    if (ini_get(buf, "screen_ps", &v)) screen_ps = (int)v;
    if (ini_get(buf, "screen_scale", &v)) screen_scale = v;
    if (ini_get(buf, "screen_dx", &v)) screen_dx = v;
    if (ini_get(buf, "screen_dy", &v)) screen_dy = v;
    if (ini_get(buf, "screen_dz", &v)) screen_dz = v;
    if (ini_get(buf, "chord_pause", &v)) chord_pause = (int)v;
    if (ini_get(buf, "pause_any", &v)) pause_any = (int)v;
    { DWORD pm[1]; if (ini_hexlist(buf, "pause_mask", pm, 1) == 1) pause_mask = pm[0]; }
    if (ini_get(buf, "kin_yaw_rate", &v)) kin_yaw_rate = v;
    if (ini_get(buf, "unlock_fps", &v)) unlock_fps = (int)v;
    if (ini_get(buf, "force_windowed", &v)) force_windowed = (int)v;
    if (ini_get(buf, "fp_follow_body", &v)) fp_follow_body = (int)v;
    if (ini_get(buf, "fp_neck_ahead", &v)) fp_neck_ahead = v;
    if (ini_get(buf, "cutscene_cam", &v)) cutscene_cam = (int)v;
    if (ini_get(buf, "bench_cam", &v)) bench_cam = (int)v;
    { int n = ini_hexlist(buf, "game_cam_ctx", gcam_ctx, 16); if (n >= 0) gcam_n = n; }
    if (ini_get(buf, "cutscene_in", &v)) cutscene_in = v;
    if (ini_get(buf, "cutscene_out", &v)) cutscene_out = v;
    if (ini_get(buf, "auto_recenter", &v)) auto_recenter = (int)v;
    if (ini_get(buf, "hide_attached", &v)) hide_attached = (int)v;
    if (ini_get(buf, "fp_forward", &v)) fp_fwd = v;
    if (ini_get(buf, "fp_neck_rise", &v)) fp_rise = v;
    if (ini_get(buf, "aim_pitch", &v)) aim_pitch = v * 0.0174533f;
    if (ini_get(buf, "hand_aim", &v)) { if ((int)v >= 3 && hand_aim < 3) gun_calib_need = 1; hand_aim = (int)v; }
    if (ini_get(buf, "ipd_scale", &v)) ipd_scale = v;
    if (ini_get(buf, "head_move", &v)) head_move = (int)v;
    if (ini_get(buf, "body_follow", &v)) body_follow = (int)v;
    if (ini_get(buf, "menu_mode", &v)) menu_mode = (int)v;
    if (ini_get(buf, "menu_ps", &v)) menu_ps = (int)v;
    if (ini_get(buf, "menu_fix", &v)) menu_fix = (int)v;
    if (ini_get(buf, "menu_yaw", &v)) menu_yaw = v;
    if (ini_get(buf, "menu_pitch", &v)) menu_pitch = v;
    if (ini_get(buf, "menu_face", &v)) menu_face = v;
    if (ini_get(buf, "menu_dist", &v)) menu_dist = v;
    if (ini_get(buf, "menu_hsign", &v)) menu_hsign = v;
    if (ini_get(buf, "body_follow_rate", &v)) body_follow_rate = v;
    if (ini_get(buf, "near_clip", &v)) near_clip = v;
    if (ini_get(buf, "gun_up", &v)) gun_up = v;
    if (ini_get(buf, "hpscan", &v)) hps_on = (int)v;
    if (ini_get(buf, "arm_ik", &v)) arm_ik = (int)v;
    if (ini_get(buf, "stasis_aim", &v)) stasis_aim = (int)v;
    if (ini_get(buf, "flat_size", &v)) flat_size = v;
    if (ini_get(buf, "ui_size", &v)) ui_size = v;
    if (ini_get(buf, "ui_skip_vs", &v)) ui_skip_vs = (int)v;
    if (ini_get(buf, "arm_left_roll", &v)) arm_left_roll = v;
    if (ini_get(buf, "arm_left_abs", &v)) arm_left_abs = (int)v;
    if (ini_get(buf, "arm_extent", &v)) arm_extent = (int)v;
    if (ini_get(buf, "wrist_hud", &v)) wrist_hud = (int)v;
    if (ini_get(buf, "hud_lift", &v)) hud3_lift = v;
    if (ini_get(buf, "hud_face", &v)) hud_face = (int)v;
    if (ini_get(buf, "hud_along", &v)) hud3_along = v;
    if (ini_get(buf, "hud_flipx", &v)) hud_flipx = v;
    if (ini_get(buf, "hud_size", &v)) hud_size = v;
    if (ini_get(buf, "arm_hand_up", &v)) arm_hand_up = v;
    dbg_skip_lo = dbg_skip_hi = -1; dbg_skip_verts = 0;
    if (ini_get(buf, "dbg_skip_lo", &v)) dbg_skip_lo = (int)v;
    if (ini_get(buf, "dbg_skip_hi", &v)) dbg_skip_hi = (int)v;
    if (ini_get(buf, "dbg_skip_verts", &v)) dbg_skip_verts = (int)v;
    if (ini_get(buf, "rig_wrist", &v)) rig_wrist = (int)v;
    if (ini_get(buf, "rig_mesh", &v)) rig_mesh = (int)v;
    if (ini_get(buf, "rig_face", &v)) rig_face = (int)v;
    if (ini_get(buf, "rig_flip", &v)) rig_flip = (int)v;
    if (ini_get(buf, "arm_left_gun", &v)) arm_left_gun = (int)v;
    if (ini_get(buf, "rig_mode", &v)) rig_mode = (int)v;
    if (ini_get(buf, "rig_keep_r", &v)) rig_keep_r = v;
    if (ini_get(buf, "rig_keep_tmax", &v)) rig_keep_tmax = v;
    rig_keep_n = ini_hexlist(buf, "rig_keep_bones", rig_keep_h, 64);
    if (ini_get(buf, "rig_fa_model", &v)) rig_fa_model = (int)v;
    rig_dx = rig_dy = rig_dz = rig_roll = 0;
    if (ini_get(buf, "rig_dx", &v)) rig_dx = v;
    if (ini_get(buf, "rig_dy", &v)) rig_dy = v;
    if (ini_get(buf, "rig_dz", &v)) rig_dz = v;
    if (ini_get(buf, "rig_roll", &v)) rig_roll = v;
    if (ini_get(buf, "rig_ps_health", &v)) rig_ps_h = (int)v;
    if (ini_get(buf, "rig_ps_stasis", &v)) rig_ps_s = (int)v;
    if (ini_get(buf, "rig_scale", &v)) rig_scale = v;
    if (ini_get(buf, "rig_along", &v)) rig_along = v;
    if (ini_get(buf, "rig_out", &v)) rig_out = v;
    if (ini_get(buf, "arm_left_yaw", &v)) arm_left_yaw = v;
    if (ini_get(buf, "arm_left_pitch", &v)) arm_left_pitch = v;
    if (ini_get(buf, "arm_wrist_back", &v)) arm_wrist_back = v;
    if (ini_get(buf, "arm_pole_x", &v)) arm_pole[0] = v;
    if (ini_get(buf, "arm_pole_y", &v)) arm_pole[1] = v;
    if (ini_get(buf, "arm_pole_z", &v)) arm_pole[2] = v;
    if (ini_get(buf, "hide_body", &v)) { if ((int)v == 3 && hide_body != 3) gun_calib_need = 1; hide_body = (int)v; }
    if (ini_get(buf, "gun_forward", &v)) gun_fwd = v;
    if (ini_get(buf, "gun_pos_calib", &v)) gun_pos_calib = (int)v;
    if (ini_get(buf, "mono_below_draws", &v)) mono_draws = (int)v;
}
static void head_present(void) {
    if (frame % 60 == 20) read_ini();
    if (frame % 30 == 10) { head_test = exists("testpose.on"); vr_flat = exists("flat.on"); swap_eyes = exists("swapeyes.on"); stereo_mode = !exists("afr.on"); fp_mode = exists("fpneck.on") ? 2 : exists("fp.on") ? 1 : 0; }
    if (frame % 30 == 18 && exists("rigdump.now")) { del("rigdump.now"); rig_dump_req = 1; }
    if (frame % 30 == 12 && exists("recenter.now")) { del("recenter.now"); vr_recenter = 1; }
    if (frame % 30 == 14 && exists("probe.now")) { del("probe.now"); probe_req = 1; probe_call = 0; }
    if (frame % 30 == 16 && exists("probe2.now")) { del("probe2.now"); probe_req = 1; probe_call = 1; }
    if (!xin_status && frame > 120) install_xinput_hook();
    vr_frame();
}
