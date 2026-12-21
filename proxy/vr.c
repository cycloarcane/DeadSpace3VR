/* OpenVR head tracking for the DS3 camera hook. #included by ds3trace.c after headpose.c.
 * Loads openvr_api.dll (32-bit, from the game folder), reads the HMD pose each camera update and turns it into
 * head_pose (relative to a recentred reference: yaw + position at start or on recenter.now).
 * Axis conversion: OpenVR is right-handed (x right, y up, z back), column vectors. The DS3 camera rows are
 * x = left (the projection mirrors X), y = up, z = forward, row vectors. C = diag(-1, 1, -1) maps one to the
 * other (a 180 degree turn about up), so  R_game = (C R C)^T  and  t_game = C t. */
#include "../third_party/openvr/openvr_capi.h"

typedef uint32_t (__cdecl *PFN_VR_InitInternal2)(EVRInitError *, EVRApplicationType, const char *);
typedef intptr_t (__cdecl *PFN_VR_GetGenericInterface)(const char *, EVRInitError *);

static struct VR_IVRSystem_FnTable *vrsys;
static struct VR_IVRCompositor_FnTable *vrcomp;
static TrackedDevicePose_t hmd_pose;        /* latest pose from WaitGetPoses (once per Present) */
static int hmd_frames, wgp_err;
static TrackedDevicePose_t right_pose, left_pose; static int right_valid, left_valid; static TrackedDeviceIndex_t right_idx = 0xffffffff, left_idx = 0xffffffff;
static float aim_pitch = -0.6f;     /* radians added to the controller pitch for the aim ray (vr.ini aim_pitch, degrees) */
static int sub_count, sub_err, stereo_frames, mono_frames, render_status, xin_polls, xin_vr_polls;
static int vr_state;                 /* 0 untried, 1 running, <0 failed (see trace/vr.txt) */
static int vr_recenter = 1;
static float ref_yaw_c, ref_yaw_s, ref_pos[3];
float vr_scale = 1.0f;               /* engine units per metre */
/* stereo: per-eye offset from head (OpenVR head space, metres), symmetric render frustum covering both eyes
 * (vr_fov = horizontal fov in radians, vr_aspect = tan_x / tan_y, as the engine's camera +0x14C / +0x150 expect)
 * and the per-eye texture bounds that crop each eye's asymmetric frustum out of that symmetric image. */
static float eye_off[2][3], vr_fov, vr_aspect, ipd_scale = 1.0f;
static VRTextureBounds_t eye_bounds[2];
static int cur_eye;                  /* eye the camera was set up for this frame (latched in head_post) */
static Pose head_only;               /* HMD pose without eye offset, this frame */

static void vr_log(const char *s) {
    HANDLE keep = out; flush(); out = create("trace\\vr.txt");
    if (out != (HANDLE)-1) { put(s); flush(); CloseHandle(out); }
    out = keep;
}

static char *fmtf(char *o, float f);
static void vr_log2(const char *s);
static float sqrtf_(float x) { float r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }

