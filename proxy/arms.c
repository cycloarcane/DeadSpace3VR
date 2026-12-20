/* Arms-only body (vr.ini hide_body = 3), DS2PCVR "hand_extent = full arms" style.
 * Isaac stays visible; just before the frame render every bone that isn't part of the shoulder -> elbow -> wrist ->
 * hand chains is collapsed to (almost) zero scale at the nearest shoulder, so body/head triangles become degenerate,
 * and everything is restored right after the render so game logic never sees it.
 * Skeleton skel = entity+0x190; name map *(*(skel+0x70)+0x1C) + (short)skel[0x74]*0x18:
 * +8 count, +0x14 sorted array of 0x14 B {hash, .., +0x10 bone}; bone -> slot byte at *(skel+0xB8)+bone (0xFF none);
 * matrices 64 B at *(skel+0xBC) + slot*0x40, translation row at +0x30. #included by ds3trace.c after stereo.c. */
#include "bonehash.h"

#define ARM_MAX 256
static float arm_save[ARM_MAX][16];
static unsigned char arm_slot_drop[ARM_MAX];
static int arm_applied, arm_dumped;
static DWORD arm_skel_saved;
static float arm_radius = 0.10f, arm_lNm[3][3], arm_lTn[3]; static int arm_lik = -100; static float arm_En[2][3], arm_lw_w[3], arm_le_w[3]; static int arm_lw_frame = -100;
static signed char arm_side[ARM_MAX]; static DWORD arm_side_skel; static int arm_side_n;

typedef struct { DWORD hash; int bone, slot; } ArmBone;

static float *arm_mtx(DWORD skel, int slot) { return (float *)(*(DWORD *)(skel + 0xBC) + slot * 0x40); }

/* bone list: returns count (<= max), 0 if the skeleton isn't readable */
static int arm_bones(DWORD skel, ArmBone *out, int max) {
    if (!readable(skel, 0xC0)) return 0;
    DWORD def = *(DWORD *)(skel + 0x70), slots = *(DWORD *)(skel + 0xB8), mats = *(DWORD *)(skel + 0xBC);
    if (!def || !slots || !mats || !readable(def + 0x1C, 4)) return 0;
    DWORD t = *(DWORD *)(def + 0x1C);
    if (!t) return 0;
    t += (short)*(unsigned short *)(skel + 0x74) * 0x18;
    if (!readable(t, 0x18)) return 0;
    int n = *(int *)(t + 8); DWORD arr = *(DWORD *)(t + 0x14);
    if (n <= 0 || n > 1024 || !readable(arr, n * 0x14)) return 0;
    int k = 0;
    for (int i = 0; i < n && k < max; i++) {
        DWORD e = arr + i * 0x14;
        int bone = *(int *)(e + 0x10);
        if (bone < 0 || bone > 1024 || !readable(slots + bone, 1)) continue;
        int slot = *(unsigned char *)(slots + bone);
        if (slot == 0xff || slot >= ARM_MAX || !readable(mats + slot * 0x40, 0x40)) continue;
        out[k].hash = *(DWORD *)e; out[k].bone = bone; out[k].slot = slot; k++;
    }
    return k;
}

static int arm_find(ArmBone *b, int n, DWORD h) { for (int i = 0; i < n; i++) if (b[i].hash == h) return i; return -1; }
static void orth_rows(const float *m, float R[3][3]);
/* a bone (m_pelvis, m_neck2) in world space (bone matrices are model space; world = m * Rp + Tp). Called from the camera update, before
 * the render, so the bones are the game's own (arms.c only collapses them during the render). */
