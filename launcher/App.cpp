// Nexus Launcher - application graphique (Win32 + DirectX 11 + Dear ImGui).
// Fenetre stylisee facon client Nexus : nouveautes, selection de version (client + Minecraft),
// et lancement (injection si un client existe pour la version, sinon Minecraft seul).
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>   // ShellExecuteW (liens des credits)
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dwmapi.h>
#include <thread>
#include <mutex>
#include <functional>
#include <atomic>
#include <cmath>
#include <array>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"   // degrades (ShadeVerts...) et primitives bas niveau
#include "backends/imgui_impl_win32.h"
#include "backends/imgui_impl_dx11.h"

#include "Launcher.h"
#include "Credits.h"   // credits partages avec le client
#include "Updater.h"
#include "Presence.h"   // Rich Presence Discord du launcher
#include "version.h"
#include "stb_image.h" // decodage des logos serveurs (implementation dans StbImageLauncher.cpp)

#include <map>
#include <string>
#include <fstream>
#include <filesystem>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwmapi.lib")

// --- DirectX 11 (global, comme l'exemple officiel ImGui) ------------------------
static ID3D11Device*            g_device = nullptr;
static ID3D11DeviceContext*     g_context = nullptr;
static IDXGISwapChain*          g_swap = nullptr;
static ID3D11RenderTargetView*  g_rtv = nullptr;

// --- Logos serveurs : cache de textures D3D11 chargees depuis des fichiers image ----
struct LogoTex { ID3D11ShaderResourceView* srv = nullptr; int w = 0, h = 0; bool tried = false; };
static std::map<std::wstring, LogoTex> g_logos;

// Cree une texture D3D11 a partir de pixels RGBA (logos, fond de la banniere).
static LogoTex MakeTexture(const unsigned char* rgba, int w, int h) {
    LogoTex t; t.tried = true;
    if (!g_device || !rgba || w <= 0 || h <= 0) return t;
    D3D11_TEXTURE2D_DESC d{}; d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sr{}; sr.pSysMem = rgba; sr.SysMemPitch = w * 4;
    ID3D11Texture2D* tex = nullptr;
    if (SUCCEEDED(g_device->CreateTexture2D(&d, &sr, &tex)) && tex) {
        g_device->CreateShaderResourceView(tex, nullptr, &t.srv);
        tex->Release();
        t.w = w; t.h = h;
    }
    return t;
}

static const LogoTex& GetLogo(const std::wstring& path) {
    LogoTex& t = g_logos[path];
    if (t.tried) return t;                 // charge une seule fois (l'UI tourne a chaque frame)
    t.tried = true;
    if (path.empty() || !g_device) return t;
    // Lecture des octets via ifstream (gere les chemins larges), puis decodage en memoire :
    // evite tout probleme d'encodage de chemin de stbi_load/fopen.
    std::ifstream f(std::filesystem::path(path), std::ios::binary);
    std::string bytes;
    if (f) { f.seekg(0, std::ios::end); bytes.resize((size_t)f.tellg()); f.seekg(0);
             if (!bytes.empty()) f.read(&bytes[0], (std::streamsize)bytes.size()); }
    if (bytes.empty()) return t;
    int w = 0, h = 0, ch = 0;
    unsigned char* data = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()),
                                                (int)bytes.size(), &w, &h, &ch, 4);
    if (!data) return t;
    const LogoTex made = MakeTexture(data, w, h);
    t.srv = made.srv; t.w = made.w; t.h = made.h;
    stbi_image_free(data);
    return t;
}

// Ouvre un lien (UTF-8) dans le navigateur par defaut.
static void OpenUrl(const char* url) {
    if (!url || !*url) return;
    const int n = MultiByteToWideChar(CP_UTF8, 0, url, -1, nullptr, 0);
    std::wstring w(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, url, -1, w.data(), n);
    ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static void CreateRenderTarget() {
    ID3D11Texture2D* back = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
    if (back) { g_device->CreateRenderTargetView(back, nullptr, &g_rtv); back->Release(); }
}
static void CleanupRenderTarget() { if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; } }

static bool CreateDevice(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    UINT flags = 0;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &fl, &g_context);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &fl, &g_context);
    if (FAILED(hr)) return false;
    CreateRenderTarget();
    return true;
}
static void CleanupDevice() {
    CleanupRenderTarget();
    if (g_swap) { g_swap->Release(); g_swap = nullptr; }
    if (g_context) { g_context->Release(); g_context = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
}

// --- Fenetre sans bordure : barre de titre dessinee par ImGui ----------------------
// Hauteur de la barre de titre et zones cliquables de celle-ci (onglets, boutons) qui ne
// doivent pas servir a deplacer la fenetre. Remplies a chaque image par l'interface.
static float g_titleH = 56.f;
static std::vector<ImVec4> g_noDrag;

static LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return true;
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp == TRUE) return 0;          // toute la fenetre est zone client (pas de cadre Windows)
            break;
        case WM_NCACTIVATE:
            return DefWindowProcW(hwnd, msg, wp, -1);  // -1 : ne pas redessiner l'ancien cadre
        case WM_NCHITTEST: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &pt);
            RECT rc; GetClientRect(hwnd, &rc);
            const int b = 6;                   // bords de redimensionnement
            const bool L = pt.x < b, R = pt.x >= rc.right - b, T = pt.y < b, B = pt.y >= rc.bottom - b;
            if (T && L) return HTTOPLEFT;    if (T && R) return HTTOPRIGHT;
            if (B && L) return HTBOTTOMLEFT; if (B && R) return HTBOTTOMRIGHT;
            if (L) return HTLEFT; if (R) return HTRIGHT; if (T) return HTTOP; if (B) return HTBOTTOM;
            if (pt.y < (LONG)g_titleH) {
                for (const ImVec4& r : g_noDrag)
                    if (pt.x >= r.x && pt.x < r.z && pt.y >= r.y && pt.y < r.w) return HTCLIENT;
                return HTCAPTION;                // glisser la barre de titre deplace la fenetre
            }
            return HTCLIENT;
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 920; mmi->ptMinTrackSize.y = 640;
            return 0;
        }
        case WM_SIZE:
            if (g_device && wp != SIZE_MINIMIZED) {
                CleanupRenderTarget();
                g_swap->ResizeBuffers(0, LOWORD(lp), HIWORD(lp), DXGI_FORMAT_UNKNOWN, 0);
                CreateRenderTarget();
            }
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// --- Palette Nexus --------------------------------------------------------------
static const ImU32 kAccent    = IM_COL32(139,  92, 246, 255);  // violet Nexus (#8B5CF6)
static const ImU32 kAccentHi  = IM_COL32(167, 139, 250, 255);  // #A78BFA
static const ImU32 kAccentLo  = IM_COL32(109,  40, 217, 255);  // #6D28D9
static const ImU32 kPink      = IM_COL32(236,  72, 153, 255);  // #EC4899
static const ImU32 kBg        = IM_COL32( 11,  10,  17, 255);  // fond general
static const ImU32 kBar       = IM_COL32( 15,  14,  23, 255);  // barre de titre / dock
static const ImU32 kCard      = IM_COL32( 21,  20,  31, 255);
static const ImU32 kCardHi    = IM_COL32( 28,  26,  41, 255);
static const ImU32 kLine      = IM_COL32(255, 255, 255,  14);
static const ImU32 kText      = IM_COL32(238, 237, 245, 255);
static const ImU32 kTextDim   = IM_COL32(150, 148, 172, 255);
static const ImU32 kTextFaint = IM_COL32(104, 102, 128, 255);
static const ImU32 kGood      = IM_COL32( 74, 222, 128, 255);
static const ImU32 kWarn      = IM_COL32(251, 191,  36, 255);
static const ImU32 kInfo      = IM_COL32( 96, 165, 250, 255);

// --- Polices (Segoe UI ; repli sur la police ImGui si absentes) -----------------
static ImFont* g_fBody  = nullptr;   // texte courant
static ImFont* g_fSemi  = nullptr;   // libelles, boutons
static ImFont* g_fSmall = nullptr;   // petites etiquettes en majuscules
static ImFont* g_fTitle = nullptr;   // titres de page
static ImFont* g_fHero  = nullptr;   // grand titre de l'accueil
static ImFont* F(ImFont* f) { return f ? f : ImGui::GetFont(); }

// --- Style de base ---------------------------------------------------------------
static void ApplyNexusStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0.f; s.FrameRounding = 8.f; s.GrabRounding = 8.f;
    s.ChildRounding = 14.f; s.PopupRounding = 12.f;
    s.WindowPadding = ImVec2(0, 0); s.FramePadding = ImVec2(12, 9); s.ItemSpacing = ImVec2(12, 10);
    s.ScrollbarRounding = 8.f; s.ScrollbarSize = 9.f; s.WindowBorderSize = 0.f; s.ChildBorderSize = 0.f;
    s.PopupBorderSize = 1.f; s.SelectableTextAlign = ImVec2(0.f, 0.5f);
    ImVec4* c = s.Colors;
    const ImVec4 accent  = ImGui::ColorConvertU32ToFloat4(kAccent);
    c[ImGuiCol_WindowBg]      = ImGui::ColorConvertU32ToFloat4(kBg);
    c[ImGuiCol_ChildBg]       = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg]       = ImVec4(0.085f, 0.080f, 0.125f, 0.99f);
    c[ImGuiCol_Border]        = ImVec4(1, 1, 1, 0.07f);
    c[ImGuiCol_FrameBg]       = ImVec4(0.12f, 0.12f, 0.17f, 1.00f);
    c[ImGuiCol_FrameBgHovered]= ImVec4(0.17f, 0.16f, 0.24f, 1.00f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.18f, 0.30f, 1.00f);
    c[ImGuiCol_Button]        = ImVec4(0.18f, 0.17f, 0.26f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.24f, 0.22f, 0.34f, 1.00f);
    c[ImGuiCol_ButtonActive]  = ImVec4(0.28f, 0.24f, 0.40f, 1.00f);
    c[ImGuiCol_Header]        = ImVec4(0.545f, 0.36f, 0.965f, 0.22f);
    c[ImGuiCol_HeaderHovered] = ImVec4(1, 1, 1, 0.06f);
    c[ImGuiCol_HeaderActive]  = ImVec4(0.545f, 0.36f, 0.965f, 0.30f);
    c[ImGuiCol_CheckMark]     = accent;
    c[ImGuiCol_SliderGrab]    = accent;
    c[ImGuiCol_Separator]     = ImGui::ColorConvertU32ToFloat4(kLine);
    c[ImGuiCol_ScrollbarBg]   = ImVec4(0,0,0,0);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1,1,1,0.10f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1,1,1,0.18f);
    c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(1,1,1,0.24f);
    c[ImGuiCol_Text]          = ImGui::ColorConvertU32ToFloat4(kText);
    c[ImGuiCol_TextDisabled]  = ImGui::ColorConvertU32ToFloat4(kTextDim);
    c[ImGuiCol_NavHighlight]  = ImVec4(0.65f, 0.55f, 0.98f, 0.6f);
}