static void vr_init(void) {
    char p[300], msg[200]; EVRInitError e = 0;
    path(p, "openvr_api.dll");
    HMODULE h = LoadLibraryA(p);
    if (!h) { vr_state = -1; vr_log("no openvr_api.dll next to the game\r\n"); return; }
    PFN_VR_InitInternal2 init = (PFN_VR_InitInternal2)GetProcAddress(h, "VR_InitInternal2");
    PFN_VR_GetGenericInterface get = (PFN_VR_GetGenericInterface)GetProcAddress(h, "VR_GetGenericInterface");
    if (!init || !get) { vr_state = -2; vr_log("openvr_api.dll lacks VR_InitInternal2/VR_GetGenericInterface\r\n"); return; }
    init(&e, EVRApplicationType_VRApplication_Scene, 0);
    if (e) { vr_state = -3; wsprintfA(msg, "VR_InitInternal2 error %d\r\n", e); vr_log(msg); return; }
    char name[64]; const char *v = IVRSystem_Version; const char *pre = "FnTable:"; int k = 0;
    while (*pre) name[k++] = *pre++;
    while (*v) name[k++] = *v++;
    name[k] = 0;
    vrsys = (struct VR_IVRSystem_FnTable *)get(name, &e);
    if (!vrsys || e) { vr_state = -4; wsprintfA(msg, "%s error %d\r\n", name, e); vr_log(msg); return; }
    k = 8; v = IVRCompositor_Version; while (*v) name[k++] = *v++; name[k] = 0;
    vrcomp = (struct VR_IVRCompositor_FnTable *)get(name, &e);
    if (!vrcomp || e) { vr_state = -5; wsprintfA(msg, "%s error %d\r\n", name, e); vr_log(msg); return; }
    uint32_t w = 0, hh = 0; vrsys->GetRecommendedRenderTargetSize(&w, &hh);
    float tl[2], tr[2], tt[2], tb[2], tx = 0, ty = 0;
    for (int e = 0; e < 2; e++) {
        vrsys->GetProjectionRaw(e, &tl[e], &tr[e], &tt[e], &tb[e]);
        struct HmdMatrix34_t m = vrsys->GetEyeToHeadTransform(e);
        eye_off[e][0] = m.m[0][3]; eye_off[e][1] = m.m[1][3]; eye_off[e][2] = m.m[2][3];
        float v[4] = { tl[e], tr[e], tt[e], tb[e] };
        for (int k = 0; k < 4; k++) { float a = v[k] < 0 ? -v[k] : v[k]; if (k < 2) { if (a > tx) tx = a; } else if (a > ty) ty = a; }
    }
    for (int e = 0; e < 2; e++) {
        eye_bounds[e].uMin = (tl[e] / tx + 1) * 0.5f; eye_bounds[e].uMax = (tr[e] / tx + 1) * 0.5f;
        eye_bounds[e].vMin = (tt[e] / ty + 1) * 0.5f; eye_bounds[e].vMax = (tb[e] / ty + 1) * 0.5f;
    }
    vr_aspect = tx / ty;
    { float a = tx, r; __asm__("fld1\n\tfpatan" : "=t"(r) : "0"(a) : "st(1)"); vr_fov = 2 * r; }   /* 2*atan(tx) */
    {
        char b[400], *o = b;
        o += wsprintfA(o, "tangents L/R/T/B: ");
        for (int e = 0; e < 2; e++) { o = fmtf(o, tl[e]); o = fmtf(o, tr[e]); o = fmtf(o, tt[e]); o = fmtf(o, tb[e]); o += wsprintfA(o, "| "); }
        o += wsprintfA(o, "\r\nfov "); o = fmtf(o, vr_fov); o += wsprintfA(o, "aspect "); o = fmtf(o, vr_aspect);
        o += wsprintfA(o, "eye x "); o = fmtf(o, eye_off[0][0]); o = fmtf(o, eye_off[1][0]);
        o += wsprintfA(o, "\r\n"); vr_log2(b);
    }
    wsprintfA(msg, "VR running, %s, recommended eye %ux%u\r\n", name, w, hh); vr_log(msg);
    vr_state = 1;
}

/* fills head_pose from the HMD; returns 0 when no valid pose */
/* OpenVR pose (3x4, column vectors) -> pose in game camera axes relative to the recentred reference */
static void vr_to_game(float (*m)[4], Pose *outp) {
    float c = ref_yaw_c, s = ref_yaw_s;      /* reference forward = (s, 0, c) */
    /* yaw rotation Q taking the reference forward (s,0,c) onto VR forward (0,0,-1) */
    float Q[3][3] = { { -c, 0, s }, { 0, 1, 0 }, { -s, 0, -c } };
    float R[3][3], t[3], d[3] = { m[0][3] - ref_pos[0], m[1][3] - (play_mode == 1 && stand_eye > 0.5f ? stand_eye : ref_pos[1]), m[2][3] - ref_pos[2] };   /* standing: height from the floor against your saved standing eye height */
    for (int i = 0; i < 3; i++) {
        t[i] = 0; for (int k = 0; k < 3; k++) t[i] += Q[i][k] * d[k];
        for (int j = 0; j < 3; j++) { R[i][j] = 0; for (int k = 0; k < 3; k++) R[i][j] += Q[i][k] * m[k][j]; }
    }
    /* to game camera axes: R_g = (C R C)^T, t_g = C t, C = diag(-1,1,-1) */
    static const float C[3] = { -1, 1, -1 };
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) outp->r[j][i] = C[i] * R[i][j] * C[j];
        outp->t[i] = C[i] * t[i] * vr_scale;
    }
}

