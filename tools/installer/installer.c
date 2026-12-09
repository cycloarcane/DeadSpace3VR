/* DS3VR one-click installer for Windows. A tiny no-CRT exe with the mod files appended as a payload:
 *   [exe][file data...][index: n x {char name[64]; DWORD offset, size}][DWORD n][DWORD index_offset]["DS3VRPK1"]
 * It finds Dead Space 3 through Steam (registry -> libraryfolders.vdf), asks to confirm (or lets you browse),
 * backs up an existing d3d9.dll / vr.ini, writes the files and creates the trace folder. Built by build.sh. */
typedef unsigned long DWORD; typedef int BOOL; typedef void *HANDLE; typedef void *HKEY; typedef long LONG;
#define WINAPI __stdcall
#define INVALID ((HANDLE)(long)-1)
__declspec(dllimport) DWORD WINAPI GetModuleFileNameA(void *, char *, DWORD);
__declspec(dllimport) HANDLE WINAPI CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) DWORD WINAPI SetFilePointer(HANDLE, LONG, LONG *, DWORD);
__declspec(dllimport) DWORD WINAPI GetFileSize(HANDLE, DWORD *);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) BOOL WINAPI CreateDirectoryA(const char *, void *);
__declspec(dllimport) BOOL WINAPI CopyFileA(const char *, const char *, BOOL);
__declspec(dllimport) DWORD WINAPI GetFileAttributesA(const char *);
__declspec(dllimport) void WINAPI ExitProcess(unsigned);
__declspec(dllimport) void *WINAPI VirtualAlloc(void *, DWORD, DWORD, DWORD);
__declspec(dllimport) int WINAPI MessageBoxA(void *, const char *, const char *, unsigned);
__declspec(dllimport) int __cdecl wsprintfA(char *, const char *, ...);
__declspec(dllimport) LONG WINAPI RegOpenKeyExA(HKEY, const char *, DWORD, DWORD, HKEY *);
__declspec(dllimport) LONG WINAPI RegQueryValueExA(HKEY, const char *, DWORD *, DWORD *, unsigned char *, DWORD *);
__declspec(dllimport) LONG WINAPI RegCloseKey(HKEY);
__declspec(dllimport) void *WINAPI SHBrowseForFolderA(void *);
__declspec(dllimport) BOOL WINAPI SHGetPathFromIDListA(void *, char *);
__declspec(dllimport) DWORD WINAPI GetEnvironmentVariableA(const char *, char *, DWORD);
__declspec(dllimport) BOOL WINAPI EnumDisplaySettingsA(const char *, DWORD, void *);

#define HKCU ((HKEY)(long)0x80000001)
#define HKLM ((HKEY)(long)0x80000002)
#define TITLE "DS3VR installer"

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void scpy(char *d, const char *s) { while ((*d++ = *s++)); }
static void scat(char *d, const char *s) { scpy(d + slen(d), s); }
static int exists(const char *p) { return GetFileAttributesA(p) != 0xffffffff; }
static void fail(const char *m) { MessageBoxA(0, m, TITLE, 0x10); ExitProcess(1); }

static int is_game(const char *dir) { char p[600]; scpy(p, dir); scat(p, "\\deadspace3.exe"); return exists(p); }