static int fp_bone_world(DWORD pl, DWORD hash, float *out) {
    static ArmBone b[ARM_MAX];
    if (!pl || !readable(pl + 0xD0, 0x40) || !readable(pl + 0x190, 4)) return 0;
    DWORD skel = *(DWORD *)(pl + 0x190);
    if (!skel || !readable(skel + 0xBC, 4) || !readable(skel + 0xB8, 4)) return 0;
    int n = arm_bones(skel, b, ARM_MAX), i = arm_find(b, n, hash);
    if (i < 0) return 0;
    float *m = arm_mtx(skel, b[i].slot) + 12, *T = (float *)(pl + 0x100), R[3][3];
    if (!readable((DWORD)m, 12)) return 0;
    orth_rows((float *)(pl + 0xD0), R);
    for (int j = 0; j < 3; j++) out[j] = T[j] + m[0] * R[0][j] + m[1] * R[1][j] + m[2] * R[2][j];
    return 1;
}
static int arm_in(const DWORD *l, int n, DWORD h) { for (int i = 0; i < n; i++) if (l[i] == h) return 1; return 0; }
static float arm_seg_d2(const float *p, const float *a, const float *b) {
    float ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, ap[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
    float L = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2], t = L > 1e-8f ? (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / L : 0;
    if (t < 0) t = 0; if (t > 1) t = 1;
    float d[3] = { ap[0] - ab[0] * t, ap[1] - ab[1] * t, ap[2] - ab[2] * t };
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
}

static void arm_dump(DWORD skel, ArmBone *b, int n, const unsigned char *keep) {
    HANDLE f = create("trace\\bones.txt"); if (f == (HANDLE)-1) return;
    char line[200]; DWORD w;
    int l = wsprintfA(line, "skel %08x bones %d\r\n", skel, n); WriteFile(f, line, l, &w, 0);
    for (int i = 0; i < n; i++) {
        float *m = arm_mtx(skel, b[i].slot);
        const char *nm = "";
        for (int j = 0; j < (int)(sizeof arm_names_h / 4); j++) if (arm_names_h[j] == b[i].hash) nm = arm_names[j];
        l = wsprintfA(line, "%3d hash %08x bone %3d slot %3d keep %d pos %6d %6d %6d (mm) x %5d %5d %5d %s\r\n", i, b[i].hash, b[i].bone,
                      b[i].slot, keep[i], (int)(m[12] * 1000), (int)(m[13] * 1000), (int)(m[14] * 1000),
                      (int)(m[0] * 1000), (int)(m[1] * 1000), (int)(m[2] * 1000), nm);
        WriteFile(f, line, l, &w, 0);
    }
    CloseHandle(f);
}


/* ---------- arm IK (vr.ini arm_ik = 1) ----------
 * Row-vector convention like the engine: point' = point * R + T, matrix rows = axes. Model space = the skeleton's
 * (bone matrices), world = model * player rows (+0xD0/E0/F0, pos +0x100).
 * Wrist targets: right = the free gun (hand_aim 3) with the wrist-vs-gun grip captured at calibration;
 * left = the left controller with the wrist-vs-controller rotation captured at calibration (recenter while holding
 * the controllers like the gun), positioned arm_wrist_back behind the controller.
 * Shoulder fixed; elbow from 2-bone IK with the bend towards a pole (down/out/back); fingers + weapon bones rigid with
 * the wrist; forearm stretched if the target is out of reach. */
static float gunM_last[16]; static int gunM_frame = -100;
static float armK[2][3][3], armO[3], armKL[3][3], armOL[3]; static int armL_have;        /* wrist rotation vs (left controller | gun), right wrist offset in gun frame */

static void m3mul(const float A[3][3], const float B[3][3], float C[3][3]) {
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) C[i][j] = A[i][0] * B[0][j] + A[i][1] * B[1][j] + A[i][2] * B[2][j];
}
static void m3T(const float A[3][3], float T[3][3]) { for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) T[i][j] = A[j][i]; }
static void v3mul(const float v[3], const float R[3][3], float o[3]) { for (int j = 0; j < 3; j++) o[j] = v[0] * R[0][j] + v[1] * R[1][j] + v[2] * R[2][j]; }
static float v3dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float v3norm(float *a) { float l = sqrtf_(v3dot(a, a)); if (l > 1e-8f) { a[0] /= l; a[1] /= l; a[2] /= l; } return l; }
/* Gram-Schmidt on the 3 rows of a (possibly scaled / mirrored) 4x4 -> orthonormal, handedness kept */
static void orth_rows(const float *m, float R[3][3]) {
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) R[i][j] = m[4 * i + j];
    v3norm(R[0]);
    float d = v3dot(R[1], R[0]); for (int j = 0; j < 3; j++) R[1][j] -= d * R[0][j];
    v3norm(R[1]);
    float d0 = v3dot(R[2], R[0]), d1 = v3dot(R[2], R[1]); for (int j = 0; j < 3; j++) R[2][j] -= d0 * R[0][j] + d1 * R[1][j];
    v3norm(R[2]);
}
/* row-convention rotation taking direction a onto direction b */
static void rot_between(const float *a0, const float *b0, float R[3][3]) {
    float a[3] = { a0[0], a0[1], a0[2] }, b[3] = { b0[0], b0[1], b0[2] };
    v3norm(a); v3norm(b);
    float k[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
    float sn = v3norm(k), c = v3dot(a, b);
    if (sn < 1e-6f) { for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) R[i][j] = i == j; return; }
    float K[3][3] = { { 0, -k[2], k[1] }, { k[2], 0, -k[0] }, { -k[1], k[0], 0 } };
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
        float col = (i == j) * c + sn * K[i][j] + (1 - c) * k[i] * k[j];    /* column-convention Rodrigues */
        R[j][i] = col;                                                      /* transpose -> row convention */
    }
}
/* world <-> model (player matrix) */
static int arm_player_frame(float Rp[3][3], float Tp[3]) {
    if (!local_player || !readable(local_player + 0xD0, 0x40)) return 0;
    orth_rows((float *)(local_player + 0xD0), Rp);
    for (int j = 0; j < 3; j++) Tp[j] = *(float *)(local_player + 0x100 + 4 * j);
    return 1;
}
static void w2m_pos(const float *p, const float Rp[3][3], const float *Tp, float *o) {
    float d[3] = { p[0] - Tp[0], p[1] - Tp[1], p[2] - Tp[2] };
    for (int i = 0; i < 3; i++) o[i] = v3dot(d, Rp[i]);                     /* d * Rp^T */
}
static void w2m_rot(const float W[3][3], const float Rp[3][3], float o[3][3]) { float T[3][3]; m3T(Rp, T); m3mul(W, T, o); }
/* controller pose in game world (rows: N[1] up, N[2] forward), like hand_world */
static void ctl_world(TrackedDevicePose_t *pose, float N[3][3], float P[3]) {
    Pose h; vr_to_game(pose->mDeviceToAbsoluteTracking.m, &h);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { N[i][j] = 0; for (int k = 0; k < 3; k++) N[i][j] += h.r[i][k] * base_world[4 * k + j]; }
    for (int j = 0; j < 3; j++) { P[j] = base_world[12 + j]; for (int k = 0; k < 3; k++) P[j] += h.t[k] * base_world[4 * k + j]; }
}
static float *arm_named(DWORD skel, DWORD h) {
    static ArmBone b[ARM_MAX]; int n = arm_bones(skel, b, ARM_MAX), i = arm_find(b, n, h);
    return i < 0 ? 0 : arm_mtx(skel, b[i].slot);
}
/* called from free_gun at calibration time with the gun's animated world matrix (bones still animated) */
static void arms_calibrate(const float *Ganim) {
    float Rp[3][3], Tp[3];
    if (!arm_player_frame(Rp, Tp) || !readable(local_player + 0x190, 4)) return;
    DWORD skel = *(DWORD *)(local_player + 0x190);
    float *rw = arm_named(skel, arm_keep_h[5]), *lw = arm_named(skel, arm_keep_h[4]);
    if (!rw || !lw) return;
    /* right: wrist relative to the gun, in model space */
    float Gw[3][3], Gm[3][3], Gp[3], GmT[3][3], Wr[3][3];
    orth_rows(Ganim, Gw); w2m_rot(Gw, Rp, Gm); w2m_pos(Ganim + 12, Rp, Tp, Gp);
    orth_rows(rw, Wr); m3T(Gm, GmT);
    m3mul(Wr, GmT, armK[1]);
    float d[3] = { rw[12] - Gp[0], rw[13] - Gp[1], rw[14] - Gp[2] }; v3mul(d, GmT, armO);
    /* left wrist relative to the gun too (the animation holds the gun two-handed while aiming) */
    { float Wl2[3][3]; orth_rows(lw, Wl2); m3mul(Wl2, GmT, armKL);
      float dl[3] = { lw[12] - Gp[0], lw[13] - Gp[1], lw[14] - Gp[2] }; v3mul(dl, GmT, armOL); armL_have = 1; }
    /* left: wrist rotation relative to the left controller */
    if (left_valid) {
        float N[3][3], P[3], Nm[3][3], NmT[3][3], Wl[3][3];
        ctl_world(&left_pose, N, P); w2m_rot(N, Rp, Nm); m3T(Nm, NmT);
        orth_rows(lw, Wl); m3mul(Wl, NmT, armK[0]);
    } else {
        /* no left controller: mirror the right grip */
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) armK[0][i][j] = armK[1][i][j] * ((i == 0) != (j == 0) ? -1 : 1);
    }
    arm_calibrated = 1;
}

