/* ds3trace: d3d9.dll pass-through proxy that records how Dead Space 3 drives Direct3D 9, so we can find the
 * camera/projection constants and the render passes. No CRT, no SDK (see build.sh).
 *
 * - Every vertex/pixel shader the game creates is saved as trace/vs_<n>.bin / ps_<n>.bin (bytecode with its
 *   CTAB constant table: names -> registers; parse with tools/ctab.py).
 * - Create a file named trace.now next to the DLL: the next whole frame is logged call by call to
 *   trace/frame_<k>.txt (draws, shader binds, render targets, every VS constant upload with raw float bits).
 * - trace/device.txt: device creation parameters; trace/hist.txt: per-register VS constant upload counts.
 * Local analysis only. */
typedef unsigned int DWORD; typedef int BOOL; typedef void *HANDLE; typedef void *HMODULE; typedef unsigned long SIZE_T;
typedef long HRESULT; typedef unsigned int UINT;
#define WINAPI __stdcall
__declspec(dllimport) HMODULE WINAPI LoadLibraryA(const char *);
__declspec(dllimport) void *WINAPI GetProcAddress(HMODULE, const char *);
__declspec(dllimport) DWORD WINAPI GetModuleFileNameA(HMODULE, char *, DWORD);
__declspec(dllimport) HMODULE WINAPI GetModuleHandleA(const char *);
__declspec(dllimport) DWORD WINAPI GetSystemDirectoryA(char *, DWORD);
__declspec(dllimport) HANDLE WINAPI CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) BOOL WINAPI DisableThreadLibraryCalls(HMODULE);
__declspec(dllimport) BOOL WINAPI VirtualProtect(void *, SIZE_T, DWORD, DWORD *);
__declspec(dllimport) DWORD WINAPI GetFileAttributesA(const char *);
__declspec(dllimport) BOOL WINAPI DeleteFileA(const char *);
__declspec(dllimport) BOOL WINAPI CreateDirectoryA(const char *, void *);
__declspec(dllimport) int __cdecl wsprintfA(char *, const char *, ...);

int _fltused;
static HMODULE real;
static char dir[260];

static void path(char *buf, const char *name) {
    int i = 0, cut = 0;
    for (; dir[i]; i++) { buf[i] = dir[i]; if (dir[i] == '\\' || dir[i] == '/') cut = i + 1; }
    i = cut; while (*name) buf[i++] = *name++; buf[i] = 0;
}
static HANDLE create(const char *name) { char p[300]; path(p, name); return CreateFileA(p, 0x40000000, 1, 0, 2, 0x80, 0); }
static int exists(const char *name) { char p[300]; path(p, name); return GetFileAttributesA(p) != 0xffffffff; }
static void del(const char *name) { char p[300]; path(p, name); DeleteFileA(p); }

/* buffered text output */
static HANDLE out; static char obuf[1 << 16]; static int olen;
static void flush(void) { DWORD w; if (out && olen) WriteFile(out, obuf, olen, &w, 0); olen = 0; }
static void put(const char *s) { while (*s) { if (olen == sizeof obuf) flush(); obuf[olen++] = *s++; } }
#define P(...) do { char _l[512]; wsprintfA(_l, __VA_ARGS__); put(_l); } while (0)

static void *real_fn(const char *n) {
    /* Windows: the VR submission needs DXVK's D3D9 Vulkan interop, so load the bundled d3d9_dxvk.dll from the game
       folder. Under Wine/Proton the system d3d9 already is DXVK (and the bundled copy is skipped). */
    if (!real) {
        HMODULE nt = GetModuleHandleA("ntdll.dll");
        if (!(nt && GetProcAddress(nt, "wine_get_version"))) { char q[300]; path(q, "d3d9_dxvk.dll"); real = LoadLibraryA(q); }
    }
    if (!real) { char p[300]; DWORD k = GetSystemDirectoryA(p, 260); const char *s = "\\d3d9.dll"; while (*s) p[k++] = *s++; p[k] = 0; real = LoadLibraryA(p); }
    return real ? GetProcAddress(real, n) : 0;
}

static void patch(void **vt, int slot, void *fn, void **orig) {
    DWORD old;
    if (*orig) return;                    /* already patched (vtable is shared by every device) */
    VirtualProtect(&vt[slot], 4, 0x04, &old);
    *orig = vt[slot]; vt[slot] = fn;
    VirtualProtect(&vt[slot], 4, old, &old);
}

/* ---- device hooks ---- */
static int capturing, frame, nfile, nvs, nps, hist[256];
static int menu_ps = 991, menu_last = -100, menu_block;
static int xin_btn_seen, xin_lx, xin_ly, xin_lt, xin_rt;   /* 2D testing: what the real pad sends (flat.txt) */   /* last frame the RIG menu hologram shader was drawn */
static void *cur_vs, *cur_ps;

static HRESULT (WINAPI *o_Present)(void *, void *, void *, void *, void *);
static HRESULT (WINAPI *o_SetVSConstF)(void *, UINT, const float *, UINT);
static HRESULT (WINAPI *o_SetPSConstF)(void *, UINT, const float *, UINT);
static HRESULT (WINAPI *o_SetVS)(void *, void *);
static HRESULT (WINAPI *o_SetPS)(void *, void *);
static HRESULT (WINAPI *o_CreateVS)(void *, const DWORD *, void **);
static HRESULT (WINAPI *o_CreatePS)(void *, const DWORD *, void **);
static HRESULT (WINAPI *o_DIP)(void *, int, int, UINT, UINT, UINT, UINT);
static HRESULT (WINAPI *o_DP)(void *, int, UINT, UINT);
static HRESULT (WINAPI *o_SetRT)(void *, DWORD, void *);
static HRESULT (WINAPI *o_Clear)(void *, DWORD, const void *, DWORD, DWORD, float, DWORD);
static HRESULT (WINAPI *o_SetViewport)(void *, const DWORD *);
static HRESULT (WINAPI *o_BeginScene)(void *);
static HRESULT (WINAPI *o_EndScene)(void *);