// --- Outils de dessin -------------------------------------------------------------
// Valeur animee par widget : avance en douceur (ease exponentiel) vers 'target' a chaque image.
static float Anim(ImGuiID id, float target, float speed = 14.f) {
    static std::map<ImGuiID, float> store;
    auto it = store.find(id);
    if (it == store.end()) it = store.emplace(id, target).first;   // 1re image : pas d'animation parasite
    float& v = it->second;
    float dt = ImGui::GetIO().DeltaTime; if (dt > 0.1f) dt = 0.1f;
    v += (target - v) * (1.f - std::exp(-speed * dt));
    if (std::fabs(v - target) < 0.0015f) v = target;
    return v;
}
static ImU32 LerpCol(ImU32 a, ImU32 b, float t) {
    const ImVec4 ca = ImGui::ColorConvertU32ToFloat4(a), cb = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(ca.x + (cb.x - ca.x) * t, ca.y + (cb.y - ca.y) * t,
                                                 ca.z + (cb.z - ca.z) * t, ca.w + (cb.w - ca.w) * t));
}
static ImU32 WithAlpha(ImU32 c, float a) {
    const int al = (int)(((c >> IM_COL32_A_SHIFT) & 0xFF) * (a < 0 ? 0 : a > 1 ? 1 : a));
    return (c & ~IM_COL32_A_MASK) | ((ImU32)al << IM_COL32_A_SHIFT);
}
static void Text(ImDrawList* dl, ImFont* f, ImVec2 p, ImU32 col, const char* t) {
    dl->AddText(F(f), F(f)->FontSize, p, col, t);
}
static ImVec2 Measure(ImFont* f, const char* t) { return F(f)->CalcTextSizeA(F(f)->FontSize, FLT_MAX, 0.f, t); }

// Coupe un texte UTF-8 pour qu'il tienne dans maxW (ajoute "…").
static std::string Ellipsize(ImFont* f, std::string s, float maxW) {
    if (Measure(f, s.c_str()).x <= maxW) return s;
    while (!s.empty()) {
        do { s.pop_back(); } while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80);
        if (!s.empty()) s.pop_back();
        if (Measure(f, (s + "\xE2\x80\xA6").c_str()).x <= maxW) return s + "\xE2\x80\xA6";
    }
    return s;
}

// Comme Ellipsize, mais coupe le milieu (pour les chemins : on garde le lecteur et la fin).
static std::string EllipsizeMiddle(ImFont* f, const std::string& s, float maxW) {
    if (Measure(f, s.c_str()).x <= maxW) return s;
    size_t head = s.size() / 3, tail = s.size() - head;   // s[0, head) + "…" + s[tail, end)
    auto cont = [&](size_t i) { return i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80; };
    bool cutTail = true;
    while (head > 0 || tail < s.size()) {
        if ((cutTail && tail < s.size()) || head == 0) { do { ++tail; } while (cont(tail)); }
        else                                             { do { --head; } while (head > 0 && cont(head)); }
        cutTail = !cutTail;
        const std::string r = s.substr(0, head) + "\xE2\x80\xA6" + s.substr(tail < s.size() ? tail : s.size());
        if (Measure(f, r.c_str()).x <= maxW) return r;
    }
    return "\xE2\x80\xA6";
}

// Petite icone de dossier (contour), centree sur c.
static void FolderIcon(ImDrawList* dl, ImVec2 c, float w, ImU32 col) {
    const float h = w * 0.72f, x0 = c.x - w * 0.5f, y0 = c.y - h * 0.5f + 1.f;
    dl->PathLineTo(ImVec2(x0, y0 + h));
    dl->PathLineTo(ImVec2(x0, y0 - 1.5f));
    dl->PathLineTo(ImVec2(x0 + w * 0.36f, y0 - 1.5f));
    dl->PathLineTo(ImVec2(x0 + w * 0.46f, y0 + 1.f));
    dl->PathLineTo(ImVec2(x0 + w, y0 + 1.f));
    dl->PathLineTo(ImVec2(x0 + w, y0 + h));
    dl->PathStroke(col, ImDrawFlags_Closed, 1.4f);
    dl->AddLine(ImVec2(x0, y0 + 3.5f), ImVec2(x0 + w, y0 + 3.5f), col, 1.2f);
}

// Ouvre un dossier dans l'Explorateur.
static void OpenFolder(const std::wstring& dir) {
    if (!dir.empty()) ShellExecuteW(nullptr, L"explore", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// Rectangle arrondi rempli d'un degrade lineaire (p0 -> p1).
static void GradientRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, ImU32 c0, ImU32 c1, ImVec2 g0, ImVec2 g1, ImDrawFlags fl = 0) {
    const int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE, r, fl);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, g0, g1, c0, c1);
}

// Halo radial doux (centre colore -> bord transparent).
static void Glow(ImDrawList* dl, ImVec2 c, float rad, ImU32 col, int seg = 48) {
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    const ImU32 edge = WithAlpha(col, 0.f);
    dl->PrimReserve(seg * 3, seg + 1);
    const ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv, col);
    for (int i = 0; i < seg; ++i) {
        const float a = 6.2831853f * i / seg;
        dl->PrimWriteVtx(ImVec2(c.x + std::cos(a) * rad, c.y + std::sin(a) * rad), uv, edge);
    }
    for (int i = 0; i < seg; ++i) {
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i));
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (i + 1) % seg));
    }
}

// Ombre portee douce sous une carte.
static void Shadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, float a0 = 0.35f) {
    for (int i = 4; i >= 1; --i) {
        const float e = i * 3.f;
        dl->AddRectFilled(ImVec2(a.x - e * 0.5f, a.y - e * 0.2f), ImVec2(b.x + e * 0.5f, b.y + e),
                          IM_COL32(0, 0, 0, (int)(255 * a0 / (i * 2.2f))), r + e);
    }
}

// Logo Nexus : hexagone pointu a contour degrade, un "N" et deux noeuds.
static void DrawNexusMark(ImDrawList* dl, ImVec2 c, float r, float alpha = 1.f) {
    const ImU32 cTL = WithAlpha(kAccentHi, alpha), cMid = WithAlpha(kAccent, alpha),
                cBR = WithAlpha(kAccentLo, alpha), cPk = WithAlpha(kPink, alpha);
    auto grad = [&](float t){ t = t<0?0:(t>1?1:t);
        return t<0.5f ? LerpCol(cTL,cMid,t*2.f) : LerpCol(cMid,cBR,(t-0.5f)*2.f); };
    ImVec2 hx[6]; float tv[6];
    for (int i = 0; i < 6; ++i) { const float a = -1.5707963f + 1.0471976f*i;
        hx[i] = { c.x + std::cos(a)*r, c.y + std::sin(a)*r };
        tv[i] = 0.5f + ((hx[i].x-c.x)+(hx[i].y-c.y))/(2.4f*r); }
    const float hw = std::fmax(1.5f, r*0.11f);
    const int v0 = dl->VtxBuffer.Size;                                 // contour ferme (angles propres)
    dl->AddPolyline(hx, 6, IM_COL32_WHITE, ImDrawFlags_Closed, hw);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), cTL, cBR);
    (void)tv;
    const float s = r/46.f, w = 8.f*s;
    const ImVec2 nBL(c.x-16*s,c.y+22*s), nTL(c.x-16*s,c.y-16*s), nBR(c.x+16*s,c.y+16*s), nTR(c.x+16*s,c.y-22*s);
    dl->AddLine(nBL,nTL,cMid,w); dl->AddLine(nTL,nBR,grad(0.62f),w); dl->AddLine(nBR,nTR,grad(0.8f),w);
    dl->AddCircleFilled(nBL,w*0.5f,cMid,12); dl->AddCircleFilled(nTR,w*0.5f,grad(0.8f),12);
    dl->AddCircleFilled(nTL,6.f*s,cTL,16);  dl->AddCircleFilled(nBR,6.f*s,cPk,16);
}

// Petite fleche "chevron" vers le bas / la droite.
static void Chevron(ImDrawList* dl, ImVec2 c, float s, ImU32 col, bool down = true) {
    if (down) dl->AddPolyline(std::array<ImVec2,3>{ ImVec2(c.x - s, c.y - s * 0.5f), ImVec2(c.x, c.y + s * 0.5f), ImVec2(c.x + s, c.y - s * 0.5f) }.data(), 3, col, 0, 1.6f);
    else      dl->AddPolyline(std::array<ImVec2,3>{ ImVec2(c.x - s * 0.5f, c.y - s), ImVec2(c.x + s * 0.5f, c.y), ImVec2(c.x - s * 0.5f, c.y + s) }.data(), 3, col, 0, 1.6f);
}

// Zones de la barre de titre a NE PAS traiter comme poignee de deplacement (onglets, boutons).
static void NoDrag() { const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(); g_noDrag.push_back(ImVec4(a.x, a.y, b.x, b.y)); }

// --- Composants -------------------------------------------------------------------
// Bouton secondaire (fond translucide qui s'eclaircit au survol/clic).
// --- Infobulle Nexus : marges, bord violet, titre + ligne secondaire -----------------
static void NexusTip(const char* title, const char* sub = nullptr) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.f, 9.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.f, 3.f));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 10.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.f);   // les infobulles utilisent celui-ci
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.070f, 0.064f, 0.110f, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(WithAlpha(kAccent, 0.45f)));
    if (ImGui::BeginTooltip()) {
        ImGui::PushFont(F(g_fSemi)); ImGui::TextUnformatted(title); ImGui::PopFont();
        if (sub && *sub) { ImGui::PushFont(F(g_fBody)); ImGui::TextDisabled("%s", sub); ImGui::PopFont(); }
        ImGui::EndTooltip();
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(6);
}

static bool GhostButton(const char* label, const ImVec2& size, bool enabled = true) {
    ImGui::BeginDisabled(!enabled);
    ImVec2 sz = size; if (sz.x <= 0.f) sz.x = ImGui::GetContentRegionAvail().x;
    const bool pressed = ImGui::InvisibleButton(label, sz);
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    const ImGuiID iid = ImGui::GetItemID();
    const float hv = enabled ? Anim(iid, hov ? 1.f : 0.f) : 0.f;
    const float av = enabled ? Anim(iid + 1u, act ? 1.f : 0.f, 24.f) : 0.f;
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, enabled ? (int)(10 + 14 * hv + 10 * av) : 6), 9.f);
    dl->AddRect(a, b, IM_COL32(255, 255, 255, (int)(16 + 26 * hv)), 9.f, 0, 1.f);
    const char* end = ImGui::FindRenderedTextEnd(label);
    const std::string vis(label, end);
    const ImVec2 ts = Measure(g_fSemi, vis.c_str());
    Text(dl, g_fSemi, ImVec2(a.x + (sz.x - ts.x) * 0.5f, a.y + (sz.y - ts.y) * 0.5f), IM_COL32(230, 229, 242, enabled ? 255 : 120), vis.c_str());
    ImGui::EndDisabled();
    return pressed && enabled;
}

// Interrupteur on/off anime. Renvoie true si la valeur a change.
static bool Toggle(const char* id, bool* v) {
    const ImVec2 sz(44, 24);
    const bool pressed = ImGui::InvisibleButton(id, sz);
    if (pressed) *v = !*v;
    const ImGuiID iid = ImGui::GetItemID();
    const float t = Anim(iid, *v ? 1.f : 0.f, 18.f);
    const float hv = Anim(iid + 1u, ImGui::IsItemHovered() ? 1.f : 0.f);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, LerpCol(IM_COL32(52, 50, 70, 255), kAccent, t), sz.y * 0.5f);
    if (hv > 0.01f) dl->AddRect(a, b, IM_COL32(255, 255, 255, (int)(40 * hv)), sz.y * 0.5f);
    const float kr = sz.y * 0.5f - 3.f;
    dl->AddCircleFilled(ImVec2(a.x + 3.f + kr + (sz.x - 6.f - kr * 2.f) * t, (a.y + b.y) * 0.5f), kr, IM_COL32_WHITE, 20);
    return pressed;
}

// Pastille d'information (texte court sur fond translucide).
static float Chip(ImDrawList* dl, ImVec2 p, const char* txt, ImU32 dot, ImU32 bg = IM_COL32(255, 255, 255, 14)) {
    const ImVec2 ts = Measure(g_fSemi, txt);
    const float h = ts.y + 10.f, dotW = dot ? 14.f : 0.f;
    const float w = ts.x + 22.f + dotW;
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), bg, h * 0.5f);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), IM_COL32(255, 255, 255, 18), h * 0.5f);
    if (dot) dl->AddCircleFilled(ImVec2(p.x + 15.f, p.y + h * 0.5f), 3.5f, dot, 12);
    Text(dl, g_fSemi, ImVec2(p.x + 11.f + dotW, p.y + 5.f), IM_COL32(225, 223, 240, 255), txt);
    return w;
}