/* Left hand placed like a real left hand on a Touch controller, from the skeleton's own geometry (no calibration):
 * fingers along the controller's pointing ray (aim_pitch tilt, as for the gun), thumb on top. Finger chains = runs of
 * left-side bones with consecutive name hashes (x1, x2, x3); the thumb is the chain base farthest off the finger axis.
 * Nm = controller rows in model space [left, up, forward]. Returns 0 if the hand bones aren't found. */
static int arm_left_hand_frame(DWORD skel, ArmBone *b, int n, int ch[2][3], float W[2][3], const float Nm[3][3], float out[3][3]) {
    float base[8][3]; int nb = 0;
    for (int i = 0; i < n && nb < 8; i++) {
        if (arm_side[i] != 0 || i == ch[0][2]) continue;
        int next = 0, prev = 0;
        for (int j = 0; j < n; j++) if (arm_side[j] == 0) { if (b[j].hash == b[i].hash + 1) next = 1; if (b[j].hash == b[i].hash - 1) prev = 1; }
        if (!next || prev) continue;
        float *p = arm_mtx(skel, b[i].slot) + 12;
        float d2 = (p[0] - W[0][0]) * (p[0] - W[0][0]) + (p[1] - W[0][1]) * (p[1] - W[0][1]) + (p[2] - W[0][2]) * (p[2] - W[0][2]);
        if (d2 > 0.04f) continue;                               /* chain must start within 20 cm of the wrist */
        for (int k = 0; k < 3; k++) base[nb][k] = p[k];
        nb++;
    }
    arm_fingers = nb;
    if (nb < 3) return 0;
    float m[3] = { 0, 0, 0 };
    for (int i = 0; i < nb; i++) for (int k = 0; k < 3; k++) m[k] += base[i][k] / nb;
    float f[3] = { m[0] - W[0][0], m[1] - W[0][1], m[2] - W[0][2] }; v3norm(f);
    int th = 0; float best = -1;
    for (int i = 0; i < nb; i++) {
        float d[3] = { base[i][0] - W[0][0], base[i][1] - W[0][1], base[i][2] - W[0][2] }, a = v3dot(d, f);
        float q[3] = { d[0] - a * f[0], d[1] - a * f[1], d[2] - a * f[2] }, l = v3dot(q, q);
        if (l > best) { best = l; th = i; }
    }
    /* recompute the finger axis without the thumb */
    float m2[3] = { 0, 0, 0 }; int c2 = 0;
    for (int i = 0; i < nb; i++) if (i != th) { for (int k = 0; k < 3; k++) m2[k] += base[i][k]; c2++; }
    for (int k = 0; k < 3; k++) f[k] = m2[k] / c2 - W[0][k];
    v3norm(f);
    float t[3] = { base[th][0] - W[0][0], base[th][1] - W[0][1], base[th][2] - W[0][2] }, a = v3dot(t, f);
    for (int k = 0; k < 3; k++) t[k] -= a * f[k];
    if (v3norm(t) < 1e-4f) return 0;
    /* both directions in the wrist's local frame */
    float Wo[3][3]; orth_rows(arm_mtx(skel, b[ch[0][2]].slot), Wo);
    float L[3][3];
    for (int r = 0; r < 3; r++) { L[0][r] = v3dot(f, Wo[r]); L[1][r] = v3dot(t, Wo[r]); }
    L[2][0] = L[0][1] * L[1][2] - L[0][2] * L[1][1]; L[2][1] = L[0][2] * L[1][0] - L[0][0] * L[1][2]; L[2][2] = L[0][0] * L[1][1] - L[0][1] * L[1][0];
    float det = Wo[0][0] * (Wo[1][1] * Wo[2][2] - Wo[1][2] * Wo[2][1]) - Wo[0][1] * (Wo[1][0] * Wo[2][2] - Wo[1][2] * Wo[2][0]) + Wo[0][2] * (Wo[1][0] * Wo[2][1] - Wo[1][1] * Wo[2][0]);
    /* target: fingers = controller ray, thumb = controller up (made perpendicular) */
    float ca = fcos_(aim_pitch), sa = fsin_(aim_pitch), T[3][3];
    for (int k = 0; k < 3; k++) T[0][k] = ca * Nm[2][k] + sa * Nm[1][k];
    v3norm(T[0]);
    float u = v3dot(Nm[1], T[0]); for (int k = 0; k < 3; k++) T[1][k] = Nm[1][k] - u * T[0][k];
    v3norm(T[1]);
    float sg = det < 0 ? -1.0f : 1.0f;
    T[2][0] = sg * (T[0][1] * T[1][2] - T[0][2] * T[1][1]); T[2][1] = sg * (T[0][2] * T[1][0] - T[0][0] * T[1][2]); T[2][2] = sg * (T[0][0] * T[1][1] - T[0][1] * T[1][0]);
    /* out = L^T * T : local vectors f,t,n map onto T rows */
    float LT[3][3]; m3T(L, LT); m3mul(LT, T, out);
    return 1;
}