/* shader ids: we remember pointer -> creation index */
#define MAXSH 8192
static void *sh_ptr[MAXSH]; static int sh_id[MAXSH], nsh;
static int shader_id(void *p) { for (int i = nsh - 1; i >= 0; i--) if (sh_ptr[i] == p) return sh_id[i]; return -1; }
static void remember(void *p, int id) { if (nsh < MAXSH) { sh_ptr[nsh] = p; sh_id[nsh++] = id; } }

static int bytecode_len(const DWORD *c) { int n = 1; while (c[n - 1] != 0x0000FFFF && n < (1 << 20)) n++; return n * 4; }
static void save_shader(const char *kind, int id, const DWORD *code) {
    char name[64]; DWORD w; wsprintfA(name, "trace\\%s_%d.bin", kind, id);
    HANDLE f = create(name); if (f == (HANDLE)-1) return;
    WriteFile(f, code, bytecode_len(code), &w, 0); CloseHandle(f);
}

static HRESULT WINAPI h_CreateVS(void *d, const DWORD *code, void **sh) {
    HRESULT r = o_CreateVS(d, code, sh);
    if (r >= 0 && sh && *sh) { int id = nvs++; remember(*sh, id); save_shader("vs", id, code); }
    return r;
}
static HRESULT WINAPI h_CreatePS(void *d, const DWORD *code, void **sh) {
    HRESULT r = o_CreatePS(d, code, sh);
    if (r >= 0 && sh && *sh) { int id = 100000 + nps++; remember(*sh, id); save_shader("ps", id - 100000, code); }
    return r;
}
static void menu_on_vs(int); static void menu_on_ps(int); static int menu_fix_const(UINT, const float *, UINT, float *);
static HRESULT WINAPI h_SetVS(void *d, void *s) { cur_vs = s; menu_on_vs(shader_id(s)); if (capturing) P("SetVS vs%d\r\n", shader_id(s)); return o_SetVS(d, s); }
static HRESULT WINAPI h_SetPS(void *d, void *s) { cur_ps = s; menu_on_ps(shader_id(s) - 100000); if (capturing) P("SetPS ps%d\r\n", shader_id(s) - 100000); return o_SetPS(d, s); }

static void dump_regs(const char *tag, UINT start, const float *v, UINT n) {
    P("%s c%u n%u", tag, start, n);
    UINT show = n > 16 ? 16 : n;
    for (UINT i = 0; i < show * 4; i++) P("%s%08x", (i % 4) ? " " : " | ", ((const DWORD *)v)[i]);
    put("\r\n");
}
/* stereo frames: the 2D overlay (messages, prompts, menus over the game) is drawn with a screen-space matrix in c0..c3
 * (clip = x*c0 + y*c1 + z*c2 + w*c3, e.g. [2,0,0,0][0,-2,0,0][0,0,1,0][-1,1,0,1]). Squeeze it into a centred box with
 * the backbuffer's aspect (the eye image spans vr_aspect, so unscaled it is stretched and fills the view). */
