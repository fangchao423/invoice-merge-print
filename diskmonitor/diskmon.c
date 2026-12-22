#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#ifndef ULW_ALPHA
#define ULW_ALPHA 0x00000002
#endif
#ifndef AC_SRC_ALPHA
#define AC_SRC_ALPHA 0x01
#endif
#ifndef CLEARTYPE_QUALITY
#define CLEARTYPE_QUALITY 5
#endif
#ifndef ANTIALIASED_QUALITY
#define ANTIALIASED_QUALITY 4
#endif

/* 逻辑尺寸（96dpi 基准），运行时按系统 DPI 缩放 */
#define W 280
#define COL_W 122
#define GAP 12
#define BAR_H 8

/* COLORREF = 0x00BBGGRR */
#define C_BG       0xFFFFFF
#define C_TEXT     0x37291F
#define C_SUB      0x80726B
#define C_GREEN    0x8A9F0E
#define C_RED      0x4835DC

static double g_scale = 1.0;
#define SC(x) ((int)((x) * g_scale + 0.5))
static int gW, gColW, gGap, gBarH;

static HWND  g_hwnd;
static HDC   g_hdcScreen, g_hdcMem;
static HBITMAP g_hbmp;
static unsigned char *g_bits;
static BLENDFUNCTION g_blend;
static POINT g_ptSrc = {0, 0};
static SIZE  g_size;
static int   g_h = 48;
static POINT g_pos = {0, 0};
static HFONT g_fDrive, g_fPct, g_fInfo;
static HMENU g_menu;
static int   g_drag = 0;
static POINT g_dragPt;
static int   g_locked = 1;   /* 默认固定，重启保持 */
static int   g_autostart = 0;

typedef BOOL (WINAPI *PFN_ULW)(HWND, HDC, POINT *, SIZE *, HDC, POINT *,
                               COLORREF, BLENDFUNCTION *, DWORD);
static PFN_ULW g_pULW = NULL;

/* 注册表函数动态加载（TCC 无 advapi32 导入库） */
typedef LONG (WINAPI *PFN_ROK)(HKEY, const WCHAR *, DWORD, DWORD, HKEY *);
typedef LONG (WINAPI *PFN_RQV)(HKEY, const WCHAR *, DWORD *, DWORD *, BYTE *, DWORD *);
typedef LONG (WINAPI *PFN_RSV)(HKEY, const WCHAR *, DWORD, DWORD, const BYTE *, DWORD);
typedef LONG (WINAPI *PFN_RDV)(HKEY, const WCHAR *);
typedef LONG (WINAPI *PFN_RC)(HKEY);
typedef LONG (WINAPI *PFN_RCK)(HKEY, const WCHAR *, DWORD, const WCHAR *, DWORD, DWORD, void *, HKEY *, DWORD *);
typedef BOOL (WINAPI *PFN_SPA)(void);
static PFN_ROK pRegOpen = NULL;
static PFN_RQV pRegQuery = NULL;
static PFN_RSV pRegSet = NULL;
static PFN_RDV pRegDel = NULL;
static PFN_RC  pRegClose = NULL;
static PFN_RCK pRegCreate = NULL;

static wchar_t *cat(wchar_t *dst, const wchar_t *src);

#define RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_NAME L"DiskMonitorMini"
#define CFG_KEY  L"Software\\DiskMonitorMini"

static void saveConfig(void) {
    HKEY hk = NULL; DWORD disp = 0;
    if (!pRegCreate) return;
    pRegCreate(HKEY_CURRENT_USER, CFG_KEY, 0, NULL, 0, 1 | 2, NULL, &hk, &disp);
    if (!hk) return;
    { DWORD v = (DWORD)g_pos.x; pRegSet(hk, L"PosX", 0, 4, (const BYTE *)&v, 4); }
    { DWORD v = (DWORD)g_locked; pRegSet(hk, L"Locked", 0, 4, (const BYTE *)&v, 4); }
    pRegClose(hk);
}

static void loadConfig(void) {
    HKEY hk = NULL; DWORD v, type, cb;
    if (!pRegOpen) return;
    if (pRegOpen(HKEY_CURRENT_USER, CFG_KEY, 0, 1, &hk) != 0 || !hk) return;
    cb = 4;
    if (pRegQuery(hk, L"PosX", NULL, &type, (BYTE *)&v, &cb) == 0 && type == 4 && cb == 4)
        g_pos.x = (int)v;
    cb = 4;
    if (pRegQuery(hk, L"Locked", NULL, &type, (BYTE *)&v, &cb) == 0 && type == 4 && cb == 4)
        g_locked = (int)v;
    pRegClose(hk);
}