/* moves the kept arm bones; called with all slots saved */
static void arms_ik(DWORD skel, ArmBone *b, int n, const unsigned char *keep, int ch[2][3], float S[2][3], float E[2][3], float W[2][3], float H[2][3]) {
    float Rp[3][3], Tp[3];
    arm_ik_why = 0;
    if (!arm_calibrated && !arm_left_abs) { arm_ik_why = 1; return; }
    if (!arm_player_frame(Rp, Tp)) { arm_ik_why = 2; return; }
    /* wrist targets (model space): rotation Wn[s], position Tn[s] */
    float Wn[2][3][3], Tn[2][3]; int have[2] = { 0, 0 };
    if (left_valid) {
        float N[3][3], P[3], Nm[3][3];
        ctl_world(&left_pose, N, P);
        for (int j = 0; j < 3; j++) P[j] -= arm_wrist_back * N[2][j];
        P[1] += arm_hand_up;
        /* roll the left hand about the controller's forward axis (arm_left_roll degrees, + = clockwise seen from behind) */
        /* then yaw about its up axis and pitch about its right axis (arm_left_yaw / arm_left_pitch degrees) */
        float Nr[3][3];
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) Nr[i][j] = N[i][j];
        { float c = fcos_(arm_left_roll * 0.0174533f), sn = fsin_(arm_left_roll * 0.0174533f);
          for (int j = 0; j < 3; j++) { float x = Nr[0][j], y = Nr[1][j]; Nr[0][j] = c * x - sn * y; Nr[1][j] = sn * x + c * y; } }
        { float c = fcos_(arm_left_yaw * 0.0174533f), sn = fsin_(arm_left_yaw * 0.0174533f);
          for (int j = 0; j < 3; j++) { float x = Nr[0][j], z = Nr[2][j]; Nr[0][j] = c * x + sn * z; Nr[2][j] = -sn * x + c * z; } }
        { float c = fcos_(arm_left_pitch * 0.0174533f), sn = fsin_(arm_left_pitch * 0.0174533f);
          for (int j = 0; j < 3; j++) { float y = Nr[1][j], z = Nr[2][j]; Nr[1][j] = c * y + sn * z; Nr[2][j] = -sn * y + c * z; } }
        w2m_rot(Nr, Rp, Nm);
        if (!arm_left_abs || !arm_left_hand_frame(skel, b, n, ch, W, Nm, Wn[0])) m3mul(armK[0], Nm, Wn[0]);
        w2m_pos(P, Rp, Tp, Tn[0]); have[0] = 1;
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) arm_lNm[i][j] = Nm[i][j];
    }
    if (arm_calibrated && hand_aim >= 3 && frame - gunM_frame <= 2) {
        float Gw[3][3], Gm[3][3], Gp[3], o[3];
        orth_rows(gunM_last, Gw); w2m_rot(Gw, Rp, Gm); w2m_pos(gunM_last + 12, Rp, Tp, Gp);
        m3mul(armK[1], Gm, Wn[1]); v3mul(armO, Gm, o);
        for (int j = 0; j < 3; j++) Tn[1][j] = Gp[j] + o[j];
        have[1] = 1;
    }
    /* two-handed grip (original DS3): with arm_left_gun 2 always, with 1 only while the weapon is raised; the left hand holds the gun where the animation had it */
    if (arm_left_gun && armL_have && have[1] && !left_ability && (arm_left_gun >= 2 || aim_held_frames > 0)) {   /* 2 = always (original DS3), 1 = only while aiming; stasis / kinesis free the left hand */
        float Gw[3][3], Gm[3][3], Gp[3], o[3];
        orth_rows(gunM_last, Gw); w2m_rot(Gw, Rp, Gm); w2m_pos(gunM_last + 12, Rp, Tp, Gp);
        m3mul(armKL, Gm, Wn[0]); v3mul(armOL, Gm, o);
        for (int j = 0; j < 3; j++) Tn[0][j] = Gp[j] + o[j];
        have[0] = 1; arm_left_on_gun++;
    }
    if (!have[0] && !have[1]) { arm_ik_why = 3; return; }
    /* per side: group of every kept bone (0 upper arm, 1 forearm, 2 hand) */
    static signed char side[ARM_MAX], grp[ARM_MAX];
    for (int i = 0; i < n; i++) {
        side[i] = -1; if (keep[i] != 1) continue;
        float *p = arm_mtx(skel, b[i].slot) + 12, best = 1e9f; int bs = 0, bg = 0;
        for (int s2 = 0; s2 < 2; s2++) {
            if (arm_side[i] >= 0 && arm_side[i] != s2) continue;
            float d0 = arm_seg_d2(p, S[s2], E[s2]), d1 = arm_seg_d2(p, E[s2], W[s2]), d2 = arm_seg_d2(p, W[s2], H[s2]);
            if (d0 < best) { best = d0; bs = s2; bg = 0; }
            if (d1 < best) { best = d1; bs = s2; bg = 1; }
            if (d2 < best) { best = d2; bs = s2; bg = 2; }
        }
        for (int s2 = 0; s2 < 2; s2++) for (int k = 0; k < 3; k++) if (i == ch[s2][k]) { bs = s2; bg = k; }
        if (b[i].hash == arm_keep_h[6]) { bs = 0; bg = 2; }      /* l_weapon */
        if (b[i].hash == arm_keep_h[7]) { bs = 1; bg = 2; }      /* r_weapon */
        side[i] = (signed char)bs; grp[i] = (signed char)bg;
    }
    for (int s2 = 0; s2 < 2; s2++) {
        if (!have[s2]) continue;
        float sg = s2 == 0 ? 1.0f : -1.0f;      /* left bones are on +x in model space */
        float ua[3] = { E[s2][0] - S[s2][0], E[s2][1] - S[s2][1], E[s2][2] - S[s2][2] }, fa[3] = { W[s2][0] - E[s2][0], W[s2][1] - E[s2][1], W[s2][2] - E[s2][2] };
        float a = sqrtf_(v3dot(ua, ua)), bl = sqrtf_(v3dot(fa, fa));
        float u[3] = { Tn[s2][0] - S[s2][0], Tn[s2][1] - S[s2][1], Tn[s2][2] - S[s2][2] };
        float d = v3norm(u), dmax = a + bl - 1e-3f, dmin = (a > bl ? a - bl : bl - a) + 1e-3f, dc = d < dmin ? dmin : d > dmax ? dmax : d;
        float x = (a * a - bl * bl + dc * dc) / (2 * dc), h2 = a * a - x * x, h = h2 > 0 ? sqrtf_(h2) : 0;
        float pole[3] = { arm_pole[0] * sg, arm_pole[1], arm_pole[2] }, pd = v3dot(pole, u);
        for (int j = 0; j < 3; j++) pole[j] -= pd * u[j];
        if (v3norm(pole) < 1e-4f) { pole[0] = 0; pole[1] = -1; pole[2] = 0; }
        float En[3]; for (int j = 0; j < 3; j++) En[j] = S[s2][j] + u[j] * x + pole[j] * h;
        if (s2 == 0) {   /* left wrist + elbow in world space for the wrist HUD */
            for (int j = 0; j < 3; j++) { arm_lw_w[j] = Tp[j]; arm_le_w[j] = Tp[j]; for (int k = 0; k < 3; k++) { arm_lw_w[j] += Tn[0][k] * Rp[k][j]; arm_le_w[j] += En[k] * Rp[k][j]; } }
            arm_lw_frame = frame;
        }
        for (int j = 0; j < 3; j++) arm_En[s2][j] = En[j];
        if (s2 == 0) { for (int j = 0; j < 3; j++) arm_lTn[j] = Tn[0][j]; arm_lik = frame; }
        float ub[3] = { En[0] - S[s2][0], En[1] - S[s2][1], En[2] - S[s2][2] }, R1[3][3], R2[3][3], R12[3][3], f1[3], f2[3];
        rot_between(ua, ub, R1);
        v3mul(fa, R1, f1);
        for (int j = 0; j < 3; j++) f2[j] = Tn[s2][j] - En[j];
        float fl = sqrtf_(v3dot(f2, f2)), stretch = bl > 1e-4f && fl > bl ? fl / bl : 1;
        rot_between(f1, f2, R2); m3mul(R1, R2, R12);
        float fdir[3] = { f2[0], f2[1], f2[2] }; v3norm(fdir);
        float Wo[3][3], WoT[3][3], D[3][3];
        orth_rows(arm_mtx(skel, b[ch[s2][2]].slot), Wo); m3T(Wo, WoT); m3mul(WoT, Wn[s2], D);   /* hand delta */
        for (int i = 0; i < n; i++) {
            if (side[i] != s2) continue;
            float *m = arm_mtx(skel, b[i].slot), r[3][3], o[3][3], p[3], q[3];
            for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) r[k][j] = m[4 * k + j];
            if (grp[i] == 0) {
                m3mul(r, R1, o);
                for (int j = 0; j < 3; j++) p[j] = m[12 + j] - S[s2][j];
                v3mul(p, R1, q); for (int j = 0; j < 3; j++) q[j] += S[s2][j];
            } else if (grp[i] == 1) {
                m3mul(r, R12, o);
                for (int j = 0; j < 3; j++) p[j] = m[12 + j] - E[s2][j];
                v3mul(p, R12, q);
                float al = v3dot(q, fdir) * (stretch - 1);
                for (int j = 0; j < 3; j++) q[j] += En[j] + fdir[j] * al;
            } else {
                m3mul(r, D, o);
                for (int j = 0; j < 3; j++) p[j] = m[12 + j] - W[s2][j];
                v3mul(p, D, q); for (int j = 0; j < 3; j++) q[j] += Tn[s2][j];
            }
            for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) m[4 * k + j] = o[k][j];
            m[12] = q[0]; m[13] = q[1]; m[14] = q[2];
        }
    }
    arm_ik_frames++;
}