// Libelle de section : petites majuscules espacees.
static void Label(ImDrawList* dl, ImVec2 p, const char* t, ImU32 col = kTextFaint) { Text(dl, g_fSmall, p, col, t); }

// --- Etat de l'application -------------------------------------------------------
struct App {
    Launcher::Config                  cfg;
    Launcher::Log                     log;
    std::vector<Launcher::McVersion>  mcVersions;
    std::vector<Launcher::ClientBuild> clients;
    std::vector<Launcher::ChangeEntry> changelog;
    std::vector<Launcher::ServerShortcut> servers;      // connexions rapides (config distante)
    std::vector<std::wstring> clientVersions;           // versions supportees par le client (distante)
    int   mcIndex = 0;
    HWND  hwnd = nullptr;       // fenetre du launcher (pour la cacher/restaurer pendant le jeu)
    std::atomic<bool> busy{ false };
    std::thread worker;        // thread du lancement en cours (injection)
    bool  wantRefresh = false; // demande de rechargement (traitee apres le rendu)
    int   tab = 0;             // onglet actif : 0 = Accueil, 1 = Nouveautes, 2 = Parametres, 3 = Journal
    bool  autoScroll = true;   // journal : defilement automatique vers le bas

    std::thread fetchThread;                     // recuperation des versions en ligne (tache de fond)
    std::atomic<bool> onlineReady{ false };
    std::atomic<bool> fetching{ false };
    std::atomic<bool> dlOk{ false };             // installation terminee avec succes
    std::vector<Launcher::McVersion> onlinePending;
    std::wstring installedVer;                    // version Minecraft actuellement installee
    std::wstring installedDir;                    // son dossier d'installation (vide si inconnu)
    Launcher::Featured featuredPending;           // contenu distant en attente de fusion (fetch thread)
    std::vector<Launcher::ChangeEntry> changelogPending;   // changelog distant en attente

    // Statut de Nexus Network (serveur du client), rafraichi toutes les 60 s en tache de fond.
    std::thread nexusThread;
    std::atomic<bool> quitting{ false };
    std::atomic<bool> nexusLoaded{ false };       // au moins une reponse (ou un echec) recue
    mutable std::mutex nexusMx;
    Launcher::NexusStatus nexus;
    std::wstring avatars[8];                      // chemins des avatars des credits (cache)
    std::atomic<bool> avatarsReady{ false };

    void StartNexusStatus() {
        nexusThread = std::thread([this] {
            // Avatars des credits (une fois au demarrage)
            for (int i = 0; i < Credits::kPeopleCount && i < 8 && !quitting; ++i)
                if (Credits::kPeople[i].avatar && *Credits::kPeople[i].avatar)
                    avatars[i] = Launcher::FetchImage(cfg, Credits::kPeople[i].avatar, L"avatar_" + std::to_wstring(i) + L".img", log);
            avatarsReady = true;
            ULONGLONG next = 0;
            while (!quitting) {
                // pas de requete pendant que le launcher est cache (Minecraft en cours)
                if (GetTickCount64() >= next && IsWindowVisible(hwnd)) {
                    Launcher::NexusStatus st = Launcher::FetchNexusStatus(cfg, log);
                    { std::lock_guard<std::mutex> lk(nexusMx); nexus = std::move(st); }
                    nexusLoaded = true;
                    next = GetTickCount64() + 60000;
                }
                Sleep(250);
            }
        });
    }
    Launcher::NexusStatus NexusSnapshot() const { std::lock_guard<std::mutex> lk(nexusMx); return nexus; }

    void Refresh() {
        mcVersions = Launcher::EnumerateMcVersions(cfg);   // "Version active"
        clients    = Launcher::LoadClients(cfg, log);
        changelog  = Launcher::LoadChangelog(cfg);
        if (mcIndex >= (int)mcVersions.size()) mcIndex = 0;
        // En tache de fond (ne bloque pas l'UI) : version installee, versions en ligne, config distante.
        if (fetchThread.joinable()) fetchThread.join();
        onlineReady = false; fetching = true;
        fetchThread = std::thread([this] {
            std::wstring idir;
            std::wstring iv = Launcher::GetInstalledMcVersion(&idir);
            auto v = Launcher::FetchOnlineReleases(cfg, 0, log);   // 0 = toutes les versions
            auto feat = Launcher::FetchFeatured(cfg, log);          // serveurs + versions client (dev)
            auto cl = Launcher::FetchChangelog(cfg, log);           // changelog depuis GitHub
            installedVer = iv;
            installedDir = idir;
            onlinePending = std::move(v);
            featuredPending = std::move(feat);
            changelogPending = std::move(cl);
            fetching = false; onlineReady = true;
        });
    }

    // Fusionne les versions en ligne et marque celle qui est actuellement installee.
    void MergeOnline() {
        if (!installedVer.empty() && !mcVersions.empty() && mcVersions[0].active) {
            mcVersions[0].label = L"Version active (" + installedVer + L")";
            mcVersions[0].version = installedVer;        // pour la detection de compatibilite du client
            mcVersions[0].packageVersion = installedVer;
        }
        for (auto& ov : onlinePending) {
            // installedVer est la version de paquet (ex. "1.26.6301.0") -> comparer a packageVersion.
            ov.installed = (!installedVer.empty() && ov.packageVersion == installedVer);
            ov.label = ov.version + (ov.installed ? L" (installée)" : L" (à télécharger)");
            mcVersions.push_back(ov);
        }
        onlinePending.clear();

        // Contenu mis en avant (decide par le developpeur) : serveurs + versions du client.
        servers = std::move(featuredPending.servers);
        if (!featuredPending.clientVersions.empty()) {
            clientVersions = featuredPending.clientVersions;
            for (auto& c : clients) c.mcVersions = clientVersions;  // le dev decide, pas le joueur
        }
        featuredPending = Launcher::Featured{};

        // Changelog recupere depuis GitHub (toujours a jour).
        if (!changelogPending.empty()) changelog = std::move(changelogPending);
        changelogPending.clear();
    }
};

static std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

// Pastille serveur (logo seul, nom en infobulle). Renvoie true au clic.
static bool ServerTile(const Launcher::ServerShortcut& sv, float tile) {
    const LogoTex& logo = GetLogo(sv.logoPath);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool clicked = ImGui::InvisibleButton("##logo", ImVec2(tile, tile));
    const bool hov = ImGui::IsItemHovered();
    const float hv = Anim(ImGui::GetItemID(), hov ? 1.f : 0.f);
    const float lift = 2.f * hv;                                   // leger soulevement au survol
    const ImVec2 q(p.x, p.y - lift), pmax(p.x + tile, p.y + tile - lift);
    const float r = 10.f;
    if (hv > 0.01f) Glow(dl, ImVec2((q.x + pmax.x) * 0.5f, (q.y + pmax.y) * 0.5f), tile * 0.9f, WithAlpha(kAccent, 0.35f * hv));
    dl->AddRectFilled(q, pmax, LerpCol(IM_COL32(36, 33, 54, 255), IM_COL32(58, 50, 92, 255), hv), r);
    if (logo.srv) {
        // "Cover" : remplit la pastille carree sans deformer le logo (recadrage centre).
        ImVec2 uv0(0, 0), uv1(1, 1);
        if (logo.w > 0 && logo.h > 0 && logo.w != logo.h) {
            const float ar = (float)logo.w / (float)logo.h;
            if (ar > 1.f) { const float crop = (1.f - 1.f / ar) * 0.5f; uv0.x = crop; uv1.x = 1.f - crop; }
            else          { const float crop = (1.f - ar)       * 0.5f; uv0.y = crop; uv1.y = 1.f - crop; }
        }
        dl->AddImageRounded((ImTextureID)logo.srv, q, pmax, uv0, uv1, IM_COL32_WHITE, r);
    } else {
        // Pas de logo : initiale du serveur.
        std::string n = Narrow(sv.name); if (n.empty()) n = "?";
        const std::string ini = n.substr(0, 1);
        const ImVec2 ts = Measure(g_fTitle, ini.c_str());
        Text(dl, g_fTitle, ImVec2((q.x + pmax.x - ts.x) * 0.5f, (q.y + pmax.y - ts.y) * 0.5f), kAccentHi, ini.c_str());
    }
    dl->AddRect(q, pmax, IM_COL32(255, 255, 255, (int)(18 + 110 * hv)), r, 0, 1.3f);
    if (hov) {
        char sub[160];
        snprintf(sub, sizeof sub, "%s:%d  \xE2\x80\xA2  clic pour rejoindre", Narrow(sv.address).c_str(), sv.port);
        NexusTip(Narrow(sv.name).c_str(), sub);
    }
    return clicked;
}

// --- Barre de titre (fenetre sans bordure) ----------------------------------------
static void TitleBar(App& app, ImDrawList* dl, ImVec2 o, float W) {
    const float H = g_titleH;
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), kBar);
    dl->AddLine(ImVec2(o.x, o.y + H - 0.5f), ImVec2(o.x + W, o.y + H - 0.5f), kLine);

    // Logo + nom
    DrawNexusMark(dl, ImVec2(o.x + 34.f, o.y + H * 0.5f), 14.f);
    const ImVec2 ns = Measure(g_fTitle, "Nexus");
    Text(dl, g_fTitle, ImVec2(o.x + 56.f, o.y + (H - ns.y) * 0.5f - 1.f), kText, "Nexus");

    // Onglets (soulignement anime qui glisse d'un onglet a l'autre)
    static const char* kTabs[] = { "Accueil", "Nouveautés", "Paramètres", "Journal" };
    float x = o.x + 56.f + ns.x + 40.f;
    float selX = 0.f, selW = 0.f;
    for (int i = 0; i < 4; ++i) {
        const ImVec2 ts = Measure(g_fSemi, kTabs[i]);
        const float w = ts.x + 28.f;
        ImGui::SetCursorScreenPos(ImVec2(x, o.y + 8.f));
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##tab", ImVec2(w, H - 16.f))) app.tab = i;
        NoDrag();
        const float hv = Anim(ImGui::GetItemID(), ImGui::IsItemHovered() ? 1.f : 0.f);
        ImGui::PopID();
        const bool sel = app.tab == i;
        if (hv > 0.01f && !sel) dl->AddRectFilled(ImVec2(x, o.y + 10.f), ImVec2(x + w, o.y + H - 10.f), IM_COL32(255, 255, 255, (int)(10 * hv)), 8.f);
        const ImU32 tc = sel ? kText : LerpCol(kTextDim, kText, hv * 0.6f);
        Text(dl, g_fSemi, ImVec2(x + 14.f, o.y + (H - ts.y) * 0.5f), tc, kTabs[i]);
        if (sel) { selX = x + 14.f; selW = ts.x; }
        x += w + 2.f;
    }
    const float ux = Anim(ImGui::GetID("##ulx"), selX, 18.f), uw = Anim(ImGui::GetID("##ulw"), selW, 18.f);
    GradientRect(dl, ImVec2(ux, o.y + H - 3.f), ImVec2(ux + uw, o.y + H - 1.f), 1.f, kAccentHi, kPink,
                 ImVec2(ux, 0), ImVec2(ux + uw, 0));

    // Boutons de fenetre : reduire / fermer
    const float bw = 46.f;
    for (int k = 0; k < 2; ++k) {
        const ImVec2 a(o.x + W - bw * (2 - k), o.y), b(a.x + bw, o.y + H - 1.f);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(100 + k);
        const bool click = ImGui::InvisibleButton("##wbtn", ImVec2(bw, H - 1.f));
        NoDrag();
        const float hv = Anim(ImGui::GetItemID(), ImGui::IsItemHovered() ? 1.f : 0.f, 20.f);
        ImGui::PopID();
        const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        if (k == 0) {
            if (hv > 0.01f) dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, (int)(16 * hv)));
            dl->AddLine(ImVec2(c.x - 5.5f, c.y), ImVec2(c.x + 5.5f, c.y), LerpCol(kTextDim, kText, hv), 1.2f);
            if (click) ShowWindow(app.hwnd, SW_MINIMIZE);
        } else {
            if (hv > 0.01f) dl->AddRectFilled(a, b, IM_COL32(232, 17, 35, (int)(230 * hv)));
            const ImU32 xc = LerpCol(kTextDim, IM_COL32_WHITE, hv);
            dl->AddLine(ImVec2(c.x - 5, c.y - 5), ImVec2(c.x + 5, c.y + 5), xc, 1.2f);
            dl->AddLine(ImVec2(c.x + 5, c.y - 5), ImVec2(c.x - 5, c.y + 5), xc, 1.2f);
            if (click) PostMessageW(app.hwnd, WM_CLOSE, 0, 0);
        }
    }
}

