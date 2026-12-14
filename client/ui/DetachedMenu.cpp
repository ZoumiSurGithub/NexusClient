// Fenetre detachee du menu Nexus. Voir DetachedMenu.h.
#include "DetachedMenu.h"
#include "Ui.h"
#include "core/Config.h"
#include "core/Logger.h"
#include "hooks/FocusGrab.h"
#include <d3d11.h>
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <atomic>
#include <mutex>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
    const wchar_t* kClass = L"NexusMenuWindow";
    constexpr UINT WM_NEXUS_SHOW = WM_APP + 0x61;   // wp = 1 montrer, 0 masquer ; lp = rect a appliquer

    HANDLE            g_thread = nullptr;
    DWORD             g_threadId = 0;
    std::atomic<HWND> g_hwnd{ nullptr };
    std::atomic<bool> g_detached{ false };
    std::atomic<bool> g_visible{ false };
    std::atomic<bool> g_quit{ false };
    std::mutex        g_startMutex;

    // Position demandee par Open (appliquee sur le fil de la fenetre)
    std::mutex g_rectMutex;
    RECT       g_pendingRect{};
    bool       g_hasPendingRect = false;

    ImGuiContext*           g_ctx = nullptr;
    ID3D11Device*           g_dev = nullptr;
    ID3D11DeviceContext*    g_devCtx = nullptr;
    IDXGISwapChain*         g_swap = nullptr;
    ID3D11RenderTargetView* g_rtv = nullptr;
    UINT                    g_resizeW = 0, g_resizeH = 0;
    bool                    g_inFrame = false;      // fil de la fenetre : image en cours

    struct Msg { UINT msg; WPARAM wp; LPARAM lp; };
    std::mutex       g_inputMutex;
    std::vector<Msg> g_input;

    template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

    void CreateRtv() {
        ID3D11Texture2D* back = nullptr;
        if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))) && back) {
            g_dev->CreateRenderTargetView(back, nullptr, &g_rtv);
            back->Release();
        }
    }

    bool CreateDevice(HWND hwnd) {
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 2;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
        const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL got{};
        HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                                   D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &got, &g_devCtx);
        if (hr == DXGI_ERROR_UNSUPPORTED)   // pas de GPU compatible : rendu logiciel
            hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2,
                                               D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &got, &g_devCtx);
        if (FAILED(hr)) { LOG_ERROR("Fenetre du menu : DirectX 11 indisponible (0x%08lX)", hr); return false; }
        CreateRtv();
        return true;
    }

    // Memes polices que l'overlay du jeu (Segoe UI + Segoe UI Semibold pour les titres).
    void LoadFonts() {
        ImGuiIO& io = ImGui::GetIO();
        static const ImWchar kRanges[] = { 0x0020, 0x00FF, 0x2010, 0x2027, 0x20AC, 0x20AC,
                                           0x2190, 0x2193, 0x25A0, 0x25CF, 0 };
        const char* font = "C:\\Windows\\Fonts\\segoeui.ttf";
        const char* fontBold = "C:\\Windows\\Fonts\\seguisb.ttf";
        if (GetFileAttributesA(font) != INVALID_FILE_ATTRIBUTES) io.Fonts->AddFontFromFileTTF(font, 18.f, nullptr, kRanges);
        else io.Fonts->AddFontDefault();
        if (GetFileAttributesA(fontBold) != INVALID_FILE_ATTRIBUTES) io.Fonts->AddFontFromFileTTF(fontBold, 24.f, nullptr, kRanges);
    }

    bool IsKeyMsg(UINT m) {
        return m == WM_KEYDOWN || m == WM_KEYUP || m == WM_SYSKEYDOWN || m == WM_SYSKEYUP ||
               m == WM_CHAR || m == WM_SYSCHAR || m == WM_DEADCHAR;
    }

    void SetVisible(HWND hwnd, bool show) {
        g_visible = show;
        if (show) {
            {
                std::lock_guard lock(g_rectMutex);
                if (g_hasPendingRect) {
                    const RECT r = g_pendingRect;
                    SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER);
                    g_hasPendingRect = false;
                }
            }
            ShowWindow(hwnd, SW_SHOWNORMAL);
            SetForegroundWindow(hwnd);
        } else {
            ShowWindow(hwnd, SW_HIDE);
            Ui::LockFrame(); Config::SaveSettings(); Ui::UnlockFrame();
        }
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_NEXUS_SHOW: SetVisible(hwnd, wp != 0); return 0;
            case WM_CLOSE:      SetVisible(hwnd, false); return 0;      // la croix masque, INSER rouvre
            case WM_SIZE:
                if (wp != SIZE_MINIMIZED) { g_resizeW = LOWORD(lp); g_resizeH = HIWORD(lp); }
                return 0;
            case WM_GETMINMAXINFO: {
                auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
                mm->ptMinTrackSize = { 820, 520 };
                return 0;
            }
            case WM_ACTIVATE:
                if (LOWORD(wp) == WA_INACTIVE) { Ui::LockFrame(); Config::SaveSettings(); Ui::UnlockFrame(); }
                break;
            case WM_SYSCOMMAND:
                if ((wp & 0xFFF0) == SC_KEYMENU) return 0;               // pas de menu systeme sur Alt
                break;
        }
        // Le clavier arrive par le hook bas-niveau (le jeu coupe les messages clavier classiques
        // de tout le processus) : on ignore ceux d'ici pour ne pas taper deux fois.
        if (g_ctx && !IsKeyMsg(msg)) {
            Ui::LockFrame();
            ImGuiContext* prev = ImGui::GetCurrentContext();
            ImGui::SetCurrentContext(g_ctx);
            const LRESULT r = ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp);
            ImGui::SetCurrentContext(prev);
            Ui::UnlockFrame();
            if (r) return r;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void RenderFrame() {
        if (g_resizeW && g_resizeH) {
            SafeRelease(g_rtv);
            g_swap->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
            g_resizeW = g_resizeH = 0;
            CreateRtv();
        }
        if (!g_rtv) return;

        Ui::LockFrame();
        ImGuiContext* prev = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(g_ctx);
        {
            std::vector<Msg> pending;
            { std::lock_guard lock(g_inputMutex); pending.swap(g_input); }
            for (const auto& m : pending) ImGui_ImplWin32_WndProcHandler(g_hwnd, m.msg, m.wp, m.lp);
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        {   // modificateurs : etat physique vu par le hook clavier (voir FocusGrab)
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(ImGuiMod_Ctrl,  FocusGrab::IsCtrlDown());
            io.AddKeyEvent(ImGuiMod_Shift, FocusGrab::IsShiftDown());
            io.AddKeyEvent(ImGuiMod_Alt,   FocusGrab::IsAltDown());
        }
        ImGui::NewFrame();
        g_inFrame = true;
        Ui::RenderDetached();
        g_inFrame = false;
        ImGui::Render();
        const float clear[4] = { 0.066f, 0.058f, 0.094f, 1.f };
        g_devCtx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_devCtx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        ImGui::SetCurrentContext(prev);
        Ui::UnlockFrame();

        g_swap->Present(1, 0);   // synchro ecran : pas plus de 60 images/s, CPU au repos
    }

    DWORD WINAPI ThreadProc(LPVOID) {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&WndProc), &self);
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.style = CS_CLASSDC;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = self;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);

        RECT r{ 100, 100, 1200, 780 };
        { std::lock_guard lock(g_rectMutex); if (g_hasPendingRect) r = g_pendingRect; }
        HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, kClass, L"Nexus", WS_OVERLAPPEDWINDOW,
                                    r.left, r.top, r.right - r.left, r.bottom - r.top,
                                    nullptr, nullptr, self, nullptr);
        if (!hwnd || !CreateDevice(hwnd)) {
            LOG_ERROR("Fenetre du menu : creation impossible, le menu reste dans le jeu");
            if (hwnd) DestroyWindow(hwnd);
            UnregisterClassW(kClass, self);
            g_detached = false;
            return 1;
        }
        g_hwnd = hwnd;

        Ui::LockFrame();
        ImGuiContext* prev = ImGui::GetCurrentContext();
        g_ctx = ImGui::CreateContext();
        ImGui::SetCurrentContext(g_ctx);
        ImGui::GetIO().IniFilename = nullptr;
        LoadFonts();
        ImGui::StyleColorsDark();
        ImGui_ImplWin32_Init(hwnd);
        ImGui_ImplDX11_Init(g_dev, g_devCtx);
        ImGui::SetCurrentContext(prev);
        Ui::UnlockFrame();
        LOG_INFO("Fenetre du menu creee");

        SetVisible(hwnd, true);

        while (!g_quit) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                if (msg.message == WM_QUIT) g_quit = true;
            }
            if (g_quit) break;
            if (!g_visible || IsIconic(hwnd)) { MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT); continue; }
            RenderFrame();
        }

        Ui::LockFrame();
        prev = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(g_ctx);
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(g_ctx);
        g_ctx = nullptr;
        ImGui::SetCurrentContext(prev);
        Ui::UnlockFrame();

        SafeRelease(g_rtv); SafeRelease(g_swap); SafeRelease(g_devCtx); SafeRelease(g_dev);
        g_hwnd = nullptr;
        DestroyWindow(hwnd);
        UnregisterClassW(kClass, self);
        return 0;
    }
}

