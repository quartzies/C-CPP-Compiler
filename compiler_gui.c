#define UNICODE
#define _UNICODE

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef _WIN32_IE
#define _WIN32_IE 0x0600
#endif

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define PATHBUF     1024
#define CMDBUF      8192
#define OUTBUF      4096
#define ACCCAP      16384
#define OPT_COUNT   6
#define WM_APP_DONE (WM_APP + 1)

enum {
    IDC_MINGW_EDIT = 100, IDC_MINGW_BROWSE,
    IDC_SRC_EDIT, IDC_SRC_BROWSE,
    IDC_LANG_C, IDC_LANG_CPP,
    IDC_APP_CONSOLE, IDC_APP_GUI,
    IDC_OPENGL,
    IDC_NAME_CHK, IDC_NAME_EDIT,
    IDC_PATH_CHK, IDC_PATH_EDIT, IDC_PATH_BROWSE,
    IDC_ICON_CHK, IDC_ICON_EDIT, IDC_ICON_BROWSE,
    IDC_OPT0 = 200,
    IDC_INFO0 = 210,
    IDC_COMPILE = 220, IDC_STATUS, IDC_PREVIEW
};

static const struct { const wchar_t *flag; const wchar_t *desc; } OPTS[OPT_COUNT] = {
    { L"-O0",    L"No optimization" },
    { L"-O1",    L"Basic optimization" },
    { L"-O2",    L"Recommended speed" },
    { L"-O3",    L"Aggressive speed" },
    { L"-Ofast", L"Extreme speed (unsafe)" },
    { L"-Os",    L"Optimize for size" },
};

typedef struct {
    wchar_t cmd[CMDBUF];
    wchar_t outPath[PATHBUF];
    wchar_t outDir[PATHBUF];
    wchar_t mingw[PATHBUF];
    wchar_t iconPath[PATHBUF];
    BOOL    hasIcon;
} Build;

typedef struct {
    HWND  hwnd;
    Build b;
} Job;

typedef struct {
    BOOL    ok;
    wchar_t title[64];
    wchar_t text[3000];
    wchar_t outDir[PATHBUF];
} Result;

static HINSTANCE g_inst;
static HWND      g_hwnd;
static HFONT     g_font, g_mono;
static BOOL      g_ready = FALSE;
static wchar_t   g_ini[PATHBUF];

static void Append(wchar_t *buf, size_t cap, const wchar_t *s)
{
    size_t len = wcslen(buf);
    if (len + 1 >= cap) return;
    wcsncat(buf, s, cap - 1 - len);
}

static void AppendQ(wchar_t *buf, size_t cap, const wchar_t *s)
{
    Append(buf, cap, L"\"");
    Append(buf, cap, s);
    Append(buf, cap, L"\"");
}

static void Trim(wchar_t *s)
{
    size_t n = wcslen(s), start = 0;
    while (n > 0 && (iswspace(s[n - 1]) || s[n - 1] == L'"')) n--;
    while (start < n && (iswspace(s[start]) || s[start] == L'"')) start++;
    memmove(s, s + start, (n - start) * sizeof(wchar_t));
    s[n - start] = 0;
}

static void GetTrimmed(int id, wchar_t *buf, int cap)
{
    GetDlgItemTextW(g_hwnd, id, buf, cap);
    Trim(buf);
}

static BOOL Checked(int id)
{
    return IsDlgButtonChecked(g_hwnd, id) == BST_CHECKED;
}