static int vr_update_pose(void) {
    if (vr_state == 0 || (vr_state < 0 && frame % 600 == 300)) vr_init();   /* retry every ~10 s until a runtime is up */
    if (vr_state != 1) return 0;
    TrackedDevicePose_t pose[1]; pose[0] = hmd_pose;
    if (!pose[0].bPoseIsValid) return 0;
    float (*m)[4] = pose[0].mDeviceToAbsoluteTracking.m;    /* rows of a column-vector 3x4 */
    if (vr_recenter) {
        /* yaw of the headset's forward (-z column) on the floor plane */
        float fx = -m[0][2], fz = -m[2][2], l = sqrtf_(fx * fx + fz * fz);
        if (l > 1e-4f) { ref_yaw_s = fx / l; ref_yaw_c = fz / l; vr_recenter = 0; gun_calib_need = 1; }
        ref_pos[0] = m[0][3]; ref_pos[1] = m[1][3]; ref_pos[2] = m[2][3];
        if (vr_recenter) return 0;
    }
    vr_to_game(m, &head_pose);
    /* seats (skiff): limit how far the head can move from the seat, so leaning can't look past the skiff's backdrop */
    if (seat_lean > 0 && frame - seat_on <= 2)
        for (int i = 0; i < 3; i++) { if (head_pose.t[i] > seat_lean) head_pose.t[i] = seat_lean; else if (head_pose.t[i] < -seat_lean) head_pose.t[i] = -seat_lean; }
    head_only = head_pose;
    return 1;
}

static char *fmtf(char *o, float f) {   /* tiny float printer: sign, int, 3 decimals */
    if (f < 0) { *o++ = '-'; f = -f; }
    int i = (int)f, d = (int)((f - i) * 1000);
    o += wsprintfA(o, "%d.%03d ", i, d); return o;
}

