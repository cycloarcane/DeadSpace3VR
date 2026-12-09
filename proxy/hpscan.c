/* Health / stasis discovery: every 15 frames snapshot the local player's struct (0x6000 B) as floats and log offsets
 * whose value changed after being stable for >= 4 snapshots (filters animation/physics noise). Take damage, heal,
 * use stasis -> trace/hpscan.txt shows the candidates. Runs while trace/hpscan.on exists or vr.ini hpscan = 1. */
#define HPS_N (0x6000 / 4)
static float hps_prev[HPS_N]; static unsigned char hps_stable[HPS_N];
static int hps_have, hps_lines; static DWORD hps_pl; static HANDLE hps_f = (HANDLE)-1;
static void hpscan_tick(void) {
    if (!hps_on || !local_player || frame % 15) return;
    DWORD pl = local_player;
    if (!readable(pl, 0x6000)) return;
    const float *cur = (const float *)pl;
    if (pl != hps_pl) { hps_pl = pl; hps_have = 0; }
    if (hps_f == (HANDLE)-1) hps_f = create("trace\\hpscan.txt");
    for (int i = 0; i < HPS_N; i++) {
        float v = cur[i], o = hps_prev[i];
        DWORD bits = ((const DWORD *)cur)[i];
        int plausible = (bits & 0x7f800000) != 0x7f800000 && v >= 0 && v <= 5000 && (v == 0 || v > 1e-3f);
        int isint = bits <= 100000, ob = *(DWORD *)&o;
        if (hps_have && v != o) {
            if (hps_stable[i] >= 4 && (plausible || isint) && hps_lines < 60000 && hps_f != (HANDLE)-1) {
                char line[120]; DWORD w;
                int l = isint && ob <= 100000 ? wsprintfA(line, "frame %d off %04x int old %d new %d\r\n", frame, i * 4, ob, bits)
                                              : wsprintfA(line, "frame %d off %04x old %d new %d (x1000)\r\n", frame, i * 4, (int)(o * 1000), (int)(v * 1000));
                WriteFile(hps_f, line, l, &w, 0); hps_lines++;
            }
            hps_stable[i] = 0;
        } else if (hps_stable[i] < 255) hps_stable[i]++;
        hps_prev[i] = v;
    }
    hps_have = 1;
}

/* v2: also follow the pointers stored in the player struct (components: health, stasis module, RIG ...) and watch the
 * first 0x200 bytes of up to 256 pointees the same way. Logged as "ptr @<player offset> +<offset>". */
#define HP2_P 256
#define HP2_N (0x200 / 4)
static DWORD hp2_ptr[HP2_P], hp2_from[HP2_P]; static int hp2_np; static DWORD hp2_pl;
static float hp2_prev[HP2_P][HP2_N]; static unsigned char hp2_stable[HP2_P][HP2_N]; static int hp2_have;
static void hpscan2_tick(void) {
    if (!hps_on || !local_player || frame % 15 != 7) return;
    DWORD pl = local_player;
    if (!readable(pl, 0x6000)) return;
    if (pl != hp2_pl) {
        hp2_pl = pl; hp2_np = 0; hp2_have = 0;
        for (DWORD o = 0; o < 0x6000 && hp2_np < HP2_P; o += 4) {
            DWORD v = *(DWORD *)(pl + o);
            if (v < 0x01000000 || v > 0x7fff0000 || (v & 3) || v == pl) continue;
            int dup = 0; for (int i = 0; i < hp2_np; i++) if (hp2_ptr[i] == v) { dup = 1; break; }
            if (dup || !readable(v, 0x200)) continue;
            hp2_ptr[hp2_np] = v; hp2_from[hp2_np] = o; hp2_np++;
        }
    }
    if (hps_f == (HANDLE)-1) hps_f = create("trace\\hpscan.txt");
    for (int p = 0; p < hp2_np; p++) {
        if (!readable(hp2_ptr[p], 0x200)) continue;
        const float *cur = (const float *)hp2_ptr[p];
        for (int i = 0; i < HP2_N; i++) {
            float v = cur[i], o = hp2_prev[p][i];
            DWORD bits = ((const DWORD *)cur)[i];
            int plausible = (bits & 0x7f800000) != 0x7f800000 && v >= 0 && v <= 5000 && (v == 0 || v > 1e-3f);
            int isint = bits <= 100000, ob = *(DWORD *)&o;
            if (hp2_have && v != o) {
                if (hp2_stable[p][i] >= 4 && (plausible || isint) && hps_lines < 60000 && hps_f != (HANDLE)-1) {
                    char line[140]; DWORD w;
                    int l = isint && ob <= 100000 ? wsprintfA(line, "frame %d ptr @%04x +%03x int old %d new %d\r\n", frame, hp2_from[p], i * 4, ob, bits)
                                                  : wsprintfA(line, "frame %d ptr @%04x +%03x old %d new %d (x1000)\r\n", frame, hp2_from[p], i * 4, (int)(o * 1000), (int)(v * 1000));
                    WriteFile(hps_f, line, l, &w, 0); hps_lines++;
                }
                hp2_stable[p][i] = 0;
            } else if (hp2_stable[p][i] < 255) hp2_stable[p][i]++;
            hp2_prev[p][i] = v;
        }
    }
    hp2_have = 1;
}
