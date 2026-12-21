/* Quest Touch controllers -> virtual XInput pad 0. Patches the exe's IAT slots for XInputGetState/GetCapabilities
 * (xinput1_3, IAT 0xD1C4A4 / 0xD1C4A8; single caller of GetState at 0x895210) and merges the OpenVR legacy
 * controller state (xrizer: axis0 stick, axis1 trigger, axis2 grip; A = right A / left X, ApplicationMenu =
 * right B / left Y) on top of any real pad. #included by ds3trace.c after vr.c.
 *
 * Mapping (DS3 gamepad layout):
 *   right grip = aim (LT), right trigger = fire/melee (RT), A = action/pick up, B = back/quick heal (B)
 *   left trigger = kinesis (LT+B; RT throws), left grip = stasis (LT+Y), X = reload (X)  [swap_kinesis 0: the other way round]
 *   Y: tap = inventory/RIG (Back), hold 0.4 s = stasis recharge (Y)
 *   left stick click: tap = crouch (L3), hold = run (LB)
 *   right stick click: tap = stomp / alt fire (RB), hold = locator (R3), hold + tilt = d-pad (weapon select)
 *   both stick clicks: tap = pause (Start), hold 1 s = recenter. Stick deadzone 0.15. */

typedef unsigned short WORD_;
__declspec(dllimport) DWORD WINAPI GetTickCount(void);
__declspec(dllimport) HMODULE WINAPI GetModuleHandleA(const char *);
#define IAT_XINPUT_GETSTATE 0x00d1c4a4
#define IAT_XINPUT_GETCAPS  0x00d1c4a8

typedef struct { WORD_ wButtons; unsigned char bLT, bRT; short sLX, sLY, sRX, sRY; } XPad;
typedef struct { DWORD dwPacketNumber; XPad g; } XState;

static DWORD (WINAPI *o_XInputGetState)(DWORD, XState *);
static DWORD (WINAPI *o_XInputGetCaps)(DWORD, DWORD, unsigned char *);

static DWORD xin_packet;
static TrackedDeviceIndex_t ctl_idx[2] = { 0xffffffff, 0xffffffff };   /* 0 left, 1 right */
static DWORD ctl_refresh_tick;

static short axis_to_short(float v) {
    if (v > 1) v = 1; if (v < -1) v = -1;
    return (short)(v * 32767.0f);
}
static unsigned char trig_to_byte(float v) {
    if (v < 0) v = 0; if (v > 1) v = 1;
    return (unsigned char)(v * 255.0f);
}
static short bigger(short a, short b) { int aa = a < 0 ? -a : a, bb = b < 0 ? -b : b; return aa >= bb ? a : b; }

/* DS2PCVR-style click state: single stick clicks fire on release (so a two-stick pause chord can't trigger them),
 * holding the right stick click turns the right stick into the D-pad. */
static int lc_held, rc_held, rc_used, chord, l3_pulse, r3_pulse, start_pulse, chord_done, chord_recentered;
static DWORD chord_t0, lc_t0, rc_t0, y_t0; static int y_held, back_pulse, rb_pulse;
static int menu_dir, menu_lg, menu_rg, lb_pulse; static DWORD menu_rep;

static int vrm_input(const int *ok, const VRControllerState_t *s, uint64_t lp, uint64_t rp, DWORD now);
static float dz(float v) { float a = v < 0 ? -v : v; if (a < 0.15f) return 0; return (v < 0 ? -1 : 1) * (a - 0.15f) / 0.85f; }

static int grip_held, grip_zone, zone_prev, heal_pulse; static DWORD zone_t0, lt_drop_t;
/* left controller position relative to the head, in the head's yaw frame (OpenVR: x right, y up, -z forward) */
static int body_zone(void) {
    if (!left_valid || !hmd_pose.bPoseIsValid) return 0;
    float (*h)[4] = hmd_pose.mDeviceToAbsoluteTracking.m, (*c)[4] = left_pose.mDeviceToAbsoluteTracking.m;
    float fx = -h[0][2], fz = -h[2][2], l = sqrtf_(fx * fx + fz * fz);
    if (l < 1e-3f) return 0;
    fx /= l; fz /= l;
    float dx = c[0][3] - h[0][3], dy = c[1][3] - h[1][3], dz = c[2][3] - h[2][3];
    float lx = dx * -fz + dz * fx, ly = dy, lz = dx * fx + dz * fz;   /* right, up, forward */
    if (lx > -0.28f && lx < -0.02f && ly > -0.15f && ly < 0.15f && lz > -0.15f && lz < 0.15f) return 1;   /* left temple */
    if (ly > -0.60f && ly < -0.20f && lz > -0.10f && lz < 0.30f) {
        if (lx >= 0.02f && lx < 0.28f) return 2;     /* right chest: health */
        if (lx > -0.12f && lx < 0.02f) return 3;     /* chest centre: stasis */
    }
    return 0;
}