/* once per Present: pump events and run the compositor frame loop so the runtime keeps poses fresh */
static void vr_frame(void) {
    if (vr_state == 0 || (vr_state < 0 && frame % 600 == 300)) vr_init();   /* start VR from Present, not from gameplay */
    if (vr_state != 1) {   /* no headset (2D testing): still log the state checks every ~2 s */
        if (frame % 120 == 0) {
            char b[512];
            wsprintfA(b, "frame %d vr_state %d menu_age %d look_calls %d wpn_calls %d xin_polls %d pad btn %04x L %d,%d LT %d RT %d player %08x\r\n", frame, vr_state, frame - menu_last, look_calls, wpn_calls, xin_polls, xin_btn_seen, xin_lx, xin_ly, xin_lt, xin_rt, get_player_c()); xin_btn_seen = 0;
            {   /* gravity check: player up row (+0xE0) and the game camera's up / forward rows */
                char *o = b; while (*o) o++; o -= 2;
                DWORD pl = get_player_c(); float *cw = (float *)MAIN_CAM + 16;
                o += wsprintfA(o, " pup");
                if (pl && readable(pl + 0xD0, 0x40)) for (int i = 0; i < 3; i++) o += wsprintfA(o, " %d", (int)(((float *)(pl + 0xE0))[i] * 1000)); else o += wsprintfA(o, " -");
                o += wsprintfA(o, " cup %d %d %d cfwd %d %d %d\r\n", (int)(cw[4] * 1000), (int)(cw[5] * 1000), (int)(cw[6] * 1000), (int)(cw[8] * 1000), (int)(cw[9] * 1000), (int)(cw[10] * 1000));
            }
            HANDLE keep = out; flush(); out = create("trace\\flat.txt");
            if (out != (HANDLE)-1) { put(b); flush(); CloseHandle(out); }
            out = keep;
        }
        return;
    }
    struct VREvent_t ev; int nev = 0;
    while (nev++ < 32 && vrsys->PollNextEvent(&ev, sizeof ev)) { vr_ev_last = ev.eventType; vr_ev_n++; }
    static TrackedDevicePose_t p[16];
    /* frame timing: whole frame (WaitGetPoses to WaitGetPoses) and the part spent waiting in it (= headroom) */
    long long q0, q1; static long long qf, qlast;
    if (!qf) QueryPerformanceFrequency(&qf);
    QueryPerformanceCounter(&q0);
    int e = vrcomp->WaitGetPoses(p, 16, 0, 0);
    QueryPerformanceCounter(&q1);
    if (qf) {
        double k = 100000.0 / (double)qf;
        int ft = qlast ? (int)((double)(q1 - qlast) * k) : 0;   /* 0.01 ms */
        int wt = (int)((double)(q1 - q0) * k);
        qlast = q1;
        static int n, sft, swt, mft, slow;
        if (ft > 0 && ft < 100000) { n++; sft += ft; swt += wt; if (ft > mft) mft = ft; }
        if (n >= 120) {
            int avg = sft / n; slow = 0;
            ft_avg = avg; ft_max = mft; ft_wait = swt / n; n = sft = swt = mft = 0;
        }
        if (ft_avg && ft > ft_avg * 3 / 2) ft_slow++;
    }
    if (e) wgp_err = e; else { hmd_pose = p[0]; hmd_frames++; }
    /* the headset's own recentre (Meta button hold, WiVRn) makes the tracked pose jump in one frame: recentre the game
     * too, so one recentre is enough. Normal head motion never moves 20 cm or turns 25 deg between two frames. */
    if (!e && hmd_pose.bPoseIsValid && auto_recenter) {
        static float pp[3], pf[2]; static int have; static DWORD pt; DWORD nt = GetTickCount();
        if (nt - pt > 40) have = 0;     /* only compare two quick consecutive frames (loading stalls look like jumps) */
        pt = nt;
        float (*m)[4] = hmd_pose.mDeviceToAbsoluteTracking.m, f[2] = { -m[0][2], -m[2][2] }, l = sqrtf_(f[0] * f[0] + f[1] * f[1]);
        if (l > 0.3f) { f[0] /= l; f[1] /= l;
            float dx = m[0][3] - pp[0], dy = m[1][3] - pp[1], dz2 = m[2][3] - pp[2];
            if (have && (dx * dx + dy * dy + dz2 * dz2 > 0.04f || f[0] * pf[0] + f[1] * pf[1] < 0.906f)) { vr_recenter = 1; auto_recenters++; }
            pp[0] = m[0][3]; pp[1] = m[1][3]; pp[2] = m[2][3]; pf[0] = f[0]; pf[1] = f[1]; have = 1; }
    }
    if (frame % 120 == 1) right_idx = vrsys->GetTrackedDeviceIndexForControllerRole(ETrackedControllerRole_TrackedControllerRole_RightHand);
    if (!e && right_idx < 16 && p[right_idx].bPoseIsValid) { right_pose = p[right_idx]; right_valid = 1; } else right_valid = 0;
    if (frame % 120 == 2) left_idx = vrsys->GetTrackedDeviceIndexForControllerRole(ETrackedControllerRole_TrackedControllerRole_LeftHand);
    if (!e && left_idx < 16 && p[left_idx].bPoseIsValid) { left_pose = p[left_idx]; left_valid = 1; } else left_valid = 0;
    if (frame % 120 == 0) {
        char b[2400], *o = b; float (*m)[4] = hmd_pose.mDeviceToAbsoluteTracking.m;
        o += wsprintfA(o, "frame %d hmd_frames %d wgp_err %d valid %d submits %d sub_err %d stereo %d mono %d render_hook %d xinput %d polls %d vr_polls %d mono_why %x look %d/%d/%d skip %d wpn %d/%d/%d why %d free %d skipown %d xz %d %d votes %d b0 %d tgt %d yawt %d (mdeg) near %d/%d (mm) body %d/%x gunshow %d arms %d/%d/%d ik %d/%d/%d fingers %d draws %d min %d max %d pairbad %d ui %d hud %d/%d/%d at %d,%d hp %08x rig %d/%d moved %d upd %d mesh %d kept %d rel %d err %d/%d vals %d/%d %d/%d camview %08x idx %u inst %08x player %08x\r\nraw: ", frame, hmd_frames, wgp_err, hmd_pose.bPoseIsValid, sub_count, sub_err, stereo_frames, mono_frames, render_status, xin_status, xin_polls, xin_vr_polls, mono_why, look_status, look_calls, look_driven, look_skip, wpn_status, wpn_calls, wpn_swapped, wpn_why, gun_free_frames, gun_skip_owner, (int)(wpn_xz[0] * 1000), (int)(wpn_xz[1] * 1000), pitch_votes, (int)(look_last_b0 * 57296), (int)(look_last_target * 57296), (int)(look_last_yaw_t * 57296), (int)(near_game * 1000), (int)(near_set * 1000), body_hidden_mode, local_player && readable(local_player + 0x16c, 4) ? *(DWORD *)(local_player + 0x168) : 0, gun_shows, arm_status, arm_kept, arm_dropped, arm_calibrated, arm_ik_why, arm_ik_frames, arm_fingers, last_draws, draws_min, draws_max, pair_bad, ui_scaled, hud_status, hud_drawn, hp_found, hud_px, hud_py, hp_obj, rig_status, rig_calls, rig_moved, rig_placed_n, rig_mesh_n, rig_kept, rig_rel, rig_err0, rig_err1, hp_obj && readable(hp_obj + 0xF0, 0x18) ? (int)(*(float *)(hp_obj + 0xF8) * 100) : -1, hp_obj && readable(hp_obj + 0xF0, 0x18) ? (int)(*(float *)(hp_obj + 0xF4) * 100) : -1, hp_obj && readable(hp_obj + 0xF0, 0x18) ? (int)(*(float *)(hp_obj + 0x100) * 100) : -1, hp_obj && readable(hp_obj + 0xF0, 0x18) ? (int)(*(float *)(hp_obj + 0x104) * 100) : -1, camview_self, camview_idx, camview_self ? *(DWORD *)(camview_self + 0x1c) + camview_idx * 0x350 : 0, get_player_c());
        o += wsprintfA(o, " rigdbg o %d,%d,%d A %d,%d,%d B %d,%d,%d cam %d,%d,%d Tp %d,%d,%d new %d,%d,%d oview %d,%d,%d", rig_dbg[0][0], rig_dbg[0][1], rig_dbg[0][2], rig_dbg[1][0], rig_dbg[1][1], rig_dbg[1][2], rig_dbg[2][0], rig_dbg[2][1], rig_dbg[2][2], rig_dbg[3][0], rig_dbg[3][1], rig_dbg[3][2], rig_dbg[4][0], rig_dbg[4][1], rig_dbg[4][2], rig_dbg[5][0], rig_dbg[5][1], rig_dbg[5][2], rig_dbg[6][0], rig_dbg[6][1], rig_dbg[6][2]);
        o += wsprintfA(o, " menu %d/%d fix %d P %d/%d mods %d hv %d/%d follow %d g %d kv %d sv %d pend %d inj %d (mdeg) live %d fp pelvis %d neck %d armwhy %x recentre %d ev %d/%d stasis %d/%d att %d cinema %d raw %d sfire %d/%d/%d air %d/%d tk %d/%d ctx %d kin %d rigb %d/%d rig3 %d/%d/%d/%d view %d,%d,%d dmid %d,%d,%d A %d,%d,%d ftime %d max %d wait %d slow %d (x0.01ms) tkhold %d/%d min %d pulled %d scr %d %x %x %x %x vrm %d/%d/%d seat %d nkh %d mode %d kyaw %d/%d btn %x %x menubtn %d scrq %d tkmv %d tkrel %d lstall %d corpse %d/%d set %d held %d pad %04x ", menu_open, frame - menu_last, menu_fix, frame - menu_Pok[0], frame - menu_Pok[1], menu_mods, (int)(menu_hv[0] * 1000), (int)(menu_hv[1] * 1000), body_follow, (int)(bf_g * 57296), bf_kvotes, bf_svotes, (int)(bf_pending * 57296), (int)(bf_inj * 57296), frame - bf_frame <= 2, fp_dbg_pelvis, fp_dbg_neck, arm_why0, auto_recenters, vr_ev_n, vr_ev_last, left_ability, gun_left_frames, att_hid, frame - cinema_frame <= 2, fp_dbg_raw, stasis_status, stasis_calls, stasis_redirected, air_dbg, air_dbg_max, tk_status, tk_redirected, ui_ctx, left_kin, rig_bone_n, rig_kept, rig3_dbg[0], rig3_dbg[1], rig3_dbg[2], rig3_dbg[3], rig3_v[0], rig3_v[1], rig3_v[2], rig3_mid[0], rig3_mid[1], rig3_mid[2], rig3_a[0], rig3_a[1], rig3_a[2], ft_avg, ft_max, ft_wait, ft_slow, tk_len, frame - tk_len_frame, (int)(tk_len_min * 1000), tk_pulled, scr_dbg[0], scr_dbg[1], scr_dbg[2], scr_dbg[3], scr_dbg[4], vrm_open, vrm_sel, vrm_drawn, frame - seat_on <= 2, fp_dbg_nkh, play_mode, kin_yaw_now, kin_yaw_frames, btn_seen[0], btn_seen[1], menu_btn_seen, screen_hits, tk_moved, tk_releases, look_stalls, corpse_dbg[0], corpse_dbg[1], corpse_dbg[2] < 0 ? -1 : corpse_raised_g, stale_held, pad_seen); pad_seen = 0; btn_seen[0] = btn_seen[1] = 0;
        draws_min = 1 << 30; draws_max = 0;
        for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) o = fmtf(o, m[i][j]);
        o += wsprintfA(o, "\r\nhead t: "); for (int i = 0; i < 3; i++) o = fmtf(o, head_pose.t[i]);
        o += wsprintfA(o, "\r\nhead r: "); for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) o = fmtf(o, head_pose.r[i][j]);
        o += wsprintfA(o, "\r\n");
        HANDLE keep = out; flush(); out = create("trace\\pose.txt");
        if (out != (HANDLE)-1) { put(b); flush(); CloseHandle(out); }
        out = keep;
    }
}