static int taskbarRect(RECT *tr) {
    HWND tb = FindWindowW(L"Shell_TrayWnd", NULL);
    if (tb && GetWindowRect(tb, tr)) return 1;
    return 0;
}

static void dockToTaskbar(void) {
    RECT tr;
    int sw = GetSystemMetrics(0), sh = GetSystemMetrics(1);
    if (taskbarRect(&tr)) {
        int tw = tr.right - tr.left, th = tr.bottom - tr.top;
        if (tw >= th) {
            g_h = th;
            g_pos.y = tr.top;
            if (g_pos.x < tr.left) g_pos.x = tr.left;
            if (g_pos.x > tr.right - gW) g_pos.x = tr.right - gW;
        } else {
            g_h = th;
            g_pos.x = (tr.left > sw / 2) ? tr.left - gW : tr.right;
            if (g_pos.y < tr.top) g_pos.y = tr.top;
            if (g_pos.y > tr.bottom - g_h) g_pos.y = tr.bottom - g_h;
        }
    } else {
        g_h = SC(48);
        g_pos.x = sw - gW - SC(120);
        g_pos.y = sh - g_h;
    }
    if (g_pos.x < 0) g_pos.x = 0;
    if (g_pos.y < 0) g_pos.y = 0;
    if (g_pos.x > sw - gW) g_pos.x = sw - gW;
    if (g_pos.y > sh - g_h) g_pos.y = sh - g_h;
}

static HKEY openRunKey(void) {
    HKEY hk = NULL;
    if (!pRegOpen) return NULL;
    pRegOpen(HKEY_CURRENT_USER, RUN_KEY, 0, 1 | 2, &hk);
    return hk;
}

static int autoStartEnabled(void) {
    HKEY hk = openRunKey(); LONG r = -1;
    if (hk) { r = pRegQuery ? pRegQuery(hk, RUN_NAME, NULL, NULL, NULL, NULL) : -1; pRegClose(hk); }
    return r == 0;
}

static void buildRunValue(wchar_t *out) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(NULL, path, MAX_PATH);
    out[0] = L'"'; out[1] = 0;
    cat(out, path); cat(out, L"\"");
}