/* returns 1 and fills pad if at least one VR controller is reporting */
static int vr_pad(XPad *p) {
    if (vr_state != 1 || !vrsys) return 0;
    DWORD now = GetTickCount();
    if (now - ctl_refresh_tick > 2000) {
        ctl_refresh_tick = now;
        ctl_idx[0] = vrsys->GetTrackedDeviceIndexForControllerRole(ETrackedControllerRole_TrackedControllerRole_LeftHand);
        ctl_idx[1] = vrsys->GetTrackedDeviceIndexForControllerRole(ETrackedControllerRole_TrackedControllerRole_RightHand);
    }
    VRControllerState_t s[2]; int ok[2] = { 0, 0 };
    for (int h = 0; h < 2; h++) {
        if (ctl_idx[h] == 0xffffffff) continue;
        ok[h] = vrsys->GetControllerState(ctl_idx[h], &s[h], sizeof(VRControllerState_t));
    }
    if (!ok[0] && !ok[1]) return 0;
    const uint64_t B_MENU = 1ull << 1, B_GRIP = 1ull << 2, B_A = 1ull << 7, B_STICK = 1ull << 32;
    (void)B_GRIP;
    uint64_t lp = ok[0] ? s[0].ulButtonPressed : 0, rp = ok[1] ? s[1].ulButtonPressed : 0;
    WORD_ b = 0; int kin = 0;
    int lc = (lp & B_STICK) != 0, rc = (rp & B_STICK) != 0;
    btn_seen[0] |= (DWORD)lp | (DWORD)(lp >> 32) << 16; btn_seen[1] |= (DWORD)rp | (DWORD)(rp >> 32) << 16;
    /* left controller menu button (any left button the mapping doesn't use: system / menu): tap = pause, hold 1 s =
     * recenter. Once it has been seen, the two-stick press is left to WiVRn (it opens the WiVRn window). */
    { uint64_t used = B_MENU | B_GRIP | B_A | B_STICK | (1ull << 33) | (1ull << 34) | (1ull << 0 & ~pause_mask);
      int md = ((lp & pause_mask) != 0) || ((lp & ~used & 0xffffffffffull) != 0 && pause_any);
      static int m_held, m_recentered; static DWORD m_t0;
      if (md) { menu_btn_seen = 1; if (!m_held) { m_t0 = now; m_recentered = 0; } if (!m_recentered && now - m_t0 > 1000) { m_recentered = 1; vr_recenter = 1; } }
      if (!md && m_held && !m_recentered) start_pulse = 6;
      m_held = md; }

    /* both stick clicks: tap = Start (pause, sent on release), hold 1 s = recenter the view.
       Suppresses the single-click actions of that press. */
    int chord_acts = !menu_btn_seen || chord_pause;   /* once the menu button works, both sticks belong to WiVRn */
    if (lc && rc) {
        if (!chord) { chord = 1; chord_t0 = now; chord_recentered = 0; }
        if (chord_acts && !chord_recentered && now - chord_t0 > 1000) { chord_recentered = 1; vr_recenter = 1; }
    }
    if (chord && !(lc && rc) && !chord_done) { chord_done = 1; if (chord_acts && !chord_recentered) start_pulse = 6; }
    if (lc && !lc_held) lc_t0 = now;
    if (!lc && lc_held) { if (!chord && now - lc_t0 < 300) { if (game_paused()) vrm_toggle = 1; else l3_pulse = 6; } }   /* paused: VR settings panel */
    if (rc && !rc_held) rc_t0 = now;
    if (!rc && rc_held) { if (!chord && !rc_used && now - rc_t0 < 400) rb_pulse = 6; }
    if (!lc && !rc) { chord = 0; chord_done = 0; }
    if (rc && !rc_held) rc_used = 0;
    lc_held = lc; rc_held = rc;

    if (vrm_input(ok, s, lp, rp, now)) { b = 0; aim_held_frames = 0; left_ability = 0; left_kin = 0; goto pulses; }

    /* menu mode: the RIG inventory / codex hologram is on screen (its panel shader was drawn in the last few frames).
     * Sticks = d-pad (repeat while held), grips = LB / RB (tabs), triggers = LT / RT, A / B as usual, Y tap = close. */
    /* the icons vanish for a few frames while tabs switch: also trust the game's inventory / objectives / sub-menu
     * input contexts, so the held grip doesn't turn back into aim (which closes the menu) mid-switch */
    menu_open = menu_mode && (frame - menu_last <= 8 || ui_ctx == 4 || ui_ctx == 6 || ui_ctx == 0xA);
    static int grip_latch[2];   /* a grip pressed in the menu stays a menu grip until it's let go */
    if (menu_open) { grip_latch[0] |= ok[0] && s[0].rAxis[2].x > 0.6f; grip_latch[1] |= ok[1] && s[1].rAxis[2].x > 0.6f; }
    for (int h = 0; h < 2; h++) if (!ok[h] || s[h].rAxis[2].x < 0.3f) grip_latch[h] = 0;
    if (menu_open) {
        int dir = 0;
        for (int h = 0; h < 2; h++) {
            if (!ok[h]) continue;
            float x = s[h].rAxis[0].x, y = s[h].rAxis[0].y;
            if (y > 0.6f && y > x && y > -x) dir = 0x0001; else if (y < -0.6f && -y > x && -y > -x) dir = 0x0002;
            else if (x < -0.6f) dir = 0x0004; else if (x > 0.6f) dir = 0x0008;
            if (dir) break;
        }
        if (dir != menu_dir) { menu_dir = dir; menu_rep = now + 450; if (dir) b |= dir; }
        else if (dir && (int)(now - menu_rep) >= 0) { menu_rep = now + 160; b |= dir; }
        else if (dir && now + 450 - menu_rep < 60) b |= dir;          /* hold the first press for a few polls */
        int lg = ok[0] && s[0].rAxis[2].x > 0.6f, rg = ok[1] && s[1].rAxis[2].x > 0.6f;
        if (lg && !menu_lg) lb_pulse = 6;
        if (rg && !menu_rg) rb_pulse = 6;
        menu_lg = lg; menu_rg = rg;
        if (ok[0]) p->bLT = trig_to_byte(s[0].rAxis[1].x);
        if (ok[1]) p->bRT = trig_to_byte(s[1].rAxis[1].x);
        if (rp & B_A) b |= 0x1000;
        if (rp & B_MENU) b |= 0x2000;
        if (lp & B_A) b |= 0x4000;
        int yd = (lp & B_MENU) != 0;
        if (yd && !y_held) y_t0 = now;
        if (!yd && y_held) back_pulse = 6;
        y_held = yd;
        aim_held_frames = 0; left_ability = 0; left_kin = 0;
        goto pulses;
    }

    if (ok[0]) {
        float lx = dz(s[0].rAxis[0].x), ly = dz(s[0].rAxis[0].y);
        if (head_move && fp_mode && frame - hm_frame <= 2 && frame - player_frame <= 2 && ui_ctx < 4 && !UI_CAM) {
            /* stick is meant in the view's axes; the game reads it in its camera's axes */
            float Dx = hm_vf[0] * ly - hm_vl[0] * lx, Dz = hm_vf[1] * ly - hm_vl[1] * lx;
            float ny = Dx * hm_cf[0] + Dz * hm_cf[1], nx = -(Dx * hm_cl[0] + Dz * hm_cl[1]);
            lx = nx; ly = ny;
        }
        p->sLX = axis_to_short(lx); p->sLY = axis_to_short(ly);
        /* DS3 abilities are aim + face button: kinesis = LT+B, stasis = LT+Y */
        /* DS2PCVR-style body zones for the left grip (zone picked when the grip goes down; that press is not kinesis):
         * left temple = RIG inventory (Back), right chest = med pack (B, quick heal), chest centre = stasis pack (hold Y) */
        int gz = body_zone(), grip = s[0].rAxis[2].x > 0.6f;
        if (gz != zone_prev) { if (gz && ctl_idx[0] != 0xffffffff) vrsys->TriggerHapticPulse(ctl_idx[0], 0, 1500); zone_prev = gz; }
        if (grip && !grip_held) { grip_zone = gz; zone_t0 = now; if (gz == 1) back_pulse = 6; else if (gz == 2) heal_pulse = 6; }
        /* letting go of kinesis while still aiming with the right grip: the game keeps holding the object as long as aim
         * (LT) is held, so drop aim for a moment to release it, then the right grip's aim resumes */
        if (!grip) grip_zone = 0;
        grip_held = grip;
        if (grip_zone == 3 && now - zone_t0 < 1500) b |= 0x8000;      /* stasis recharge: Y held */
        /* kinesis / stasis: aim with the left hand. The game aims them along the gun, so the gun is moved to the left
         * hand while they aim. stasis_aim 2: for stasis only around the shot (from a half-pulled trigger until 8 frames
         * after it fires), so the gun stays in the right hand the rest of the time. Kinesis stays continuous. */
        /* swap_kinesis 1: left trigger = kinesis, left grip = stasis (the body-zone gestures stay on the grip) */
        float gax = (grip_zone || grip_latch[0]) ? 0 : s[0].rAxis[2].x, tax = s[0].rAxis[1].x;
        float kax = swap_kinesis ? tax : gax, sax = swap_kinesis ? gax : tax;
        int kin_on = kax > 0.6f;
        { static int kin_prev;
          /* letting go of kinesis while still aiming with the right grip: the game keeps holding the object as long as
           * aim (LT) is held, so drop aim for a moment to release it, then the right grip's aim resumes */
          if (!kin_on && kin_prev && tk_release && frame - tk_len_frame <= 3) { lt_drop_t = now + 150; tk_releases++; }
          kin_prev = kin_on; }
        { static int st_down, st_press = -1000; float lt = sax;
          if (lt > 0.6f) { if (!st_down) st_press = frame; st_down = 1; } else st_down = 0;
          int st_aim = stasis_aim >= 3 ? 0 : stasis_aim >= 2 ? (lt > 0.35f && (!st_down || frame - st_press < 8)) : lt > 0.6f;
          left_ability = kin_on || st_aim; left_kin = kin_on; }
        if (kin_on) { kin = 1; b |= 0x2000; }             /* kinesis: LT + B */
        if (sax > 0.6f) { kin = 1; b |= 0x8000; }         /* stasis: LT + Y */
        if (lp & B_A) b |= 0x4000;                          /* X -> X */
        /* Y: tap = Back (inventory/RIG), hold 0.4 s = Y (stasis recharge) */
        int yd = (lp & B_MENU) != 0;
        if (yd && !y_held) y_t0 = now;
        if (yd && now - y_t0 >= 400) b |= 0x8000;
        if (!yd && y_held && now - y_t0 < 400) back_pulse = 6;
        y_held = yd;
        if (lc && !chord && now - lc_t0 >= 300) b |= 0x0100;   /* left stick click held -> LB (run) */
    }
    if (ok[1]) {
        float rx = dz(s[1].rAxis[0].x), ry = dz(s[1].rAxis[0].y);
        if (rc && !chord) {                                 /* right stick click held: right stick = D-pad */
            if (ry > 0.7f) b |= 0x0001; if (ry < -0.7f) b |= 0x0002;
            if (rx < -0.7f) b |= 0x0004; if (rx > 0.7f) b |= 0x0008;
            if (b & 0x000f) rc_used = 1;
        } else { p->sRX = axis_to_short(rx); p->sRY = axis_to_short(ry); }
        if (rc && !chord && !rc_used && now - rc_t0 >= 400) b |= 0x0080;   /* right click held (no tilt) -> R3 (locator) */
        p->bRT = trig_to_byte(s[1].rAxis[1].x);             /* right trigger -> RT (fire) */
        p->bLT = grip_latch[1] ? 0 : trig_to_byte(s[1].rAxis[2].x);   /* right grip -> LT (aim), as in DS2PCVR */
        aim_held_frames = s[1].rAxis[2].x > 0.6f ? aim_held_frames + 1 : 0;
        if (kin) p->bLT = 255;
        if ((int)(lt_drop_t - now) > 0) p->bLT = 0;
        if (rp & B_A) b |= 0x1000;                          /* A -> A */
        /* B: in play = secondary fire / stomp (RB), so the right stick click isn't needed for it; menus etc. = B (back).
         * Quick heal stays on the right-chest gesture. alt_on_b 0 = B is B everywhere */
        if (rp & B_MENU) b |= (alt_on_b && ui_ctx >= 0 && ui_ctx <= 1 && !game_menu_screen()) ? 0x0200 : 0x2000;
    }
pulses:
    if (lb_pulse > 0) { lb_pulse--; b |= 0x0100; }
    if (start_pulse > 0) { start_pulse--; b |= 0x0010; }
    if (l3_pulse > 0) { l3_pulse--; b |= 0x0040; }
    if (r3_pulse > 0) { r3_pulse--; b |= 0x0080; }
    if (rb_pulse > 0) { rb_pulse--; b |= 0x0200; }
    if (back_pulse > 0) { back_pulse--; b |= 0x0020; }
    if (heal_pulse > 0) { heal_pulse--; b |= 0x2000; }
    p->wButtons = b; pad_seen |= b;
    return 1;
}