static void ui_anchor_shift(float *dx, float *dy);
static int spin_frame = -1000;
static int screen_ps = 116, screen_hits; static float screen_scale = 1.0f, screen_dx, screen_dy, screen_dz;
static float ui_size = 0.5f; static int ui_scaled, ui_bb_w, ui_bb_h, ui_skip_vs = 57;   /* vs57 = full-screen dimming layer (black 80%): left full size */
static int stereo_pass_now(void);
static float vr_aspect_now(void);
static float vs_c4[16], vs_c8[16];   /* shadow of VS c4..c7 (object world matrix for most mesh shaders) */
static HRESULT WINAPI h_SetVSConstF(void *d, UINT start, const float *v, UINT n) {
    if (start < 256) hist[start]++;
    if (capturing) dump_regs("VSC", start, v, n);
    /* skiff travel backdrop (movie quad, DrawPrimitive vs45/ps116, ~18 m out): sized for the game's camera, so its edges
     * show in VR. Scale it about its origin and move it along its own axes: c0..c2 = object axes, c3 = origin (WVP rows). */
    static float scr_m[64];
    if (start == 0 && n >= 4 && n <= 16 && screen_ps > 0 && shader_id(cur_ps) - 100000 == screen_ps) {
        for (UINT i = 0; i < n * 4; i++) scr_m[i] = v[i];
        for (int j = 0; j < 4; j++) scr_m[12 + j] += screen_dx * v[j] + screen_dy * v[4 + j] + screen_dz * v[8 + j];
        for (int i = 0; i < 12; i++) scr_m[i] *= screen_scale;
        v = scr_m; screen_hits++;
    }
    { static float mf[64]; if (menu_fix_const(start, v, n, mf)) { v = mf; if (capturing) { P("MENU-MOD vs%d eye %d ", shader_id(cur_vs), stereo_pass_now()); dump_regs("VSC'", start, v, n); } } }
    for (UINT r = 0; r < n; r++) { UINT c = start + r; if (c >= 4 && c < 8) for (int j = 0; j < 4; j++) vs_c4[(c - 4) * 4 + j] = v[r * 4 + j]; else if (c >= 8 && c < 12) for (int j = 0; j < 4; j++) vs_c8[(c - 8) * 4 + j] = v[r * 4 + j]; }
    if (start == 0 && n >= 4 && ui_size > 0 && ui_size < 1 && stereo_pass_now() >= 0 && shader_id(cur_vs) != ui_skip_vs &&
        v[0] > 0 && v[1] == 0 && v[3] == 0 && v[4] == 0 && v[5] < 0 && v[7] == 0 && v[8] == 0 && v[9] == 0 && v[11] == 0 && v[15] == 1) {
        float m[64]; UINT k = n > 16 ? 16 : n;
        for (UINT i = 0; i < k * 4; i++) m[i] = v[i];
        float A = ui_bb_w && ui_bb_h ? (float)ui_bb_w / ui_bb_h : 16.0f / 9.0f, va = vr_aspect_now();
        float kx = ui_size, ky = ui_size * (va > 0.1f ? va : 1) / A;
        if (ky > 0.95f) { kx *= 0.95f / ky; ky = 0.95f; }
        for (int r = 0; r < 4; r++) { m[4 * r] *= kx; m[4 * r + 1] *= ky; }
        { float ax, ay; ui_anchor_shift(&ax, &ay); m[12] += ax; m[13] += ay; }   /* world-anchored, not head-locked */
        ui_scaled++;
        if (capturing) P("UI-SCALED kx %d ky %d (x1000)\r\n", (int)(kx * 1000), (int)(ky * 1000));
        HRESULT hr = o_SetVSConstF(d, 0, m, 4);
        if (n > 4) hr = o_SetVSConstF(d, 4, v + 16, n - 4);
        return hr;
    }
    /* full-screen icons / spinners (vs128, e.g. the "connecting" popup) carry their own orthographic screen matrix in
     * c8..c11 (diagonal x, y, tiny z, w = 1) instead of the c0 overlay matrix: squeeze them into the same box.
     * The RIG menu's vs128 icons (inside the ps991 block) use a perspective matrix and are left to menu3d.c. */
    if (start == 8 && n >= 4 && shader_id(cur_vs) == 128 && !menu_block && v[1] == 0 && v[4] == 0 && v[15] == 1) spin_frame = frame;   /* popup / spinner on screen */
    if (start == 8 && n >= 4 && n <= 16 && ui_size > 0 && ui_size < 1 && stereo_pass_now() >= 0 && !menu_block && shader_id(cur_vs) == 128 &&
        v[0] != 0 && v[1] == 0 && v[2] == 0 && v[3] == 0 && v[4] == 0 && v[5] != 0 && v[6] == 0 && v[7] == 0 &&
        v[8] == 0 && v[9] == 0 && v[11] == 0 && v[15] == 1) {
        float m[64]; UINT k = n > 16 ? 16 : n;
        for (UINT i = 0; i < k * 4; i++) m[i] = v[i];
        float A = ui_bb_w && ui_bb_h ? (float)ui_bb_w / ui_bb_h : 16.0f / 9.0f, va = vr_aspect_now();
        float kx = ui_size, ky = ui_size * (va > 0.1f ? va : 1) / A;
        if (ky > 0.95f) { kx *= 0.95f / ky; ky = 0.95f; }
        for (int r = 0; r < 4; r++) { m[4 * r] *= kx; m[4 * r + 1] *= ky; }
        ui_scaled++;
        { float ax, ay; ui_anchor_shift(&ax, &ay); m[12] += ax; m[13] += ay; }   /* same anchor as the overlay text */
        if (capturing) P("UI-SCALED-ORTHO kx %d ky %d (x1000)\r\n", (int)(kx * 1000), (int)(ky * 1000));
        return o_SetVSConstF(d, start, m, k);
    }
    return o_SetVSConstF(d, start, v, n);
}
static HRESULT WINAPI h_SetPSConstF(void *d, UINT start, const float *v, UINT n) {
    if (capturing) dump_regs("PSC", start, v, n);
    return o_SetPSConstF(d, start, v, n);
}
static int rig_draw_fix(void *d, int ps, UINT nv);
static int fe_txt, fe_txt_prev, auto_snap, auto_left; static int fe_ctx = -9, fe_hide_copy = 1; static int draw_count, dbg_skip_lo = -1, dbg_skip_hi = -1, dbg_skip_verts, dbg_skipped;   /* debug: skip draws whose ps id is in [lo,hi] (and verts match) */
static HRESULT WINAPI h_DIP(void *d, int type, int base, UINT minv, UINT nv, UINT si, UINT pc) {
    draw_count++;
    if (capturing) P("DIP vs%d ps%d type%d verts%u prims%u\r\n", shader_id(cur_vs), shader_id(cur_ps) - 100000, type, nv, pc);
    if (dbg_skip_lo >= 0) {
        int ps = shader_id(cur_ps) - 100000;
        if (ps >= dbg_skip_lo && ps <= dbg_skip_hi && (!dbg_skip_verts || (UINT)dbg_skip_verts == nv)) { dbg_skipped++; return 0; }
    }
    /* RIG menu open = its icon shader (ps359) drawn inside a hologram-panel block (ps991, then only vs237/128/89).
     * ps991 alone also draws in-world holograms (e.g. the ship bridge in chapter 2), which froze walking. */
    if (menu_block && shader_id(cur_ps) - 100000 == 359) menu_last = frame;
    if (nv == 42 || nv == 24) {
        float keep[32]; for (int i = 0; i < 16; i++) { keep[i] = vs_c4[i]; keep[16 + i] = vs_c8[i]; }
        if (rig_draw_fix(d, shader_id(cur_ps) - 100000, nv)) {
            HRESULT hr = o_DIP(d, type, base, minv, nv, si, pc);
            o_SetVSConstF(d, 4, keep, 8); for (int i = 0; i < 16; i++) { vs_c4[i] = keep[i]; vs_c8[i] = keep[16 + i]; }
            return hr;
        }
    }
    return o_DIP(d, type, base, minv, nv, si, pc);
}
static HRESULT WINAPI h_DP(void *d, int type, UINT sv, UINT pc) {
    draw_count++;
    if (capturing) P("DP vs%d ps%d type%d prims%u pass %d\r\n", shader_id(cur_vs), shader_id(cur_ps) - 100000, type, pc, stereo_pass_now());
    if (shader_id(cur_ps) - 100000 == 131) fe_txt++;
    /* main / pause menus: the monitor shows a flat copy of the whole frame while a sub-menu changes (ps112 quad) -
     * seamless on a TV, a 2D "popup" in VR. Not drawn. */
    if (fe_hide_copy && fe_ctx == 0xC && shader_id(cur_ps) - 100000 == 112) return 0;
    if (dbg_skip_lo >= 0) { int ps = shader_id(cur_ps) - 100000; if (ps >= dbg_skip_lo && ps <= dbg_skip_hi) { dbg_skipped++; return 0; } }
    return o_DP(d, type, sv, pc);
}
static HRESULT WINAPI h_SetRT(void *d, DWORD i, void *s) { if (capturing) P("SetRT %u %08x\r\n", i, (DWORD)s); return o_SetRT(d, i, s); }
static HRESULT WINAPI h_Clear(void *d, DWORD n, const void *r, DWORD f, DWORD c, float z, DWORD s) {
    if (capturing) P("Clear flags%x color%08x\r\n", f, c);
    return o_Clear(d, n, r, f, c, z, s);
}
static HRESULT WINAPI h_SetViewport(void *d, const DWORD *vp) {
    if (capturing) P("Viewport %u %u %u %u\r\n", vp[0], vp[1], vp[2], vp[3]);
    return o_SetViewport(d, vp);
}
static HRESULT WINAPI h_BeginScene(void *d) { if (capturing) put("BeginScene\r\n"); return o_BeginScene(d); }
static HRESULT WINAPI h_EndScene(void *d) { if (capturing) put("EndScene\r\n"); return o_EndScene(d); }

