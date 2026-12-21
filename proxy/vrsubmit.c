/* Frame submission to OpenVR through DXVK's D3D9 Vulkan interop. #included by ds3trace.c after vr.c.
 * Step 1 (mono): each Present, copy the finished backbuffer into our own render-target texture and submit
 * that Vulkan image to both eyes. xrizer only starts a real (tracked) OpenXR session once frames arrive.
 * D3D9 vtable slots: device 18 GetBackBuffer, 23 CreateTexture, 34 StretchRect; texture 18 GetSurfaceLevel;
 * surface 12 GetDesc. Interop device (QI from the device): 3 GetVulkanHandles, 4 GetSubmissionQueue,
 * 5 TransitionTextureLayout, 6 FlushRenderingCommands, 7 LockSubmissionQueue, 8 ReleaseSubmissionQueue.
 * Interop texture (QI from the texture): 3 GetVulkanImageInfo. */

typedef struct { DWORD a; unsigned short b, c; unsigned char d[8]; } GUID_;
static const GUID_ IID_InteropDevice  = { 0x2eaa4b89, 0x0107, 0x4bdb, { 0x87, 0xf7, 0x0f, 0x54, 0x1c, 0x49, 0x3c, 0xe0 } };
static const GUID_ IID_InteropTexture = { 0xd56344f5, 0x8d35, 0x46fd, { 0x80, 0x6d, 0x94, 0xc3, 0x51, 0xb4, 0x72, 0xc1 } };

#define VFN(obj, slot) ((*(void ***)(obj))[slot])
typedef HRESULT (WINAPI *QI_t)(void *, const GUID_ *, void **);
typedef unsigned long (WINAPI *Rel_t)(void *);

static void *sub_dev, *sub_interop, *sub_tex[2], *sub_surf[2], *sub_itex[2];
static UINT sub_w, sub_h;
static int sub_state, sub_fill, sub_mirror;

static int stereo_pass = -1;         /* set by stereo.c: -1 not in a stereo frame, 0 left pass, 1 right pass */                 /* 0 not set up, 1 ready, <0 failed */
static uint64_t sub_image[2]; static int sub_layout[2];
static VRVulkanTextureData_t sub_vk[2];
static int sub_have[2];   /* eye texture has been written at least once */
static unsigned char sub_ci[128];      /* VkImageCreateInfo */

static void sub_fail(int code, const char *what, HRESULT hr) {
    char m[160]; sub_state = code; wsprintfA(m, "submit setup failed at %s hr=%08x\r\n", what, (DWORD)hr); vr_log(m);
}

