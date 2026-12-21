/* VR settings panel, shown on the pause screen (SP Pause). Tap the left stick click while paused to open / close it.
 * Pause detection: the front-end screen stack (manager *0x11D19D4, ids at +0x524, count +0x52C, searched by
 * FUN_00505830; ids from FUN_00529120: 0x1A "SP Pause", 0x1B-0x21 SP Options / PC settings screens).
 * While paused the frame goes to the flat virtual screen, so the panel is drawn straight into the backbuffer as
 * pre-transformed quads (5x7 pixel font) with the wrist meter's state-block path. Changes are written to vr.ini,
 * so they stick and the once-a-second reload sees the same values. #included by ds3trace.c after menu3d.c. */

static int game_paused(void) {
    scr_dbg[0] = -1;
    if (!readable(0x011D19D4, 4)) return 0;
    DWORD m = *(DWORD *)0x011D19D4;
    if (!m || !readable(m + 0x524, 0xC)) return 0;
    DWORD arr = *(DWORD *)(m + 0x524); int n = *(int *)(m + 0x52C);
    scr_dbg[0] = n;
    if (n <= 0 || n > 64 || !arr || !readable(arr, n * 4)) return 0;
    int *a = (int *)arr, pause = 0, sub = 0;
    for (int i = 0; i < 4; i++) scr_dbg[1 + i] = i < n ? a[n - 1 - i] : -1;
    for (int i = 0; i < n; i++) { if (a[i] == 0x1a) pause = 1; if (a[i] >= 0x1b && a[i] <= 0x21) sub = 1; }
    return pause && !sub;          /* hidden while the game's own options screens are open */
}
/* any pause / options screen up (B must stay "back" there) */
static int game_menu_screen(void) {
    if (!readable(0x011D19D4, 4)) return 0;
    DWORD m = *(DWORD *)0x011D19D4;
    if (!m || !readable(m + 0x524, 0xC)) return 0;
    DWORD arr = *(DWORD *)(m + 0x524); int n = *(int *)(m + 0x52C);
    if (n <= 0 || n > 64 || !arr || !readable(arr, n * 4)) return 0;
    for (int i = 0; i < n; i++) { int id = ((int *)arr)[i]; if (id >= 0x1a && id <= 0x21) return 1; }
    return 0;
}

/* ---- vr.ini writer: replace the first "key = ..." line, else append ---- */
static void ini_set(const char *key, const char *val) {
    char p[300]; static char buf[16384], nb[16800]; DWORD got = 0, w;
    path(p, "vr.ini");
    HANDLE f = CreateFileA(p, 0x80000000, 1, 0, 3, 0x80, 0);
    if (f != (HANDLE)-1) { ReadFile(f, buf, sizeof buf - 1, &got, 0); CloseHandle(f); }
    buf[got] = 0;
    int kl = 0; while (key[kl]) kl++;
    int vl = 0; while (val[vl]) vl++;
    int at = -1;
    for (int i = 0; i < (int)got; i++)
        if ((i == 0 || buf[i - 1] == '\n') && !mcmp(buf + i, key, kl) && (buf[i + kl] == ' ' || buf[i + kl] == '=')) { at = i; break; }
    int o = 0;
    if (at >= 0) {
        int e = at; while (e < (int)got && buf[e] != '\r' && buf[e] != '\n') e++;
        for (int i = 0; i < at; i++) nb[o++] = buf[i];
        for (int i = 0; i < kl; i++) nb[o++] = key[i];
        nb[o++] = ' '; nb[o++] = '='; nb[o++] = ' ';
        for (int i = 0; i < vl; i++) nb[o++] = val[i];
        for (int i = e; i < (int)got; i++) nb[o++] = buf[i];
    } else {
        for (int i = 0; i < (int)got; i++) nb[o++] = buf[i];
        if (o && nb[o - 1] != '\n') nb[o++] = '\n';
        for (int i = 0; i < kl; i++) nb[o++] = key[i];
        nb[o++] = ' '; nb[o++] = '='; nb[o++] = ' ';
        for (int i = 0; i < vl; i++) nb[o++] = val[i];
        nb[o++] = '\n';
    }
    f = CreateFileA(p, 0x40000000, 1, 0, 2, 0x80, 0);
    if (f == (HANDLE)-1) return;
    WriteFile(f, nb, o, &w, 0); CloseHandle(f);
}
static void fmt2(char *o, float v) { int c = (int)(v * 100 + (v < 0 ? -0.5f : 0.5f)); if (c < 0) { *o++ = '-'; c = -c; } wsprintfA(o, "%d.%02d", c / 100, c % 100); }
static void ini_set_i(const char *key, int v) { char s[16]; wsprintfA(s, "%d", v); ini_set(key, s); }
static void ini_set_f(const char *key, float v) { char s[16]; fmt2(s, v); ini_set(key, s); }