/* scan.now = 4 little-endian floats: x y z tolerance. Every readable+writable committed page of the process is
 * searched for three consecutive floats within tolerance; hits go to trace/scan_<k>.txt with 64 dwords of
 * context (raw hex) and the region's allocation base, so the camera object can be identified. */
typedef struct { void *BaseAddress, *AllocationBase; DWORD AllocationProtect; SIZE_T RegionSize; DWORD State, Protect, Type; } MBI;
__declspec(dllimport) SIZE_T WINAPI VirtualQuery(const void *, MBI *, SIZE_T);
__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
static int nscan;
static float fabsf_(float x) { return x < 0 ? -x : x; }
static void scan(void) {
    char p[300], name[64]; float q[4]; DWORD got = 0;
    path(p, "scan.now");
    HANDLE f = CreateFileA(p, 0x80000000, 1, 0, 3, 0x80, 0);
    if (f == (HANDLE)-1) return;
    ReadFile(f, q, 16, &got, 0); CloseHandle(f); del("scan.now");
    if (got < 16) return;
    wsprintfA(name, "trace\\scan_%d.txt", nscan++);
    HANDLE keep = out; int keeplen = olen; flush(); out = create(name);
    if (out == (HANDLE)-1) { out = keep; return; }
    P("frame %d query %08x %08x %08x tol %08x\r\n", frame, ((DWORD *)q)[0], ((DWORD *)q)[1], ((DWORD *)q)[2], ((DWORD *)q)[3]);
    int hits = 0;
    for (unsigned char *a = (unsigned char *)0x10000; (DWORD)a < 0x7fff0000;) {
        MBI m;
        if (!VirtualQuery(a, &m, sizeof m)) break;
        unsigned char *end = (unsigned char *)m.BaseAddress + m.RegionSize;
        if (m.State == 0x1000 && (m.Protect & 0xcc) && !(m.Protect & 0x100)) {   /* RW / WC / XRW / XWC, no guard */
            const float *v = (const float *)m.BaseAddress;
            DWORD n = m.RegionSize / 4;
            for (DWORD i = 0; i + 2 < n && hits < 400; i++) {
                if (fabsf_(v[i] - q[0]) <= q[3] && fabsf_(v[i + 1] - q[1]) <= q[3] && fabsf_(v[i + 2] - q[2]) <= q[3]) {
                    hits++;
                    P("hit %08x alloc %08x protect %x\r\n", (DWORD)&v[i], (DWORD)m.AllocationBase, m.Protect);
                    const DWORD *s = (const DWORD *)&v[i] - (i >= 32 ? 32 : i);
                    P("  context from %08x", (DWORD)s);
                    for (DWORD k = 0; k < 64 && (const unsigned char *)(s + k + 1) <= end; k++)
                        P("%s%08x", k % 8 ? " " : "\r\n  ", s[k]);
                    put("\r\n");
                }
            }
        }
        a = end;
    }
    P("hits %d\r\n", hits);
    flush(); CloseHandle(out); out = keep; (void)keeplen;
}

