// Audio Toggle (version native C) - un clic sur l'icône bascule la sortie audio par défaut.
// Conçu pour être le plus léger et discret possible :
//  - Win32 + COM pur, aucun runtime .NET, un seul thread à nous ;
//  - aucun minuteur ni sondage : l'icône se met à jour uniquement sur notification de Windows ;
//  - la mémoire inutilisée est rendue à Windows après chaque action.
// Compilation : build.cmd (Zig : zig cc).
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <mmdeviceapi.h>
#include <propidl.h>
#include "AudioToggle.h"

// --- GUID (définis ici pour ne dépendre d'aucune bibliothèque d'import) ---
static const GUID CLSID_MMDevEnum = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID IID_MMDevEnum   = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID IID_NotifClient = {0x7991EEC9, 0x7E89, 0x4D85, {0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0}};
static const GUID IID_Unknown     = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID CLSID_PolicyCfg = {0x870AF99C, 0x171D, 0x4F9E, {0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9}};
static const GUID IID_PolicyCfg   = {0xF8679F50, 0x850A, 0x41CF, {0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8}};
static const PROPERTYKEY PK_FriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
static const PROPERTYKEY PK_FormFactor   = {{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};

// Interface non documentée utilisée par Windows lui-même pour changer la sortie par défaut (stable depuis Windows 7)
typedef struct IPolicyConfig IPolicyConfig;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(IPolicyConfig *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(IPolicyConfig *);
    ULONG (STDMETHODCALLTYPE *Release)(IPolicyConfig *);
    void *unused[10];
    HRESULT (STDMETHODCALLTYPE *SetDefaultEndpoint)(IPolicyConfig *, LPCWSTR, ERole);
} IPolicyConfigVtbl;
struct IPolicyConfig { const IPolicyConfigVtbl *lpVtbl; };

#define REG_KEY L"Software\\AudioToggle"
#define RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_NAME L"AudioToggle"
#define MAXDEV 32

#define WM_TRAY (WM_APP + 1)
#define WM_AUDIOCHANGED (WM_APP + 2)
#define TIMER_DEBOUNCE 1
enum { CMD_TOGGLE = 1, CMD_SETTINGS, CMD_STARTUP, CMD_QUIT, CMD_DEV = 100, CMD_PICK = 200 };

typedef struct { WCHAR id[160]; WCHAR name[128]; int kind; BOOL isDefault, inCycle; } Dev;

static Dev devs[MAXDEV];
static int ndev;
static IMMDeviceEnumerator *en;
static HWND hwnd;
static UINT taskbarCreated;
static HICON icons[ICO_COUNT];
static int shownIcon = -1;
static WCHAR shownTip[128];

// ---------------- Réglages (registre) ----------------
static DWORD ReadCycle(WCHAR *buf, DWORD cch)
{
    DWORD cb = cch * sizeof(WCHAR);
    buf[0] = buf[1] = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, REG_KEY, L"Cycle", RRF_RT_REG_MULTI_SZ, NULL, buf, &cb) != ERROR_SUCCESS) return 0;
    return cb / sizeof(WCHAR);
}

static BOOL InMulti(const WCHAR *multi, const WCHAR *id)
{
    for (const WCHAR *p = multi; *p; p += lstrlenW(p) + 1)
        if (lstrcmpiW(p, id) == 0) return TRUE;
    return FALSE;
}

static void SetInCycle(const WCHAR *id, BOOL on)
{
    static WCHAR cur[4096], out[4200];
    ReadCycle(cur, 4096);
    WCHAR *o = out;
    for (const WCHAR *p = cur; *p; p += lstrlenW(p) + 1)
        if (lstrcmpiW(p, id) != 0 && o - out + lstrlenW(p) + 2 < 4096) { lstrcpyW(o, p); o += lstrlenW(p) + 1; }
    if (on) { lstrcpyW(o, id); o += lstrlenW(id) + 1; }
    *o++ = 0;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS)
    {
        RegSetValueExW(k, L"Cycle", 0, REG_MULTI_SZ, (const BYTE *)out, (DWORD)((o - out) * sizeof(WCHAR)));
        RegCloseKey(k);
    }
}

