/* First-chance fault logger (access violations, illegal instructions, stack overflow): writes trace/crash_N.txt
 * with the faulting address, its module+offset and module-resolved return-address candidates from the stack.
 * #included by ds3trace.c after the watchpoint code (uses its AddVectoredExceptionHandler declaration). */
__declspec(dllimport) BOOL WINAPI GetModuleHandleExA(DWORD, const char *, HMODULE *);
static int crash_n;

static char *modname(DWORD a, char *buf, DWORD *base) {
    HMODULE m = 0; buf[0] = 0; *base = 0;
    if (GetModuleHandleExA(6, (const char *)a, &m) && m) {
        char full[260]; GetModuleFileNameA(m, full, 260);
        char *s = full, *b = full; while (*s) { if (*s == '\\' || *s == '/') b = s + 1; s++; }
        int i = 0; while (b[i] && i < 63) { buf[i] = b[i]; i++; } buf[i] = 0;
        *base = (DWORD)m;
    }
    return buf;
}

static long WINAPI crash_veh(void *pp) {
    DWORD *rec = ((DWORD **)pp)[0]; unsigned char *ctx = ((unsigned char **)pp)[1];
    DWORD code = rec[0];
    if (code != 0xC0000005 && code != 0xC000001D && code != 0xC00000FD && code != 0xC0000096) return 0;
    if (crash_n >= 6) return 0;
    char name[64], fn[40], line[200]; DWORD base;
    wsprintfA(fn, "trace\\crash_%d.txt", crash_n++);
    HANDLE keep = out; flush(); out = create(fn);
    if (out == (HANDLE)-1) { out = keep; return 0; }
    DWORD eip = *(DWORD *)(ctx + 0xB8), esp = *(DWORD *)(ctx + 0xC4);
    modname(eip, name, &base);
    wsprintfA(line, "code %08x eip %08x (%s+%x) av-info %x %08x thread %u frame %d\r\n", code, eip, name, eip - base,
              rec[5], rec[6], GetCurrentThreadId(), frame);
    put(line);
    wsprintfA(line, "eax %08x ebx %08x ecx %08x edx %08x esi %08x edi %08x ebp %08x esp %08x\r\n",
              *(DWORD *)(ctx + 0xB0), *(DWORD *)(ctx + 0xA4), *(DWORD *)(ctx + 0xAC), *(DWORD *)(ctx + 0xA8),
              *(DWORD *)(ctx + 0xA0), *(DWORD *)(ctx + 0x9C), *(DWORD *)(ctx + 0xB4), esp);
    put(line);
    for (int i = 0; i < 512; i++) {
        DWORD v = ((DWORD *)esp)[i];
        if (v < 0x10000) continue;
        modname(v, name, &base);
        if (base) { wsprintfA(line, "  [esp+%x] %08x %s+%x\r\n", i * 4, v, name, v - base); put(line); }
    }
    flush(); CloseHandle(out); out = keep;
    return 0;
}

static void crash_install(void) { AddVectoredExceptionHandler(0, crash_veh); }