static void cam_present(void);
static void watch_present(void);
static void head_present(void);
static void vr_submit(void *);
static void thread_probe(void);
static int stereo_swallow_present(void *);
static int shot_req, snap_n, snap_req; static void wrist_hud_draw(void *, int); static void vrmenu_draw(void *); static void corpse_tick(void); static void shot_save(void *, const char *); static void snap_pose(void); static int stereo_pass_now(void);
static HRESULT WINAPI h_Present(void *d, void *a, void *b, void *c, void *e) {
    if (stereo_swallow_present(d)) return 0;
    if (stereo_pass_now() == 1) wrist_hud_draw(d, 1);
    vrmenu_draw(d);
    if (stereo_pass_now() != 0) corpse_tick();
    if (shot_req) {
        char nm[64];
        if (shot_req == 2) { wsprintfA(nm, "trace\\snap%02d_%c.bmp", snap_n, stereo_pass_now() == 1 ? 'R' : 'M'); snap_pose(); }
        else wsprintfA(nm, "trace\\shot_%c.bmp", stereo_pass_now() == 1 ? 'R' : 'M');
        shot_save(d, nm); shot_req = 0;
    }
    if (capturing) { P("Present frame %d\r\n", frame); flush(); CloseHandle(out); out = 0; capturing = 0; }
    frame++;
    /* debug (auto_snap = N): when the main-menu text (ps131) appears or vanishes, snapshot + trace the next frames */
    if (auto_snap > 0 && fe_ctx == 0xC && stereo_pass_now() != 0) {
        if ((fe_txt > 0) != (fe_txt_prev > 0) && auto_left <= 0) auto_left = 6;
        fe_txt_prev = fe_txt;
        if (auto_left > 0 && !shot_req && !capturing) {
            auto_left--; auto_snap--; snap_req = 1;
            char name[64]; wsprintfA(name, "trace\\auto_%d.txt", snap_n + 1);
            out = create(name); if (out != (HANDLE)-1) { capturing = 1; P("frame %d auto fe_txt %d\r\n", frame, fe_txt); }
        }
    }
    if (stereo_pass_now() != 0) fe_txt = 0;
    if (frame % 30 == 0 && exists("trace.now")) {
        char name[64]; del("trace.now");
        wsprintfA(name, "trace\\frame_%d.txt", nfile++);
        out = create(name); if (out != (HANDLE)-1) { capturing = 1; P("frame %d\r\n", frame); }
    }
    if (frame == 1800) {                       /* about 30 s in: which registers get uploaded how often */
        HANDLE h = create("trace\\hist.txt"); HANDLE keep = out; int kc = olen;
        if (h != (HANDLE)-1) {
            flush(); out = h;
            for (int i = 0; i < 256; i++) if (hist[i]) P("c%d %d\r\n", i, hist[i]);
            flush(); CloseHandle(h);
        }
        out = keep; (void)kc;
    }
    if (frame % 30 == 15 && exists("scan.now")) scan();
    if (frame % 30 == 10 && exists("shot.now")) { del("shot.now"); shot_req = 1; }
    if (snap_req) { snap_req = 0; shot_req = 2; snap_n++; }
    cam_present();
    watch_present();
    thread_probe();
    vr_submit(d);
    head_present();
    return o_Present(d, a, b, c, e);
}

/* ---- Camera::Apply probe (DS3 Steam build 10351566, FUN_00a81870, __fastcall cam in ECX) ----
 * Create cam.now next to the DLL: the next 3 frames of camera applications are written to trace/cams_<k>.txt
 * (camera pointer, caller return address, thread, projection fields +0x140..+0x170, eye position +0x70). */
__declspec(dllimport) void *WINAPI VirtualAlloc(void *, SIZE_T, DWORD, DWORD);
__declspec(dllimport) BOOL WINAPI VirtualFree(void *, SIZE_T, DWORD);
__declspec(dllimport) BOOL WINAPI FlushInstructionCache(HANDLE, const void *, SIZE_T);
__declspec(dllimport) HANDLE WINAPI GetCurrentProcess(void);
__declspec(dllimport) DWORD WINAPI GetCurrentThreadId(void);

#define CAM_APPLY 0x00a81870
static const unsigned char cam_pristine[7] = { 0x55, 0x8b, 0xec, 0x83, 0xec, 0x08, 0x56 };
void *cam_tramp;                                  /* original 7 bytes + jmp back; used from asm */
typedef struct { int frame; DWORD thread, cam, caller, f[13]; } CamRec;
static CamRec camrec[1024]; static volatile long ncam; static volatile int cam_frames; static int ncamfile, cam_status;

void __cdecl cam_record(DWORD cam, DWORD caller) {
    if (!cam_frames) return;
    long i = __sync_fetch_and_add(&ncam, 1);
    if (i >= 1024) return;
    CamRec *r = &camrec[i];
    r->frame = frame; r->thread = GetCurrentThreadId(); r->cam = cam; r->caller = caller;
    const DWORD *c = (const DWORD *)cam;
    for (int k = 0; k < 10; k++) r->f[k] = c[0x140 / 4 + k];      /* +0x140 .. +0x164 */
    r->f[10] = c[0x70 / 4]; r->f[11] = c[0x74 / 4]; r->f[12] = c[0x78 / 4];   /* eye = invView row 3 */
}

/* entry stub: save registers, record(ecx, return address), restore, run original prologue */
__attribute__((naked)) void cam_hook(void) {
    __asm__("pushal\n\t"
            "pushl 32(%esp)\n\t"            /* caller return address (above the 8 saved regs) */
            "pushl %ecx\n\t"
            "call _cam_record\n\t"
            "addl $8, %esp\n\t"
            "popal\n\t"
            "jmp *_cam_tramp");
}

