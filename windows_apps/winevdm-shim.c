/*
 * winevdm-shim.c - built as winevdm.exe and installed over system32\winevdm.exe of a Wine prefix (MIT licence).
 *
 * Wine starts a Win16/DOS program by running
 *     C:\windows\system32\winevdm.exe --app-name "<path of program>" <original command line>
 * (dlls/kernelbase/process.c create_vdm_process).  Wine's own Win16 support does not work
 * here (no LDT), so this file, installed in system32, hands the same arguments to otvdm.
 * otvdm's own entry point already understands the "--app-name" form, so the arguments are
 * passed on verbatim; the shim only (1) points WINEDLLOVERRIDES (and PATH and WINEPATH, for dll\) at otvdm's own 16-bit
 * modules, (2) picks otvdmw.exe (GUI) or otvdm.exe (DOS console), (3) waits and returns
 * the exit code.
 *
 * otvdm location: registry value "Path" (a directory) under HKCU or HKLM
 * Software\Arca\Otvdm; default C:\otvdm.  Optional DWORD "Log" = 1 appends to
 * <dir>\winevdm-shim.log.
 */
#include <windows.h>

static WCHAR g_dir[MAX_PATH];

static BOOL reg_read(HKEY root, const WCHAR *name, WCHAR *buf, DWORD cch, DWORD *dw)
{
    HKEY k;
    DWORD type = 0, sz = cch * sizeof(WCHAR);
    LONG r;
    if (RegOpenKeyExW(root, L"Software\\Arca\\Otvdm", 0, KEY_READ, &k)) return FALSE;
    if (dw) { sz = sizeof(*dw); r = RegQueryValueExW(k, name, NULL, &type, (BYTE *)dw, &sz); r = r || type != REG_DWORD; }
    else    { r = RegQueryValueExW(k, name, NULL, &type, (BYTE *)buf, &sz); r = r || type != REG_SZ; }
    RegCloseKey(k);
    return !r;
}

static void get_config(void)
{
    lstrcpyW(g_dir, L"C:\\otvdm");
    if (!reg_read(HKEY_CURRENT_USER, L"Path", g_dir, MAX_PATH - 1, NULL))
        if (!reg_read(HKEY_LOCAL_MACHINE, L"Path", g_dir, MAX_PATH - 1, NULL))
            lstrcpyW(g_dir, L"C:\\otvdm");
    { int n = lstrlenW(g_dir); while (n > 3 && g_dir[n - 1] == L'\\') g_dir[--n] = 0; }
}

static BOOL log_enabled(void)
{
    DWORD v = 0;
    if (!reg_read(HKEY_CURRENT_USER, L"Log", NULL, 0, &v)) reg_read(HKEY_LOCAL_MACHINE, L"Log", NULL, 0, &v);
    return v != 0;
}

static void log_line(const WCHAR *a, const WCHAR *b)
{
    WCHAR path[MAX_PATH + 32];
    char *buf;
    int n1 = lstrlenW(a), n2 = b ? lstrlenW(b) : 0, n;
    DWORD w;
    HANDLE h;
    lstrcpyW(path, g_dir); lstrcatW(path, L"\\winevdm-shim.log");
    h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    buf = HeapAlloc(GetProcessHeap(), 0, (n1 + n2 + 4) * 3);
    if (buf) {
        n = WideCharToMultiByte(CP_UTF8, 0, a, n1, buf, (n1 + n2 + 4) * 3, NULL, NULL);
        if (b) { buf[n++] = ' '; n += WideCharToMultiByte(CP_UTF8, 0, b, n2, buf + n, (n1 + n2 + 4) * 3 - n, NULL, NULL); }
        buf[n++] = '\r'; buf[n++] = '\n';
        WriteFile(h, buf, n, &w, NULL);
        HeapFree(GetProcessHeap(), 0, buf);
    }
    CloseHandle(h);
}

/* skip argv[0] of a raw command line (CreateProcess rules: quote ends at next quote) */
static const WCHAR *skip_argv0(const WCHAR *p)
{
    while (*p == L' ' || *p == L'\t') p++;
    if (*p == L'"') { p++; while (*p && *p != L'"') p++; if (*p) p++; }
    else while (*p && *p != L' ' && *p != L'\t') p++;
    while (*p == L' ' || *p == L'\t') p++;
    return p;
}

/* After "--app-name": copy the program path (quoted or bare) into out. */
static BOOL get_app_name(const WCHAR *rest, WCHAR *out, int cch)
{
    static const WCHAR opt[] = L"--app-name";
    int i, n = 10;
    for (i = 0; i < n; i++) if (rest[i] != opt[i]) return FALSE;
    rest += n;
    if (*rest != L' ' && *rest != L'\t') return FALSE;
    while (*rest == L' ' || *rest == L'\t') rest++;
    i = 0;
    if (*rest == L'"') { rest++; while (*rest && *rest != L'"' && i < cch - 1) out[i++] = *rest++; }
    else while (*rest && *rest != L' ' && *rest != L'\t' && i < cch - 1) out[i++] = *rest++;
    out[i] = 0;
    return i > 0;
}