static BOOL StartupEnabled(void)
{
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_NAME, RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}

static void SetStartup(BOOL on)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    if (on)
    {
        WCHAR path[MAX_PATH + 2], v[MAX_PATH + 4];
        GetModuleFileNameW(NULL, path, MAX_PATH);
        wsprintfW(v, L"\"%s\"", path);
        RegSetValueExW(k, RUN_NAME, 0, REG_SZ, (const BYTE *)v, (DWORD)((lstrlenW(v) + 1) * sizeof(WCHAR)));
    }
    else RegDeleteValueW(k, RUN_NAME);
    RegCloseKey(k);
}

// ---------------- Audio ----------------
static void LoadDevices(void)
{
    static WCHAR cycle[4096];
    WCHAR def[160] = L"";
    IMMDevice *d;
    LPWSTR s;
    ndev = 0;
    if (!en) return;
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eMultimedia, &d)))
    {
        if (SUCCEEDED(IMMDevice_GetId(d, &s))) { lstrcpynW(def, s, 160); CoTaskMemFree(s); }
        IMMDevice_Release(d);
    }
    IMMDeviceCollection *col;
    if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &col))) return;
    ReadCycle(cycle, 4096);
    UINT n = 0;
    IMMDeviceCollection_GetCount(col, &n);
    for (UINT i = 0; i < n && ndev < MAXDEV; i++)
    {
        if (FAILED(IMMDeviceCollection_Item(col, i, &d))) continue;
        Dev *v = &devs[ndev];
        if (SUCCEEDED(IMMDevice_GetId(d, &s)))
        {
            lstrcpynW(v->id, s, 160);
            CoTaskMemFree(s);
            lstrcpyW(v->name, L"Sortie audio");
            v->kind = 0;
            IPropertyStore *ps;
            if (SUCCEEDED(IMMDevice_OpenPropertyStore(d, STGM_READ, &ps)))
            {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(IPropertyStore_GetValue(ps, &PK_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
                    lstrcpynW(v->name, pv.pwszVal, 128);
                PropVariantClear(&pv);
                if (SUCCEEDED(IPropertyStore_GetValue(ps, &PK_FormFactor, &pv)) && pv.vt == VT_UI4)
                    v->kind = (pv.ulVal == 3 || pv.ulVal == 5 || pv.ulVal == 6) ? 1 : pv.ulVal == 9 ? 2 : 0; // casque / écran
                PropVariantClear(&pv);
                IPropertyStore_Release(ps);
            }
            v->isDefault = lstrcmpiW(v->id, def) == 0;
            v->inCycle = InMulti(cycle, v->id);
            ndev++;
        }
        IMMDevice_Release(d);
    }
    IMMDeviceCollection_Release(col);
}

// Sorties du cycle : celles cochées, ou toutes s'il y en a moins de 2 de cochées
static int Cycle(int *idx)
{
    int c = 0;
    for (int i = 0; i < ndev; i++) if (devs[i].inCycle) idx[c++] = i;
    if (c >= 2) return c;
    for (int i = 0; i < ndev; i++) idx[i] = i;
    return ndev;
}

static int Current(void)
{
    for (int i = 0; i < ndev; i++) if (devs[i].isDefault) return i;
    return -1;
}

static int Next(void)
{
    int idx[MAXDEV], c = Cycle(idx), cur = -1, me = Current();
    if (c < 2) return -1;
    for (int i = 0; i < c; i++) if (idx[i] == me) { cur = i; break; }
    return idx[(cur + 1) % c];
}

static BOOL SetDefault(const WCHAR *id)
{
    IPolicyConfig *pc;
    if (FAILED(CoCreateInstance(&CLSID_PolicyCfg, NULL, CLSCTX_ALL, &IID_PolicyCfg, (void **)&pc))) return FALSE;
    HRESULT r = pc->lpVtbl->SetDefaultEndpoint(pc, id, eConsole);
    r |= pc->lpVtbl->SetDefaultEndpoint(pc, id, eMultimedia);
    r |= pc->lpVtbl->SetDefaultEndpoint(pc, id, eCommunications);
    pc->lpVtbl->Release(pc);
    return SUCCEEDED(r);
}

// ---------------- Notifications de Windows (autre thread : on se contente de poster un message) ----------------
static HRESULT STDMETHODCALLTYPE N_QueryInterface(IMMNotificationClient *t, REFIID r, void **pp)
{
    if (IsEqualIID(r, &IID_Unknown) || IsEqualIID(r, &IID_NotifClient)) { *pp = t; return S_OK; }
    *pp = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE N_AddRef(IMMNotificationClient *t) { (void)t; return 1; }
static ULONG STDMETHODCALLTYPE N_Release(IMMNotificationClient *t) { (void)t; return 1; }
static void Ping(void) { PostMessageW(hwnd, WM_AUDIOCHANGED, 0, 0); }
static HRESULT STDMETHODCALLTYPE N_StateChanged(IMMNotificationClient *t, LPCWSTR id, DWORD st) { (void)t; (void)id; (void)st; Ping(); return S_OK; }
static HRESULT STDMETHODCALLTYPE N_Added(IMMNotificationClient *t, LPCWSTR id) { (void)t; (void)id; Ping(); return S_OK; }
static HRESULT STDMETHODCALLTYPE N_Removed(IMMNotificationClient *t, LPCWSTR id) { (void)t; (void)id; Ping(); return S_OK; }
static HRESULT STDMETHODCALLTYPE N_DefaultChanged(IMMNotificationClient *t, EDataFlow f, ERole r, LPCWSTR id) { (void)t; (void)r; (void)id; if (f == eRender) Ping(); return S_OK; }
static HRESULT STDMETHODCALLTYPE N_PropChanged(IMMNotificationClient *t, LPCWSTR id, const PROPERTYKEY k) { (void)t; (void)id; (void)k; return S_OK; }
static IMMNotificationClientVtbl notifVtbl = { N_QueryInterface, N_AddRef, N_Release, N_StateChanged, N_Added, N_Removed, N_DefaultChanged, N_PropChanged };
static IMMNotificationClient notif = { &notifVtbl };

// ---------------- Icône de notification ----------------
static void Trim(void) { SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }

static HICON GetIcon(int i)
{
    if (!icons[i])
    {
        int cx = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
        icons[i] = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(ICO_FIRST + i), IMAGE_ICON, cx, cx, 0);
    }
    return icons[i];
}

// Forme selon le type (haut-parleurs / casque / écran), couleur selon la position dans le cycle
static int IconIndex(void)
{
    int me = Current();
    if (me < 0) return ICO_NA;
    int idx[MAXDEV], c = Cycle(idx), slot = 2;
    for (int i = 0; i < c && i < 2; i++) if (idx[i] == me) slot = i;
    return devs[me].kind * 3 + slot;
}

static void BuildTip(WCHAR *tip)
{
    int me = Current(), nx = Next();
    if (me < 0) { lstrcpyW(tip, L"Audio : aucune sortie active"); return; }
    WCHAR t[300];
    if (nx >= 0 && nx != me) wsprintfW(t, L"Sortie : %s\nClic \x2192 %s", devs[me].name, devs[nx].name);
    else wsprintfW(t, L"Sortie : %s", devs[me].name);
    lstrcpynW(tip, t, 128);
}

static void InitNid(NOTIFYICONDATAW *n, UINT flags)
{
    ZeroMemory(n, sizeof *n);
    n->cbSize = sizeof *n;
    n->hWnd = hwnd;
    n->uID = 1;
    n->uFlags = flags;
}

static void UpdateIcon(BOOL add)
{
    NOTIFYICONDATAW n;
    int ic = IconIndex();
    WCHAR tip[128];
    BuildTip(tip);
    if (!add && ic == shownIcon && lstrcmpW(tip, shownTip) == 0) return; // rien n'a changé : aucun appel au shell
    InitNid(&n, NIF_ICON | NIF_TIP | (add ? NIF_MESSAGE : 0));
    n.uCallbackMessage = WM_TRAY;
    n.hIcon = GetIcon(ic);
    lstrcpyW(n.szTip, tip);
    Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &n);
    shownIcon = ic;
    lstrcpyW(shownTip, tip);
}