/* side of each bone from its name hash: l_X / r_X (and Deform_l_X / Deform_r_X) differ by ('r'-'l') * 0x1003F^k.
 * 0 left, 1 right, -1 no pair (centre bones). Cached per skeleton. */
static void arm_sides(DWORD skel, ArmBone *b, int n) {
    if (skel == arm_side_skel && n == arm_side_n) return;
    DWORD pw[32]; pw[0] = 6; for (int k = 1; k < 32; k++) pw[k] = pw[k - 1] * 0x1003F;
    for (int i = 0; i < n; i++) arm_side[i] = -1;
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) if (i != j)
        for (int k = 0; k < 32; k++) if (b[i].hash + pw[k] == b[j].hash) { arm_side[i] = 0; arm_side[j] = 1; break; }
    arm_side_skel = skel; arm_side_n = n;
}

/* called by render_hook before the render pass(es) */
/* RIG on the wrist: the exoskeleton spine bones m_exeoSpine01..06 (spine meter; health meter VFX on 06) are moved,
 * scaled by rig_scale, from the back onto the top of the left forearm. Called during the game update (RIG HUD
 * update, look update) so the meter's effects/light are positioned from the moved bones, and again at render.
 * The animated layout is recaptured whenever the bones are not where we last put them (animation rewrote them). */
