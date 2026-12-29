#include <windows.h>
#include <commctrl.h>
#include <dbt.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <atomic>
#include <string>
#include <thread>
#include "disk.h"

static const bool g_es = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_SPANISH;
#define L_(es, en) (g_es ? L##es : L##en)
enum { PICK = 10, DISKS, JOIN, FLASH, TIMER, WM_STEP = WM_APP, WM_DONE };
static HWND g_win, g_parts, g_pick, g_disks, g_text, g_bar, g_join, g_flash, g_one, g_two;
static HFONT g_font, g_bold;
static uf_set* g_set;
static std::wstring g_folder;
static std::vector<Disk> g_list;
static std::atomic<bool> g_busy, g_stop;
static bool g_red_parts, g_red_text;

static std::string utf8(const std::wstring& w) {
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
    return s;
}
static std::wstring wide(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    w.resize(n ? n - 1 : 0);
    return w;
}
static std::wstring size_text(uint64_t n) {
    wchar_t b[32];
    swprintf(b, 32, n >= 1000000000 ? L"%.1f GB" : L"%.0f MB", (double)n / (n >= 1000000000 ? 1e9 : 1e6));
    return b;
}
static std::wstring explain(int e, const std::wstring& f, bool busy) {
    if (busy) return L_("La USB está en uso. Cierra lo que la esté usando.", "The USB drive is in use. Close whatever is using it.");
    switch (e) {
        case UF_NO_LIST: return L_("En esa carpeta falta el archivo .sha256. Descárgalo junto a las partes.", "The .sha256 file is missing from that folder. Download it next to the parts.");
        case UF_BAD_LIST: return L_("La lista no es válida, o hay más de una en la carpeta: ", "The list is not valid, or there is more than one in the folder: ") + f;
        case UF_MISSING: return L_("Falta ", "Missing: ") + f;
        case UF_DAMAGED: return f + L_(" está dañado o incompleto. Descárgalo otra vez.", " is damaged or incomplete. Download it again.");
        case UF_READ: return L_("No se pudo leer ", "Could not read ") + f;
        case UF_WRITE: return L_("No se pudo escribir. Revisa la USB y vuelve a intentarlo.", "Could not write. Check the USB drive and try again.");
        case UF_SMALL: return L_("No hay espacio suficiente.", "There is not enough space.");
        case UF_VERIFY: return L_("Lo grabado no coincide. No uses esta USB: prueba con otra.", "What was written does not match. Do not use this USB drive, try another one.");
        case UF_EXISTS: return L_("Ya existe un archivo con ese nombre.", "There is already a file with that name.");
        default: return L_("Cancelado.", "Canceled.");
    }
}
static void say(const std::wstring& t, bool red = false) { g_red_text = red; SetWindowTextW(g_text, t.c_str()); InvalidateRect(g_text, nullptr, TRUE); }