static void sub_setup(void *dev) {
    HRESULT hr; void *bb = 0;
    sub_dev = dev;
    hr = ((QI_t)VFN(dev, 0))(dev, &IID_InteropDevice, &sub_interop);
    if (hr < 0 || !sub_interop) { sub_fail(-1, "QI ID3D9VkInteropDevice", hr); return; }
    hr = ((HRESULT (WINAPI *)(void *, UINT, UINT, int, void **))VFN(dev, 18))(dev, 0, 0, 0, &bb);
    if (hr < 0) { sub_fail(-2, "GetBackBuffer", hr); return; }
    DWORD desc[8];
    ((HRESULT (WINAPI *)(void *, DWORD *))VFN(bb, 12))(bb, desc);
    ((Rel_t)VFN(bb, 2))(bb);
    sub_w = desc[6]; sub_h = desc[7];
    void *inst = 0, *phys = 0, *vdev = 0, *queue = 0; uint32_t qi = 0, qfam = 0;
    ((void (WINAPI *)(void *, void **, void **, void **))VFN(sub_interop, 3))(sub_interop, &inst, &phys, &vdev);
    ((void (WINAPI *)(void *, void **, uint32_t *, uint32_t *))VFN(sub_interop, 4))(sub_interop, &queue, &qi, &qfam);
    for (int e = 0; e < 2; e++) {
        hr = ((HRESULT (WINAPI *)(void *, UINT, UINT, UINT, DWORD, int, int, void **, void *))VFN(dev, 23))
             (dev, sub_w, sub_h, 1, 1 /*RENDERTARGET*/, 32 /*A8B8G8R8 = VK R8G8B8A8; BGRA showed black*/, 0 /*DEFAULT*/, &sub_tex[e], 0);
        if (hr < 0) { sub_fail(-3, "CreateTexture", hr); return; }
        ((HRESULT (WINAPI *)(void *, UINT, void **))VFN(sub_tex[e], 18))(sub_tex[e], 0, &sub_surf[e]);
        hr = ((QI_t)VFN(sub_tex[e], 0))(sub_tex[e], &IID_InteropTexture, &sub_itex[e]);
        if (hr < 0 || !sub_itex[e]) { sub_fail(-4, "QI ID3D9VkInteropTexture", hr); return; }
        *(DWORD *)sub_ci = 14;   /* VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO */
        hr = ((HRESULT (WINAPI *)(void *, uint64_t *, int *, void *))VFN(sub_itex[e], 3))(sub_itex[e], &sub_image[e], &sub_layout[e], sub_ci);
        if (hr < 0) { sub_fail(-5, "GetVulkanImageInfo", hr); return; }
        VRVulkanTextureData_t *v = &sub_vk[e];
        v->m_nImage = sub_image[e];
        v->m_pDevice = vdev; v->m_pPhysicalDevice = phys; v->m_pInstance = inst; v->m_pQueue = queue;
        v->m_nQueueFamilyIndex = qfam; v->m_nWidth = sub_w; v->m_nHeight = sub_h;
        v->m_nFormat = *(DWORD *)(sub_ci + 16); v->m_nSampleCount = 1;
    }
    char m[200];
    wsprintfA(m, "submit ready %ux%u vkformat %u layout %d image %08x%08x queue family %u\r\n", sub_w, sub_h,
              sub_vk[0].m_nFormat, sub_layout[0], (DWORD)(sub_image[0] >> 32), (DWORD)sub_image[0], qfam);
    vr_log(m);
    sub_state = 1;
}

static void sub_transition(int e, int from, int to) {
    DWORD range[5] = { 1 /*COLOR*/, 0, 1, 0, 1 };
    ((void (WINAPI *)(void *, void *, const void *, int, int))VFN(sub_interop, 5))(sub_interop, sub_itex[e], range, from, to);
}