// --- Contenu des onglets ------------------------------------------------------------
static void BulletNotes(ImDrawList* dl, const std::vector<std::wstring>& notes, size_t maxN) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(12, 7));
    for (size_t k = 0; k < notes.size() && k < maxN; ++k) {
        const ImVec2 bp = ImGui::GetCursorScreenPos();
        dl->AddCircleFilled(ImVec2(bp.x + 4.f, bp.y + ImGui::GetTextLineHeight() * 0.5f + 1.f), 2.6f, kAccentHi, 12);
        ImGui::Indent(16.f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.80f, 0.79f, 0.88f, 1.f));
        ImGui::TextWrapped("%s", Narrow(notes[k]).c_str());
        ImGui::PopStyleColor();
        ImGui::Unindent(16.f);
    }
    ImGui::PopStyleVar();
}

static float VersionPill(ImDrawList* dl, ImVec2 p, const std::string& ver) {
    const ImVec2 ts = Measure(g_fSemi, ver.c_str());
    const ImVec2 b(p.x + ts.x + 20.f, p.y + ts.y + 8.f);
    GradientRect(dl, p, b, 7.f, IM_COL32(139, 92, 246, 70), IM_COL32(236, 72, 153, 50), p, b);
    dl->AddRect(p, b, IM_COL32(167, 139, 250, 90), 7.f);
    Text(dl, g_fSemi, ImVec2(p.x + 10.f, p.y + 4.f), IM_COL32(225, 215, 255, 255), ver.c_str());
    return b.x - p.x;
}

static void PageTitle(const char* t, const char* sub) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    Text(dl, g_fTitle, p, kText, t);
    const float th = F(g_fTitle)->FontSize;
    if (sub) Text(dl, g_fBody, ImVec2(p.x, p.y + th + 4.f), kTextDim, sub);
    ImGui::Dummy(ImVec2(0, th + (sub ? F(g_fBody)->FontSize + 18.f : 12.f)));
}

// Fond de la banniere de l'accueil, calcule une fois (pixels RGBA, taille de reference 976x224).
static constexpr int kBannerW = 976, kBannerH = 224;
static std::vector<unsigned char> BakeBanner(int w, int h) {
    std::vector<unsigned char> px((size_t)w * h * 4);
    struct G { float x, y, r, cr, cg, cb, a; };
    const G glows[] = { { w - 120.f, 40.f, 260.f, 139, 92, 246, 120 / 255.f },     // violet en haut a droite
                        { w - 40.f, h + 10.f, 200.f, 236, 72, 153, 70 / 255.f } };  // rose en bas a droite
    const float dl = std::sqrt((float)w * w + (float)h * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            // degrade diagonal : violet profond (haut droite) -> presque noir (bas gauche)
            float t = ((w - x) * (float)w + y * (float)h) / (dl * dl);
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float r = 46 + (16 - 46) * t, g = 26 + (13 - 26) * t, b = 98 + (30 - 98) * t;
            for (const G& gl : glows) {
                const float d = std::sqrt((x - gl.x) * (x - gl.x) + (y - gl.y) * (y - gl.y));
                if (d >= gl.r) continue;
                const float a = gl.a * (1.f - d / gl.r);
                r += (gl.cr - r) * a; g += (gl.cg - g) * a; b += (gl.cb - b) * a;
            }
            // fines diagonales decoratives (de (x0, h) a (x0 + 160, 0))
            for (int i = 0; i < 9; ++i) {
                const float x0 = w - 380.f + i * 38.f;
                const float lx = x0 + 160.f * (1.f - (float)y / h);       // x de la ligne a cette hauteur
                const float dist = std::fabs(x - lx) * (float)h / std::sqrt(160.f * 160.f + (float)h * h);
                if (dist < 1.f) { const float a = (7 / 255.f) * (1.f - dist); r += (255 - r) * a; g += (255 - g) * a; b += (255 - b) * a; }
            }
            unsigned char* o = &px[((size_t)y * w + x) * 4];
            o[0] = (unsigned char)(r + 0.5f); o[1] = (unsigned char)(g + 0.5f); o[2] = (unsigned char)(b + 0.5f); o[3] = 255;
        }
    return px;
}

// Nexus Network : le serveur du client, mis en avant sur l'accueil.
static bool IsNexusNetwork(const Launcher::ServerShortcut& sv) {
    std::wstring a = sv.address;
    for (auto& ch : a) ch = (wchar_t)towlower(ch);
    return a.find(L"nexusmcbe") != std::wstring::npos;
}
static Launcher::ServerShortcut NexusServer(const App& app) {
    for (const auto& sv : app.servers) if (IsNexusNetwork(sv)) return sv;
    Launcher::ServerShortcut sv;                         // config distante indisponible : valeurs connues
    sv.name = L"Nexus Network"; sv.address = L"nexusmcbe.net"; sv.port = 19132;
    return sv;
}

static const ImU32 kGold = IM_COL32(251, 191, 36, 255);

// Carte "serveur partenaire" : logo, nom, statut en direct (API), modes de jeu, bouton REJOINDRE.
static void NexusNetworkCard(App& app, ImDrawList* dl, ImVec2 p, float W, float H,
                             const std::function<void(const Launcher::ServerShortcut&)>& join, bool canJoin) {
    const ImVec2 q(p.x + W, p.y + H);
    const Launcher::ServerShortcut sv = NexusServer(app);
    const Launcher::NexusStatus st = app.NexusSnapshot();
    const bool loaded = app.nexusLoaded;

    // Fond : rose/violet de Nexus Network, halo dore discret, liseré dore
    Shadow(dl, p, q, 16.f, 0.30f);
    GradientRect(dl, p, q, 16.f, IM_COL32(88, 24, 110, 255), IM_COL32(24, 18, 40, 255), ImVec2(p.x, p.y), ImVec2(p.x + W * 0.7f, q.y));
    dl->AddRect(p, q, IM_COL32(251, 191, 36, 70), 16.f, 0, 1.2f);

    // Logo
    const float ls = H - 32.f;
    const ImVec2 la(p.x + 16.f, p.y + 16.f), lb(la.x + ls, la.y + ls);
    const LogoTex& logo = GetLogo(sv.logoPath);
    if (logo.srv) dl->AddImageRounded((ImTextureID)logo.srv, la, lb, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 12.f);
    else {
        GradientRect(dl, la, lb, 12.f, IM_COL32(236, 72, 153, 255), IM_COL32(126, 34, 206, 255), la, lb);
        const ImVec2 ns = Measure(g_fHero, "N");
        Text(dl, g_fHero, ImVec2((la.x + lb.x - ns.x) * 0.5f, (la.y + lb.y - ns.y) * 0.5f), IM_COL32_WHITE, "N");
    }
    dl->AddRect(la, lb, IM_COL32(255, 255, 255, 40), 12.f);

    // Textes
    const float tx = lb.x + 18.f;
    float y = p.y + 16.f;
    {   // badge "SERVEUR OFFICIEL"
        const char* b = "SERVEUR OFFICIEL";
        const ImVec2 bs = Measure(g_fSmall, b);
        dl->AddRectFilled(ImVec2(tx, y), ImVec2(tx + bs.x + 14.f, y + bs.y + 6.f), IM_COL32(251, 191, 36, 40), 5.f);
        Text(dl, g_fSmall, ImVec2(tx + 7.f, y + 3.f), IM_COL32(253, 224, 140, 255), b);
        y += bs.y + 12.f;
    }
    Text(dl, g_fTitle, ImVec2(tx, y), IM_COL32_WHITE, "Nexus Network");
    y += F(g_fTitle)->FontSize + 4.f;
    const std::string addr = Narrow(sv.address) + (sv.port != 19132 ? ":" + std::to_string(sv.port) : std::string());
    Text(dl, g_fBody, ImVec2(tx, y), IM_COL32(220, 205, 235, 255), (addr + "  \xE2\x80\xA2  Battle Royale et plus").c_str());
    y += F(g_fBody)->FontSize + 10.f;

    // Statut en direct
    {
        const bool up = st.ok && st.online >= 0;
        std::string s = !loaded ? "Statut\xE2\x80\xA6" : !st.ok ? "Statut indisponible"
                      : std::to_string(st.online) + (st.online > 1 ? " joueurs en ligne" : " joueur en ligne");
        const ImU32 dot = !loaded ? kTextDim : up ? kGood : kWarn;
        const float pulse = 0.5f + 0.5f * (float)std::sin(ImGui::GetTime() * 3.0);
        if (up) Glow(dl, ImVec2(tx + 5.f, y + F(g_fSemi)->FontSize * 0.5f), 11.f, WithAlpha(dot, 0.5f * pulse));
        dl->AddCircleFilled(ImVec2(tx + 5.f, y + F(g_fSemi)->FontSize * 0.5f), 4.f, dot, 16);
        Text(dl, g_fSemi, ImVec2(tx + 16.f, y), up ? IM_COL32(187, 247, 208, 255) : kTextDim, s.c_str());
    }

    // Bouton REJOINDRE (droite)
    const float bw = 176.f, bh = 50.f, lh = 26.f, lgap = 8.f;
    const ImVec2 ba(q.x - 20.f - bw, p.y + (H - bh - lgap - lh) * 0.5f);
    ImGui::SetCursorScreenPos(ba);
    ImGui::BeginDisabled(!canJoin);
    const bool pressed = ImGui::InvisibleButton("##joinnexus", ImVec2(bw, bh));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    ImGui::EndDisabled();
    const float hv = canJoin ? Anim(ImGui::GetItemID(), hov ? 1.f : 0.f) : 0.f;
    const float av = canJoin ? Anim(ImGui::GetItemID() + 1u, act ? 1.f : 0.f, 24.f) : 0.f;
    const float ins = 1.5f * av;
    const ImVec2 a(ba.x + ins, ba.y + ins), b(ba.x + bw - ins, ba.y + bh - ins);
    if (canJoin) {
        Glow(dl, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f + 4.f), bw * 0.6f, IM_COL32(251, 191, 36, (int)(40 + 60 * hv)));
        GradientRect(dl, a, b, 12.f, LerpCol(IM_COL32(251, 191, 36, 255), IM_COL32(253, 224, 71, 255), hv), LerpCol(IM_COL32(236, 72, 153, 255), IM_COL32(244, 114, 182, 255), hv), a, b);
    } else dl->AddRectFilled(a, b, IM_COL32(60, 52, 72, 255), 12.f);
    dl->AddRect(a, b, IM_COL32(255, 255, 255, canJoin ? (int)(50 + 60 * hv) : 20), 12.f);
    {
        const char* big = "REJOINDRE";
        const char* sub = "en un clic";
        const ImVec2 bs = Measure(g_fTitle, big), ss = Measure(g_fSmall, sub);
        const float th = bs.y + ss.y - 2.f, ty = (a.y + b.y - th) * 0.5f;
        const ImU32 tc = canJoin ? IM_COL32(40, 12, 40, 255) : IM_COL32(200, 198, 215, 160);
        Text(dl, g_fTitle, ImVec2((a.x + b.x - bs.x) * 0.5f, ty - 1.f), tc, big);
        Text(dl, g_fSmall, ImVec2((a.x + b.x - ss.x) * 0.5f, ty + bs.y - 2.f), WithAlpha(tc, 0.75f), sub);
    }
    if (hov) {
        char sub[160];
        snprintf(sub, sizeof sub, "%s:%d", Narrow(sv.address).c_str(), sv.port);
        NexusTip("Rejoindre Nexus Network", sub);
    }
    if (pressed && canJoin) join(sv);

    {   // lien vers le site, sous REJOINDRE
        const ImVec2 sa(ba.x, ba.y + bh + lgap);
        ImGui::SetCursorScreenPos(sa);
        if (ImGui::InvisibleButton("##nexussite", ImVec2(bw, lh))) OpenUrl(Credits::kSiteUrl);
        const bool sh = ImGui::IsItemHovered();
        const float shv = Anim(ImGui::GetItemID(), sh ? 1.f : 0.f);
        if (sh) { ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); NexusTip("Ouvrir le site", "nexusmcbe.net"); }
        const ImVec2 sb(sa.x + bw, sa.y + lh);
        dl->AddRectFilled(sa, sb, IM_COL32(0, 0, 0, (int)(50 + 40 * shv)), 8.f);
        dl->AddRect(sa, sb, IM_COL32(255, 255, 255, (int)(24 + 50 * shv)), 8.f);
        const char* t = "Site web  nexusmcbe.net";
        const ImVec2 ts = Measure(g_fSmall, t);
        Text(dl, g_fSmall, ImVec2((sa.x + sb.x - ts.x) * 0.5f - 5.f, (sa.y + sb.y - ts.y) * 0.5f), LerpCol(IM_COL32(230, 215, 240, 255), IM_COL32_WHITE, shv), t);
        const ImU32 ac = LerpCol(IM_COL32(230, 215, 240, 255), IM_COL32_WHITE, shv);
        const ImVec2 e((sa.x + sb.x + ts.x) * 0.5f + 4.f, (sa.y + sb.y) * 0.5f);
        dl->AddLine(ImVec2(e.x - 3.f, e.y + 3.f), ImVec2(e.x + 3.f, e.y - 3.f), ac, 1.3f);
        dl->AddLine(ImVec2(e.x - 1.f, e.y - 3.f), ImVec2(e.x + 3.f, e.y - 3.f), ac, 1.3f);
        dl->AddLine(ImVec2(e.x + 3.f, e.y - 3.f), ImVec2(e.x + 3.f, e.y + 1.f), ac, 1.3f);
    }

    // Modes de jeu (entre le texte et le bouton, si la place le permet)
    if (st.ok && !st.games.empty()) {
        const float gx0 = tx + 300.f, gx1 = ba.x - 20.f;
        if (gx1 - gx0 >= 170.f) {
            const float gw = gx1 - gx0;
            const int maxRows = 3;
            const float rh = (H - 28.f) / maxRows;
            int row = 0;
            for (const auto& g : st.games) {
                if (row >= maxRows) break;
                const float ry = p.y + 14.f + row * rh;
                const ImVec2 ra(gx0, ry), rb(gx0 + gw, ry + rh - 6.f);
                dl->AddRectFilled(ra, rb, IM_COL32(0, 0, 0, 55), 8.f);
                const bool open = g.online && (g.state.empty() || g.state == "open");
                dl->AddCircleFilled(ImVec2(ra.x + 12.f, (ra.y + rb.y) * 0.5f), 3.f, open ? kGood : kWarn, 12);
                const std::string pl = g.players >= 0 ? std::to_string(g.players) : "\xE2\x80\x93";
                const ImVec2 ps = Measure(g_fSemi, pl.c_str());
                Text(dl, g_fSemi, ImVec2(rb.x - 10.f - ps.x, (ra.y + rb.y - ps.y) * 0.5f), kText, pl.c_str());
                Text(dl, g_fBody, ImVec2(ra.x + 22.f, (ra.y + rb.y - F(g_fBody)->FontSize) * 0.5f), IM_COL32(220, 215, 235, 255),
                     Ellipsize(g_fBody, g.name, rb.x - ra.x - 44.f - ps.x).c_str());
                ++row;
            }
        }
    }
}