/* ---- items ---- */
enum { VI_MODE, VI_SETH, VI_EYE, VI_WALK, VI_ABIL, VI_WRIST, VI_SEAT, VI_RECENTER, VI_CLOSE, VI_N };
static int vrm_dir, vrm_a, vrm_b; static DWORD vrm_rep; static int vrm_msg_frame = -1000; static const char *vrm_msg;
static void vrm_capture_height(void) {
    if (!hmd_pose.bPoseIsValid) return;
    stand_eye = hmd_pose.mDeviceToAbsoluteTracking.m[1][3];
    ini_set_f("stand_eye", stand_eye);
    vrm_msg = "HEIGHT SAVED"; vrm_msg_frame = frame;
}
static void vrm_change(int it, int d) {   /* d = -1 / +1 (stick), 0 = A */
    switch (it) {
    case VI_MODE:
        play_mode = !play_mode; ini_set_i("play_mode", play_mode);
        if (play_mode == 1 && stand_eye < 0.5f) vrm_capture_height();
        break;
    case VI_SETH: if (d == 0) vrm_capture_height(); break;
    case VI_EYE:
        fp_height += (d < 0 ? -0.02f : 0.02f) * (d == 0 ? 0 : 1);
        if (fp_height < 1.20f) fp_height = 1.20f; if (fp_height > 2.00f) fp_height = 2.00f;
        ini_set_f("fp_height", fp_height); break;
    case VI_WALK: head_move = !head_move; ini_set_i("head_move", head_move); break;
    case VI_ABIL: stasis_aim = stasis_aim >= 3 ? 0 : 3; ini_set_i("stasis_aim", stasis_aim); break;
    case VI_WRIST: wrist_hud = (wrist_hud + (d < 0 ? 2 : 1)) % 3; ini_set_i("wrist_hud", wrist_hud); break;
    case VI_SEAT: seat_neck = (seat_neck + (d < 0 ? 2 : 1)) % 3; ini_set_i("seat_neck", seat_neck); break;
    case VI_RECENTER: if (d == 0) { vr_recenter = 1; vrm_msg = "VIEW RECENTRED"; vrm_msg_frame = frame; } break;
    case VI_CLOSE: if (d == 0) vrm_open = 0; break;
    }
}
/* called from vr_pad: returns 1 while the panel has the controllers (the game then gets an idle pad) */
static int vrm_input(const int *ok, const VRControllerState_t *s, uint64_t lp, uint64_t rp, DWORD now) {
    int paused = game_paused();
    if (vrm_toggle) { vrm_toggle = 0; if (paused) { vrm_open = !vrm_open; vrm_sel = 0; vrm_a = vrm_b = 1; vrm_dir = -1; } }
    if (!paused) vrm_open = 0;
    if (!vrm_open) return 0;
    int dir = 0;
    for (int h = 0; h < 2 && !dir; h++) {
        if (!ok[h]) continue;
        float x = s[h].rAxis[0].x, y = s[h].rAxis[0].y;
        if (y > 0.6f && y > x && y > -x) dir = 1; else if (y < -0.6f && -y > x && -y > -x) dir = 2;
        else if (x < -0.6f) dir = 3; else if (x > 0.6f) dir = 4;
    }
    int fire = 0;
    if (dir != vrm_dir) { if (vrm_dir != -1) fire = dir; vrm_dir = dir; vrm_rep = now + 450; }
    else if (dir && (int)(now - vrm_rep) >= 0) { vrm_rep = now + 180; fire = dir; }
    if (fire == 1) vrm_sel = (vrm_sel + VI_N - 1) % VI_N;
    if (fire == 2) vrm_sel = (vrm_sel + 1) % VI_N;
    if (fire == 3 || fire == 4) vrm_change(vrm_sel, fire == 3 ? -1 : 1);
    const uint64_t B_A = 1ull << 7, B_MENU = 1ull << 1;
    int a = ((rp | lp) & B_A) != 0, b = (rp & B_MENU) != 0;
    if (a && !vrm_a) vrm_change(vrm_sel, 0);
    if (b && !vrm_b) vrm_open = 0;
    vrm_a = a; vrm_b = b;
    return 1;
}