/* called from Present, before the original Present and before vr_frame() */
static void vr_submit(void *dev) {
    if (vr_state != 1) return;
    if (sub_state == 0) sub_setup(dev);
    if (sub_state != 1) return;
    int st = (stereo_pass == 1);         /* second pass of a same-frame stereo render: texture 0 already holds eye 0 */
    if (st && (left_frame != render_seq || left_presents != 1)) { st = 0; pair_bad++; }   /* left image not from this frame's pass 0 (loading/menu flow) -> screen */
    int eye = st ? 1 : (cur_eye ^ swap_eyes);
    int stale = frame - eye_frame > 2 || (stereo_mode && !st);   /* stereo mode but no stereo render this frame -> screen */
    if (!st && (vr_flat || head_test || stale)) eye = 0;
    /* short gaps in the stereo render (main-menu screen changes): keep showing the last stereo pair for up to
     * stale_hold frames instead of dropping to the small floating screen for a moment. Not while paused. */
    static int last_st = -100000;
    if (st) last_st = frame;
    int hold = !st && stale && !vr_flat && !head_test && !sub_fill && frame - last_st <= stale_hold && sub_have[0] && sub_have[1] && !game_paused();
    if (hold) { stale_held++; goto submit; }
    void *bb = 0;
    if (((HRESULT (WINAPI *)(void *, UINT, UINT, int, void **))VFN(dev, 18))(dev, 0, 0, 0, &bb) < 0) return;
    if (frame % 30 == 5) sub_fill = exists("fill.on");
    if (sub_fill)   /* diagnostic: solid colour per eye instead of the game frame */
        ((HRESULT (WINAPI *)(void *, void *, void *, DWORD))VFN(dev, 35))(dev, sub_surf[eye], 0, eye ? 0xffff00ff : 0xff00ff00);
    else if (!st && (stale || vr_flat)) {
        /* menus / loading / flat mode: centred virtual screen (~60% of the eye's view) on black, same in both eyes */
        /* keep the image's true aspect: the eye texture spans vr_aspect in tangent space, the image is sub_w/sub_h */
        /* image aspect = the backbuffer's (IDirect3DSurface9::GetDesc, vtable 12: Width/Height at DWORD 6/7) */
        DWORD dsc[8] = { 0 }; float A = 16.0f / 9.0f;
        if (((HRESULT (WINAPI *)(void *, DWORD *))VFN(bb, 12))(bb, dsc) >= 0 && dsc[6] && dsc[7]) A = (float)dsc[6] / dsc[7];
        float fw = flat_size, fh = fw * (vr_aspect > 0.1f ? vr_aspect : 1) / A;
        if (fh > 0.9f) { fw *= 0.9f / fh; fh = 0.9f; }
        long r[4] = { (long)(sub_w * (1 - fw) / 2), (long)(sub_h * (1 - fh) / 2), (long)(sub_w * (1 + fw) / 2), (long)(sub_h * (1 + fh) / 2) };
        ((HRESULT (WINAPI *)(void *, void *, void *, DWORD))VFN(dev, 35))(dev, sub_surf[eye], 0, 0xff000000);
        ((HRESULT (WINAPI *)(void *, void *, void *, void *, void *, int))VFN(dev, 34))(dev, bb, 0, sub_surf[eye], r, 2);
    } else
        ((HRESULT (WINAPI *)(void *, void *, void *, void *, void *, int))VFN(dev, 34))(dev, bb, 0, sub_surf[eye], 0, 2 /*LINEAR*/);
    ((Rel_t)VFN(bb, 2))(bb);
    sub_have[eye] = 1;
    /* paused / menus: the game camera isn't updated, so there's no per-eye image this frame -> same image to both eyes */
    int flat;
    flat = !st && (vr_flat || head_test || stale || !sub_have[eye ^ 1]);
submit:
    if (hold) { flat = 0; st = 1; }
    for (int e = 0; e < 2; e++) sub_transition(e, sub_layout[e], 6 /*TRANSFER_SRC_OPTIMAL*/);
    ((void (WINAPI *)(void *))VFN(sub_interop, 6))(sub_interop);       /* FlushRenderingCommands */
    ((void (WINAPI *)(void *))VFN(sub_interop, 7))(sub_interop);       /* LockSubmissionQueue */
    int err = 0;
    for (int e = 0; e < 2; e++) {
        int src = flat ? eye : (st ? (e ^ swap_eyes) : e);
        Texture_t t = { &sub_vk[src], ETextureType_TextureType_Vulkan, EColorSpace_ColorSpace_Gamma };
        VRTextureBounds_t full = { 0, 0, 1, 1 };
        /* always crop per eye: the same pixel then maps to the same direction in both eyes (flat images sit at infinity
         * instead of ~17 cm away and doubled, as with full bounds on the Quest's off-centre lenses) */
        int r = vrcomp->Submit(e, &t, &eye_bounds[e], EVRSubmitFlags_Submit_Default);
        if (r) err = r;
    }
    ((void (WINAPI *)(void *))VFN(sub_interop, 8))(sub_interop);       /* ReleaseSubmissionQueue */
    for (int e = 0; e < 2; e++) sub_transition(e, 6, sub_layout[e]);
    if (err) sub_err = err; else sub_count++;
}

/* D3D9 Reset fails while D3DPOOL_DEFAULT resources exist, so drop ours first; vr_submit recreates them. */
static void sub_release(void) {
    for (int e = 0; e < 2; e++) {
        if (sub_itex[e]) { ((Rel_t)VFN(sub_itex[e], 2))(sub_itex[e]); sub_itex[e] = 0; }
        if (sub_surf[e]) { ((Rel_t)VFN(sub_surf[e], 2))(sub_surf[e]); sub_surf[e] = 0; }
        if (sub_tex[e])  { ((Rel_t)VFN(sub_tex[e], 2))(sub_tex[e]);  sub_tex[e] = 0; }
        sub_have[e] = 0;
    }
    if (sub_interop) { ((Rel_t)VFN(sub_interop, 2))(sub_interop); sub_interop = 0; }
    if (sub_state == 1) sub_state = 0;
}