static void Balloon(const WCHAR *text)
{
    NOTIFYICONDATAW n;
    InitNid(&n, NIF_INFO);
    lstrcpyW(n.szInfoTitle, L"Audio Toggle");
    lstrcpynW(n.szInfo, text, 256);
    n.dwInfoFlags = NIIF_WARNING | NIIF_NOSOUND;
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

static void Toggle(void)
{
    LoadDevices();
    int nx = Next();
    if (nx < 0) Balloon(L"Il faut au moins deux sorties audio actives pour basculer.");
    else if (!SetDefault(devs[nx].id)) Balloon(L"Windows a refusé de changer la sortie audio.");
    LoadDevices();
    UpdateIcon(FALSE);
}

static void ShowMenu(void)
{
    LoadDevices();
    int nx = Next();
    WCHAR t[200];
    HMENU m = CreatePopupMenu();
    if (nx >= 0) wsprintfW(t, L"Basculer vers « %s »", devs[nx].name);
    else lstrcpyW(t, L"Basculer la sortie");
    AppendMenuW(m, MF_STRING | (nx < 0 ? MF_GRAYED : 0), CMD_TOGGLE, t);
    SetMenuDefaultItem(m, CMD_TOGGLE, FALSE);
    if (ndev > 0)
    {
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        HMENU pick = CreatePopupMenu();
        for (int i = 0; i < ndev; i++)
        {
            AppendMenuW(m, MF_STRING | (devs[i].isDefault ? MF_CHECKED : 0), CMD_DEV + i, devs[i].name);
            AppendMenuW(pick, MF_STRING | (devs[i].inCycle ? MF_CHECKED : 0), CMD_PICK + i, devs[i].name);
        }
        AppendMenuW(pick, MF_SEPARATOR, 0, NULL);
        AppendMenuW(pick, MF_STRING | MF_GRAYED, 0, L"Moins de 2 cochées = toutes les sorties");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)pick, L"Sorties alternées par le clic");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_SETTINGS, L"Paramètres de son Windows…");
    AppendMenuW(m, MF_STRING | (StartupEnabled() ? MF_CHECKED : 0), CMD_STARTUP, L"Lancer au démarrage de Windows");
    AppendMenuW(m, MF_STRING, CMD_QUIT, L"Quitter");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    int cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, hwnd, NULL);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);

    if (cmd == CMD_TOGGLE) { Toggle(); return; }
    if (cmd == CMD_SETTINGS) ShellExecuteW(NULL, L"open", L"ms-settings:sound", NULL, NULL, SW_SHOWNORMAL);
    else if (cmd == CMD_STARTUP) SetStartup(!StartupEnabled());
    else if (cmd == CMD_QUIT) DestroyWindow(hwnd);
    else if (cmd >= CMD_PICK && cmd - CMD_PICK < ndev) SetInCycle(devs[cmd - CMD_PICK].id, !devs[cmd - CMD_PICK].inCycle);
    else if (cmd >= CMD_DEV && cmd - CMD_DEV < ndev)
    {
        if (!SetDefault(devs[cmd - CMD_DEV].id)) Balloon(L"Impossible de changer de sortie.");
    }
    LoadDevices();
    UpdateIcon(FALSE);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP) { Toggle(); Trim(); }
        else if (LOWORD(lp) == WM_RBUTTONUP) { ShowMenu(); Trim(); }
        return 0;
    case WM_AUDIOCHANGED: // Windows envoie plusieurs notifications d'affilée : on les regroupe
        SetTimer(h, TIMER_DEBOUNCE, 250, NULL);
        return 0;
    case WM_TIMER:
        KillTimer(h, TIMER_DEBOUNCE);
        LoadDevices();
        UpdateIcon(FALSE);
        Trim();
        return 0;
    case WM_DESTROY:
    {
        NOTIFYICONDATAW n;
        InitNid(&n, 0);
        Shell_NotifyIconW(NIM_DELETE, &n);
        PostQuitMessage(0);
        return 0;
    }
    }
    if (msg == taskbarCreated && msg != 0)
    {
        // Explorer a redémarré ou le DPI a changé : on recharge les icônes et on recrée l'icône
        for (int i = 0; i < ICO_COUNT; i++) if (icons[i]) { DestroyIcon(icons[i]); icons[i] = NULL; }
        LoadDevices();
        UpdateIcon(TRUE);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------- Ligne de commande : --status / --next ----------------
static void Print(const WCHAR *s)
{
    HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!o || o == INVALID_HANDLE_VALUE) { AttachConsole(ATTACH_PARENT_PROCESS); o = GetStdHandle(STD_OUTPUT_HANDLE); }
    if (!o || o == INVALID_HANDLE_VALUE) return;
    DWORD w;
    if (GetFileType(o) == FILE_TYPE_CHAR) { WriteConsoleW(o, s, lstrlenW(s), &w, NULL); return; }
    char buf[2048];
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, buf, sizeof buf, NULL, NULL);
    if (n > 1) WriteFile(o, buf, n - 1, &w, NULL);
}