/* ---- 5x7 font ---- */
static const char vrm_chars[] = " -.:/<>()0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const unsigned char vrm_font[][7] = {
    { 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0x1F, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0x0C, 0x0C }, { 0, 0x0C, 0x0C, 0, 0x0C, 0x0C, 0 },
    { 0, 0x01, 0x02, 0x04, 0x08, 0x10, 0 }, { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 }, { 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 },
    { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 }, { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 },
    { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E }, { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },
    { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E }, { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },
    { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E }, { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },
    { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C },
    { 0x0E, 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11 }, { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E }, { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E },
    { 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C }, { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F }, { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 },
    { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F }, { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E },
    { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C }, { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 }, { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F },
    { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 }, { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 }, { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },
    { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 }, { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D }, { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 },
    { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E }, { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },
    { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 }, { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A }, { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 },
    { 0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04 }, { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F },
};
#define VRM_MAXV 36000
static HudV vrm_v[VRM_MAXV]; static int vrm_nv;
static void vrm_rect(float x0, float y0, float x1, float y1, DWORD c) {
    if (vrm_nv + 6 > VRM_MAXV) return;
    HudV q[4] = { { x0, y0, 0.5f, 1, c }, { x1, y0, 0.5f, 1, c }, { x1, y1, 0.5f, 1, c }, { x0, y1, 0.5f, 1, c } };
    static const int tri[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) vrm_v[vrm_nv++] = q[tri[i]];
}
/* text at (x, y) top-left, pixel size px; returns the x after it */
static float vrm_text(float x, float y, float px, const char *t, DWORD c) {
    for (; *t; t++, x += 6 * px) {
        int g = 0; for (int i = 0; vrm_chars[i]; i++) if (vrm_chars[i] == *t) { g = i; break; }
        for (int r = 0; r < 7; r++) {
            unsigned char bits = vrm_font[g][r];
            for (int col = 0; col < 5;) {
                if (!(bits & (0x10 >> col))) { col++; continue; }
                int e = col; while (e < 5 && (bits & (0x10 >> e))) e++;   /* merge runs */
                vrm_rect(x + col * px, y + r * px, x + e * px, y + (r + 1) * px, c);
                col = e;
            }
        }
    }
    return x;
}
static void vcat(char *d, const char *s) { while (*d) d++; while ((*d++ = *s++)); }
static int vrm_len(const char *t) { int n = 0; while (t[n]) n++; return n; }