static BOOL IsDir(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static BOOL IsFile(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void JoinPath(wchar_t *out, size_t cap, const wchar_t *dir, const wchar_t *name)
{
    size_t n;
    out[0] = 0;
    Append(out, cap, dir);
    n = wcslen(out);
    if (n > 0 && out[n - 1] != L'\\' && out[n - 1] != L'/')
        Append(out, cap, L"\\");
    Append(out, cap, name);
}

static const wchar_t *LastSep(const wchar_t *p)
{
    const wchar_t *a = wcsrchr(p, L'\\');
    const wchar_t *b = wcsrchr(p, L'/');
    return (a > b) ? a : b;
}

static void SafeName(const wchar_t *in, wchar_t *out, size_t cap)
{
    size_t j = 0;
    for (; *in && j + 1 < cap; in++)
        if (!wcschr(L"<>:\"/\\|?*", *in))
            out[j++] = *in;
    out[j] = 0;
}

static void InitIniPath(void)
{
    wchar_t *slash;
    GetModuleFileNameW(NULL, g_ini, PATHBUF);
    slash = wcsrchr(g_ini, L'\\');
    if (slash) slash[1] = 0; else g_ini[0] = 0;
    Append(g_ini, PATHBUF, L"config.ini");
}

static void LoadMingwPath(wchar_t *out, DWORD cap)
{
    GetPrivateProfileStringW(L"Settings", L"MinGWPath", L"C:\\mingw64\\bin", out, cap, g_ini);
}

static void SaveMingwPath(void)
{
    wchar_t buf[PATHBUF];
    GetTrimmed(IDC_MINGW_EDIT, buf, PATHBUF);
    WritePrivateProfileStringW(L"Settings", L"MinGWPath", buf, g_ini);
}

static void BuildFromUI(Build *b, BOOL preview)
{
    wchar_t src[PATHBUF], customName[PATHBUF], customPath[PATHBUF];
    wchar_t compiler[PATHBUF], srcDir[PATHBUF], base[PATHBUF], exeName[PATHBUF];
    BOOL isC, gui;
    int i;

    memset(b, 0, sizeof *b);

    GetTrimmed(IDC_SRC_EDIT, src, PATHBUF);
    GetTrimmed(IDC_NAME_EDIT, customName, PATHBUF);
    GetTrimmed(IDC_PATH_EDIT, customPath, PATHBUF);
    GetTrimmed(IDC_MINGW_EDIT, b->mingw, PATHBUF);
    GetTrimmed(IDC_ICON_EDIT, b->iconPath, PATHBUF);

    isC = Checked(IDC_LANG_C);
    gui = Checked(IDC_APP_GUI);
    b->hasIcon = Checked(IDC_ICON_CHK) && b->iconPath[0];

    JoinPath(compiler, PATHBUF, b->mingw, isC ? L"gcc.exe" : L"g++.exe");
    AppendQ(b->cmd, CMDBUF, compiler);

    if (src[0]) {
        const wchar_t *sep = LastSep(src);
        const wchar_t *name = sep ? sep + 1 : src;
        wchar_t *dot;
        size_t len;

        Append(b->cmd, CMDBUF, L" ");
        AppendQ(b->cmd, CMDBUF, src);

        if (sep) {
            size_t n = (size_t)(sep - src);
            if (n == 0) wcscpy(srcDir, L"\\");
            else { wcsncpy(srcDir, src, n); srcDir[n] = 0; }
        } else {
            wcscpy(srcDir, L".");
        }

        wcsncpy(base, name, PATHBUF - 1);
        base[PATHBUF - 1] = 0;
        dot = wcsrchr(base, L'.');
        if (dot && dot != base) *dot = 0;

        if (Checked(IDC_PATH_CHK) && customPath[0]) wcscpy(b->outDir, customPath);
        else wcscpy(b->outDir, srcDir);

        if (Checked(IDC_NAME_CHK) && customName[0]) SafeName(customName, exeName, PATHBUF);
        else exeName[0] = 0;
        if (!exeName[0]) wcscpy(exeName, base);

        len = wcslen(exeName);
        if (len < 4 || _wcsicmp(exeName + len - 4, L".exe") != 0)
            Append(exeName, PATHBUF, L".exe");

        JoinPath(b->outPath, PATHBUF, b->outDir, exeName);

        Append(b->cmd, CMDBUF, L" -o ");
        AppendQ(b->cmd, CMDBUF, b->outPath);
    } else {
        Append(b->cmd, CMDBUF, L" <source_file> -o <output.exe>");
    }

    Append(b->cmd, CMDBUF, L" -ffunction-sections -fdata-sections -Wl,--gc-sections");

    for (i = 0; i < OPT_COUNT; i++) {
        if (Checked(IDC_OPT0 + i)) {
            Append(b->cmd, CMDBUF, L" ");
            Append(b->cmd, CMDBUF, OPTS[i].flag);
            break;
        }
    }

    if (gui) {
        Append(b->cmd, CMDBUF,
            L" -mwindows -lgdi32 -lgdiplus -lmsimg32 -lcomdlg32 -lcomctl32"
            L" -lshell32 -luxtheme -ldwmapi -lwinmm -lole32");
    }

    if (Checked(IDC_OPENGL))
        Append(b->cmd, CMDBUF, L" -lopengl32");

    if (preview && b->hasIcon)
        Append(b->cmd, CMDBUF, L" <compiled_icon.res>");
}

static void UpdatePreview(void)
{
    Build b;
    wchar_t text[CMDBUF + PATHBUF * 2];
    wchar_t strip[PATHBUF];

    if (!g_ready) return;

    BuildFromUI(&b, TRUE);
    JoinPath(strip, PATHBUF, b.mingw, L"strip.exe");

    text[0] = 0;
    Append(text, CMDBUF + PATHBUF * 2, b.cmd);
    Append(text, CMDBUF + PATHBUF * 2, L" && ");
    AppendQ(text, CMDBUF + PATHBUF * 2, strip);
    Append(text, CMDBUF + PATHBUF * 2, L" --strip-all ");
    if (b.outPath[0]) AppendQ(text, CMDBUF + PATHBUF * 2, b.outPath);
    else Append(text, CMDBUF + PATHBUF * 2, L"<output.exe>");

    SetDlgItemTextW(g_hwnd, IDC_PREVIEW, text);
}

static DWORD RunCapture(wchar_t *cmd, wchar_t *out, size_t outCap)
{
    SECURITY_ATTRIBUTES sa;
    HANDLE rd = NULL, wr = NULL;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    char *acc;
    char chunk[4096];
    size_t used = 0;
    DWORD n, code = 0xFFFFFFFF;
    int w;

    out[0] = 0;

    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        _snwprintf(out, outCap - 1, L"CreatePipe failed (error %lu).", GetLastError());
        out[outCap - 1] = 0;
        return code;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    memset(&pi, 0, sizeof pi);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        _snwprintf(out, outCap - 1, L"Could not start process (error %lu).", GetLastError());
        out[outCap - 1] = 0;
        CloseHandle(rd);
        CloseHandle(wr);
        return code;
    }
    CloseHandle(wr);

    acc = (char *)malloc(ACCCAP);
    while (ReadFile(rd, chunk, sizeof chunk, &n, NULL) && n > 0) {
        if (acc) {
            size_t room = ACCCAP - 1 - used;
            size_t take = n < room ? n : room;
            memcpy(acc + used, chunk, take);
            used += take;
        }
    }
    CloseHandle(rd);

    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (acc) {
        w = MultiByteToWideChar(CP_ACP, 0, acc, (int)used, out, (int)outCap - 1);
        out[w > 0 ? w : 0] = 0;
        free(acc);
    }
    return code;
}

static BOOL WriteRc(const wchar_t *rcPath, const wchar_t *icon)
{
    wchar_t esc[PATHBUF * 2], line[PATHBUF * 2 + 64];
    char *ansi;
    int len;
    size_t k = 0;
    const wchar_t *p;
    HANDLE h;
    DWORD written = 0;
    BOOL ok;

    for (p = icon; *p && k + 2 < PATHBUF * 2; p++) {
        if (*p == L'\\') esc[k++] = L'\\';
        esc[k++] = *p;
    }
    esc[k] = 0;

    line[0] = 0;
    Append(line, PATHBUF * 2 + 64, L"IDI_ICON1 ICON \"");
    Append(line, PATHBUF * 2 + 64, esc);
    Append(line, PATHBUF * 2 + 64, L"\"\r\n");

    len = WideCharToMultiByte(CP_ACP, 0, line, -1, NULL, 0, NULL, NULL);
    if (len <= 1) return FALSE;
    ansi = (char *)malloc((size_t)len);
    if (!ansi) return FALSE;
    WideCharToMultiByte(CP_ACP, 0, line, -1, ansi, len, NULL, NULL);

    h = CreateFileW(rcPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { free(ansi); return FALSE; }
    ok = WriteFile(h, ansi, (DWORD)(len - 1), &written, NULL);
    CloseHandle(h);
    free(ansi);
    return ok;
}

static void SetResult(Result *r, BOOL ok, const wchar_t *title, const wchar_t *text)
{
    r->ok = ok;
    r->title[0] = 0;
    r->text[0] = 0;
    Append(r->title, 64, title);
    Append(r->text, 3000, text);
}

static DWORD WINAPI Worker(LPVOID param)
{
    Job *j = (Job *)param;
    Result *r = (Result *)calloc(1, sizeof *r);
    wchar_t tmpBase[PATHBUF], rcPath[PATHBUF], resPath[PATHBUF];
    wchar_t tool[PATHBUF], toolCmd[CMDBUF], out[OUTBUF];
    DWORD code;

    tmpBase[0] = rcPath[0] = resPath[0] = 0;

    if (!r) { free(j); return 0; }
    Append(r->outDir, PATHBUF, j->b.outDir);

    if (j->b.hasIcon) {
        wchar_t tdir[PATHBUF];
        if (!GetTempPathW(PATHBUF, tdir) || !GetTempFileNameW(tdir, L"mgw", 0, tmpBase)) {
            SetResult(r, FALSE, L"Error", L"Could not create a temporary file.");
            goto done;
        }
        Append(rcPath, PATHBUF, tmpBase);  Append(rcPath, PATHBUF, L".rc");
        Append(resPath, PATHBUF, tmpBase); Append(resPath, PATHBUF, L".res");

        if (!WriteRc(rcPath, j->b.iconPath)) {
            SetResult(r, FALSE, L"Error", L"Could not write the temporary resource file.");
            goto done;
        }

        JoinPath(tool, PATHBUF, j->b.mingw, L"windres.exe");
        toolCmd[0] = 0;
        AppendQ(toolCmd, CMDBUF, tool);
        Append(toolCmd, CMDBUF, L" ");
        AppendQ(toolCmd, CMDBUF, rcPath);
        Append(toolCmd, CMDBUF, L" -O coff -o ");
        AppendQ(toolCmd, CMDBUF, resPath);

        code = RunCapture(toolCmd, out, OUTBUF);
        if (code != 0) {
            SetResult(r, FALSE, L"windres Error", out[0] ? out : L"Unknown error");
            goto done;
        }

        Append(j->b.cmd, CMDBUF, L" ");
        AppendQ(j->b.cmd, CMDBUF, resPath);
    }

    code = RunCapture(j->b.cmd, out, OUTBUF);
    if (code != 0) {
        SetResult(r, FALSE, L"GCC Error", out[0] ? out : L"Unknown error");
        goto done;
    }

    JoinPath(tool, PATHBUF, j->b.mingw, L"strip.exe");
    toolCmd[0] = 0;
    AppendQ(toolCmd, CMDBUF, tool);
    Append(toolCmd, CMDBUF, L" --strip-all ");
    AppendQ(toolCmd, CMDBUF, j->b.outPath);
    RunCapture(toolCmd, out, OUTBUF);

    {
        wchar_t msg[PATHBUF + 32];
        msg[0] = 0;
        Append(msg, PATHBUF + 32, L"Compiled to:\n");
        Append(msg, PATHBUF + 32, j->b.outPath);
        SetResult(r, TRUE, L"Success", msg);
    }

done:
    if (tmpBase[0]) DeleteFileW(tmpBase);
    if (rcPath[0])  DeleteFileW(rcPath);
    if (resPath[0]) DeleteFileW(resPath);

    PostMessageW(j->hwnd, WM_APP_DONE, 0, (LPARAM)r);
    free(j);
    return 0;
}

static void StartCompile(void)
{
    wchar_t src[PATHBUF], customPath[PATHBUF], icon[PATHBUF], mingw[PATHBUF];
    Job *j;
    HANDLE h;

    GetTrimmed(IDC_SRC_EDIT, src, PATHBUF);
    GetTrimmed(IDC_PATH_EDIT, customPath, PATHBUF);
    GetTrimmed(IDC_ICON_EDIT, icon, PATHBUF);
    GetTrimmed(IDC_MINGW_EDIT, mingw, PATHBUF);

    if (!src[0]) {
        MessageBoxW(g_hwnd, L"Select a source file.", L"Error", MB_ICONERROR);
        return;
    }
    if (!IsFile(src)) {
        MessageBoxW(g_hwnd, L"Invalid source file.", L"Error", MB_ICONERROR);
        return;
    }
    if (!IsDir(mingw)) {
        MessageBoxW(g_hwnd, L"Invalid MinGW bin path.", L"Error", MB_ICONERROR);
        return;
    }
    if (Checked(IDC_PATH_CHK) && !IsDir(customPath)) {
        MessageBoxW(g_hwnd, L"Custom output path is invalid.", L"Error", MB_ICONERROR);
        return;
    }
    if (Checked(IDC_ICON_CHK) && (!icon[0] || !IsFile(icon))) {
        MessageBoxW(g_hwnd, L"Invalid icon file.", L"Error", MB_ICONERROR);
        return;
    }

    j = (Job *)calloc(1, sizeof *j);
    if (!j) return;
    j->hwnd = g_hwnd;
    BuildFromUI(&j->b, FALSE);

    EnableWindow(GetDlgItem(g_hwnd, IDC_COMPILE), FALSE);
    SetDlgItemTextW(g_hwnd, IDC_STATUS, L"Compiling...");

    h = CreateThread(NULL, 0, Worker, j, 0, NULL);
    if (!h) {
        free(j);
        EnableWindow(GetDlgItem(g_hwnd, IDC_COMPILE), TRUE);
        SetDlgItemTextW(g_hwnd, IDC_STATUS, L"");
        MessageBoxW(g_hwnd, L"Could not start the compile thread.", L"Error", MB_ICONERROR);
        return;
    }
    CloseHandle(h);
}

static BOOL BrowseFolder(HWND owner, wchar_t *out)
{
    BROWSEINFOW bi;
    LPITEMIDLIST pidl;
    BOOL ok;

    memset(&bi, 0, sizeof bi);
    bi.hwndOwner = owner;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return FALSE;
    ok = SHGetPathFromIDListW(pidl, out);
    CoTaskMemFree(pidl);
    return ok;
}

static BOOL BrowseFile(HWND owner, const wchar_t *filter, wchar_t *out)
{
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof ofn);
    out[0] = 0;
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = out;
    ofn.nMaxFile = PATHBUF;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    return GetOpenFileNameW(&ofn);
}

static HWND Mk(HWND parent, const wchar_t *cls, const wchar_t *text, DWORD style,
               int x, int y, int w, int h, int id, DWORD ex)
{
    return CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style,
                           x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
}

static BOOL CALLBACK SetFontProc(HWND h, LPARAM lp)
{
    SendMessageW(h, WM_SETFONT, (WPARAM)lp, TRUE);
    return TRUE;
}

static void CreateControls(HWND hwnd)
{
    const DWORD ED = ES_AUTOHSCROLL | WS_TABSTOP;
    const DWORD EDX = WS_EX_CLIENTEDGE;
    const DWORD BTN = BS_PUSHBUTTON | WS_TABSTOP;
    wchar_t mingw[PATHBUF];
    NONCLIENTMETRICSW ncm;
    int i;

    Mk(hwnd, L"STATIC", L"MinGW bin Path:", SS_LEFT, 20, 10, 300, 18, 0, 0);
    Mk(hwnd, L"EDIT", L"", ED, 20, 30, 480, 22, IDC_MINGW_EDIT, EDX);
    Mk(hwnd, L"BUTTON", L"Browse", BTN, 510, 29, 90, 24, IDC_MINGW_BROWSE, 0);

    Mk(hwnd, L"STATIC", L"Source File:", SS_LEFT, 20, 65, 300, 18, 0, 0);
    Mk(hwnd, L"EDIT", L"", ED, 20, 85, 480, 22, IDC_SRC_EDIT, EDX);
    Mk(hwnd, L"BUTTON", L"Browse", BTN, 510, 84, 90, 24, IDC_SRC_BROWSE, 0);

    Mk(hwnd, L"BUTTON", L"C", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 20, 120, 60, 20, IDC_LANG_C, 0);
    Mk(hwnd, L"BUTTON", L"C++", BS_AUTORADIOBUTTON, 90, 120, 70, 20, IDC_LANG_CPP, 0);

    Mk(hwnd, L"STATIC", L"App Type:", SS_LEFT | WS_GROUP, 20, 152, 70, 18, 0, 0);
    Mk(hwnd, L"BUTTON", L"Console", BS_AUTORADIOBUTTON | WS_TABSTOP, 95, 150, 80, 20, IDC_APP_CONSOLE, 0);
    Mk(hwnd, L"BUTTON", L"GUI", BS_AUTORADIOBUTTON, 180, 150, 60, 20, IDC_APP_GUI, 0);

    Mk(hwnd, L"BUTTON", L"Link OpenGL (-lopengl32)", BS_AUTOCHECKBOX | WS_GROUP | WS_TABSTOP,
       20, 180, 250, 20, IDC_OPENGL, 0);

    Mk(hwnd, L"BUTTON", L"Custom filename", BS_AUTOCHECKBOX | WS_TABSTOP, 20, 210, 200, 20, IDC_NAME_CHK, 0);
    Mk(hwnd, L"EDIT", L"", ED, 20, 232, 580, 22, IDC_NAME_EDIT, EDX);

    Mk(hwnd, L"BUTTON", L"Custom output folder", BS_AUTOCHECKBOX | WS_TABSTOP, 20, 264, 200, 20, IDC_PATH_CHK, 0);
    Mk(hwnd, L"EDIT", L"", ED, 20, 286, 480, 22, IDC_PATH_EDIT, EDX);
    Mk(hwnd, L"BUTTON", L"Browse", BTN, 510, 285, 90, 24, IDC_PATH_BROWSE, 0);

    Mk(hwnd, L"BUTTON", L"Include icon", BS_AUTOCHECKBOX | WS_TABSTOP, 20, 318, 200, 20, IDC_ICON_CHK, 0);
    Mk(hwnd, L"EDIT", L"", ED, 20, 340, 480, 22, IDC_ICON_EDIT, EDX);
    Mk(hwnd, L"BUTTON", L"Browse", BTN, 510, 339, 90, 24, IDC_ICON_BROWSE, 0);

    Mk(hwnd, L"STATIC", L"Optimization Level:", SS_LEFT | WS_GROUP, 20, 376, 200, 18, 0, 0);
    for (i = 0; i < OPT_COUNT; i++) {
        DWORD st = BS_AUTORADIOBUTTON | (i == 0 ? WS_TABSTOP : 0);
        Mk(hwnd, L"BUTTON", OPTS[i].flag, st, 30, 398 + i * 24, 80, 20, IDC_OPT0 + i, 0);
        Mk(hwnd, L"STATIC", OPTS[i].desc, SS_LEFT, 115, 400 + i * 24, 300, 16, IDC_INFO0 + i, 0);
    }

    Mk(hwnd, L"BUTTON", L"Compile", BS_DEFPUSHBUTTON | WS_GROUP | WS_TABSTOP, 20, 555, 110, 28, IDC_COMPILE, 0);
    Mk(hwnd, L"STATIC", L"", SS_LEFT, 145, 562, 250, 18, IDC_STATUS, 0);

    Mk(hwnd, L"STATIC", L"Live Command Preview:", SS_LEFT, 20, 598, 300, 18, 0, 0);
    Mk(hwnd, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
       20, 618, 580, 72, IDC_PREVIEW, EDX);

    memset(&ncm, 0, sizeof ncm);
    ncm.cbSize = sizeof ncm;
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0))
        g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    if (!g_font) g_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    EnumChildWindows(hwnd, SetFontProc, (LPARAM)g_font);

    g_mono = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                         FIXED_PITCH | FF_MODERN, L"Consolas");
    if (g_mono) SendDlgItemMessageW(hwnd, IDC_PREVIEW, WM_SETFONT, (WPARAM)g_mono, TRUE);

    LoadMingwPath(mingw, PATHBUF);
    SetDlgItemTextW(hwnd, IDC_MINGW_EDIT, mingw);
    CheckRadioButton(hwnd, IDC_LANG_C, IDC_LANG_CPP, IDC_LANG_C);
    CheckRadioButton(hwnd, IDC_APP_CONSOLE, IDC_APP_GUI, IDC_APP_CONSOLE);
    CheckRadioButton(hwnd, IDC_OPT0, IDC_OPT0 + OPT_COUNT - 1, IDC_OPT0 + 2);

    EnableWindow(GetDlgItem(hwnd, IDC_NAME_EDIT), FALSE);
    EnableWindow(GetDlgItem(hwnd, IDC_PATH_EDIT), FALSE);
    EnableWindow(GetDlgItem(hwnd, IDC_PATH_BROWSE), FALSE);
    EnableWindow(GetDlgItem(hwnd, IDC_ICON_EDIT), FALSE);
    EnableWindow(GetDlgItem(hwnd, IDC_ICON_BROWSE), FALSE);

    g_ready = TRUE;
    UpdatePreview();
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    wchar_t buf[PATHBUF];

    switch (msg) {
    case WM_CREATE:
        g_hwnd = hwnd;
        CreateControls(hwnd);
        return 0;

    case WM_CTLCOLORSTATIC: {
        int id = GetDlgCtrlID((HWND)lp);
        if (id == IDC_STATUS || (id >= IDC_INFO0 && id < IDC_INFO0 + OPT_COUNT)) {
            SetTextColor((HDC)wp, id == IDC_STATUS ? RGB(0, 0, 255) : RGB(96, 96, 96));
            SetBkColor((HDC)wp, GetSysColor(COLOR_BTNFACE));
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        break;
    }

    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);

        switch (id) {
        case IDC_PREVIEW:
            return 0;
        case IDC_MINGW_BROWSE:
            if (BrowseFolder(hwnd, buf)) SetDlgItemTextW(hwnd, IDC_MINGW_EDIT, buf);
            return 0;
        case IDC_SRC_BROWSE:
            if (BrowseFile(hwnd, L"C/C++ source files\0*.c;*.cpp\0All files\0*.*\0", buf))
                SetDlgItemTextW(hwnd, IDC_SRC_EDIT, buf);
            return 0;
        case IDC_PATH_BROWSE:
            if (BrowseFolder(hwnd, buf)) SetDlgItemTextW(hwnd, IDC_PATH_EDIT, buf);
            return 0;
        case IDC_ICON_BROWSE:
            if (BrowseFile(hwnd, L"Icon files\0*.ico\0", buf))
                SetDlgItemTextW(hwnd, IDC_ICON_EDIT, buf);
            return 0;
        case IDC_COMPILE:
            if (code == BN_CLICKED) StartCompile();
            return 0;
        case IDC_NAME_CHK:
            EnableWindow(GetDlgItem(hwnd, IDC_NAME_EDIT), Checked(IDC_NAME_CHK));
            break;
        case IDC_PATH_CHK: {
            BOOL on = Checked(IDC_PATH_CHK);
            EnableWindow(GetDlgItem(hwnd, IDC_PATH_EDIT), on);
            EnableWindow(GetDlgItem(hwnd, IDC_PATH_BROWSE), on);
            break;
        }
        case IDC_ICON_CHK: {
            BOOL on = Checked(IDC_ICON_CHK);
            EnableWindow(GetDlgItem(hwnd, IDC_ICON_EDIT), on);
            EnableWindow(GetDlgItem(hwnd, IDC_ICON_BROWSE), on);
            break;
        }
        }

        if (g_ready) {
            if (id == IDC_MINGW_EDIT && code == EN_CHANGE) SaveMingwPath();
            if (code == EN_CHANGE || code == BN_CLICKED) UpdatePreview();
        }
        return 0;
    }

    case WM_APP_DONE: {
        Result *r = (Result *)lp;
        EnableWindow(GetDlgItem(hwnd, IDC_COMPILE), TRUE);
        SetDlgItemTextW(hwnd, IDC_STATUS, L"");
        if (r) {
            if (r->ok) {
                MessageBoxW(hwnd, r->text, r->title, MB_ICONINFORMATION);
                ShellExecuteW(hwnd, L"open", r->outDir, NULL, NULL, SW_SHOWNORMAL);
            } else {
                MessageBoxW(hwnd, r->text, r->title, MB_ICONERROR);
            }
            free(r);
        }
        return 0;
    }

    case WM_DESTROY:
        if (g_mono) DeleteObject(g_mono);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmdLine, int show)
{
    WNDCLASSEXW wc;
    INITCOMMONCONTROLSEX icc;
    RECT rc = { 0, 0, 620, 700 };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    HWND hwnd;
    MSG m;
    HICON hIconBig = NULL, hIconSm = NULL;

    (void)hPrev; (void)cmdLine;
    g_inst = hInst;

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    icc.dwSize = sizeof icc;
    icc.dwICC = ICC_WIN95_CLASSES;
    InitCommonControlsEx(&icc);

    InitIniPath();

    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    ExtractIconExW(L"shell32.dll", -154, &hIconBig, &hIconSm, 1);
    wc.hIcon = hIconBig ? hIconBig : LoadIconW(NULL, IDI_APPLICATION);
    wc.hIconSm = hIconSm ? hIconSm : wc.hIcon;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"MinGWCompilerGUI";
    if (!RegisterClassExW(&wc)) return 1;

    AdjustWindowRect(&rc, style, FALSE);
    hwnd = CreateWindowExW(0, wc.lpszClassName, L"MinGW Compiler GUI", style,
                           CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
                           NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }

    if (hIconBig) DestroyIcon(hIconBig);
    if (hIconSm) DestroyIcon(hIconSm);
    CoUninitialize();
    return (int)m.wParam;
}