void DetachedMenu::Open(int x, int y, int w, int h) {
    // Taille de la zone cliente demandee -> taille de fenetre (bordure + barre de titre).
    RECT r{ x, y, x + w, y + h };
    AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_APPWINDOW);
    const int dx = x - r.left, dy = y - r.top;   // garde la zone cliente la ou etait le menu
    OffsetRect(&r, dx, dy);
    { std::lock_guard lock(g_rectMutex); g_pendingRect = r; g_hasPendingRect = true; }
    g_detached = true;

    std::lock_guard lock(g_startMutex);
    if (!g_thread) {
        g_quit = false;
        g_thread = CreateThread(nullptr, 0, ThreadProc, nullptr, 0, &g_threadId);
        if (!g_thread) { g_detached = false; LOG_ERROR("Fenetre du menu : fil impossible"); }
        return;
    }
    if (HWND hwnd = g_hwnd.load()) PostMessageW(hwnd, WM_NEXUS_SHOW, 1, 0);
}

void DetachedMenu::Hide() {
    if (HWND hwnd = g_hwnd.load()) PostMessageW(hwnd, WM_NEXUS_SHOW, 0, 0);
}

void DetachedMenu::Attach() {
    g_detached = false;
    Hide();
    if (!Ui::IsMenuOpen()) Ui::ToggleMenu();
}