static void install_cam_probe(void) {
    unsigned char *t = (unsigned char *)CAM_APPLY; DWORD old;
    for (int i = 0; i < 7; i++) if (t[i] != cam_pristine[i]) { cam_status = -1; return; }   /* different build: stay off */
    unsigned char *tr = VirtualAlloc(0, 4096, 0x3000, 0x40);
    if (!tr) { cam_status = -2; return; }
    for (int i = 0; i < 7; i++) tr[i] = t[i];
    tr[7] = 0xe9; *(DWORD *)(tr + 8) = (DWORD)(t + 7) - (DWORD)(tr + 12);
    cam_tramp = tr;
    VirtualProtect(t, 7, 0x40, &old);
    t[0] = 0xe9; *(DWORD *)(t + 1) = (DWORD)cam_hook - (DWORD)(t + 5); t[5] = 0x90; t[6] = 0x90;
    VirtualProtect(t, 7, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, 7);
    cam_status = 1;
}

static void cam_present(void) {
    if (cam_frames) {
        if (--cam_frames == 0) {
            char name[64]; wsprintfA(name, "trace\\cams_%d.txt", ncamfile++);
            HANDLE keep = out; flush(); out = create(name);
            if (out != (HANDLE)-1) {
                long n = ncam > 1024 ? 1024 : ncam;
                P("probe status %d records %d (dropped %d)\r\n", cam_status, n, ncam - n);
                for (long i = 0; i < n; i++) {
                    CamRec *r = &camrec[i];
                    P("f%d t%u cam %08x caller %08x type %u", r->frame, r->thread, r->cam, r->caller, r->f[0]);
                    for (int k = 1; k < 13; k++) P(" %08x", r->f[k]);
                    put("\r\n");
                }
                flush(); CloseHandle(out);
            }
            out = keep;
        }
    } else if (frame % 30 == 20 && exists("cam.now")) {
        del("cam.now");
        ncam = 0; cam_frames = 4;               /* this partial frame + 3 whole frames */
    }
}

#include "headpose.c"
#include "vr.c"
#include "vrsubmit.c"
#include "shot.c"
#include "vrinput.c"
#include "player.c"
#include "hpscan.c"
#include "arms.c"
#include "wristhud.c"
#include "stereo.c"
#include "handaim.c"
#include "menu3d.c"
#include "vrmenu.c"
static int stereo_pass_now(void) { return stereo_pass; }
static float vr_aspect_now(void) { return vr_aspect; }

/* ---- hardware write watchpoint ----
 * watch.now = text "<hex address>": DR0 is set (write, 4 bytes) on every thread; each hit records the faulting
 * EIP and a short EBP-chain stack. After 400 hits or 2 s, DR0 is cleared everywhere and trace/watch_<k>.txt
 * lists unique (eip, stack) combinations with counts. */
__declspec(dllimport) void *WINAPI AddVectoredExceptionHandler(DWORD, long (WINAPI *)(void *));
__declspec(dllimport) HANDLE WINAPI CreateToolhelp32Snapshot(DWORD, DWORD);
__declspec(dllimport) BOOL WINAPI Thread32First(HANDLE, void *);
__declspec(dllimport) BOOL WINAPI Thread32Next(HANDLE, void *);
__declspec(dllimport) HANDLE WINAPI OpenThread(DWORD, BOOL, DWORD);
__declspec(dllimport) DWORD WINAPI SuspendThread(HANDLE);
__declspec(dllimport) DWORD WINAPI ResumeThread(HANDLE);
__declspec(dllimport) BOOL WINAPI GetThreadContext(HANDLE, void *);
__declspec(dllimport) BOOL WINAPI SetThreadContext(HANDLE, void *);
__declspec(dllimport) DWORD WINAPI GetCurrentProcessId(void);

typedef struct { DWORD eip, stack[6], count, thread; } WatchHit;
static WatchHit whits[256]; static volatile long nwhit, wtotal; static int watching, watch_frames, nwatchfile, veh_on, wthreads;
static DWORD watch_addr; static int watch_rw; volatile int in_render;

static long WINAPI veh(void *ep) {
    DWORD *rec = ((DWORD **)ep)[0]; unsigned char *ctx = ((unsigned char **)ep)[1];
    if (rec[0] != 0x80000004) return 0;                      /* EXCEPTION_SINGLE_STEP */
    DWORD *dr6 = (DWORD *)(ctx + 0x14);
    if (!(*dr6 & 1)) return 0;
    *dr6 = 0;
    if (!watching) { *(DWORD *)(ctx + 0x18) &= ~3u; return -1; }   /* stray: disable DR0 on this thread */
    if (watch_rw) {   /* read mode: ignore rendering and our own code */
        DWORD e0 = *(DWORD *)(ctx + 0xb8);
        if (in_render || (e0 >= (DWORD)&veh - 0x40000 && e0 < (DWORD)&veh + 0x40000)) return -1;
    }
    __sync_fetch_and_add(&wtotal, 1);
    DWORD st[6] = {0}, ebp = *(DWORD *)(ctx + 0xb4), eip = *(DWORD *)(ctx + 0xb8);
    for (int i = 0; i < 6 && ebp > 0x10000 && ebp < 0x7fff0000; i++) {
        MBI m; if (!VirtualQuery((void *)ebp, &m, sizeof m) || m.State != 0x1000 || (m.Protect & 0x101)) break;
        st[i] = ((DWORD *)ebp)[1]; ebp = ((DWORD *)ebp)[0];
    }
    long n = nwhit;
    for (long i = 0; i < n; i++)
        if (whits[i].eip == eip && whits[i].stack[0] == st[0] && whits[i].stack[1] == st[1]) { whits[i].count++; return -1; }
    long i = __sync_fetch_and_add(&nwhit, 1);
    if (i < 256) { whits[i].eip = eip; for (int k = 0; k < 6; k++) whits[i].stack[k] = st[k]; whits[i].count = 1; whits[i].thread = GetCurrentThreadId(); }
    return -1;                                                /* EXCEPTION_CONTINUE_EXECUTION */
}