static BOOL HasArg(const WCHAR *a)
{
    int argc;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    BOOL r = FALSE;
    for (int i = 1; argv && i < argc; i++) if (lstrcmpiW(argv[i], a) == 0) r = TRUE;
    LocalFree(argv);
    return r;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev; (void)cmd; (void)show;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    CoCreateInstance(&CLSID_MMDevEnum, NULL, CLSCTX_ALL, &IID_MMDevEnum, (void **)&en);

    if (HasArg(L"--status") || HasArg(L"--next"))
    {
        WCHAR line[512];
        LoadDevices();
        if (HasArg(L"--next"))
        {
            int nx = Next();
            if (nx < 0) Print(L"Rien a basculer\n");
            else { wsprintfW(line, L"%s -> %s\n", SetDefault(devs[nx].id) ? L"OK" : L"ECHEC", devs[nx].name); Print(line); }
        }
        else
        {
            if (ndev == 0) Print(L"Aucune sortie active\n");
            for (int i = 0; i < ndev; i++)
            {
                static const WCHAR *kinds[] = { L"haut-parleurs", L"casque", L"ecran" };
                wsprintfW(line, L"%s | defaut=%d | type=%s | cycle=%d | id=%s\n", devs[i].name, devs[i].isDefault, kinds[devs[i].kind], devs[i].inCycle, devs[i].id);
                Print(line);
            }
        }
        return 0;
    }

    HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\AudioToggle_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"AudioToggleWnd";
    RegisterClassExW(&wc);
    // Fenêtre invisible de premier niveau (pas « message-only ») pour recevoir TaskbarCreated
    hwnd = CreateWindowExW(0, wc.lpszClassName, L"Audio Toggle", 0, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    LoadDevices();
    UpdateIcon(TRUE);
    if (en) IMMDeviceEnumerator_RegisterEndpointNotificationCallback(en, &notif);
    Trim();

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }

    if (en) { IMMDeviceEnumerator_UnregisterEndpointNotificationCallback(en, &notif); IMMDeviceEnumerator_Release(en); }
    CoUninitialize();
    CloseHandle(mutex);
    return 0;
}