/* TRUE if the file is an MZ exe whose new-exe header says NE (Win16). */
static BOOL is_ne(const WCHAR *file)
{
    IMAGE_DOS_HEADER mz;
    WORD magic = 0;
    DWORD got = 0;
    BOOL ret = FALSE;
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return TRUE;  /* unknown: let otvdmw report it */
    if (ReadFile(h, &mz, sizeof(mz), &got, NULL) && got == sizeof(mz) && mz.e_magic == IMAGE_DOS_SIGNATURE &&
        mz.e_lfanew >= (LONG)sizeof(mz) &&
        SetFilePointer(h, mz.e_lfanew, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
        ReadFile(h, &magic, 2, &got, NULL) && got == 2 && magic == IMAGE_OS2_SIGNATURE)
        ret = TRUE;
    CloseHandle(h);
    return ret;
}

static BOOL has_ext(const WCHAR *n, const WCHAR *ext)
{
    int a = lstrlenW(n), b = lstrlenW(ext);
    return a > b && CompareStringOrdinal(n + a - b, b, ext, b, TRUE) == CSTR_EQUAL;
}

/* WINEDLLOVERRIDES += every 16-bit module in otvdm's dll dir = n,b */
static void set_overrides(void)
{
    static const WCHAR *exts[] = { L".dll16", L".drv16", L".mod16", L".exe16" };
    WCHAR dir[MAX_PATH + 8], pat[MAX_PATH + 8];
    WCHAR old[4096];
    DWORD oldlen, cap, len;
    WCHAR *buf;
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int i, k;

    lstrcpyW(dir, g_dir); lstrcatW(dir, L"\\dll");
    if (GetFileAttributesW(dir) == INVALID_FILE_ATTRIBUTES) lstrcpyW(dir, g_dir);
    lstrcpyW(pat, dir); lstrcatW(pat, L"\\*");
    /* a build of ours does not find dll\ by itself: without it Wine's own krnl386 is picked. Wine reads
       WINEPATH only in the process it starts, so PATH (which the DLL search uses) gets the directory too. */
    {
        static const WCHAR *vars[] = { L"WINEPATH", L"PATH" };
        WCHAR wp[MAX_PATH + 8 + 4096 + 2], cur[4096];
        int k;
        for (k = 0; k < 2; k++) {
            DWORD n = GetEnvironmentVariableW(vars[k], cur, 4096);
            lstrcpyW(wp, dir);
            if (n && n < 4096) { lstrcatW(wp, L";"); lstrcatW(wp, cur); }
            SetEnvironmentVariableW(vars[k], wp);
        }
    }
    oldlen = GetEnvironmentVariableW(L"WINEDLLOVERRIDES", old, 4096);
    if (oldlen >= 4096) oldlen = 0;
    cap = oldlen + 2 + 4096 * 4;
    buf = HeapAlloc(GetProcessHeap(), 0, cap * sizeof(WCHAR));
    if (!buf) return;
    lstrcpyW(buf, oldlen ? old : L"");
    len = lstrlenW(buf);
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            for (i = 0; i < 4; i++) {
                if (has_ext(fd.cFileName, exts[i]) && len + lstrlenW(fd.cFileName) + 8 < cap) {
                    if (len && buf[len - 1] != L';') buf[len++] = L';';
                    lstrcpyW(buf + len, fd.cFileName);
                    /* Wine reads WINEDLLOVERRIDES from the Unix environment of a process, which a child
                       does not get from here; the registry key of the program reaches it through the server */
                    for (k = 0; k < 2; k++) {
                        HKEY key;
                        WCHAR kn[96];
                        lstrcpyW(kn, L"Software\\Wine\\AppDefaults\\");
                        lstrcatW(kn, k ? L"otvdm.exe" : L"otvdmw.exe");
                        lstrcatW(kn, L"\\DllOverrides");
                        if (RegCreateKeyExW(HKEY_CURRENT_USER, kn, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL) == ERROR_SUCCESS) {
                            RegSetValueExW(key, fd.cFileName, 0, REG_SZ, (const BYTE *)L"native,builtin", 15 * sizeof(WCHAR));
                            RegCloseKey(key);
                        }
                    }
                    len += lstrlenW(fd.cFileName);
                    lstrcpyW(buf + len, L"=n,b");
                    len += 4;
                    break;
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    SetEnvironmentVariableW(L"WINEDLLOVERRIDES", buf);
    HeapFree(GetProcessHeap(), 0, buf);
}

int main(void)
{
    const WCHAR *cl = GetCommandLineW(), *rest = skip_argv0(cl);
    WCHAR app[MAX_PATH] = L"", exe[MAX_PATH + 16], self[MAX_PATH];
    WCHAR *cmd;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 1;
    BOOL dos;

    get_config();
    if (!*rest) { /* usage: nothing to show without user32 */
        return 1;
    }
    if (get_app_name(rest, app, MAX_PATH)) dos = !is_ne(app);
    else dos = FALSE;  /* "winevdm.exe prog args" form: otvdm searches the path itself */

    lstrcpyW(exe, g_dir);
    lstrcatW(exe, dos ? L"\\otvdm.exe" : L"\\otvdmw.exe");
    GetModuleFileNameW(NULL, self, MAX_PATH);
    if (!lstrcmpiW(self, exe)) return 1;  /* never start ourselves */

    cmd = HeapAlloc(GetProcessHeap(), 0, (lstrlenW(exe) + lstrlenW(rest) + 8) * sizeof(WCHAR));
    if (!cmd) return 1;
    lstrcpyW(cmd, L"\""); lstrcatW(cmd, exe); lstrcatW(cmd, L"\" "); lstrcatW(cmd, rest);

    if (log_enabled()) log_line(L"cmdline:", cl), log_line(L"exec:", cmd);

    set_overrides();
    GetStartupInfoW(&si);
    if (!CreateProcessW(exe, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        code = GetLastError();
        if (log_enabled()) log_line(L"CreateProcess failed", L"");
        return code ? code : 1;
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return code;
}