static void set_dr0_all(DWORD addr, int on) {
    DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(4 /*TH32CS_SNAPTHREAD*/, 0);
    if (snap == (HANDLE)-1) return;
    DWORD te[7] = { 28 }; wthreads = 0;                       /* THREADENTRY32: size, usage, tid, owner pid, ... */
    static unsigned char ctx[0x2cc];
    for (BOOL ok = Thread32First(snap, te); ok; ok = Thread32Next(snap, te)) {
        if (te[3] != pid) continue;
        HANDLE t = OpenThread(0x1a /* SUSPEND|GET|SET_CONTEXT */, 0, te[2]);
        if (!t) continue;
        int self = te[2] == me;
        if (!self) SuspendThread(t);
        for (int k = 0; k < 0x2cc; k++) ctx[k] = 0;
        *(DWORD *)ctx = 0x10010;                              /* CONTEXT_DEBUG_REGISTERS */
        if (GetThreadContext(t, ctx)) {
            DWORD *dr7 = (DWORD *)(ctx + 0x18);
            if (on) { *(DWORD *)(ctx + 4) = addr; *dr7 = (*dr7 & ~0x000f0003u) | 1u | ((watch_rw ? 3u : 1u) << 16) | (3u << 18); }
            else { *dr7 &= ~0x000f0003u; *(DWORD *)(ctx + 4) = 0; }
            if (SetThreadContext(t, ctx)) wthreads++;
        }
        if (!self) ResumeThread(t);
        CloseHandle(t);
    }
    CloseHandle(snap);
}

static void watch_present(void) {
    if (watching) {
        if (--watch_frames <= 0 || (!watch_rw && wtotal >= 400) || nwhit >= 250) {   /* read mode: run the full ~10 s */
            watching = 0; set_dr0_all(0, 0);
            char name[64]; wsprintfA(name, "trace\\watch_%d.txt", nwatchfile++);
            HANDLE keep = out; flush(); out = create(name);
            if (out != (HANDLE)-1) {
                long n = nwhit > 256 ? 256 : nwhit;
                P("watch %08x threads %d total hits %d unique %d\r\n", watch_addr, wthreads, wtotal, n);
                for (long i = 0; i < n; i++) {
                    P("eip %08x x%u t%u stack", whits[i].eip, whits[i].count, whits[i].thread);
                    for (int k = 0; k < 6; k++) P(" %08x", whits[i].stack[k]);
                    put("\r\n");
                }
                flush(); CloseHandle(out);
            }
            out = keep;
        }
    } else if (frame % 30 == 25 && exists("watch.now")) {
        char p[300], buf[16] = {0}; DWORD got = 0;
        path(p, "watch.now");
        HANDLE f = CreateFileA(p, 0x80000000, 1, 0, 3, 0x80, 0);
        if (f == (HANDLE)-1) return;
        ReadFile(f, buf, 15, &got, 0); CloseHandle(f); del("watch.now");
        int rw = 0, rel = 0; char *bp = buf; if (*bp == 'r') { rw = 1; bp++; }
        if (*bp == 'B') { rel = 1; bp++; }     /* "rB30" = offset 0x30 into the local player's aim struct [player+0x890]+0xC0 */
        DWORD a = 0; for (int i = 0; bp[i]; i++) { char *buf = bp; char c = buf[i]; int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (v < 0) break; a = a * 16 + v; }
        if (rel) {
            DWORD pl = local_player, obj;
            if (!pl || !readable(pl + 0x890, 4) || !(obj = *(DWORD *)(pl + 0x890))) return;
            a += obj + 0xc0;
        }
        if (!a) return;
        if (!veh_on) { AddVectoredExceptionHandler(1, veh); veh_on = 1; }
        watch_addr = a; watch_rw = rw; nwhit = 0; wtotal = 0; watch_frames = rw ? 600 : 120; watching = 1;
        set_dr0_all(a, 1);
    }
}

/* IDirect3D9::CreateDevice (slot 16) */
#include "crashlog.c"

/* one-shot: which thread presents and which game code is on the stack at Present */
static DWORD present_thread;
static void thread_probe(void) {
    present_thread = GetCurrentThreadId();
    if (frame != 900) return;
    DWORD *sp = (DWORD *)__builtin_frame_address(0);
    HANDLE keep = out; flush(); out = create("trace\\threads.txt");
    if (out == (HANDLE)-1) { out = keep; return; }
    char line[120];
    wsprintfA(line, "present thread %u, head_post thread %u\r\nstack return candidates in game .text:\r\n", present_thread, post_thread); put(line);
    for (int i = 0; i < 1500; i++) {
        DWORD v = sp[i];
        if (v > 0x401000 && v < 0xd1c000) {
            unsigned char *c = (unsigned char *)v;
            if (c[-5] == 0xe8) { wsprintfA(line, "  [+%x] %08x call-> %08x\r\n", i * 4, v, v + *(int *)(v - 4)); put(line); }
            else if (c[-2] == 0xff || c[-3] == 0xff || c[-6] == 0xff) { wsprintfA(line, "  [+%x] %08x (indirect)\r\n", i * 4, v); put(line); }
        }
    }
    flush(); CloseHandle(out); out = keep;
}

/* D3DPRESENT_PARAMETERS (dwords): 0/1 backbuffer w/h, 8 Windowed, 12 FullScreen_RefreshRateInHz, 13 PresentationInterval.
 * The headset paces the frames (WaitGetPoses), so the monitor shouldn't: unlock_fps presents immediately (no vsync),
 * force_windowed runs borderless windowed so the resolution isn't tied to a monitor mode and its refresh rate. */