static void vr_log2(const char *s) {   /* second line file for eye setup */
    HANDLE keep = out; flush(); out = create("trace\\vr_eyes.txt");
    if (out != (HANDLE)-1) { put(s); flush(); CloseHandle(out); }
    out = keep;
}

/* head_pose = head_only + eye offset (OpenVR head space -> game head axes via C, rotated into camera space by the head rows) */
static void pose_for_eye(int e) {
    head_pose = head_only;
    float eo[3] = { -eye_off[e][0] * ipd_scale, eye_off[e][1] * ipd_scale, -eye_off[e][2] * ipd_scale };
    for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) head_pose.t[j] += eo[k] * head_only.r[k][j] * vr_scale;
}

/* right controller as a pose in game camera axes (same reference as the head), with the aim pitch offset */
static int vr_hand_pose(Pose *outp) {
    if (!right_valid) return 0;
    Pose h; vr_to_game(right_pose.mDeviceToAbsoluteTracking.m, &h);
    Pose tilt; pose_from_ypr(&tilt, 0, aim_pitch, 0);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { outp->r[i][j] = 0; for (int k = 0; k < 3; k++) outp->r[i][j] += tilt.r[i][k] * h.r[k][j]; }
    for (int i = 0; i < 3; i++) outp->t[i] = h.t[i];
    return 1;
}