void DetachedMenu::ToggleVisible() {
    if (HWND hwnd = g_hwnd.load()) PostMessageW(hwnd, WM_NEXUS_SHOW, g_visible ? 0 : 1, 0);
}

bool DetachedMenu::IsDetached() { return g_detached; }

bool DetachedMenu::IsForeground() {
    const HWND hwnd = g_hwnd.load();
    return hwnd && g_visible && GetForegroundWindow() == hwnd;
}

bool DetachedMenu::IsOwnThread() { return g_threadId != 0 && GetCurrentThreadId() == g_threadId; }

bool DetachedMenu::InDetachedWindow() { return IsOwnThread() && g_inFrame; }

void DetachedMenu::QueueInput(UINT msg, WPARAM wp, LPARAM lp) {
    std::lock_guard lock(g_inputMutex);
    if (g_input.size() < 512) g_input.push_back({ msg, wp, lp });
}

void DetachedMenu::Shutdown() {
    std::lock_guard lock(g_startMutex);
    if (!g_thread) return;
    g_quit = true;
    if (HWND hwnd = g_hwnd.load()) PostMessageW(hwnd, WM_NULL, 0, 0);
    if (WaitForSingleObject(g_thread, 3000) != WAIT_OBJECT_0)
        LOG_WARN("Fenetre du menu : le fil ne s'est pas arrete a temps");
    CloseHandle(g_thread);
    g_thread = nullptr;
    g_threadId = 0;
    g_detached = false;
}