static void pp_adjust(DWORD *pp) {
    read_ini();
    if (!pp) return;
    if (force_windowed) { pp[8] = 1; pp[12] = 0; }
    if (unlock_fps) pp[13] = 0x80000000;   /* D3DPRESENT_INTERVAL_IMMEDIATE */
}
static HRESULT (WINAPI *o_Reset)(void *, DWORD *);
static int reset_count; static HRESULT reset_last;
static HRESULT WINAPI h_Reset(void *d, DWORD *pp) {
    sub_release();
    pp_adjust(pp);
    HRESULT r = o_Reset(d, pp);
    reset_count++; reset_last = r;
    if (r >= 0) { ui_bb_w = pp[0]; ui_bb_h = pp[1]; }
    char m[160]; wsprintfA(m, "Reset #%d hr=%08x backbuffer %ux%u windowed %u\r\n", reset_count, (DWORD)r, pp[0], pp[1], pp[8]);
    vr_log(m);
    return r;
}

static HRESULT (WINAPI *o_CreateDevice)(void *, UINT, int, void *, DWORD, DWORD *, void **);
static HRESULT WINAPI h_CreateDevice(void *self, UINT ad, int type, void *wnd, DWORD flags, DWORD *pp, void **dev) {
    pp_adjust(pp);
    HRESULT r = o_CreateDevice(self, ad, type, wnd, flags, pp, dev);
    if (r >= 0) { ui_bb_w = pp[0]; ui_bb_h = pp[1]; }
    HANDLE f = create("trace\\device.txt");
    if (f != (HANDLE)-1) {
        HANDLE keep = out; out = f;
        P("CreateDevice hr=%08x flags=%08x backbuffer %ux%u fmt %u count %u msaa %u swap %u windowed %u depthfmt %u autodepth %u refresh %u interval %08x\r\n",
          r, flags, pp[0], pp[1], pp[2], pp[3], pp[4], pp[6], pp[8], pp[10], pp[9], pp[12], pp[13]);
        flush(); CloseHandle(f); out = keep;
    }
    if (r >= 0 && dev && *dev) {
        void **vt = *(void ***)*dev;
        patch(vt, 16, h_Reset, (void **)&o_Reset);
        patch(vt, 17, h_Present, (void **)&o_Present);
        patch(vt, 37, h_SetRT, (void **)&o_SetRT);
        patch(vt, 41, h_BeginScene, (void **)&o_BeginScene);
        patch(vt, 42, h_EndScene, (void **)&o_EndScene);
        patch(vt, 43, h_Clear, (void **)&o_Clear);
        patch(vt, 47, h_SetViewport, (void **)&o_SetViewport);
        patch(vt, 81, h_DP, (void **)&o_DP);
        patch(vt, 82, h_DIP, (void **)&o_DIP);
        patch(vt, 91, h_CreateVS, (void **)&o_CreateVS);
        patch(vt, 92, h_SetVS, (void **)&o_SetVS);
        patch(vt, 94, h_SetVSConstF, (void **)&o_SetVSConstF);
        patch(vt, 106, h_CreatePS, (void **)&o_CreatePS);
        patch(vt, 107, h_SetPS, (void **)&o_SetPS);
        patch(vt, 109, h_SetPSConstF, (void **)&o_SetPSConstF);
    }
    return r;
}

__declspec(dllexport) void *WINAPI Direct3DCreate9(DWORD v) {
    void *(WINAPI *f)(DWORD) = real_fn("Direct3DCreate9");
    void *d3d = f ? f(v) : 0;
    if (d3d) { char p[300]; path(p, "trace"); CreateDirectoryA(p, 0); crash_install(); patch(*(void ***)d3d, 16, h_CreateDevice, (void **)&o_CreateDevice);
        if (!cam_status) install_cam_probe();
        if (!head_status) install_head_hook();
        /* corpse hook disabled: raising the limit corrupts the heap */
        if (!render_status) install_render_hook(); if (!look_status) install_look_hook(); if (!wpn_status) install_wpn_hook(); if (!stasis_status) install_stasis_hook(); if (!tk_status) install_tk_hooks(); if (!rig_status) install_rig_hook(); }
    return d3d;
}
__declspec(dllexport) long WINAPI Direct3DCreate9Ex(DWORD v, void **o) {
    long (WINAPI *f)(DWORD, void **) = real_fn("Direct3DCreate9Ex");
    return f ? f(v, o) : 0x80004005;
}
#define FWD(name) static void *p_##name; __attribute__((naked)) void name(void) { \
    __asm__("call _resolve_" #name "\n\tjmp *%eax"); } \
    void *resolve_##name(void) { if (!p_##name) p_##name = real_fn(#name); return p_##name; }
FWD(D3DPERF_BeginEvent) FWD(D3DPERF_EndEvent) FWD(D3DPERF_GetStatus) FWD(D3DPERF_QueryRepeatFrame)
FWD(D3DPERF_SetMarker) FWD(D3DPERF_SetOptions) FWD(D3DPERF_SetRegion) FWD(DebugSetLevel) FWD(DebugSetMute)
FWD(Direct3DShaderValidatorCreate9) FWD(PSGPError) FWD(PSGPSampleTexture) FWD(Direct3D9EnableMaximizedWindowedModeShim)

BOOL WINAPI DllMain(HMODULE h, DWORD reason, void *r) {
    if (reason == 1) { DisableThreadLibraryCalls(h); GetModuleFileNameA(h, dir, 260); }
    return 1;
}