/* Steam library roots -> "<root>\steamapps\common\Dead Space 3" */
static int try_root(const char *root, char *out) {
    char p[600]; int i = 0;
    for (; root[i] && i < 500; i++) p[i] = root[i] == '/' ? '\\' : root[i];
    p[i] = 0; scat(p, "\\steamapps\\common\\Dead Space 3");
    if (is_game(p)) { scpy(out, p); return 1; }
    return 0;
}
static int reg_str(HKEY root, const char *key, const char *val, char *out, DWORD n) {
    HKEY k; if (RegOpenKeyExA(root, key, 0, 0x20019 /*KEY_READ*/ | 0x0200 /*WOW64_32*/, &k)) return 0;
    DWORD t = 0, sz = n - 1; LONG r = RegQueryValueExA(k, val, 0, &t, (unsigned char *)out, &sz); RegCloseKey(k);
    if (r || t != 1) return 0; out[sz] = 0; return 1;
}
static int find_game(char *out) {
    char steam[600];
    if (!reg_str(HKCU, "Software\\Valve\\Steam", "SteamPath", steam, sizeof steam) &&
        !reg_str(HKLM, "SOFTWARE\\WOW6432Node\\Valve\\Steam", "InstallPath", steam, sizeof steam) &&
        !reg_str(HKLM, "SOFTWARE\\Valve\\Steam", "InstallPath", steam, sizeof steam))
        scpy(steam, "C:\\Program Files (x86)\\Steam");
    if (try_root(steam, out)) return 1;
    /* other libraries: "path"  "D:\\SteamLibrary" in steamapps\libraryfolders.vdf */
    char vdf[600]; scpy(vdf, steam); scat(vdf, "\\steamapps\\libraryfolders.vdf");
    for (char *c = vdf; *c; c++) if (*c == '/') *c = '\\';
    HANDLE h = CreateFileA(vdf, 0x80000000, 1, 0, 3, 0x80, 0);
    if (h == INVALID) return 0;
    static char buf[1 << 16]; DWORD got = 0; ReadFile(h, buf, sizeof buf - 1, &got, 0); CloseHandle(h); buf[got] = 0;
    for (char *s = buf; *s; s++) {
        if (s[0] == '"' && s[1] == 'p' && s[2] == 'a' && s[3] == 't' && s[4] == 'h' && s[5] == '"') {
            char *q = s + 6; while (*q == ' ' || *q == '\t') q++;
            if (*q != '"') continue;
            q++; char root[600]; int n = 0;
            while (*q && *q != '"' && n < 590) { if (q[0] == '\\' && q[1] == '\\') q++; root[n++] = *q++; }
            root[n] = 0;
            if (try_root(root, out)) return 1;
        }
    }
    return 0;
}
static int browse(char *out) {
    struct { void *owner; void *root; char *name; const char *title; unsigned flags; void *cb; long lp; int img; } bi = { 0 };
    char name[600]; bi.name = name; bi.title = "Select the Dead Space 3 folder (the one with deadspace3.exe)"; bi.flags = 0x1;   /* BIF_RETURNONLYFSDIRS (the new-style dialog would need COM) */
    void *id = SHBrowseForFolderA(&bi);
    return id && SHGetPathFromIDListA(id, out);
}

/* --- the game's own settings (%LOCALAPPDATA%\EA Games\Dead Space 3\*.txt, "Key = value" lines) --- */
static char cfg[1 << 16]; static int cfg_n;
static int cfg_load(const char *p) {
    cfg_n = 0; cfg[0] = 0;
    HANDLE h = CreateFileA(p, 0x80000000, 1, 0, 3, 0x80, 0);
    if (h == INVALID) return 0;
    DWORD got = 0; ReadFile(h, cfg, sizeof cfg - 4096, &got, 0); CloseHandle(h); cfg_n = (int)got; cfg[cfg_n] = 0;
    return 1;
}
static void cfg_set(const char *key, const char *val) {
    int kl = slen(key);
    for (int i = 0; i < cfg_n; i++) {
        if ((i == 0 || cfg[i - 1] == '\n') && cfg_n - i > kl) {
            int m = 1; for (int j = 0; j < kl; j++) if (cfg[i + j] != key[j]) { m = 0; break; }
            if (m && (cfg[i + kl] == ' ' || cfg[i + kl] == '=')) {
                int e = i; while (e < cfg_n && cfg[e] != '\r' && cfg[e] != '\n') e++;
                char line[200]; wsprintfA(line, "%s = %s", key, val); int ll = slen(line), d = ll - (e - i);
                if (cfg_n + d >= (int)sizeof cfg - 1) return;
                if (d > 0) for (int k = cfg_n; k >= e; k--) cfg[k + d] = cfg[k];
                else if (d < 0) for (int k = e; k <= cfg_n; k++) cfg[k + d] = cfg[k];
                for (int k = 0; k < ll; k++) cfg[i + k] = line[k];
                cfg_n += d; cfg[cfg_n] = 0; return;
            }
        }
    }
    char line[200]; wsprintfA(line, "%s%s = %s\r\n", cfg_n && cfg[cfg_n - 1] != '\n' ? "\r\n" : "", key, val);
    scat(cfg, line); cfg_n = slen(cfg);
}
static void cfg_save(const char *p) {
    HANDLE h = CreateFileA(p, 0x40000000, 0, 0, 2, 0x80, 0);
    if (h == INVALID) return;
    DWORD w; WriteFile(h, cfg, cfg_n, &w, 0); CloseHandle(h);
}
/* highest-resolution display mode of the main monitor (includes DSR/VSR modes): the game renders each eye at
   this size, so the low default makes VR blurry */