static void toggleAutoStart(void) {
    HKEY hk = openRunKey();
    if (!hk) return;
    if (g_autostart) { pRegDel(hk, RUN_NAME); g_autostart = 0; }
    else {
        wchar_t val[MAX_PATH + 4];
        buildRunValue(val);
        pRegSet(hk, RUN_NAME, 0, 1, (const BYTE *)val,
                (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
        g_autostart = 1;
    }
    pRegClose(hk);
}

static wchar_t *u64w(unsigned long long v, wchar_t *out) {
    wchar_t tmp[32]; int i = 0, n = 0;
    if (v == 0) { out[0] = L'0'; out[1] = 0; return out; }
    while (v > 0) { tmp[i++] = (wchar_t)(L'0' + (v % 10)); v /= 10; }
    while (i > 0) out[n++] = tmp[--i];
    out[n] = 0; return out;
}
static wchar_t *pctw(int p, wchar_t *out) {
    wchar_t tmp[8]; int i = 0, n = 0;
    if (p == 0) { out[0]=L'0'; out[1]=L'%'; out[2]=0; return out; }
    while (p > 0) { tmp[i++] = (wchar_t)(L'0' + (p % 10)); p /= 10; }
    while (i > 0) out[n++] = tmp[--i];
    out[n++] = L'%'; out[n] = 0; return out;
}
static wchar_t *cat(wchar_t *dst, const wchar_t *src) {
    while (*dst) dst++;
    while (*src) *dst++ = *src++;
    *dst = 0; return dst;
}

static HFONT mkfont(int px, int weight, const wchar_t *face) {
    return CreateFontW(px, 0, 0, 0, weight, 0, 0, 0,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

static void textAt(int x, int y, const wchar_t *s, HFONT f, COLORREF c) {
    SelectObject(g_hdcMem, f);
    SetTextColor(g_hdcMem, c);
    TextOutW(g_hdcMem, x, y, s, (int)wcslen(s));
}

static void textRight(int rx, int y, const wchar_t *s, HFONT f, COLORREF c) {
    SIZE sz;
    SelectObject(g_hdcMem, f);
    GetTextExtentPoint32W(g_hdcMem, s, (int)wcslen(s), &sz);
    SetTextColor(g_hdcMem, c);
    TextOutW(g_hdcMem, rx - sz.cx, y, s, (int)wcslen(s));
}

static COLORREF stateColor(int pct) {
    if (pct >= 85) return C_RED;
    return C_GREEN;
}

static void fillRound(int x1, int y1, int x2, int y2, int r, COLORREF c) {
    HRGN rgn = CreateRoundRectRgn(x1, y1, x2, y2, r, r);
    HBRUSH br = CreateSolidBrush(c);
    FillRgn(g_hdcMem, rgn, br);
    DeleteObject(br);
    DeleteObject(rgn);
}

static void bar(int x, int y, int w, int h, int pct, COLORREF c) {
    int fw = (int)((long long)w * pct / 100);
    if (fw > 1) fillRound(x, y, x + fw, y + h, h / 2, c);
}

static unsigned long long toGB(ULARGE_INTEGER v) {
    return (v.QuadPart + 536870912ULL) / 1073741824ULL;
}

static void drawDrive(int x, int idx) {
    wchar_t root[4];
    root[0] = (wchar_t)(L'C' + idx); root[1] = L':'; root[2] = L'\\'; root[3] = 0;
    ULARGE_INTEGER freeAv, total, freeTot;
    wchar_t drive[4], pctbuf[8], d2[48], nb[24];
    drive[0] = (wchar_t)(L'C' + idx); drive[1] = L':'; drive[2] = 0;

    BOOL ok = GetDiskFreeSpaceExW(root, &freeAv, &total, &freeTot);
    if (!ok || total.QuadPart == 0) {
        textAt(x + SC(2), SC(6), drive, g_fDrive, C_SUB);
        textRight(x + gColW - SC(2), SC(9), L"N/A", g_fPct, C_SUB);
        return;
    }

    int pct = (int)((total.QuadPart - freeTot.QuadPart) * 100 / total.QuadPart);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    unsigned long long freeGB = toGB(freeTot);
    COLORREF col = stateColor(pct);

    d2[0] = 0;
    cat(d2, L"\u53EF\u7528 "); cat(d2, u64w(freeGB, nb)); cat(d2, L"G");
    pctw(pct, pctbuf);
    textAt(x + SC(2), SC(6), drive, g_fDrive, C_TEXT);
    textAt(x + SC(40), SC(9), pctbuf, g_fPct, col);
    textRight(x + gColW - SC(2), SC(9), d2, g_fInfo, C_SUB);

    bar(x + SC(2), g_h - gBarH - SC(3), gColW - SC(4), gBarH, pct, col);
}

static void render(void) {
    if (!g_bits) return;
    dockToTaskbar();
    g_size.cx = gW; g_size.cy = g_h;

    /* 填充白底 RGB（alpha=0），文字/进度条绘制后与白混合，便于计算 alpha */
    memset(g_bits, 0, gW * g_h * 4);
    HBRUSH wb = CreateSolidBrush(C_BG);
    RECT rc; rc.left = 0; rc.top = 0; rc.right = gW; rc.bottom = g_h;
    FillRect(g_hdcMem, &rc, wb);
    DeleteObject(wb);
    SetBkMode(g_hdcMem, TRANSPARENT);

    int x0 = SC(12);
    drawDrive(x0, 0);
    drawDrive(x0 + gColW + gGap, 1);

    /* alpha 后处理：与白底的差异 → alpha，差异小=透明，差异大=不透明 */
    int n = gW * g_h;
    unsigned char *p = g_bits;
    for (int i = 0; i < n; i++, p += 4) {
        int d = 255 - p[0];
        if (255 - p[1] > d) d = 255 - p[1];
        if (255 - p[2] > d) d = 255 - p[2];
        if (d > 4) {
            int a = d * 3;
            /* 预乘 alpha：RGB 必须乘 alpha/255，否则 AC_SRC_ALPHA 下颜色失真 */
            int al = (a > 255) ? 255 : a;
            p[0] = (unsigned char)((int)p[0] * al / 255);
            p[1] = (unsigned char)((int)p[1] * al / 255);
            p[2] = (unsigned char)((int)p[2] * al / 255);
            p[3] = (unsigned char)al;
        } else {
            /* 背景：预乘 alpha=0 时 RGB 必须为 0，否则显示为纯白 */
            p[0] = p[1] = p[2] = 0;
            p[3] = 0;
        }
    }

    g_pULW(g_hwnd, g_hdcScreen, &g_pos, &g_size,
        g_hdcMem, &g_ptSrc, 0, &g_blend, ULW_ALPHA);
    /* UpdateLayeredWindow 会移出置顶组，立即拉回 */
    SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

/* 检测式置顶：被盖才置顶，平时不碰 Z 序 */
static void ensureTop(void) {
    RECT rc; POINT pt; HWND at;
    if (!GetWindowRect(g_hwnd, &rc)) return;
    pt.x = (rc.left + rc.right) / 2;
    pt.y = (rc.top + rc.bottom) / 2;
    at = WindowFromPoint(pt);
    if (at != g_hwnd && !IsChild(g_hwnd, at)) {
        SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_LBUTTONDOWN:
        if (g_locked) return 0;
        g_drag = 1;
        g_dragPt.x = LOWORD(l); g_dragPt.y = HIWORD(l);
        SetCapture(h);
        return 0;
    case WM_MOUSEMOVE:
        if (g_drag && !g_locked) {
            POINT cur; GetCursorPos(&cur);
            g_pos.x = cur.x - g_dragPt.x;
            dockToTaskbar();
            SetWindowPos(h, HWND_TOPMOST, g_pos.x, g_pos.y, 0, 0,
                SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            g_pULW(h, g_hdcScreen, &g_pos, &g_size,
                g_hdcMem, &g_ptSrc, 0, &g_blend, ULW_ALPHA);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_drag) saveConfig();
        g_drag = 0; ReleaseCapture(); return 0;
    case WM_RBUTTONUP: {
        POINT p; GetCursorPos(&p);
        SetForegroundWindow(h);
        CheckMenuItem(g_menu, 20, g_locked ? MF_CHECKED : MF_UNCHECKED);
        CheckMenuItem(g_menu, 21, g_autostart ? MF_CHECKED : MF_UNCHECKED);
        TrackPopupMenu(g_menu, TPM_RIGHTBUTTON, p.x, p.y, 0, h, NULL);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == 1) DestroyWindow(h);
        else if (id == 20) { g_locked = !g_locked; saveConfig(); }
        else if (id == 21) toggleAutoStart();
        return 0;
    }
    case WM_TIMER:
        if (w == 1) render();
        else if (w == 2) ensureTop();
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_DESTROY:
        KillTimer(h, 1); KillTimer(h, 2);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

/* ---- 崩溃自动重启：异常过滤器 + 冷却，零额外进程 ---- */
typedef LONG (WINAPI *PFN_RAR)(const WCHAR *, DWORD);
typedef HINSTANCE (WINAPI *PFN_SEW)(HWND, const WCHAR *, const WCHAR *,
                                     const WCHAR *, const WCHAR *, int);

static unsigned long long ft64(FILETIME f) {
    return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *ep) {
    (void)ep;
    int allow = 1;
    FILETIME now, last;
    DWORD cb = sizeof(last);
    HKEY hk = NULL;

    GetSystemTimeAsFileTime(&now);
    if (pRegCreate && pRegQuery && pRegSet) {
        pRegCreate(HKEY_CURRENT_USER, CFG_KEY, 0, NULL, 0, 1 | 2, NULL, &hk, NULL);
        if (hk) {
            if (pRegQuery(hk, L"LastCrash", NULL, NULL, (BYTE *)&last, &cb) == 0 &&
                cb == sizeof(last) &&
                (ft64(now) - ft64(last)) < 50000000ULL)   /* 5 秒内重复崩溃则不重启 */
                allow = 0;
            if (allow) pRegSet(hk, L"LastCrash", 0, 3, (BYTE *)&now, sizeof(now));
            pRegClose(hk);
        }
    }
    if (allow) {
        HMODULE sh = LoadLibraryW(L"shell32.dll");
        if (sh) {
            PFN_SEW p = (PFN_SEW)GetProcAddress(sh, "ShellExecuteW");
            if (p) {
                WCHAR exe[MAX_PATH];
                GetModuleFileNameW(NULL, exe, MAX_PATH);
                p(NULL, L"open", exe, NULL, NULL, SW_SHOWNORMAL);
            }
            FreeLibrary(sh);
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show) {
    (void)prev; (void)cmd; (void)show;

    /* DPI 感知：字体按物理像素原生渲染，避免位图拉伸发虚 */
    {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        PFN_SPA pSPA = u32 ? (PFN_SPA)GetProcAddress(u32, "SetProcessDPIAware") : NULL;
        if (pSPA) pSPA();
    }
    {
        HDC h = GetDC(NULL);
        int dpi = GetDeviceCaps(h, LOGPIXELSX);
        ReleaseDC(NULL, h);
        g_scale = (double)dpi / 96.0;
        if (g_scale < 1.0) g_scale = 1.0;
    }
    gW = SC(W); gColW = SC(COL_W); gGap = SC(GAP); gBarH = SC(BAR_H);

    g_pULW = (PFN_ULW)GetProcAddress(GetModuleHandleW(L"user32.dll"), "UpdateLayeredWindow");
    if (!g_pULW) return 0;

    HANDLE mx = CreateMutexW(NULL, TRUE, L"DiskMonitorMiniSingleton2");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    {
        HMODULE adv = LoadLibraryW(L"advapi32.dll");
        if (adv) {
            pRegOpen   = (PFN_ROK)GetProcAddress(adv, "RegOpenKeyExW");
            pRegQuery  = (PFN_RQV)GetProcAddress(adv, "RegQueryValueExW");
            pRegSet    = (PFN_RSV)GetProcAddress(adv, "RegSetValueExW");
            pRegDel    = (PFN_RDV)GetProcAddress(adv, "RegDeleteValueW");
            pRegClose  = (PFN_RC)GetProcAddress(adv, "RegCloseKey");
            pRegCreate = (PFN_RCK)GetProcAddress(adv, "RegCreateKeyExW");
        }
    }
    g_autostart = autoStartEnabled();

    /* 崩溃自愈：官方 API + 异常过滤器双保险，无额外进程 */
    {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        PFN_RAR pRAR = k32 ? (PFN_RAR)GetProcAddress(k32, "RegisterApplicationRestart") : NULL;
        if (pRAR) pRAR(NULL, 0);   /* 崩溃后由 Windows 自动重启，正常退出不触发 */
        SetUnhandledExceptionFilter(CrashFilter);
    }

    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"DiskMonitorMiniClass2";
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    RegisterClassW(&wc);

    g_pos.x = GetSystemMetrics(0) - gW - SC(120);
    g_pos.y = GetSystemMetrics(1) - SC(48);
    loadConfig();
    dockToTaskbar();

    g_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"DiskMonitorMiniClass2", L"Disk Monitor", WS_POPUP,
        g_pos.x, g_pos.y, gW, g_h, NULL, NULL, inst, NULL);

    g_hdcScreen = GetDC(NULL);
    {
        BITMAPINFO bi;
        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = gW;
        bi.bmiHeader.biHeight = g_h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        g_hbmp = CreateDIBSection(g_hdcScreen, &bi, DIB_RGB_COLORS, (void **)&g_bits, NULL, 0);
    }
    g_hdcMem = CreateCompatibleDC(g_hdcScreen);
    SelectObject(g_hdcMem, g_hbmp);

    g_blend.BlendOp = AC_SRC_OVER;
    g_blend.BlendFlags = 0;
    g_blend.SourceConstantAlpha = 255;
    g_blend.AlphaFormat = AC_SRC_ALPHA;

    g_fDrive = mkfont(-SC(18), FW_BOLD, L"Consolas");
    g_fPct   = mkfont(-SC(15), FW_BOLD, L"Consolas");
    g_fInfo  = mkfont(-SC(12), FW_NORMAL, L"Microsoft YaHei UI");

    g_menu = CreatePopupMenu();
    AppendMenuW(g_menu, MF_STRING, 20, L"\u56FA\u5B9A\u4F4D\u7F6E");
    AppendMenuW(g_menu, MF_STRING, 21, L"\u5F00\u673A\u81EA\u542F");
    AppendMenuW(g_menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(g_menu, MF_STRING, 1, L"\u9000\u51FA");

    ShowWindow(g_hwnd, SW_SHOW);
    render();
    SetTimer(g_hwnd, 1, 10000, NULL);
    SetTimer(g_hwnd, 2, 80, NULL);   /* 置顶检测：被盖后最快 80ms 恢复，消除肉眼可见的闪烁 */

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DeleteObject(g_hbmp); DeleteDC(g_hdcMem);
    ReleaseDC(NULL, g_hdcScreen);
    DestroyMenu(g_menu);
    CloseHandle(mx);
    return 0;
}
