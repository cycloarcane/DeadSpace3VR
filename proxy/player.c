/* Player-entity probe (first person groundwork). Triggered by the file probe.now; runs once on the game thread in
 * head_post. Walks pointers from the CameraView object and its per-camera instance blocks (0x350 bytes each) up to
 * depth 3, collects "entities": objects whose vtable (in .rdata) has >= 234 code pointers (slot 0x3A4 = the
 * animation-component getter used by FUN_0047cb50). For each, calls the same API FUN_0047cb50 uses:
 *   anim = ent->vf[0x3A4/4]();  anim->vf[0x98/4](&bone, "m_neck2");  anim->vf[0xA8/4](&out, &bone);
 * and logs the neck position and its distance to the game camera. Output: trace/player_probe.txt.
 * #included by ds3trace.c after headpose.c / vr.c. */

#define TEXT_LO 0x00401000u
#define TEXT_HI 0x00d1b0b5u
#define RDATA_LO 0x00d1c000u
#define RDATA_HI 0x00ea4fe4u
#define NECK_NAME ((const char *)0x00d1fbcc)   /* "m_neck2" */


static DWORD rc_lo, rc_hi;   /* cached readable region */
static int readable(DWORD p, DWORD n) {
    if (p < 0x10000 || p > 0x7fff0000) return 0;
    if (p >= rc_lo && p + n <= rc_hi) return 1;
    MBI m;
    if (!VirtualQuery((void *)p, &m, sizeof m)) return 0;
    if (m.State != 0x1000 || (m.Protect & 0x101) || !(m.Protect & 0xee)) { rc_lo = rc_hi = 0; return 0; }   /* committed, not NOACCESS/GUARD */
    DWORD end = (DWORD)m.BaseAddress + (DWORD)m.RegionSize;
    rc_lo = (DWORD)m.BaseAddress; rc_hi = end;
    return p + n <= end;
}

static int is_entity(DWORD o) {
    if (!readable(o, 8)) return 0;
    DWORD vt = *(DWORD *)o;
    if (vt < RDATA_LO || vt >= RDATA_HI || !readable(vt, 0x3a8)) return 0;
    for (int i = 0; i <= 0x3a4 / 4; i++) { DWORD f = ((DWORD *)vt)[i]; if (f < TEXT_LO || f >= TEXT_HI) return 0; }
    return 1;
}

typedef DWORD (__thiscall *vf_get_t)(void *);
typedef DWORD (__thiscall *vf_find_t)(void *, DWORD *, const char *);
typedef DWORD (__thiscall *vf_xf_t)(void *, float *, DWORD *);

static DWORD probe_ents[256], probe_from[256]; static int probe_n;
static DWORD probe_seen[65536]; static int probe_seen_n;

static int seen(DWORD p) {   /* open-addressing hash set, 64k slots */
    DWORD h = (p >> 2) * 2654435761u;
    for (int k = 0; k < 65536; k++) {
        DWORD i = (h + k) & 65535;
        if (probe_seen[i] == p) return 1;
        if (!probe_seen[i]) { if (probe_seen_n < 60000) { probe_seen[i] = p; probe_seen_n++; } return 0; }
    }
    return 0;
}

static void walk(DWORD obj, int depth, DWORD span) {
    if (depth > 3 || probe_n >= 256 || !readable(obj, span)) return;
    for (DWORD off = 0; off < span; off += 4) {
        DWORD v = *(DWORD *)(obj + off);
        if (v < 0x10000 || (v >= 0x400000 && v < 0x1800000) || (v & 3)) continue;   /* skip image addresses */
        if (seen(v)) continue;
        if (is_entity(v)) { if (probe_n < 256) { probe_from[probe_n] = obj + off; probe_ents[probe_n++] = v; } }
        else walk(v, depth + 1, 0x200);
    }
}

/* FUN_00436170(i) = GetLocalPlayer(i) (cdecl): players[i]->vf[3](), validated; entity world position at +0x100.
 * Found via the Lua bindings GetPlayerDistanceTo/GetDoorStateData. */
#define GET_LOCAL_PLAYER 0x00436170
static DWORD get_player(void) { return ((DWORD (__cdecl *)(int))GET_LOCAL_PLAYER)(0); }

