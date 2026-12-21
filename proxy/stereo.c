/* Same-frame stereo: FUN_00ac2190 (frame render, cdecl(int), same thread as Present - is wrapped
 * and run twice per game frame: pass 0 with the main camera at the left eye, pass 1 at the right eye.
 * Pass 0's Present (reached via ac2190 -> ac05a0 -> b7a500 -> b6f060 -> Present) is swallowed by h_Present after the
 * backbuffer is copied into the left-eye texture; pass 1 presents normally and vr_submit sends both eyes.
 * Falls back to one pass when the camera wasn't updated this frame (pause, menus, loading) or VR isn't ready.
 * #included by ds3trace.c after vrsubmit.c. */

#define RENDER_FN 0x00ac2190
static const unsigned char render_pristine[6] = { 0x53, 0x8b, 0xdc, 0x83, 0xec, 0x08 };
static void (__cdecl *render_orig)(int);


extern volatile int in_render;
static void note_draws(int n) { last_draws = n; if (n < draws_min) draws_min = n; if (n > draws_max) draws_max = n; }
static void gun_fix_for_render(void);
static void wrist_hud_draw(void *, int);
static void __cdecl render_hook(int p) {
    in_render = 1;
    gun_fix_for_render();
    arms_apply();
    int ok = stereo_mode && vr_state == 1 && sub_state == 1 && !vr_flat && !head_test && eye_frame == frame && !(mono_draws > 0 && last_draws < mono_draws);   /* camera updated this frame (gameplay, cutscenes, the 3D menu room) */
    if (!ok) {
        mono_why = (!stereo_mode) | (vr_state != 1) << 1 | (sub_state != 1) << 2 | (vr_flat != 0) << 3 | (head_test != 0) << 4 | (eye_frame != frame) << 5 | (player_frame != frame) << 6;
        stereo_pass = -1; mono_frames++;
        if (aim_active) cam_set_eye(0);
        { int d0 = draw_count; render_orig(p); note_draws(draw_count - d0); }
        in_render = 0; arms_restore();
        if (aim_active) cam_set_aim();
        return;
    }
    stereo_frames++;
    left_presents = 0; render_seq++;
    stereo_pass = 0;
    cam_set_eye(0);
    { int d0 = draw_count; render_orig(p); note_draws(draw_count - d0); }
    stereo_pass = 1;
    cam_set_eye(1);
    render_orig(p);
    stereo_pass = -1;
    in_render = 0; arms_restore();
    cam_set_aim();                   /* leave the camera on the hand for game logic until next frame */
}

/* called first thing in h_Present: returns 1 if this Present belongs to the left-eye pass and must be swallowed */
static int stereo_swallow_present(void *dev) {
    if (stereo_pass != 0) return 0;
    wrist_hud_draw(dev, 0);
    vrmenu_draw(dev);
    if (shot_req) { char nm[64]; if (shot_req == 2) wsprintfA(nm, "trace\\snap%02d_L.bmp", snap_n); else wsprintfA(nm, "trace\\shot_L.bmp"); shot_save(dev, nm); }
    void *bb = 0;
    if (((HRESULT (WINAPI *)(void *, UINT, UINT, int, void **))VFN(dev, 18))(dev, 0, 0, 0, &bb) >= 0) {
        ((HRESULT (WINAPI *)(void *, void *, void *, void *, void *, int))VFN(dev, 34))(dev, bb, 0, sub_surf[0], 0, 2);
        ((Rel_t)VFN(bb, 2))(bb);
        sub_have[0] = 1;
    }
    left_frame = render_seq; left_presents++;
    return 1;
}

static void install_render_hook(void) {
    unsigned char *t = (unsigned char *)RENDER_FN; DWORD old;
    for (int i = 0; i < 6; i++) if (t[i] != render_pristine[i]) { render_status = -1; return; }
    unsigned char *tr = VirtualAlloc(0, 4096, 0x3000, 0x40);
    if (!tr) { render_status = -2; return; }
    for (int i = 0; i < 6; i++) tr[i] = t[i];
    tr[6] = 0xe9; *(DWORD *)(tr + 7) = (DWORD)(t + 6) - (DWORD)(tr + 11);
    render_orig = (void (__cdecl *)(int))tr;
    VirtualProtect(t, 6, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)render_hook - (DWORD)(t + 5); t[5] = 0x90;
    VirtualProtect(t, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 6);
    render_status = 1;
}