static void vrmenu_draw(void *dev) {
    if (!game_paused()) { vrm_open = 0; return; }
    void *bb = 0; DWORD dsc[8] = { 0 };
    if (((HRESULT (WINAPI *)(void *, UINT, UINT, int, void **))VFN(dev, 18))(dev, 0, 0, 0, &bb) < 0 || !bb) return;
    ((HRESULT (WINAPI *)(void *, DWORD *))VFN(bb, 12))(bb, dsc);
    float W = (float)dsc[6], H = (float)dsc[7];
    if (W < 64 || H < 64) { ((Rel_t)VFN(bb, 2))(bb); return; }
    vrm_nv = 0;
    if (!vrm_open) {   /* hint under the pause menu */
        const char *h = "CLICK LEFT STICK: VR SETTINGS"; float px = H / 260;
        float w = vrm_len(h) * 6 * px, x = (W - w) / 2, y = H * 0.90f;
        vrm_rect(x - 2 * px, y - 2 * px, x + w + px, y + 9 * px, 0xff05080a);
        vrm_text(x, y, px, h, 0xff7fd8ff);
    } else {
        char val[VI_N][24]; const char *lab[VI_N] = { "PLAY MODE", "MY STANDING HEIGHT", "ISAAC EYE HEIGHT", "WALK DIRECTION", "KINESIS / STASIS AIM",
                                                      "WRIST METER", "SEATS AND VEHICLES", "RECENTRE VIEW", "CLOSE" };
        wsprintfA(val[VI_MODE], "%s", play_mode ? "STANDING" : "SEATED");
        if (stand_eye > 0.5f) { fmt2(val[VI_SETH], stand_eye); vcat(val[VI_SETH], " M  (A: SET)"); } else wsprintfA(val[VI_SETH], "A: SET NOW");
        fmt2(val[VI_EYE], fp_height); vcat(val[VI_EYE], " M");
        wsprintfA(val[VI_WALK], "%s", head_move ? "WHERE I LOOK" : "GAME CAMERA");
        if (stasis_aim >= 3) wsprintfA(val[VI_ABIL], "LEFT HAND"); else if (stasis_aim == 0) wsprintfA(val[VI_ABIL], "GUN"); else wsprintfA(val[VI_ABIL], "MODE %d", stasis_aim);
        wsprintfA(val[VI_WRIST], "%s", wrist_hud == 2 ? "3D" : wrist_hud == 1 ? "FLAT" : "OFF");
        wsprintfA(val[VI_SEAT], "%s", seat_neck == 2 ? "GAME CAMERA" : seat_neck ? "ISAAC HEAD" : "FIXED HEIGHT");
        val[VI_RECENTER][0] = 0; val[VI_CLOSE][0] = 0;
        float px = H / 200, lh = 12 * px, pw = 52 * 6 * px, x0 = (W - pw) / 2, ph = (VI_N + 5) * lh, y0 = (H - ph) / 2;
        vrm_rect(x0 - 3 * px, y0 - 3 * px, x0 + pw + 3 * px, y0 + ph + 3 * px, 0xff2a6f8f);   /* border */
        vrm_rect(x0, y0, x0 + pw, y0 + ph, 0xff06090c);
        vrm_text(x0 + 3 * px, y0 + 2 * px, px * 1.4f, "VR SETTINGS", 0xff7fd8ff);
        float y = y0 + 2.2f * lh;
        for (int i = 0; i < VI_N; i++, y += lh) {
            int sel = i == vrm_sel;
            if (sel) vrm_rect(x0 + px, y - 2.5f * px, x0 + pw - px, y + 9.5f * px, 0xff163447);
            DWORD c = sel ? 0xffffffff : 0xff9fb4c0;
            vrm_text(x0 + 4 * px, y, px, lab[i], c);
            if (val[i][0]) {
                float vx = x0 + 27 * 6 * px;
                if (sel && i != VI_SETH) vx = vrm_text(vx, y, px, "< ", 0xff7fd8ff);
                vx = vrm_text(vx, y, px, val[i], sel ? 0xff7fd8ff : 0xffd0e0e8);
                if (sel && i != VI_SETH) vrm_text(vx, y, px, " >", 0xff7fd8ff);
            }
        }
        y += 0.6f * lh;
        if (frame - vrm_msg_frame < 120 && vrm_msg) vrm_text(x0 + 4 * px, y, px, vrm_msg, 0xff60ff90);
        else if (vrm_sel == VI_MODE) vrm_text(x0 + 4 * px, y, px * 0.8f, play_mode ? "REAL HEIGHT. SET YOUR HEIGHT STANDING UP STRAIGHT." : "RECENTRE SETS ISAAC EYE HEIGHT AT YOUR HEAD.", 0xff8090a0);
        vrm_text(x0 + 4 * px, y0 + ph - 1.2f * lh, px * 0.8f, "STICK: CHOOSE / CHANGE   A: SELECT   B: CLOSE", 0xff8090a0);
    }
    if (vrm_nv) { hud_submit(dev, bb, vrm_v, vrm_nv); vrm_drawn++; }
    ((Rel_t)VFN(bb, 2))(bb);
}

/* ---- in-game messages / tooltips anchored in the world ----
 * They're drawn flat into each eye (ui_size box), so they'd stay glued to the view. Shift them against head rotation
 * from an anchor direction (yaw in game space, pitch from the headset); the anchor is only dragged along once the head
 * turns more than ui_anchor_yaw / ui_anchor_pitch away, so they stay where they appeared while you look at them. */
