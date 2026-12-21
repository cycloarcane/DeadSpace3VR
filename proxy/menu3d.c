/* ---- RIG inventory / codex hologram turned to the front ----
 * The menu is one block of draws: panels vs237/ps991 (c4 = W*V*P), icons vs128 (c8 = X*V*P), text vs89 (c0 = X*V*P).
 * The game anchors it low and to the side (where the RIG projects from), framed for its over-the-shoulder camera.
 * P is recovered from a panel matrix itself: W has uniform scale, so M = X*P with X affine and orthogonal-scaled pins
 * down a, b, c, d (x/y scale and skew) and e, f (depth). Each matrix in the block then becomes M * P^-1 * R * P, where R
 * turns about the eye: menu_yaw around world up (from this eye's view matrix) and menu_pitch around the view's right
 * axis. A turn about a vertical axis through the eye commutes with head yaw, so the menu stays put in the world.
 * menu_fix 2 = test: zero the matrices (the menu should vanish in both eyes). */
static int m4inv(const float *m, float *o) {
    float a[16], inv[16]; for (int i = 0; i < 16; i++) { a[i] = m[i]; inv[i] = (i % 5 == 0); }
    for (int c = 0; c < 4; c++) {
        int p = c; for (int r = c + 1; r < 4; r++) if ((a[4*r+c] < 0 ? -a[4*r+c] : a[4*r+c]) > (a[4*p+c] < 0 ? -a[4*p+c] : a[4*p+c])) p = r;
        if (a[4*p+c] > -1e-20f && a[4*p+c] < 1e-20f) return 0;
        if (p != c) for (int j = 0; j < 4; j++) { float t = a[4*c+j]; a[4*c+j] = a[4*p+j]; a[4*p+j] = t; t = inv[4*c+j]; inv[4*c+j] = inv[4*p+j]; inv[4*p+j] = t; }
        float d = 1 / a[4*c+c];
        for (int j = 0; j < 4; j++) { a[4*c+j] *= d; inv[4*c+j] *= d; }
        for (int r = 0; r < 4; r++) if (r != c) { float f = a[4*r+c]; for (int j = 0; j < 4; j++) { a[4*r+j] -= f * a[4*c+j]; inv[4*r+j] -= f * inv[4*c+j]; } }
    }
    for (int i = 0; i < 16; i++) o[i] = inv[i];
    return 1;
}