static DWORD neck_anim, neck_bone; static int neck_ok;
/* neck bone world position through the entity animation API used by FUN_0047cb50 */
static int neck_pos(DWORD p, float *out) {
    if (!is_entity(p)) return 0;
    DWORD vt = *(DWORD *)p;
    DWORD anim = ((vf_get_t)((DWORD *)vt)[0x3a4 / 4])((void *)p);
    if (!readable(anim, 8)) return 0;
    DWORD avt = *(DWORD *)anim;
    if (avt < RDATA_LO || avt >= RDATA_HI || !readable(avt, 0xac)) return 0;
    if (anim != neck_anim) { neck_bone = 0; ((vf_find_t)((DWORD *)avt)[0x98 / 4])((void *)anim, &neck_bone, NECK_NAME); neck_anim = anim; }
    float xf[16] = { 0 };
    ((vf_xf_t)((DWORD *)avt)[0xa8 / 4])((void *)anim, xf, &neck_bone);
    out[0] = xf[0]; out[1] = xf[1]; out[2] = xf[2];
    return 1;
}

static char *fmtv(char *o, const char *tag, const float *v, int n) {
    o += wsprintfA(o, "%s", tag); for (int i = 0; i < n; i++) o = fmtf(o, v[i]); o += wsprintfA(o, "\r\n"); return o;
}

static void player_probe(DWORD camview) {
    (void)camview;
    HANDLE keep = out; flush(); out = create("trace\\player_probe.txt");
    if (out == (HANDLE)-1) { out = keep; return; }
    static char b[2000]; char *o = b;
    DWORD p = get_player();
    o += wsprintfA(o, "frame %d player %08x\r\n", frame, p);
    if (p && readable(p, 0x200)) {
        DWORD vt = *(DWORD *)p;
        o += wsprintfA(o, "vt %08x is_entity %d vf3a4 %08x\r\n", vt, is_entity(p), is_entity(p) ? ((DWORD *)vt)[0x3a4 / 4] : 0);
        o = fmtv(o, "pos+100: ", (float *)(p + 0x100), 4);
        o = fmtv(o, "m+c0 r0: ", (float *)(p + 0xc0), 4); o = fmtv(o, "m+c0 r1: ", (float *)(p + 0xd0), 4);
        o = fmtv(o, "m+c0 r2: ", (float *)(p + 0xe0), 4); o = fmtv(o, "m+c0 r3: ", (float *)(p + 0xf0), 4);
    }
    float *cw = base_world;
    o = fmtv(o, "cam r0: ", cw, 4); o = fmtv(o, "cam r1: ", cw + 4, 4); o = fmtv(o, "cam r2: ", cw + 8, 4); o = fmtv(o, "cam r3: ", cw + 12, 4);
    put(b); flush();
    if (probe_call && p) {
        float n[3];
        int ok = neck_pos(p, n);
        o = b; o += wsprintfA(o, "neck api ok %d bone %08x anim %08x: ", ok, neck_bone, neck_anim); o = fmtv(o, "", n, 3);
        put(b); neck_ok = ok;
    }
    flush(); CloseHandle(out); out = keep;
}

/* First person: replace the game camera's base transform with a level, yaw-only frame at Isaac's neck (or, as a
 * fallback, at the entity position + fp_height). Head tracking is applied on top by cam_set_eye. Assumes Y-up. */
static float fp_height = 1.62f, fp_fwd = 0.25f, fp_rise = 0.10f;
static void fp_adjust(float *w) {
    DWORD p = get_player();
    if (!p || !readable(p, 0x110)) return;
    float pos[3];
    if (fp_mode == 2 && neck_ok && neck_pos(p, pos)) pos[1] += fp_rise;
    else { float *q = (float *)(p + 0x100); pos[0] = q[0]; pos[1] = q[1] + fp_height; pos[2] = q[2]; }
    float fx = w[8], fz = w[10], l = sqrtf_(fx * fx + fz * fz);
    if (l < 1e-3f) return;
    fx /= l; fz /= l;
    float lx = fz, lz = -fx;                                  /* horizontal side axis, sign matched to the game's row 0 */
    if (lx * w[0] + lz * w[2] < 0) { lx = -lx; lz = -lz; }
    w[0] = lx; w[1] = 0; w[2] = lz; w[3] = 0;
    w[4] = 0;  w[5] = 1; w[6] = 0;  w[7] = 0;
    w[8] = fx; w[9] = 0; w[10] = fz; w[11] = 0;
    w[12] = pos[0] + fx * fp_fwd; w[13] = pos[1]; w[14] = pos[2] + fz * fp_fwd; w[15] = 1;
}