static DWORD rig_skel; static int rig_sl[6], rig_have, rig_frame = -100;
static float rig_orig_m[6][16], rig_last[3];
static void rig_place(DWORD skel) {
    if (!rig_wrist || !skel || skel != rig_skel || frame - arm_lik > 3) return;
    float *m1 = arm_mtx(skel, rig_sl[0]);
    float dx = m1[12] - rig_last[0], dy = m1[13] - rig_last[1], dz = m1[14] - rig_last[2];
    if (!rig_have || dx * dx + dy * dy + dz * dz > 1e-6f) {
        for (int k = 0; k < 6; k++) { float *m = arm_mtx(skel, rig_sl[k]); for (int j = 0; j < 16; j++) rig_orig_m[k][j] = m[j]; }
        rig_have = 1;
    }
    float *s1 = rig_orig_m[0] + 12, *s6 = rig_orig_m[5] + 12, Fa[3][3], Fb[3][3];
    for (int j = 0; j < 3; j++) Fa[0][j] = s6[j] - s1[j];
    if (v3norm(Fa[0]) < 1e-4f) return;
    float zb[3] = { 0, 0, -1 }, d = v3dot(zb, Fa[0]);
    for (int j = 0; j < 3; j++) Fa[1][j] = zb[j] - d * Fa[0][j];
    v3norm(Fa[1]);
    Fa[2][0] = Fa[0][1] * Fa[1][2] - Fa[0][2] * Fa[1][1]; Fa[2][1] = Fa[0][2] * Fa[1][0] - Fa[0][0] * Fa[1][2]; Fa[2][2] = Fa[0][0] * Fa[1][1] - Fa[0][1] * Fa[1][0];
    for (int j = 0; j < 3; j++) Fb[0][j] = arm_En[0][j] - arm_lTn[j];
    float fl = v3norm(Fb[0]);
    if (fl < 1e-4f) return;
    float ob[3] = { arm_lNm[0][0], arm_lNm[0][1], arm_lNm[0][2] }; d = v3dot(ob, Fb[0]);
    for (int j = 0; j < 3; j++) Fb[1][j] = ob[j] - d * Fb[0][j];
    v3norm(Fb[1]);
    Fb[2][0] = Fb[0][1] * Fb[1][2] - Fb[0][2] * Fb[1][1]; Fb[2][1] = Fb[0][2] * Fb[1][0] - Fb[0][0] * Fb[1][2]; Fb[2][2] = Fb[0][0] * Fb[1][1] - Fb[0][1] * Fb[1][0];
    float FaT[3][3], M[3][3]; m3T(Fa, FaT); m3mul(FaT, Fb, M);
    float O2[3];
    for (int j = 0; j < 3; j++) O2[j] = arm_lTn[j] + Fb[0][j] * fl * rig_along + Fb[1][j] * rig_out;
    for (int k = 0; k < 6; k++) {
        float *m = arm_mtx(skel, rig_sl[k]), *o = rig_orig_m[k], r[3][3], q[3][3], pp[3], pq[3];
        for (int a = 0; a < 3; a++) for (int c = 0; c < 3; c++) r[a][c] = o[4 * a + c] * rig_scale;
        m3mul(r, M, q);
        for (int j = 0; j < 3; j++) pp[j] = o[12 + j] - s1[j];
        v3mul(pp, M, pq);
        for (int a = 0; a < 3; a++) for (int c = 0; c < 3; c++) m[4 * a + c] = q[a][c];
        for (int j = 0; j < 3; j++) m[12 + j] = O2[j] + pq[j] * rig_scale;
    }
    for (int j = 0; j < 3; j++) rig_last[j] = m1[12 + j];
    rig_moved++;
}