static void HomePage(App& app, const std::string& mcLabel,
                     const std::function<void(const Launcher::ServerShortcut&)>& join, bool canJoin) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float H = 168.f;
    const ImVec2 q(p.x + W, p.y + H);

    // Banniere : degrade + halos + diagonales precalcules dans une texture, affichee avec des
    // coins arrondis (AddImageRounded). Un clip rectangulaire laissait deborder les halos
    // dans les coins arrondis ; la texture, elle, est decoupee proprement.
    Shadow(dl, p, q, 18.f);
    static const LogoTex banner = [] {
        const std::vector<unsigned char> px = BakeBanner(kBannerW, kBannerH);
        return MakeTexture(px.data(), kBannerW, kBannerH);
    }();
    if (banner.srv) dl->AddImageRounded((ImTextureID)banner.srv, p, q, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 18.f);
    else GradientRect(dl, p, q, 18.f, IM_COL32(46, 26, 98, 255), IM_COL32(16, 13, 30, 255), ImVec2(p.x + W, p.y), ImVec2(p.x, q.y));
    DrawNexusMark(dl, ImVec2(q.x - 110.f, p.y + H * 0.5f), 60.f, 0.9f);
    dl->AddRect(p, q, IM_COL32(255, 255, 255, 22), 18.f);

    const float lx = p.x + 30.f;
    Label(dl, ImVec2(lx, p.y + 22.f), "CLIENT MINECRAFT BEDROCK", IM_COL32(196, 181, 253, 255));
    Text(dl, g_fHero, ImVec2(lx - 2.f, p.y + 36.f), IM_COL32_WHITE, "Nexus");
    const float hy = p.y + 36.f + F(g_fHero)->FontSize + 2.f;
    Text(dl, g_fBody, ImVec2(lx, hy), IM_COL32(205, 200, 228, 255), "Plus de FPS, des modules utiles et un menu propre, en un clic.");
    float cx = lx;
    const float cy = q.y - 40.f;
    cx += Chip(dl, ImVec2(cx, cy), ("Launcher v" + Narrow(NEXUS_VERSION_W)).c_str(), 0, IM_COL32(0, 0, 0, 60)) + 8.f;
    if (!app.installedVer.empty()) cx += Chip(dl, ImVec2(cx, cy), ("Minecraft " + Narrow(app.installedVer)).c_str(), kGood, IM_COL32(0, 0, 0, 60)) + 8.f;
    else if (!mcLabel.empty())     cx += Chip(dl, ImVec2(cx, cy), mcLabel.c_str(), 0, IM_COL32(0, 0, 0, 60)) + 8.f;
    if (!app.clientVersions.empty()) {
        std::string cv = "Nexus compatible ";
        for (size_t i = 0; i < app.clientVersions.size(); ++i) cv += (i ? ", " : "") + Narrow(app.clientVersions[i]);
        Chip(dl, ImVec2(cx, cy), cv.c_str(), kAccentHi, IM_COL32(0, 0, 0, 60));
    }
    ImGui::Dummy(ImVec2(W, H + 16.f));

    // Nexus Network, le serveur du client
    {
        const float nh = 116.f;
        NexusNetworkCard(app, dl, ImGui::GetCursorScreenPos(), W, nh, join, canJoin);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + H + 16.f + nh + 20.f));
        ImGui::Dummy(ImVec2(0, 0));
    }

    // Derniere mise a jour
    const ImVec2 lp = ImGui::GetCursorScreenPos();
    Label(dl, lp, "DERNIÈRE MISE À JOUR");
    if (!app.changelog.empty()) {
        const char* more = "Tout voir";
        const ImVec2 ms = Measure(g_fSemi, more);
        ImGui::SetCursorScreenPos(ImVec2(lp.x + W - ms.x - 18.f, lp.y - 2.f));
        if (ImGui::InvisibleButton("##more", ImVec2(ms.x + 18.f, ms.y + 4.f))) app.tab = 1;
        const float hv = Anim(ImGui::GetItemID(), ImGui::IsItemHovered() ? 1.f : 0.f);
        const ImU32 mc = LerpCol(kAccentHi, kText, hv);
        Text(dl, g_fSemi, ImVec2(lp.x + W - ms.x - 18.f, lp.y - 2.f), mc, more);
        Chevron(dl, ImVec2(lp.x + W - 6.f + 2.f * hv, lp.y + ms.y * 0.5f), 4.f, mc, false);
    }
    ImGui::SetCursorScreenPos(ImVec2(lp.x, lp.y + F(g_fSmall)->FontSize + 10.f));

    const ImVec2 cp = ImGui::GetCursorScreenPos();
    const float ch = ImGui::GetContentRegionAvail().y;
    dl->AddRectFilled(cp, ImVec2(cp.x + W, cp.y + ch), kCard, 14.f);
    dl->AddRect(cp, ImVec2(cp.x + W, cp.y + ch), kLine, 14.f);
    ImGui::SetCursorScreenPos(ImVec2(cp.x + 22.f, cp.y + 18.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##latest", ImVec2(W - 34.f, ch - 30.f), ImGuiChildFlags_None);
    {
        ImDrawList* d2 = ImGui::GetWindowDrawList();
        if (app.changelog.empty()) {
            ImGui::TextDisabled("Aucune note de version pour l'instant.");
        } else {
            const auto& e = app.changelog.front();
            const ImVec2 hp = ImGui::GetCursorScreenPos();
            const float pw = VersionPill(d2, hp, "v" + Narrow(e.version));
            if (!e.date.empty()) Text(d2, g_fBody, ImVec2(hp.x + pw + 12.f, hp.y + 4.f), kTextDim, Narrow(e.date).c_str());
            ImGui::Dummy(ImVec2(0, F(g_fSemi)->FontSize + 18.f));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W - 70.f);
            BulletNotes(d2, e.notes, 99);
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

static void NewsPage(App& app) {
    PageTitle("Nouveautés", "Tout ce qui a changé, version par version.");
    ImGui::BeginChild("##news", ImVec2(0, 0), ImGuiChildFlags_None);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (app.changelog.empty()) ImGui::TextDisabled("Aucune note de version (CHANGELOG.md introuvable).");
    const float W = ImGui::GetContentRegionAvail().x - 12.f;
    for (size_t i = 0; i < app.changelog.size(); ++i) {
        const auto& e = app.changelog[i];
        const ImVec2 p = ImGui::GetCursorScreenPos();
        // Fil chronologique a gauche
        const float rx = p.x + 8.f;
        dl->AddCircleFilled(ImVec2(rx, p.y + 14.f), i == 0 ? 6.f : 4.5f, i == 0 ? kAccent : IM_COL32(80, 76, 108, 255), 16);
        if (i == 0) dl->AddCircle(ImVec2(rx, p.y + 14.f), 10.f, WithAlpha(kAccent, 0.35f), 20, 2.f);

        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        ImGui::SetCursorScreenPos(ImVec2(p.x + 32.f + 20.f, p.y + 16.f));
        ImGui::BeginGroup();
        const ImVec2 hp = ImGui::GetCursorScreenPos();
        const float pw = VersionPill(dl, hp, "v" + Narrow(e.version));
        if (!e.date.empty()) Text(dl, g_fBody, ImVec2(hp.x + pw + 12.f, hp.y + 4.f), kTextDim, Narrow(e.date).c_str());
        if (i == 0) Chip(dl, ImVec2(hp.x + W - 32.f - 40.f - Measure(g_fSemi, "Actuelle").x - 22.f, hp.y), "Actuelle", kGood);
        ImGui::Dummy(ImVec2(0, F(g_fSemi)->FontSize + 16.f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W - 32.f - 40.f);
        BulletNotes(dl, e.notes, 999);
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        const float bottom = ImGui::GetItemRectMax().y + 14.f;
        dl->ChannelsSetCurrent(0);
        const ImVec2 ca(p.x + 32.f, p.y), cb(p.x + W, bottom);
        dl->AddRectFilled(ca, cb, i == 0 ? kCardHi : kCard, 14.f);
        dl->AddRect(ca, cb, i == 0 ? IM_COL32(167, 139, 250, 50) : kLine, 14.f);
        dl->ChannelsMerge();
        if (i + 1 < app.changelog.size())
            dl->AddLine(ImVec2(rx, p.y + 24.f), ImVec2(rx, bottom + 18.f), IM_COL32(255, 255, 255, 16), 2.f);
        ImGui::SetCursorScreenPos(ImVec2(p.x, bottom + 14.f));
        ImGui::Dummy(ImVec2(0, 0));
    }
    ImGui::Dummy(ImVec2(0, 8));
    ImGui::EndChild();
}

static void SettingRow(const char* id, const char* title, const char* desc, bool* v, bool& changed) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = 72.f;
    dl->AddRectFilled(p, ImVec2(p.x + W, p.y + h), kCard, 12.f);
    dl->AddRect(p, ImVec2(p.x + W, p.y + h), kLine, 12.f);
    Text(dl, g_fSemi, ImVec2(p.x + 20.f, p.y + 15.f), kText, title);
    Text(dl, g_fBody, ImVec2(p.x + 20.f, p.y + 15.f + F(g_fSemi)->FontSize + 4.f), kTextDim, desc);
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 64.f, p.y + (h - 24.f) * 0.5f));
    if (Toggle(id, v)) changed = true;
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + 10.f));
    ImGui::Dummy(ImVec2(0, 0));
}