static DWORD WINAPI h_XInputGetState(DWORD user, XState *st) {
    DWORD r = o_XInputGetState(user, st);
    xin_polls++;
    if (user == 0 && st && r == 0) { xin_btn_seen |= st->g.wButtons; xin_lx = st->g.sLX; xin_ly = st->g.sLY; xin_lt = st->g.bLT; xin_rt = st->g.bRT; }
    if (user != 0 || !st) return r;
    XPad v = { 0 };
    if (!vr_pad(&v)) return r;
    xin_vr_polls++;
    if (r != 0) { st->g = v; }
    else {
        st->g.wButtons |= v.wButtons;
        if (v.bLT > st->g.bLT) st->g.bLT = v.bLT;
        if (v.bRT > st->g.bRT) st->g.bRT = v.bRT;
        st->g.sLX = bigger(st->g.sLX, v.sLX); st->g.sLY = bigger(st->g.sLY, v.sLY);
        st->g.sRX = bigger(st->g.sRX, v.sRX); st->g.sRY = bigger(st->g.sRY, v.sRY);
    }
    st->dwPacketNumber = ++xin_packet;
    return 0;
}

static DWORD WINAPI h_XInputGetCaps(DWORD user, DWORD flags, unsigned char *caps) {
    DWORD r = o_XInputGetCaps(user, flags, caps);
    if (r != 0 && user == 0 && caps && vr_state == 1) {
        for (int i = 0; i < 20; i++) caps[i] = 0;
        caps[0] = 1; caps[1] = 1;                            /* XINPUT_DEVTYPE_GAMEPAD, SUBTYPE_GAMEPAD */
        *(WORD_ *)(caps + 4) = 0xf3ff;                       /* all buttons */
        caps[6] = caps[7] = 0xff;
        for (int i = 0; i < 4; i++) *(short *)(caps + 8 + 2 * i) = (short)0xffc0;
        return 0;
    }
    return r;
}

static void install_xinput_hook(void) {
    void **gs = (void **)IAT_XINPUT_GETSTATE, **gc = (void **)IAT_XINPUT_GETCAPS; DWORD old;
    HMODULE xi = GetModuleHandleA("xinput1_3.dll");
    void *real_gs = xi ? GetProcAddress(xi, "XInputGetState") : 0;
    if (!real_gs || *gs != real_gs) { xin_status = -1; return; }      /* pristine check: slot must hold the real import */
    VirtualProtect(gs, 8, 0x04, &old);
    o_XInputGetState = *gs; *gs = (void *)h_XInputGetState;
    o_XInputGetCaps = *gc; *gc = (void *)h_XInputGetCaps;
    VirtualProtect(gs, 8, old, &old);
    xin_status = 1;
}
