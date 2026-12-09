/* Screenshots: create trace/../shot.now -> the next stereo frame saves each eye's backbuffer (half size, 32-bit BMP)
 * as trace/shot_L.bmp / shot_R.bmp (mono frames: shot_M.bmp). #included by ds3trace.c after vrsubmit.c. */
static void shot_save(void *dev, const char *name) {
    void *bb = 0, *sys = 0;
    if (((HRESULT (WINAPI *)(void *, UINT, UINT, int, void **))VFN(dev, 18))(dev, 0, 0, 0, &bb) < 0) return;
    DWORD dsc[8] = { 0 };
    ((HRESULT (WINAPI *)(void *, DWORD *))VFN(bb, 12))(bb, dsc);
    UINT w = dsc[6], h = dsc[7], fmt = dsc[0];
    if (w && h && ((HRESULT (WINAPI *)(void *, UINT, UINT, DWORD, DWORD, void **, void *))VFN(dev, 36))(dev, w, h, fmt, 2, &sys, 0) >= 0) {
        if (((HRESULT (WINAPI *)(void *, void *, void *))VFN(dev, 32))(dev, bb, sys) >= 0) {
            struct { int pitch; unsigned char *bits; } lr;
            if (((HRESULT (WINAPI *)(void *, void *, void *, DWORD))VFN(sys, 13))(sys, &lr, 0, 0x10) >= 0) {
                UINT ow = w / 2, oh = h / 2;
                HANDLE f = create(name);
                if (f != (HANDLE)-1) {
                    unsigned char hd[54] = { 'B', 'M' }; DWORD wr;
                    DWORD sz = 54 + ow * oh * 4;
                    *(DWORD *)(hd + 2) = sz; *(DWORD *)(hd + 10) = 54; *(DWORD *)(hd + 14) = 40;
                    *(int *)(hd + 18) = ow; *(int *)(hd + 22) = -(int)oh; *(unsigned short *)(hd + 26) = 1; *(unsigned short *)(hd + 28) = 32;
                    WriteFile(f, hd, 54, &wr, 0);
                    DWORD *row = VirtualAlloc(0, ow * 4, 0x3000, 4);
                    if (row) {
                        for (UINT y = 0; y < oh; y++) {
                            DWORD *src = (DWORD *)(lr.bits + (2 * y) * lr.pitch);
                            for (UINT x = 0; x < ow; x++) row[x] = src[2 * x] | 0xff000000;
                            WriteFile(f, row, ow * 4, &wr, 0);
                        }
                        VirtualFree(row, 0, 0x8000);
                    }
                    CloseHandle(f);
                }
                ((HRESULT (WINAPI *)(void *))VFN(sys, 14))(sys);
            }
        }
        ((Rel_t)VFN(sys, 2))(sys);
    }
    ((Rel_t)VFN(bb, 2))(bb);
}

/* copy the current pose.txt status next to a numbered snapshot */
static void snap_pose(void) {
    char src[300], buf[2048]; DWORD got = 0, w;
    path(src, "trace\\pose.txt");
    HANDLE f = CreateFileA(src, 0x80000000, 1, 0, 3, 0x80, 0);
    if (f == (HANDLE)-1) return;
    ReadFile(f, buf, sizeof buf, &got, 0); CloseHandle(f);
    char nm[64]; wsprintfA(nm, "trace\\snap%02d.txt", snap_n);
    HANDLE o = create(nm); if (o == (HANDLE)-1) return;
    WriteFile(o, buf, got, &w, 0); CloseHandle(o);
}