static void arms_apply(void) {
    arm_applied = 0;
    hpscan_tick(); hpscan2_tick();
    if (hide_body != 3 || !fp_mode || !local_player || frame - eye_frame > 3 || vr_flat || UI_CAM) { arm_status = 0; arm_why0 = (hide_body != 3) | !fp_mode << 1 | !local_player << 2 | (frame - eye_frame > 3) << 3 | (vr_flat != 0) << 4; return; }
    arm_why0 = 0;
    if (!readable(local_player + 0x190, 4)) { arm_status = -1; return; }
    DWORD skel = *(DWORD *)(local_player + 0x190);
    static ArmBone b[ARM_MAX]; static unsigned char keep[ARM_MAX];
    int n = arm_bones(skel, b, ARM_MAX);
    if (!n) { arm_status = -2; return; }
    int ls = arm_find(b, n, arm_keep_h[0]), rs = arm_find(b, n, arm_keep_h[1]), le = arm_find(b, n, arm_keep_h[2]),
        re = arm_find(b, n, arm_keep_h[3]), lw = arm_find(b, n, arm_keep_h[4]), rw = arm_find(b, n, arm_keep_h[5]);
    if (ls < 0 || rs < 0 || le < 0 || re < 0 || lw < 0 || rw < 0) { arm_status = -3; if (!arm_dumped) { arm_dumped = 1; for (int z = 0; z < ARM_MAX; z++) keep[z] = 0; arm_dump(skel, b, n, keep); } return; }
    float S[2][3], E[2][3], W[2][3], H[2][3];
    int ch[2][3] = { { ls, le, lw }, { rs, re, rw } };
    for (int s = 0; s < 2; s++) {
        float *a = arm_mtx(skel, b[ch[s][0]].slot) + 12, *e = arm_mtx(skel, b[ch[s][1]].slot) + 12, *w = arm_mtx(skel, b[ch[s][2]].slot) + 12;
        for (int i = 0; i < 3; i++) { S[s][i] = a[i]; E[s][i] = e[i]; W[s][i] = w[i]; }
        float d[3] = { W[s][0] - E[s][0], W[s][1] - E[s][1], W[s][2] - E[s][2] }, L = sqrtf_(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int i = 0; i < 3; i++) H[s][i] = W[s][i] + (L > 1e-4f ? d[i] / L * 0.22f : 0);   /* hand / fingers */
    }
    float r2 = arm_radius * arm_radius;
    arm_sides(skel, b, n);
    arm_kept = arm_dropped = 0;
    /* the head / helmet must never ride along with the hands: unsided bones near the neck are always dropped, even
     * when a forearm passes close to them (arms up while floating, cutscenes) */
    float *neck = 0; { int q = arm_find(b, n, 0x26abea81); if (q >= 0) neck = arm_mtx(skel, b[q].slot) + 12; }   /* m_neck2 */
    for (int i = 0; i < n; i++) {
        float *p = arm_mtx(skel, b[i].slot) + 12;
        int k;
        if (arm_in(arm_keep_h, 8, b[i].hash)) k = 1;
        else if (arm_in(arm_drop_h, sizeof arm_drop_h / 4, b[i].hash)) k = 0;
        else if (arm_side[i] >= 0) {
            /* l_/r_ bone: kept only near its own arm (arm_extent 1: forearm + hand, 2: also the upper arm from 25%) */
            int s2 = arm_side[i];
            float a[3] = { S[s2][0] + (E[s2][0] - S[s2][0]) * 0.25f, S[s2][1] + (E[s2][1] - S[s2][1]) * 0.25f, S[s2][2] + (E[s2][2] - S[s2][2]) * 0.25f };
            k = (arm_extent >= 2 && arm_seg_d2(p, a, E[s2]) < r2) || arm_seg_d2(p, E[s2], W[s2]) < r2 || arm_seg_d2(p, W[s2], H[s2]) < r2;
            /* forearms: nothing closer to the upper arm than to the forearm */
            if (k && arm_extent < 2 && arm_seg_d2(p, S[s2], E[s2]) < arm_seg_d2(p, E[s2], W[s2]) && arm_seg_d2(p, W[s2], H[s2]) > r2) k = 0;
        } else {
            k = 0;
            float dn[3] = { 0, 0, 0 }; if (neck) for (int j = 0; j < 3; j++) dn[j] = p[j] - neck[j];
            int near_head = neck && dn[0] * dn[0] + dn[1] * dn[1] + dn[2] * dn[2] < 0.30f * 0.30f;
            for (int s2 = 0; s2 < 2 && !k && !near_head; s2++) {
                float a[3] = { S[s2][0] + (E[s2][0] - S[s2][0]) * 0.25f, S[s2][1] + (E[s2][1] - S[s2][1]) * 0.25f, S[s2][2] + (E[s2][2] - S[s2][2]) * 0.25f };
                if ((arm_extent >= 2 && arm_seg_d2(p, a, E[s2]) < 0.0036f) || arm_seg_d2(p, E[s2], W[s2]) < 0.0036f) k = 1;
            }
        }
        if (arm_extent < 2 && (i == ls || i == rs)) k = 0;            /* forearms: shoulders go too */
        keep[i] = (unsigned char)k;
        if (k) arm_kept++; else arm_dropped++;
    }
    if (!arm_dumped || exists("bones.now")) { arm_dumped = 1; arm_dump(skel, b, n, keep); }
    /* save every slot (restored after the render) */
    for (int z = 0; z < ARM_MAX; z++) arm_slot_drop[z] = 0;
    for (int i = 0; i < n; i++) {
        int sl = b[i].slot; if (arm_slot_drop[sl]) continue;
        float *m = arm_mtx(skel, sl);
        for (int j = 0; j < 16; j++) arm_save[sl][j] = m[j];
        arm_slot_drop[sl] = 1;
    }
    for (int s2 = 0; s2 < 2; s2++) for (int j = 0; j < 3; j++) arm_En[s2][j] = E[s2][j];
    /* arms follow the controllers */
    if (arm_ik && frame - cinema_frame > 2) arms_ik(skel, b, n, keep, ch, S, E, W, H);   /* cutscenes: the game animates the arms */
    /* RIG on the wrist (DS2PCVR native wrist HUD): the exoskeleton spine bones m_exeoSpine01..06 (spine meter mesh,
       health meter VFX on 06) are moved, shrunk by rig_scale, onto the top of the left forearm instead of collapsed */
    if (rig_wrist || rig_mesh) {
        int ok = 1;
        for (int k = 0; k < 6; k++) { int q = arm_find(b, n, rig_spine_h[k]); if (q < 0) ok = 0; else { rig_sl[k] = b[q].slot; if (rig_wrist) keep[q] = 2; } }
        rig_skel = ok ? skel : 0; rig_frame = frame;
        if (ok && rig_wrist) rig_place(skel);
    }
    /* collapse everything else towards the nearest (fixed) shoulder */
    /* the RIG meter is CPU-skinned to the back bones: leave bones within rig_keep_r of the exoskeleton spine
       (s1..s6) uncollapsed so the meter keeps its shape; its draw is then moved onto the forearm (rig_draw_fix) */
    /* rig_mesh 2: the meter's own bones (rig_keep_bones) are moved rigidly onto the forearm before the CPU skinning, like
       the arms: v' = (v - A) s R + B in model space. A = their centroid on the back; back frame = model up / model back
       (-z); forearm frame = along the IK forearm, face turned about the forearm toward the head (rig_face 1) or the
       controller's side axis (rig_face 0, the side toward the head); B = rig_along of the way wrist -> elbow, rig_out out. */
    float RX[16]; int rx_ok = 0;
    if (rig_mesh == 2 && rig_keep_n > 0 && frame - arm_lik <= 1) {
        float A[3] = { 0, 0, 0 }; int na = 0;
        for (int i = 0; i < n; i++) for (int k = 0; k < rig_keep_n; k++) if (b[i].hash == rig_keep_h[k]) { for (int j = 0; j < 3; j++) A[j] += arm_save[b[i].slot][12 + j]; na++; }
        float Rp[3][3], Tp[3];
        if (na && arm_player_frame(Rp, Tp)) {
            for (int j = 0; j < 3; j++) A[j] /= na;
            A[0] += rig_dx; A[1] += rig_dy; A[2] += rig_dz;
            float Fa[3][3] = { { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 0 } }, Fb[3][3];
            Fa[2][0] = Fa[0][1] * Fa[1][2] - Fa[0][2] * Fa[1][1]; Fa[2][1] = Fa[0][2] * Fa[1][0] - Fa[0][0] * Fa[1][2]; Fa[2][2] = Fa[0][0] * Fa[1][1] - Fa[0][1] * Fa[1][0];
            for (int j = 0; j < 3; j++) Fb[0][j] = (arm_En[0][j] - arm_lTn[j]) * (rig_flip ? -1.0f : 1.0f);
            float fl = v3norm(Fb[0]);
            float Hw[3], Hm[3], Mid[3];
            for (int j = 0; j < 3; j++) { Hw[j] = base_world[12 + j]; for (int k = 0; k < 3; k++) Hw[j] += head_pose.t[k] * base_world[4 * k + j]; }
            w2m_pos(Hw, Rp, Tp, Hm);
            for (int j = 0; j < 3; j++) Mid[j] = arm_lTn[j] + (arm_En[0][j] - arm_lTn[j]) * rig_along;
            float toH[3] = { Hm[0] - Mid[0], Hm[1] - Mid[1], Hm[2] - Mid[2] }, nv[3];
            if (rig_face) for (int j = 0; j < 3; j++) nv[j] = toH[j];
            else { float sg = v3dot(arm_lNm[0], toH) < 0 ? -1.0f : 1.0f; for (int j = 0; j < 3; j++) nv[j] = arm_lNm[0][j] * sg; }
            float dd = v3dot(nv, Fb[0]);
            for (int j = 0; j < 3; j++) Fb[1][j] = nv[j] - dd * Fb[0][j];
            if (fl > 1e-3f && v3norm(Fb[1]) > 1e-3f) {
                { float c = fcos_(rig_roll * 0.0174533f), sn = fsin_(rig_roll * 0.0174533f), x[3];
                  Fb[2][0] = Fb[0][1] * Fb[1][2] - Fb[0][2] * Fb[1][1]; Fb[2][1] = Fb[0][2] * Fb[1][0] - Fb[0][0] * Fb[1][2]; Fb[2][2] = Fb[0][0] * Fb[1][1] - Fb[0][1] * Fb[1][0];
                  for (int j = 0; j < 3; j++) { x[j] = c * Fb[1][j] + sn * Fb[2][j]; Fb[2][j] = -sn * Fb[1][j] + c * Fb[2][j]; Fb[1][j] = x[j]; } }
                float FaT[3][3], R[3][3]; m3T(Fa, FaT); m3mul(FaT, Fb, R);
                float B[3]; for (int j = 0; j < 3; j++) B[j] = Mid[j] + Fb[1][j] * rig_out;
                for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) RX[4 * i + j] = R[i][j] * rig_scale; RX[4 * i + 3] = 0; }
                for (int j = 0; j < 3; j++) RX[12 + j] = B[j] - rig_scale * (A[0] * R[0][j] + A[1] * R[1][j] + A[2] * R[2][j]);
                RX[15] = 1; rx_ok = 1;
            }
        }
    }
    rig_bone_n = 0;
    float rk1[3], rk6[3]; int rkon = rig_mesh && rig_keep_r > 0 && rig_skel == skel;
    if (rkon) for (int j = 0; j < 3; j++) { rk1[j] = arm_save[rig_sl[0]][12 + j]; rk6[j] = arm_save[rig_sl[5]][12 + j]; }
    rig_kept = 0;
    for (int i = 0; i < n; i++) if (!keep[i]) {
        float *m = arm_mtx(skel, b[i].slot), *p = m + 12;
        if (rig_mesh && rig_keep_n >= 0) {          /* explicit list (vr.ini rig_keep_bones = hex hashes) */
            int hit = 0; for (int k = 0; k < rig_keep_n; k++) if (b[i].hash == rig_keep_h[k]) hit = 1;
            if (hit) {
                rig_kept++;
                if (rx_ok) {   /* M' = M RX (rows: rotation rows then translation) */
                    float o[16]; for (int j = 0; j < 16; j++) o[j] = m[j];
                    for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) m[4 * r + c] = o[4 * r] * RX[c] + o[4 * r + 1] * RX[4 + c] + o[4 * r + 2] * RX[8 + c] + (r == 3 ? RX[12 + c] : 0);
                    rig_bone_n++;
                }
                continue;
            }
        } else if (rkon && arm_seg_d2(p, rk1, rk6) < rig_keep_r * rig_keep_r) {
            /* only along the RIG spine itself, not up into the neck and head */
            float v[3] = { rk6[0] - rk1[0], rk6[1] - rk1[1], rk6[2] - rk1[2] }, w[3] = { p[0] - rk1[0], p[1] - rk1[1], p[2] - rk1[2] };
            float vv = v3dot(v, v), t = vv > 1e-8f ? v3dot(w, v) / vv : 0;
            if (t <= rig_keep_tmax && t >= -0.35f) { rig_kept++; continue; }
        }
        if (m[0] * m[0] + m[1] * m[1] + m[2] * m[2] < 1e-6f) continue;       /* slot already collapsed */
        float dl = (p[0] - S[0][0]) * (p[0] - S[0][0]) + (p[1] - S[0][1]) * (p[1] - S[0][1]) + (p[2] - S[0][2]) * (p[2] - S[0][2]);
        float dr = (p[0] - S[1][0]) * (p[0] - S[1][0]) + (p[1] - S[1][1]) * (p[1] - S[1][1]) + (p[2] - S[1][2]) * (p[2] - S[1][2]);
        const float *T = dl < dr ? S[0] : S[1];
        float Cm[3];
        if (arm_extent < 2) {
            /* forearms: l_/r_ bones into that side's (IK) elbow, the rest into the midpoint, so every collapsed
               triangle lies on a line (zero area) */
            if (arm_side[i] >= 0) T = arm_En[arm_side[i]];
            else { for (int j = 0; j < 3; j++) Cm[j] = (arm_En[0][j] + arm_En[1][j]) * 0.5f; T = Cm; }
        }
        for (int j = 0; j < 12; j++) m[j] *= 1e-4f;
        m[12] = T[0]; m[13] = T[1]; m[14] = T[2];
    }
    arm_skel_saved = skel; arm_applied = 1; arm_status = 1;
}

/* called by render_hook after the render pass(es) */
static void arms_restore(void) {
    if (!arm_applied) return;
    arm_applied = 0;
    if (!readable(arm_skel_saved + 0xBC, 4)) return;
    for (int sl = 0; sl < ARM_MAX; sl++) if (arm_slot_drop[sl]) {
        float *m = arm_mtx(arm_skel_saved, sl);
        for (int j = 0; j < 16; j++) m[j] = arm_save[sl][j];
    }
}