static void SettingsPage(App& app) {
    PageTitle("Paramètres", "Réglages du launcher, enregistrés automatiquement.");
    ImGui::BeginChild("##settings", ImVec2(0, 0), ImGuiChildFlags_None);
    bool ch = false;
    SettingRow("##hide",   "Cacher le launcher pendant le jeu", "Il revient tout seul quand tu fermes Minecraft.", &app.cfg.hideWhilePlaying, ch);
    SettingRow("##inject", "Lancer avec Nexus", "Injecte le client quand il est compatible avec la version choisie.", &app.cfg.autoInject, ch);
    SettingRow("##center", "Centrer la fenêtre au démarrage", "Ouvre le launcher au milieu de l'écran.", &app.cfg.centerOnStart, ch);
    if (ch) Launcher::SaveLauncherSettings(app.cfg);

    ImGui::Dummy(ImVec2(0, 8));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetContentRegionAvail().x;
    ImVec2 p = ImGui::GetCursorScreenPos();
    Label(dl, p, "CRÉDITS");
    p.y += F(g_fSmall)->FontSize + 10.f;

    // Carte : en-tete Nexus + une tuile par personne (2 colonnes)
    const int   n = Credits::kPeopleCount, cols = 2, rows = (n + cols - 1) / cols;
    const float pad = 20.f, gap = 12.f, headH = 66.f, tileH = 76.f;
    const float h = headH + rows * tileH + (rows - 1) * gap + pad;
    dl->AddRectFilled(p, ImVec2(p.x + W, p.y + h), kCard, 12.f);
    dl->AddRect(p, ImVec2(p.x + W, p.y + h), kLine, 12.f);
    DrawNexusMark(dl, ImVec2(p.x + pad + 16.f, p.y + headH * 0.5f), 16.f);
    Text(dl, g_fSemi, ImVec2(p.x + pad + 44.f, p.y + headH * 0.5f - F(g_fSemi)->FontSize + 1.f), kText, "Nexus");
    Text(dl, g_fBody, ImVec2(p.x + pad + 44.f, p.y + headH * 0.5f + 2.f), kTextDim,
         ("Launcher v" + Narrow(NEXUS_VERSION_W) + "  \xE2\x80\xA2  client Minecraft Bedrock").c_str());
    dl->AddLine(ImVec2(p.x + pad, p.y + headH - 0.5f), ImVec2(p.x + W - pad, p.y + headH - 0.5f), kLine);
    {   // boutons de liens a droite de l'en-tete
        const ImVec2 bs(108.f, 34.f);
        ImGui::SetCursorScreenPos(ImVec2(p.x + W - pad - bs.x * 2.f - 8.f, p.y + (headH - bs.y) * 0.5f));
        if (GhostButton("Discord##cred", bs)) OpenUrl(Credits::kDiscordUrl);
        if (ImGui::IsItemHovered()) NexusTip("Rejoindre le Discord", Credits::kDiscordUrl);
        ImGui::SameLine(0, 8);
        if (GhostButton("GitHub##cred", bs)) OpenUrl(Credits::kRepoUrl);
        if (ImGui::IsItemHovered()) NexusTip("Code source sur GitHub", Credits::kRepoUrl);
    }

    static const ImU32 kAv[][2] = { { IM_COL32(167, 139, 250, 255), IM_COL32(236, 72, 153, 255) },
                                    { IM_COL32(251, 146, 60, 255),  IM_COL32(217, 119, 87, 255) },
                                    { IM_COL32(96, 165, 250, 255),  IM_COL32(129, 140, 248, 255) },
                                    { IM_COL32(74, 222, 128, 255),  IM_COL32(45, 212, 191, 255) } };
    const float tw = (W - pad * 2.f - gap) / cols;
    for (int i = 0; i < n; ++i) {
        const Credits::Person& pp = Credits::kPeople[i];
        const ImVec2 a(p.x + pad + (i % cols) * (tw + gap), p.y + headH + pad * 0.5f + (i / cols) * (tileH + gap));
        const ImVec2 b(a.x + tw, a.y + tileH - 8.f);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##cred", ImVec2(b.x - a.x, b.y - a.y))) OpenUrl(pp.url);
        const bool hov = ImGui::IsItemHovered();
        const float hv = Anim(ImGui::GetItemID(), hov ? 1.f : 0.f);
        ImGui::PopID();
        if (hov) { ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); NexusTip(pp.name, pp.url); }
        dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, (int)(6 + 10 * hv)), 10.f);
        if (hv > 0.01f) dl->AddRect(a, b, IM_COL32(255, 255, 255, (int)(40 * hv)), 10.f);
        {   // petite fleche "lien externe" en haut a droite
            const ImU32 ac = LerpCol(kTextFaint, kText, hv);
            const ImVec2 e(b.x - 16.f, a.y + 16.f);
            dl->AddLine(ImVec2(e.x - 6.f, e.y + 6.f), ImVec2(e.x + 1.f, e.y - 1.f), ac, 1.5f);
            dl->AddLine(ImVec2(e.x - 4.f, e.y - 1.5f), ImVec2(e.x + 1.5f, e.y - 1.5f), ac, 1.5f);
            dl->AddLine(ImVec2(e.x + 1.5f, e.y - 1.5f), ImVec2(e.x + 1.5f, e.y + 4.f), ac, 1.5f);
        }
        // avatar : pastille degradee avec l'initiale
        const float r = 20.f; const ImVec2 c(a.x + 14.f + r, (a.y + b.y) * 0.5f);
        const ImU32* av = kAv[i % 4];
        const LogoTex* pic = (app.avatarsReady && i < 8 && !app.avatars[i].empty()) ? &GetLogo(app.avatars[i]) : nullptr;
        if (pic && pic->srv) {   // vraie image de profil, ronde
            dl->AddImageRounded((ImTextureID)pic->srv, ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, r);
            dl->AddCircle(c, r, WithAlpha(av[0], 0.8f), 32, 1.5f);
        } else {                 // en attendant (ou hors ligne) : initiale sur degrade
            const int v0 = dl->VtxBuffer.Size;
            dl->AddCircleFilled(c, r, IM_COL32_WHITE, 32);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), av[0], av[1]);
            const std::string ini(pp.name, 1);
            const ImVec2 is = Measure(g_fTitle, ini.c_str());
            Text(dl, g_fTitle, ImVec2(c.x - is.x * 0.5f, c.y - is.y * 0.5f), IM_COL32_WHITE, ini.c_str());
        }
        // nom + role (pastille) + apport
        const float tx = c.x + r + 14.f, maxW = b.x - tx - 30.f;
        const float ny = a.y + (tileH - 8.f) * 0.5f - F(g_fSemi)->FontSize - 1.f;
        Text(dl, g_fSemi, ImVec2(tx, ny), kText, pp.name);
        const float nw = Measure(g_fSemi, pp.name).x;
        const ImVec2 rs = Measure(g_fSmall, pp.role);
        const ImVec2 ra(tx + nw + 8.f, ny + (F(g_fSemi)->FontSize - rs.y - 6.f) * 0.5f + 1.f);
        if (ra.x + rs.x + 12.f <= b.x - 8.f) {
            dl->AddRectFilled(ra, ImVec2(ra.x + rs.x + 12.f, ra.y + rs.y + 6.f), WithAlpha(av[0], 0.18f), 5.f);
            Text(dl, g_fSmall, ImVec2(ra.x + 6.f, ra.y + 3.f), LerpCol(av[0], IM_COL32_WHITE, 0.35f), pp.role);
        }
        Text(dl, g_fBody, ImVec2(tx, ny + F(g_fSemi)->FontSize + 4.f), kTextDim, Ellipsize(g_fBody, pp.what, maxW).c_str());
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + 12.f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kTextFaint));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
    ImGui::TextWrapped("Les serveurs mis en avant et les versions de Minecraft prises en charge par le client sont définis par le développeur et récupérés automatiquement au lancement.");
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::EndChild();
}