static void best_mode(int *w, int *hgt) {
    struct { char name[32]; unsigned short ver, drvver, sz, drvx; DWORD fields; char u1[16]; short colors, duplex, yres, tt, coll;
             char form[32]; unsigned short logpix; DWORD bpp, pw, ph, flags, freq; char rest[32]; } dm;
    *w = 0; *hgt = 0;
    for (DWORD i = 0; ; i++) {
        for (int k = 0; k < (int)sizeof dm; k++) ((char *)&dm)[k] = 0;
        dm.sz = (unsigned short)sizeof dm;
        if (!EnumDisplaySettingsA(0, i, &dm)) break;
        if (dm.bpp >= 32 && dm.pw * dm.ph > (DWORD)(*w * *hgt)) { *w = (int)dm.pw; *hgt = (int)dm.ph; }
    }
}
static int game_settings(char *note) {
    char dir[600], p[700]; note[0] = 0;
    if (!GetEnvironmentVariableA("LOCALAPPDATA", dir, 500)) return 0;
    scat(dir, "\\EA Games"); CreateDirectoryA(dir, 0);
    scat(dir, "\\Dead Space 3"); CreateDirectoryA(dir, 0);
    int w, h; best_mode(&w, &h);
    if (w >= 1280 && h >= 720) {
        char v[32];
        scpy(p, dir); scat(p, "\\system.txt"); cfg_load(p);
        wsprintfA(v, "%d", w); cfg_set("Window.Width", v);
        wsprintfA(v, "%d", h); cfg_set("Window.Height", v);
        cfg_set("Window.Fullscreen", "true");
        cfg_save(p);
        wsprintfA(note, "Game resolution set to %d x %d (the highest your display offers).\n", w, h);
    }
    scpy(p, dir); scat(p, "\\general.txt"); cfg_load(p);
    cfg_set("Game.AimingPosition", "true");          /* classic aiming position: needed for hand aiming */
    cfg_save(p);
    scat(note, "Classic aiming position turned on.\n");
    return 1;
}

void __stdcall start(void) {
    static char self[600], game[600], msg[1400];
    GetModuleFileNameA(0, self, sizeof self);
    HANDLE h = CreateFileA(self, 0x80000000, 1, 0, 3, 0x80, 0);
    if (h == INVALID) fail("Cannot read the installer file.");
    DWORD size = GetFileSize(h, 0), got;
    unsigned char *img = VirtualAlloc(0, size, 0x3000, 4);
    if (!img || !ReadFile(h, img, size, &got, 0) || got != size) fail("Cannot read the installer file.");
    CloseHandle(h);
    const char *magic = "DS3VRPK1";
    for (int i = 0; i < 8; i++) if (img[size - 8 + i] != (unsigned char)magic[i]) fail("The installer is damaged (no payload).");
    DWORD n = *(DWORD *)(img + size - 16), idx = *(DWORD *)(img + size - 12);
    struct Ent { char name[64]; DWORD off, len; } *e = (struct Ent *)(img + idx);

    int found = find_game(game);
    if (found) {
        wsprintfA(msg, "Install DS3VR into this folder?\n\n%s\n\nYes = install here, No = choose another folder.", game);
        int r = MessageBoxA(0, msg, TITLE, 0x23 /* yes/no/cancel + question */);
        if (r == 2) ExitProcess(0);
        if (r == 7) found = 0;
    } else MessageBoxA(0, "Dead Space 3 was not found in your Steam libraries.\nPlease select its folder (the one with deadspace3.exe).", TITLE, 0x40);
    while (!found) {
        if (!browse(game)) ExitProcess(0);
        if (is_game(game)) found = 1;
        else MessageBoxA(0, "That folder has no deadspace3.exe. Please pick the Dead Space 3 folder.", TITLE, 0x30);
    }

    static char a[700], b[700];
    /* keep the original d3d9.dll (if any) and the previous settings */
    scpy(a, game); scat(a, "\\d3d9.dll"); scpy(b, game); scat(b, "\\d3d9.dll.ds3vr-backup");
    if (exists(a) && !exists(b)) CopyFileA(a, b, 1);
    scpy(a, game); scat(a, "\\vr.ini"); scpy(b, game); scat(b, "\\vr.ini.old");
    if (exists(a)) CopyFileA(a, b, 0);
    scpy(a, game); scat(a, "\\trace"); CreateDirectoryA(a, 0);
    for (DWORD i = 0; i < n; i++) {
        scpy(a, game); scat(a, "\\"); scat(a, e[i].name);
        HANDLE o = CreateFileA(a, 0x40000000, 0, 0, 2, 0x80, 0);
        if (o == INVALID) {
            wsprintfA(msg, "Could not write\n%s\n\nIs the game running? Close it and run the installer again.", a);
            fail(msg);
        }
        DWORD w; WriteFile(o, img + e[i].off, e[i].len, &w, 0); CloseHandle(o);
    }
    static char note[300]; game_settings(note);
    wsprintfA(msg, "DS3VR is installed in\n%s\n\n%s\n1. Start SteamVR.\n2. Launch Dead Space 3 from Steam.\n\nTo remove it, run \"Uninstall DS3VR.bat\" in that folder.", game);
    MessageBoxA(0, msg, TITLE, 0x40);
    ExitProcess(0);
}