static float menu_piv[2][3]; static int menu_piv_f[2] = { -100, -100 };
static int menu_projfrom(const float *M, float *P) {
    const float w0 = M[3], w1 = M[7], w2 = M[11];
    float n2 = w0 * w0 + w1 * w1 + w2 * w2; if (n2 < 1e-12f) return 0;
    float c = (M[0] * w0 + M[4] * w1 + M[8] * w2) / n2, d = (M[1] * w0 + M[5] * w1 + M[9] * w2) / n2;
    float x0 = M[0] - c * w0, x1 = M[4] - c * w1, x2 = M[8] - c * w2;
    float y0 = M[1] - d * w0, y1 = M[5] - d * w1, y2 = M[9] - d * w2;
    float a = sqrtf_((x0 * x0 + x1 * x1 + x2 * x2) / n2), b = sqrtf_((y0 * y0 + y1 * y1 + y2 * y2) / n2);
    if (a < 0.1f || a > 10 || b < 0.1f || b > 10) return 0;
    /* depth: rows 0..2 of column 2 = e * column 3 */
    float e = (M[2] * w0 + M[6] * w1 + M[10] * w2) / n2;
    float r0 = M[2] - e * w0, r1 = M[6] - e * w1, r2 = M[10] - e * w2;
    if (r0 * r0 + r1 * r1 + r2 * r2 > 1e-4f * n2 || e < 0.5f || e > 1.5f) return 0;
    float f = M[14] - e * M[15];
    for (int i = 0; i < 16; i++) P[i] = 0;
    P[0] = a; P[5] = b; P[8] = c; P[9] = d; P[10] = e; P[11] = 1; P[14] = f;
    return f < 0;
}
/* rotation about unit axis u by angle t, row-vector form (v' = v R) */
static void rot_axis(const float *u, float t, float *R) {
    float c = fcos_(t), s = fsin_(t), k = 1 - c;
    float m[3][3] = { { c + k * u[0] * u[0], k * u[0] * u[1] - s * u[2], k * u[0] * u[2] + s * u[1] },
                      { k * u[1] * u[0] + s * u[2], c + k * u[1] * u[1], k * u[1] * u[2] - s * u[0] },
                      { k * u[2] * u[0] - s * u[1], k * u[2] * u[1] + s * u[0], c + k * u[2] * u[2] } };
    for (int i = 0; i < 16; i++) R[i] = 0;
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) R[4 * i + j] = m[j][i];   /* transpose: column form -> row form */
    R[15] = 1;
}
static int menu_fix_const(UINT start, const float *v, UINT n, float *out) {
    if (!menu_fix || !menu_block || !fp_mode || n > 16 || frame - menu_last > 8) return 0;   /* only while the RIG menu is confirmed open */
    int vs = shader_id(cur_vs);
    int reg = vs == 237 ? 4 : vs == 128 ? 8 : vs == 89 ? 0 : (vs == 236 && menu_frame3d) ? 8 : -1;   /* vs236/ps990: the hologram's frame mesh, WVP in c8 */
    if (reg < 0 || start > (UINT)reg || start + n < (UINT)reg + 4) return 0;
    int eye = stereo_pass_now(); if (eye < 0) eye = 0;
    const float *M = v + 4 * (reg - start);
    if (vs == 237) {
        float P[16], Pi[16];
        if (menu_projfrom(M, P) && m4inv(P, Pi)) { for (int i = 0; i < 16; i++) { menu_P[eye][i] = P[i]; menu_Pi[eye][i] = Pi[i]; } menu_Pok[eye] = frame; }
    }
    if (menu_Pok[eye] < frame - 1) return 0;
    float Mk[16];
    if (menu_fix == 2) { for (int i = 0; i < 16; i++) Mk[i] = 0; }
    else {
        /* world up in this eye's view space: the world axis that is most vertical on screen */
        const float *V = eye_view_g[eye]; int k = 0;
        for (int i = 1; i < 3; i++) if ((V[4 * i + 1] < 0 ? -V[4 * i + 1] : V[4 * i + 1]) > (V[4 * k + 1] < 0 ? -V[4 * k + 1] : V[4 * k + 1])) k = i;
        float u[3] = { V[4 * k], V[4 * k + 1], V[4 * k + 2] }, l = sqrtf_(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        if (l < 1e-6f) return 0;
        float sg = u[1] < 0 ? -1.0f / l : 1.0f / l; u[0] *= sg; u[1] *= sg; u[2] *= sg;
        /* right axis: view x made perpendicular to up */
        float r[3] = { 1 - u[0] * u[0], -u[0] * u[1], -u[0] * u[2] }, lr = sqrtf_(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        if (lr < 1e-6f) return 0;
        r[0] /= lr; r[1] /= lr; r[2] /= lr;
        /* head centre (between the eyes) in this eye's view space: turns and the push-back happen about it, so both
           eyes' images move consistently (about each eye alone, a push-back would not change that eye's image at all) */
        float Hv[3] = { 0, 0, 0 };
        {
            float I0[16], I1[16];
            if (m4inv_affine(eye_view_g[0], I0) && m4inv_affine(eye_view_g[1], I1)) {
                float Hw[3]; for (int j = 0; j < 3; j++) Hw[j] = 0.5f * (I0[12 + j] + I1[12 + j]);
                for (int j = 0; j < 3; j++) Hv[j] = Hw[0] * V[j] + Hw[1] * V[4 + j] + Hw[2] * V[8 + j] + V[12 + j];
                if (Hv[0] * Hv[0] + Hv[1] * Hv[1] + Hv[2] * Hv[2] > 0.04f) Hv[0] = Hv[1] = Hv[2] = 0;   /* implausible: use the eye */
                for (int j = 0; j < 3; j++) Hv[j] *= menu_hsign;   /* -1: eye_view_g's eye order is the opposite of the pass order */
            }
            menu_hv[eye] = Hv[0];
        }
        float Ry[16], Rp[16], R[16], t[16], K[16], X[16];
        rot_axis(u, menu_yaw * 0.0174533f, Ry); rot_axis(r, menu_pitch * 0.0174533f, Rp);
        m4mul(Rp, Ry, R);
        for (int j = 0; j < 3; j++) R[12 + j] = Hv[j] - (Hv[0] * R[j] + Hv[1] * R[4 + j] + Hv[2] * R[8 + j]);   /* about the head centre */
        /* the main panel (first scaled vs237 matrix of this eye pass) gives the pivot for turning the menu to face you */
        m4mul(M, menu_Pi[eye], X);
        if (vs == 237 && menu_piv_f[eye] != frame) {
            float sc = X[0] * X[0] + X[1] * X[1] + X[2] * X[2];
            if (sc < 0.8f) { float Xr[16]; m4mul(X, R, Xr); for (int j = 0; j < 3; j++) menu_piv[eye][j] = Xr[12 + j]; menu_piv_f[eye] = frame; }
        }
        if (menu_face != 0 && menu_piv_f[eye] == frame) {
            float F[16], *c = menu_piv[eye], R2[16];
            rot_axis(u, menu_face * 0.0174533f, F);
            for (int j = 0; j < 3; j++) F[12 + j] = c[j] - (c[0] * F[j] + c[1] * F[4 + j] + c[2] * F[8 + j]);
            m4mul(R, F, R2); for (int i = 0; i < 16; i++) R[i] = R2[i];
        }
        if (menu_dist > 0.2f && (menu_dist < 0.99f || menu_dist > 1.01f)) {
            /* push it away from the eye: scaling about the eye keeps its apparent size */
            for (int i = 0; i < 12; i++) if ((i & 3) != 3) R[i] *= menu_dist;
            for (int j = 0; j < 3; j++) R[12 + j] = (R[12 + j] - Hv[j]) * menu_dist + Hv[j];
        }
        m4mul(menu_Pi[eye], R, t); m4mul(t, menu_P[eye], K);
        m4mul(M, K, Mk);
    }
    for (UINT i = 0; i < n * 4; i++) out[i] = v[i];
    for (int i = 0; i < 16; i++) out[4 * (reg - start) + i] = Mk[i];
    menu_mods++;
    return 1;
}
static void menu_on_ps(int ps) { if (ps == menu_ps) menu_block = 1; }
static void menu_on_vs(int vs) { if (vs != 237 && vs != 128 && vs != 89 && !(vs == 236 && menu_frame3d)) menu_block = 0; }