static void LogPage(App& app) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetContentRegionAvail().x;
    const ImVec2 tp = ImGui::GetCursorScreenPos();
    PageTitle("Journal", "Ce que fait le launcher, étape par étape.");
    const auto logLines = app.log.Snapshot();

    // Barre d'outils a droite du titre
    const ImVec2 bs(92.f, 34.f);
    ImGui::SetCursorScreenPos(ImVec2(tp.x + W - bs.x * 2.f - 8.f, tp.y + 4.f));
    if (GhostButton("Copier##log", bs)) {
        std::string all; for (const auto& ln : logLines) { all += Narrow(ln.text); all += "\n"; }
        ImGui::SetClipboardText(all.c_str());
    }
    ImGui::SameLine(0, 8);
    if (GhostButton("Effacer##log", bs)) app.log.Clear();
    const float ty = tp.y + 4.f + (bs.y - 24.f) * 0.5f;
    const ImVec2 als = Measure(g_fBody, "Défilement auto");
    const float tx = tp.x + W - bs.x * 2.f - 8.f - 24.f - 44.f;
    Text(dl, g_fBody, ImVec2(tx - als.x - 10.f, tp.y + 4.f + (bs.y - als.y) * 0.5f), kTextDim, "Défilement auto");
    ImGui::SetCursorScreenPos(ImVec2(tx, ty));
    Toggle("##autoscroll", &app.autoScroll);
    ImGui::SetCursorScreenPos(ImVec2(tp.x, tp.y + F(g_fTitle)->FontSize + F(g_fBody)->FontSize + 22.f));

    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetContentRegionAvail().y;
    dl->AddRectFilled(p, ImVec2(p.x + W, p.y + h), IM_COL32(8, 8, 13, 255), 12.f);
    dl->AddRect(p, ImVec2(p.x + W, p.y + h), kLine, 12.f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 16.f, p.y + 12.f));
    ImGui::BeginChild("##log", ImVec2(W - 24.f, h - 24.f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    ImDrawList* d2 = ImGui::GetWindowDrawList();
    if (logLines.empty()) ImGui::TextDisabled("Rien pour l'instant.");
    for (const auto& ln : logLines) {
        ImU32 col = IM_COL32(200, 199, 218, 255), mark = IM_COL32(110, 106, 140, 255);
        switch (ln.level) {
            case Launcher::Log::Level::Good:  col = IM_COL32(160, 236, 180, 255); mark = kGood; break;
            case Launcher::Log::Level::Warn:  col = IM_COL32(250, 210, 120, 255); mark = kWarn; break;
            case Launcher::Log::Level::Error: col = IM_COL32(252, 140, 140, 255); mark = IM_COL32(248, 113, 113, 255); break;
            default: break;
        }
        const ImVec2 lp = ImGui::GetCursorScreenPos();
        d2->AddRectFilled(ImVec2(lp.x, lp.y + 3.f), ImVec2(lp.x + 3.f, lp.y + ImGui::GetTextLineHeight() - 1.f), mark, 1.5f);
        ImGui::Indent(14.f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
        ImGui::TextWrapped("%s", Narrow(ln.text).c_str());
        ImGui::PopStyleColor();
        ImGui::Unindent(14.f);
    }
    if (app.autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2.f) ImGui::SetScrollHereY(1.f);
    ImGui::EndChild();
}

// --- Interface complete -------------------------------------------------------------
static void DrawUi(App& app) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    g_noDrag.clear();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##nexus", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushFont(F(g_fBody));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = vp->Pos, S = vp->Size;

    const bool busy = app.busy.load();
    const Launcher::McVersion* selMc = app.mcVersions.empty() ? nullptr : &app.mcVersions[app.mcIndex];
    const bool needInstall = selMc && !selMc->active && !selMc->installed;
    const Launcher::ClientBuild* client = selMc ? Launcher::FindClientForMc(app.clients, *selMc) : nullptr;
    const bool willInject = client && app.cfg.autoInject;

    auto startLaunch = [&](const std::wstring& serverUri) {
        if (busy || !selMc) return;
        Launcher::LaunchRequest req;
        req.cfg = app.cfg; req.mc = *selMc; req.window = app.hwnd; req.needInstall = needInstall;
        if (willInject) { req.client = *client; req.hasClient = true; }
        req.serverUri = serverUri;
        app.busy = true; app.dlOk = false;
        if (app.worker.joinable()) app.worker.join();
        app.worker = std::thread([&app, req] { Launcher::RunFlow(req, app.log, app.busy, app.dlOk); });
    };

    // Libelle de la version choisie
    std::string vlabel;
    if (!selMc) vlabel = "Aucune version";
    else if (selMc->active) {
        std::string vnum = !selMc->packageVersion.empty() ? Narrow(selMc->packageVersion)
                         : !selMc->version.empty()        ? Narrow(selMc->version)
                                                          : Narrow(app.installedVer);
        vlabel = vnum.empty() ? "Version installée" : vnum + " (installée)";
    } else vlabel = Narrow(selMc->label);

    // Fond : degrade vertical tres sombre + halo violet discret en haut a droite
    dl->AddRectFilledMultiColor(o, ImVec2(o.x + S.x, o.y + S.y), IM_COL32(14, 13, 22, 255), IM_COL32(14, 13, 22, 255), kBg, kBg);
    Glow(dl, ImVec2(o.x + S.x * 0.85f, o.y + g_titleH), S.x * 0.45f, IM_COL32(139, 92, 246, 18));

    TitleBar(app, dl, o, S.x);

    // ===================== Contenu de l'onglet =====================
    const float dockH = 96.f, padX = 32.f;
    ImGui::SetCursorScreenPos(ImVec2(o.x + padX, o.y + g_titleH + 26.f));
    ImGui::BeginChild("##content", ImVec2(S.x - padX * 2.f, S.y - g_titleH - dockH - 26.f - 22.f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    switch (app.tab) {
        case 0:  HomePage(app, vlabel, [&](const Launcher::ServerShortcut& sv) { if (!busy && selMc) startLaunch(Launcher::ConnectUri(sv)); }, !busy && selMc); break;
        case 1:  NewsPage(app); break;
        case 2:  SettingsPage(app); break;
        default: LogPage(app); break;
    }
    ImGui::EndChild();

    // ===================== Dock du bas : statut, serveurs, version, JOUER =====================
    const ImVec2 da(o.x, o.y + S.y - dockH), db(o.x + S.x, o.y + S.y);
    dl->AddRectFilled(da, db, kBar);
    dl->AddLine(da, ImVec2(db.x, da.y), kLine);
    if (busy) {   // barre de progression indeterminee le long du haut du dock
        const float t = (float)std::fmod(ImGui::GetTime() * 0.55, 1.0);
        const float seg = S.x * 0.28f, x0 = da.x - seg + (S.x + seg) * t;
        dl->PushClipRect(da, ImVec2(db.x, da.y + 2.f), true);
        GradientRect(dl, ImVec2(x0, da.y), ImVec2(x0 + seg, da.y + 2.f), 0.f, WithAlpha(kAccent, 0.f), kPink, ImVec2(x0, 0), ImVec2(x0 + seg, 0));
        dl->PopClipRect();
    }
    const float my = da.y + dockH * 0.5f;

    // Statut (gauche)
    {
        const ImU32 dot = busy ? kAccentHi : needInstall ? kInfo : willInject ? kGood : kWarn;
        std::string head = needInstall ? "Installation requise" : willInject ? "Nexus est prêt" : "Minecraft seul";
        std::string sub  = needInstall ? "Cette version sera téléchargée"
                         : willInject  ? (client ? Narrow(client->name) : "Client compatible")
                                       : (app.cfg.autoInject ? "Pas de client pour cette version" : "Injection désactivée");
        if (busy) { head = "En cours"; sub = Narrow(app.log.Status()); if (sub.empty()) sub = "Opération\xE2\x80\xA6"; }
        const float x = da.x + padX;
        const float lh = F(g_fSemi)->FontSize;
        const float pulse = busy ? 0.5f + 0.5f * (float)std::sin(ImGui::GetTime() * 5.0) : 1.f;
        Glow(dl, ImVec2(x + 5.f, my - lh * 0.5f), 12.f, WithAlpha(dot, 0.45f * pulse));
        dl->AddCircleFilled(ImVec2(x + 5.f, my - lh * 0.5f), 4.5f, dot, 16);
        Text(dl, g_fSemi, ImVec2(x + 18.f, my - lh - 2.f), kText, head.c_str());
        Text(dl, g_fBody, ImVec2(x + 18.f, my + 2.f), kTextDim, Ellipsize(g_fBody, sub, 210.f).c_str());
    }

    // JOUER (droite) + choix de version
    const float playW = 200.f, playH = 56.f, gap = 10.f;
    const float verW = S.x * 0.22f < 196.f ? 196.f : (S.x * 0.22f > 236.f ? 236.f : S.x * 0.22f);
    const ImVec2 pa(db.x - padX - playW, my - playH * 0.5f);
    const ImVec2 va(pa.x - gap - verW, pa.y);
    {
        ImGui::SetCursorScreenPos(va);
        ImGui::BeginDisabled(busy);
        const bool open = ImGui::InvisibleButton("##verbtn", ImVec2(verW, playH));
        const bool hov = ImGui::IsItemHovered();
        ImGui::EndDisabled();
        const float hv = busy ? 0.f : Anim(ImGui::GetItemID(), hov ? 1.f : 0.f);
        const ImVec2 vb(va.x + verW, va.y + playH);
        dl->AddRectFilled(va, vb, IM_COL32(255, 255, 255, (int)(9 + 10 * hv)), 12.f);
        dl->AddRect(va, vb, IM_COL32(255, 255, 255, (int)(18 + 30 * hv)), 12.f);
        Label(dl, ImVec2(va.x + 16.f, va.y + 9.f), app.fetching ? "VERSION  \xE2\x80\xA2  chargement\xE2\x80\xA6" : "VERSION DE MINECRAFT");
        Text(dl, g_fSemi, ImVec2(va.x + 16.f, va.y + 9.f + F(g_fSmall)->FontSize + 3.f), busy ? kTextDim : kText,
             Ellipsize(g_fSemi, vlabel, verW - 52.f).c_str());
        Chevron(dl, ImVec2(vb.x - 22.f, va.y + playH * 0.5f), 5.f, LerpCol(kTextDim, kText, hv), true);
        if (open) ImGui::OpenPopup("##verspick");
    }
    ImGui::SetNextWindowPos(ImVec2(va.x, va.y - 8.f), ImGuiCond_Always, ImVec2(0.f, 1.f));
    ImGui::SetNextWindowSize(ImVec2(verW + gap + playW, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 10));
    if (ImGui::BeginPopup("##verspick")) {
        ImDrawList* pl = ImGui::GetWindowDrawList();
        const ImVec2 hp = ImGui::GetCursorScreenPos();
        Label(pl, ImVec2(hp.x + 6.f, hp.y + 2.f), "CHOISIR UNE VERSION");
        ImGui::Dummy(ImVec2(0, F(g_fSmall)->FontSize + 6.f));
        ImGui::BeginChild("##verslist", ImVec2(0, 320), ImGuiChildFlags_None);
        for (int i = 0; i < (int)app.mcVersions.size(); ++i) {
            const auto& v = app.mcVersions[i];
            const bool sel = (i == app.mcIndex);
            ImGui::PushID(i);
            const ImVec2 rp = ImGui::GetCursorScreenPos();
            const float rowH = 46.f, rowW = ImGui::GetContentRegionAvail().x;
            if (ImGui::Selectable("##v", sel, ImGuiSelectableFlags_AllowOverlap, ImVec2(0, rowH))) { app.mcIndex = i; ImGui::CloseCurrentPopup(); }
            if (sel) ImGui::SetItemDefaultFocus();
            ImDrawList* il = ImGui::GetWindowDrawList();
            const bool inst = v.active || v.installed;
            const ImU32 d = inst ? kGood : IM_COL32(110, 106, 140, 255);
            const float nh = F(g_fSemi)->FontSize, sh = F(g_fBody)->FontSize;
            const float ty = rp.y + (rowH - nh - sh - 2.f) * 0.5f;
            il->AddCircleFilled(ImVec2(rp.x + 12.f, ty + nh * 0.5f + 1.f), 3.5f, d, 12);
            std::string name = v.active ? "Version installée" : Narrow(v.version.empty() ? v.label : v.version);
            if (v.active && !app.installedVer.empty()) name += " (" + Narrow(app.installedVer) + ")";
            Text(il, g_fSemi, ImVec2(rp.x + 26.f, ty), kText, name.c_str());
            const char* tag = inst ? "installée" : "à télécharger";
            const ImVec2 ts = Measure(g_fBody, tag);
            Text(il, g_fBody, ImVec2(rp.x + rowW - ts.x - 10.f, ty + (nh - ts.y) * 0.5f),
                 inst ? IM_COL32(134, 239, 172, 255) : kTextFaint, tag);

            // 2e ligne : dossier d'installation (+ bouton pour l'ouvrir)
            const bool hasDir = inst && !app.installedDir.empty();
            const float btn = 26.f;
            const float pathW = rowW - 26.f - (hasDir ? btn + 16.f : 10.f);
            std::string where = hasDir ? Narrow(app.installedDir)
                              : inst ? std::string("Dossier : recherche\xE2\x80\xA6")
                                     : std::string("Pas encore téléchargée");
            where = hasDir ? EllipsizeMiddle(g_fBody, where, pathW) : Ellipsize(g_fBody, where, pathW);
            Text(il, g_fBody, ImVec2(rp.x + 26.f, ty + nh + 2.f), hasDir ? kTextDim : kTextFaint, where.c_str());
            if (hasDir) {
                const ImVec2 ba(rp.x + rowW - btn - 6.f, ty + nh + 2.f + (sh - btn) * 0.5f);
                ImGui::SetCursorScreenPos(ba);
                if (ImGui::InvisibleButton("##openDir", ImVec2(btn, btn))) OpenFolder(app.installedDir);
                const bool oh = ImGui::IsItemHovered();
                const float ov = Anim(ImGui::GetItemID(), oh ? 1.f : 0.f);
                il->AddRectFilled(ba, ImVec2(ba.x + btn, ba.y + btn), IM_COL32(255, 255, 255, (int)(8 + 22 * ov)), 7.f);
                FolderIcon(il, ImVec2(ba.x + btn * 0.5f, ba.y + btn * 0.5f), 13.f, LerpCol(kTextDim, kAccentHi, ov));
                if (oh) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    NexusTip("Ouvrir le dossier", Narrow(app.installedDir).c_str());
                }
                ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + rowH));
                ImGui::Dummy(ImVec2(0, 0));
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0, 2));
        if (GhostButton("Actualiser la liste", ImVec2(0, 34))) { app.wantRefresh = true; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();

    {   // Bouton JOUER
        const bool enabled = !busy && selMc;
        ImGui::SetCursorScreenPos(pa);
        ImGui::BeginDisabled(!enabled);
        const bool pressed = ImGui::InvisibleButton("##launch", ImVec2(playW, playH));
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        ImGui::EndDisabled();
        const ImGuiID iid = ImGui::GetItemID();
        const float hv = enabled ? Anim(iid, hov ? 1.f : 0.f) : 0.f;
        const float av = enabled ? Anim(iid + 1u, act ? 1.f : 0.f, 24.f) : 0.f;
        const float ins = 1.5f * av;
        const ImVec2 a(pa.x + ins, pa.y + ins), b(pa.x + playW - ins, pa.y + playH - ins);
        if (enabled) Glow(dl, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f + 6.f), playW * 0.55f, WithAlpha(kAccent, 0.12f + 0.22f * hv));
        if (enabled) GradientRect(dl, a, b, 12.f, LerpCol(kAccent, kAccentHi, hv * 0.5f), LerpCol(IM_COL32(192, 60, 200, 255), kPink, hv), a, b);
        else         dl->AddRectFilled(a, b, busy ? IM_COL32(52, 40, 92, 255) : IM_COL32(48, 46, 66, 255), 12.f);
        if (busy) {  // reflet qui defile pendant l'operation
            const float t = (float)std::fmod(ImGui::GetTime() * 0.9, 1.4) - 0.2f;
            const float sx = a.x + (b.x - a.x) * t;
            dl->PushClipRect(ImVec2(a.x + 12.f, a.y), ImVec2(b.x - 12.f, b.y), true);   // hors des coins arrondis
            const ImU32 c0 = IM_COL32(167, 139, 250, 0), c1 = IM_COL32(167, 139, 250, 55);
            GradientRect(dl, ImVec2(sx - 70.f, a.y), ImVec2(sx, b.y), 0.f, c0, c1, ImVec2(sx - 70.f, 0), ImVec2(sx, 0));
            GradientRect(dl, ImVec2(sx, a.y), ImVec2(sx + 70.f, b.y), 0.f, c1, c0, ImVec2(sx, 0), ImVec2(sx + 70.f, 0));
            dl->PopClipRect();
        }
        dl->AddRect(a, b, IM_COL32(255, 255, 255, enabled ? (int)(40 + 50 * hv) : 20), 12.f, 0, 1.f);
        const char* big = busy ? "PATIENTE\xE2\x80\xA6" : needInstall ? "INSTALLER" : "JOUER";
        const char* subl = busy ? "opération en cours" : needInstall ? "puis jouer" : willInject ? "avec Nexus" : "Minecraft seul";
        const ImVec2 bs = Measure(g_fTitle, big), ss = Measure(g_fBody, subl);
        const float th = bs.y + ss.y - 4.f, ty = (a.y + b.y - th) * 0.5f;
        const ImU32 tc = enabled ? IM_COL32_WHITE : IM_COL32(200, 198, 215, 200);
        Text(dl, g_fTitle, ImVec2((a.x + b.x - bs.x) * 0.5f, ty - 1.f), tc, big);
        Text(dl, g_fBody, ImVec2((a.x + b.x - ss.x) * 0.5f, ty + bs.y - 5.f), WithAlpha(tc, 0.78f), subl);
        if (pressed && enabled) startLaunch(L"");
    }

    // Connexions rapides (au milieu, entre le statut et la version)
    if (!app.servers.empty()) {
        const float tile = 44.f, sp = 10.f;
        const float left = da.x + padX + 236.f, right = va.x - 24.f;
        const char* lbl = "REJOINDRE";
        const float lblW = Measure(g_fSmall, lbl).x + 14.f;
        int n = (int)app.servers.size();
        const int fit = (int)((right - left - lblW + sp) / (tile + sp));
        if (n > fit) n = fit < 0 ? 0 : fit;
        if (n > 0) {
            const float rowW = lblW + n * tile + (n - 1) * sp;
            float x = right - rowW;
            Label(dl, ImVec2(x, my - F(g_fSmall)->FontSize * 0.5f), lbl);
            x += lblW;
            for (int i = 0; i < n; ++i) {
                ImGui::SetCursorScreenPos(ImVec2(x + i * (tile + sp), my - tile * 0.5f));
                ImGui::PushID(1000 + i);
                if (ServerTile(app.servers[i], tile) && !busy && selMc) startLaunch(Launcher::ConnectUri(app.servers[i]));
                if (IsNexusNetwork(app.servers[i])) {   // serveur officiel : liseré dore
                    const ImVec2 ta = ImGui::GetItemRectMin(), tb = ImGui::GetItemRectMax();
                    dl->AddRect(ImVec2(ta.x - 3.f, ta.y - 3.f), ImVec2(tb.x + 3.f, tb.y + 3.f), kGold, 12.f, 0, 1.6f);
                }
                ImGui::PopID();
            }
        }
    }

    ImGui::PopFont();
    ImGui::End();
}

// --- Mises a jour obligatoires au demarrage (silencieux : pas de console) --------
static bool RunUpdater(const fs::path& exeDir, const wchar_t* selfExe) {
    Updater::CleanupOldFiles(exeDir);
    switch (Updater::Run(exeDir, selfExe)) {
        case Updater::Result::Updated: return false;  // le nouveau launcher a pris le relais : quitter
        case Updater::Result::Failed:
            MessageBoxW(nullptr, L"Nexus ne peut pas démarrer sans la dernière mise à jour.",
                        L"Nexus Launcher", MB_ICONERROR | MB_OK);
            return false;
        default: return true;  // a jour / hors ligne / version de dev : on continue
    }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    const fs::path exeDir = fs::path(exePath).parent_path();

    if (!RunUpdater(exeDir, exePath)) return 0;

    // Fenetre
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"NexusLauncherWnd";
    RegisterClassExW(&wc);
    // Fenetre centree sur la zone de travail (sauf si l'option est desactivee dans launcher.ini).
    const int winW = 1040, winH = 700;
    const fs::path lini = exeDir / L"launcher.ini";
    const bool center = GetPrivateProfileIntW(L"launcher", L"center_on_start", 1, lini.c_str()) != 0;
    int winX = CW_USEDEFAULT, winY = CW_USEDEFAULT;
    if (center) {
        RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        winX = wa.left + ((wa.right - wa.left) - winW) / 2;
        winY = wa.top  + ((wa.bottom - wa.top) - winH) / 2;
    }
    // Fenetre sans cadre Windows (WM_NCCALCSIZE) mais avec les styles qui gardent l'ombre,
    // l'ancrage aux bords, la reduction depuis la barre des taches et le redimensionnement.
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Nexus Launcher",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX, winX, winY, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    if (!CreateDevice(hwnd)) { CleanupDevice(); DestroyWindow(hwnd); UnregisterClassW(wc.lpszClassName, hInst); return 1; }

    // Barre de titre sombre (Windows 10/11), ombre DWM et coins arrondis (Windows 11)
    BOOL dark = TRUE; DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    const MARGINS shadow{ 1, 1, 1, 1 }; DwmExtendFrameIntoClientArea(hwnd, &shadow);
    const int corners = 2 /*DWMWCP_ROUND*/; DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corners, sizeof(corners));
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Police : Segoe UI si disponible (accents corrects), sinon police par defaut.
    {
        static const ImWchar kRanges[] = {
            0x0020, 0x00FF, // latin + latin-1 (accents francais)
            0x2010, 0x2027, // tirets, apostrophes/guillemets courbes, puce, points de suspension
            0x20AC, 0x20AC, // euro
            0x2190, 0x2193, // fleches
            0x25A0, 0x25CF, // carres / ronds pleins
            0,
        };
        wchar_t win[MAX_PATH]; GetWindowsDirectoryW(win, MAX_PATH);
        const std::wstring fonts = std::wstring(win) + L"\\Fonts\\";
        auto load = [&](const wchar_t* file, float px) -> ImFont* {
            const std::string path = Narrow(fonts + file);
            if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
            return io.Fonts->AddFontFromFileTTF(path.c_str(), px, nullptr, kRanges);
        };
        g_fBody  = load(L"segoeui.ttf", 17.f);                       // 1re police chargee = police par defaut
        g_fSemi  = load(L"seguisb.ttf", 17.f);  if (!g_fSemi)  g_fSemi  = g_fBody;
        g_fSmall = load(L"seguisb.ttf", 12.5f); if (!g_fSmall) g_fSmall = g_fBody;
        g_fTitle = load(L"segoeuib.ttf", 24.f); if (!g_fTitle) g_fTitle = g_fSemi;
        g_fHero  = load(L"segoeuib.ttf", 54.f); if (!g_fHero)  g_fHero  = g_fTitle;
    }
    ApplyNexusStyle();
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    App app;
    app.hwnd = hwnd;
    app.cfg = Launcher::LoadConfig(exeDir);
    app.Refresh();
    app.StartNexusStatus();
    Presence::Start();
    app.log.Info(L"Pret. Choisis une version et clique sur Lancer.");

    bool running = true;
    while (running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) running = false;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if (!running) break;

        // Cachee (Minecraft en cours) : on ne rend rien pour economiser les ressources.
        if (!IsWindowVisible(hwnd)) { Sleep(100); continue; }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        DrawUi(app);
        ImGui::Render();

        if (app.wantRefresh && !app.busy) { app.Refresh(); app.wantRefresh = false; }
        if (app.onlineReady) {                       // versions en ligne pretes : on les fusionne
            app.MergeOnline();
            app.onlineReady = false;
            if (app.fetchThread.joinable()) app.fetchThread.join();
        }
        if (app.dlOk && !app.busy) { app.dlOk = false; app.wantRefresh = true; }  // version installee -> recharger

        const float clear[4] = { 0.05f, 0.05f, 0.07f, 1.0f };
        g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_context->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);  // vsync

        // Au REPOS (pas de telechargement/rafraichissement en cours), on bloque jusqu'a une
        // entree utilisateur ou 30 ms max, au lieu de redessiner a 60 fps en continu. Le CPU/GPU
        // retombe quasiment a zero quand le launcher ne fait rien -> gros gain sur petits PC.
        // Pendant une tache (app.busy), on ne bloque pas pour garder une progression fluide.
        if (!app.busy && !app.wantRefresh && !app.onlineReady && !app.dlOk)
            MsgWaitForMultipleObjectsEx(0, nullptr, 30, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }

    if (app.worker.joinable()) app.worker.join();         // attend la fin d'un lancement en cours
    if (app.fetchThread.joinable()) app.fetchThread.join();
    app.quitting = true;
    if (app.nexusThread.joinable()) app.nexusThread.join();
    Presence::Stop();                                     // efface la presence Discord du launcher

    Launcher::ClearCache(app.cfg);                        // efface les caches temporaires a la fermeture

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupDevice();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, hInst);
    return 0;
}