static void ui_anchor_shift(float *dx, float *dy) {
    static float ay, ap, sx, sy; static int f = -100, init;
    *dx = *dy = 0;
    if (f == frame) { *dx = sx; *dy = sy; return; }
    f = frame; sx = sy = 0;
    if (!ui_anchor || ui_ctx < 0 || ui_ctx > 1 || frame - hm_frame > 2 || !hmd_pose.bPoseIsValid || vr_fov < 0.1f) { init = 0; return; }   /* gameplay only (menus are their own 3D room) */
    float hy = atan2f_(hm_vf[0], hm_vf[1]);
    float fy = -hmd_pose.mDeviceToAbsoluteTracking.m[1][2]; if (fy > 1) fy = 1; if (fy < -1) fy = -1;
    float hp = atan2f_(fy, sqrtf_(1 - fy * fy));
    if (!init) { ay = hy; ap = hp; init = 1; }
    float d = hy - ay; while (d > 3.14159265f) d -= 6.2831853f; while (d < -3.14159265f) d += 6.2831853f;
    if (d > ui_anchor_yaw) { ay += d - ui_anchor_yaw; d = ui_anchor_yaw; } else if (d < -ui_anchor_yaw) { ay += d + ui_anchor_yaw; d = -ui_anchor_yaw; }
    float e = hp - ap;
    if (e > ui_anchor_pitch) { ap += e - ui_anchor_pitch; e = ui_anchor_pitch; } else if (e < -ui_anchor_pitch) { ap += e + ui_anchor_pitch; e = -ui_anchor_pitch; }
    float tx = fsin_(vr_fov * 0.5f) / fcos_(vr_fov * 0.5f), ty = tx / (vr_aspect > 0.1f ? vr_aspect : 1);
    sx = -ui_anchor * (fsin_(d) / fcos_(d)) / tx;
    sy = -ui_anchor_ysign * (fsin_(e) / fcos_(e)) / ty;
    *dx = sx; *dy = sy;
}

/* ---- corpse limit ----
 * Enemy bodies (category 0 of the lifetime manager *0x11D1984: per category 0x18 bytes, count +0x1C, limit +0x20) are
 * capped at 5 by default (EnemyLifetimeModifier entities set it per area via FUN_007A9960(cat, n); the oldest body is
 * faded out with its loot). Kept raised to corpse_limit through the game's own setter, which resizes the queue. */
static void corpse_tick(void) {
    corpse_lim_g = corpse_limit;
    if (frame % 30 != 17) return;
    if (!readable(0x011D1984, 4)) return;
    DWORD m = *(DWORD *)0x011D1984;
    if (!m || !readable(m + 0x10, 0x18 * 3 + 0x14)) return;
    int lim = *(int *)(m + 0x20), cnt = *(int *)(m + 0x1C);
    corpse_dbg[0] = cnt; corpse_dbg[1] = lim;
    if (lim < 0 || lim > 1000) return;
    corpse_lim_g = corpse_limit;
}

/* Raise the corpse limit on the game's own thread: hook the setter FUN_007A9960(this=mgr, cat, n) and lift n for
 * category 0 (enemy bodies) to corpse_lim_g. (Calling the setter from Present raced the level loader: heap crash.) */
int corpse_lim_g, corpse_raised_g; DWORD corpse_ret_g = 0x007A9965;
__attribute__((naked)) void corpse_hook(void) {
    __asm__("cmpl $0, 4(%esp)\n\t" "jne 1f\n\t"
            "movl _corpse_lim_g, %eax\n\t" "testl %eax, %eax\n\t" "jle 1f\n\t"
            "cmpl %eax, 8(%esp)\n\t" "jge 1f\n\t"
            "movl %eax, 8(%esp)\n\t" "incl _corpse_raised_g\n"
            "1:\n\t" "pushl %ebp\n\t" "movl %esp, %ebp\n\t" "pushl $-1\n\t"
            "jmp *_corpse_ret_g");
}
static void install_corpse_hook(void) {
    unsigned char *t = (unsigned char *)0x007A9960; DWORD old;
    static const unsigned char want[10] = { 0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0x28, 0x1a, 0xce, 0x00 };
    for (int i = 0; i < 10; i++) if (t[i] != want[i]) { corpse_dbg[2] = -1; return; }
    VirtualProtect(t, 5, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)corpse_hook - (DWORD)(t + 5);
    VirtualProtect(t, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 5);
}