static void refresh() {
    bool can = g_set && !g_busy;
    int i = (int)SendMessageW(g_disks, CB_GETCURSEL, 0, 0);
    EnableWindow(g_pick, !g_busy);
    EnableWindow(g_join, can);
    EnableWindow(g_disks, !g_busy && !g_list.empty());
    EnableWindow(g_flash, g_busy || (can && i > 0));
    SetWindowTextW(g_flash, g_busy ? L_("Cancelar", "Cancel") : L_("Unir y grabar", "Unite and flash"));
    ShowWindow(g_bar, g_busy ? SW_SHOW : SW_HIDE);
}
static void scan(bool force = false) {
    if (g_busy) return;
    auto now = list_disks(g_folder);
    if (!force && now == g_list) return;
    int i = (int)SendMessageW(g_disks, CB_GETCURSEL, 0, 0), keep = 0;
    Disk old;
    if (i > 0 && i <= (int)g_list.size()) old = g_list[i - 1]; else i = 0;
    g_list = now;
    SendMessageW(g_disks, CB_RESETCONTENT, 0, 0);
    SendMessageW(g_disks, CB_ADDSTRING, 0, (LPARAM)(now.empty() ? L_("Conecta una memoria USB", "Connect a USB drive") : L_("Elige una", "Choose one")));
    for (size_t k = 0; k < now.size(); k++) {
        auto t = now[k].name + L" - " + size_text(now[k].size) + L_(" - disco ", " - disk ") + std::to_wstring(now[k].number);
        SendMessageW(g_disks, CB_ADDSTRING, 0, (LPARAM)t.c_str());
        if (i && now[k] == old) keep = (int)k + 1; // never picks one by itself
    }
    SendMessageW(g_disks, CB_SETCURSEL, keep, 0);
    refresh();
}
static void open_folder(std::wstring p) {
    if (g_busy) return;
    if (!(GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY)) p = p.substr(0, p.find_last_of(L"\\/"));
    uf_close(g_set);
    int e = 0;
    g_set = uf_open(utf8(p).c_str(), &e);
    g_folder = p;
    g_red_parts = !g_set;
    auto t = g_set ? wide(uf_name(g_set)) + L"\n" + std::to_wstring(uf_parts(g_set)) + L_(" partes, ", " parts, ") + size_text(uf_size(g_set)) : explain(e, wide(uf_detail()), false);
    SetWindowTextW(g_parts, t.c_str());
    InvalidateRect(g_parts, nullptr, TRUE);
    say(L"");
    scan(true);
}
static std::wstring dialog(bool save) {
    std::wstring r;
    IFileDialog* d = nullptr;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileDialog, (void**)&d))) return r;
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions((save ? (o & ~FOS_OVERWRITEPROMPT) : (o | FOS_PICKFOLDERS)) | FOS_FORCEFILESYSTEM);
    if (save) d->SetFileName(wide(uf_name(g_set)).c_str());
    IShellItem* i = nullptr;
    if (SUCCEEDED(d->Show(g_win)) && SUCCEEDED(d->GetResult(&i))) {
        PWSTR p = nullptr;
        if (SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &p))) { r = p; CoTaskMemFree(p); }
        i->Release();
    }
    d->Release();
    return r;
}
static int report(void*, int phase, uint64_t done, uint64_t total) {
    static int last = -1;
    int v = phase * 10000 + (int)(done * 1000 / (total ? total : 1));
    if (v != last) { last = v; PostMessageW(g_win, WM_STEP, phase, v % 10000); }
    return g_stop;
}
template <class F> static void work(F f, std::wstring done) {
    g_busy = true; g_stop = false;
    SendMessageW(g_bar, PBM_SETPOS, 0, 0);
    say(L_("Preparando", "Getting ready"));
    refresh();
    std::thread([f, done] {
        SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
        bool busy = false;
        int e = f(&busy);
        auto t = new std::wstring(e ? explain(e, wide(uf_detail()), busy) : done);
        SetThreadExecutionState(ES_CONTINUOUS);
        PostMessageW(g_win, WM_DONE, (WPARAM)e, (LPARAM)t);
    }).detach();
}
static void join() {
    auto p = dialog(true);
    if (p.empty()) return;
    work([p](bool*) { return uf_join(g_set, utf8(p).c_str(), report, nullptr); }, L_("Listo. La ISO está completa.", "Done. The ISO is complete."));
}
static void flash() {
    int i = (int)SendMessageW(g_disks, CB_GETCURSEL, 0, 0);
    if (i < 1 || i > (int)g_list.size()) return;
    Disk d = g_list[i - 1];
    auto q = L_("¿Borrar todo lo que hay en ", "Erase everything on ") + d.name + L" (" + size_text(d.size) + L")?\n\n" + L_("No se puede deshacer.", "This cannot be undone.");
    if (MessageBoxW(g_win, q.c_str(), L"Shine Unite and Flash", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    work([d](bool* busy) { return flash_disk(g_set, d, g_folder, report, nullptr, busy); }, L_("Listo. Ya puedes sacar la USB.", "Done. You can take the USB drive out."));
}

static void layout() {
    UINT dpi = GetDpiForWindow(g_win);
    auto s = [&](int v) { return MulDiv(v, (int)dpi, 96); };
    if (g_font) { DeleteObject(g_font); DeleteObject(g_bold); }
    NONCLIENTMETRICSW m = {};
    m.cbSize = sizeof(m);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(m), &m, 0, dpi);
    g_font = CreateFontIndirectW(&m.lfMessageFont);
    m.lfMessageFont.lfWeight = FW_SEMIBOLD;
    g_bold = CreateFontIndirectW(&m.lfMessageFont);
    struct { HWND h; int x, y, w, t; } at[] = {{g_one, 24, 20, 432, 20}, {g_parts, 24, 46, 316, 40}, {g_pick, 356, 44, 100, 30}, {g_two, 24, 104, 432, 20}, {g_disks, 24, 130, 432, 300}, {g_text, 24, 176, 432, 36}, {g_bar, 24, 216, 432, 8}, {g_join, 24, 244, 120, 32}, {g_flash, 316, 244, 140, 32}};
    for (auto& a : at) {
        SetWindowPos(a.h, nullptr, s(a.x), s(a.y), s(a.w), s(a.t), SWP_NOZORDER);
        SendMessageW(a.h, WM_SETFONT, (WPARAM)(a.h == g_one || a.h == g_two ? g_bold : g_font), TRUE);
    }
}
static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
        case WM_CREATE: {
            g_win = h;
            auto add = [&](const wchar_t* c, const wchar_t* t, DWORD st, int id) { return CreateWindowExW(0, c, t, WS_CHILD | WS_VISIBLE | st, 0, 0, 0, 0, h, (HMENU)(INT_PTR)id, nullptr, nullptr); };
            g_one = add(L"STATIC", L_("1. Partes", "1. Parts"), 0, 0);
            g_parts = add(L"STATIC", L_("Elige la carpeta donde las descargaste", "Choose the folder you downloaded them to"), SS_NOPREFIX, 0);
            g_pick = add(L"BUTTON", L_("Elegir...", "Choose..."), WS_TABSTOP, PICK);
            g_two = add(L"STATIC", L"2. USB", 0, 0);
            g_disks = add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, DISKS);
            g_text = add(L"STATIC", L"", SS_NOPREFIX, 0);
            g_bar = add(PROGRESS_CLASSW, L"", 0, 0);
            SendMessageW(g_bar, PBM_SETRANGE32, 0, 1000);
            g_join = add(L"BUTTON", L_("Solo unir...", "Only join..."), WS_TABSTOP, JOIN);
            g_flash = add(L"BUTTON", L"", WS_TABSTOP | BS_DEFPUSHBUTTON, FLASH);
            layout();
            DragAcceptFiles(h, TRUE);
            scan(true);
            SetTimer(h, TIMER, 3000, nullptr);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(w) == PICK) { auto p = dialog(false); if (!p.empty()) open_folder(p); }
            if (LOWORD(w) == JOIN) join();
            if (LOWORD(w) == FLASH) { if (g_busy) g_stop = true; else flash(); }
            if (LOWORD(w) == DISKS && HIWORD(w) == CBN_SELCHANGE) refresh();
            return 0;
        case WM_TIMER:
            if (!SendMessageW(g_disks, CB_GETDROPPEDSTATE, 0, 0)) scan();
            return 0;
        case WM_DROPFILES: {
            wchar_t p[4096] = L"";
            DragQueryFileW((HDROP)w, 0, p, 4096);
            DragFinish((HDROP)w);
            if (*p) open_folder(p);
            return 0;
        }
        case WM_STEP: {
            if (!g_busy) return 0;
            const wchar_t* t = w == UF_CHECKING ? L_("Comprobando las partes", "Checking the parts") : w == UF_WRITING ? L_("Escribiendo", "Writing") : L_("Verificando", "Verifying");
            say(std::wstring(t) + L"  " + std::to_wstring(l / 10) + L" %");
            SendMessageW(g_bar, PBM_SETPOS, (WPARAM)l, 0);
            return 0;
        }
        case WM_DONE: {
            auto t = (std::wstring*)l;
            g_busy = false;
            say(*t, w != 0);
            delete t;
            scan(true);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
            SetBkMode((HDC)w, TRANSPARENT);
            SetTextColor((HDC)w, ((HWND)l == g_parts && g_red_parts) || ((HWND)l == g_text && g_red_text) ? RGB(192, 28, 40) : GetSysColor(COLOR_WINDOWTEXT));
            return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
        case WM_DPICHANGED: {
            auto r = (RECT*)l;
            SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
            layout();
            return 0;
        }
        case WM_CLOSE:
            if (g_busy && MessageBoxW(h, L_("Todavía no termina. Si cierras ahora, la USB queda incompleta. ¿Cerrar?", "Still working. If you quit now, the USB drive will be incomplete. Quit?"), L"Shine Unite and Flash", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return 0;
            DestroyWindow(h);
            return 0;
        case WM_DESTROY: ExitProcess(0);
    }
    return DefWindowProcW(h, msg, w, l);
}
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX cc = {sizeof(cc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&cc);
    WNDCLASSEXW c = {};
    c.cbSize = sizeof(c); c.lpfnWndProc = proc; c.hInstance = hi; c.lpszClassName = L"ShineUniteAndFlash";
    c.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW); c.hbrBackground = GetSysColorBrush(COLOR_WINDOW); c.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    RegisterClassExW(&c);
    UINT dpi = GetDpiForSystem();
    RECT r = {0, 0, MulDiv(480, (int)dpi, 96), MulDiv(296, (int)dpi, 96)};
    DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRectExForDpi(&r, st, FALSE, 0, dpi);
    HWND h = CreateWindowExW(0, c.lpszClassName, L"Shine Unite and Flash", st, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, hi, nullptr);
    ShowWindow(h, show);
    int n = 0;
    auto a = CommandLineToArgvW(GetCommandLineW(), &n);
    if (a && n > 1) open_folder(a[1]);
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;)
        if (!IsDialogMessageW(h, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
