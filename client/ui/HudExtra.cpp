// Modules HUD "vanilla" : coordonnees, touches, horloge, vitesse, point de repere et alerte
// de durabilite. Tous n'affichent que des informations sur le joueur local (sa position, ses
// touches, son equipement) : rien a travers les murs, rien sur les autres joueurs.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "Ui.h"
#include "HudKit.h"
#include "core/Config.h"
#include "game/Game.h"
#include "modules/Stats.h"
#include "modules/Waypoints.h"
#include "modules/Cooldowns.h"
#include "modules/Network.h"
#include "modules/Hive.h"
#include "modules/Session.h"
#include "modules/Screenshot.h"
#include "modules/ChatOverlay.h"
#include "hooks/InputHook.h"
#include <string>
#include <vector>
#include <windows.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <iterator>

namespace {
    float Norm180(float a) { while (a > 180.f) a -= 360.f; while (a < -180.f) a += 360.f; return a; }

    // Cap facon Minecraft : yaw 0 = Sud, 90 = Ouest, 180 = Nord, 270 = Est.
    // Renvoie le cap boussole (0 = Nord, sens horaire) et le libelle 8 directions.
    float Bearing(float yaw) { return std::fmod(std::fmod(yaw - 180.f, 360.f) + 360.f, 360.f); }
    const char* DirName(float bearing) {
        static const char* k[] = { "N", "NE", "E", "SE", "S", "SO", "O", "NO" };
        return k[(int)std::floor((bearing + 22.5f) / 45.f) & 7];
    }
    // Axe regarde (comme l'ecran F3) : utile pour construire droit.
    const char* AxisName(float bearing) {
        static const char* k[] = { "-Z", "+X", "+Z", "-X" };
        return k[(int)std::floor((bearing + 45.f) / 90.f) & 3];
    }

    ImVec4 Accent() { return Ui::AccentColor(); }

    // Lecture de l'equipement, une seule fois par image (partagee par les modules ci-dessous).
    const Game::Snapshot& FrameSnapshot() {
        static Game::Snapshot snap;
        static int frame = -1;
        if (ImGui::GetFrameCount() != frame) {
            frame = ImGui::GetFrameCount();
            snap = Game::LocalPlayer() ? Game::Read() : Game::Snapshot{};
        }
        return snap;
    }

}

// =====================================================================================
//  Coordonnees
// =====================================================================================
void Hud::RenderCoords(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.coordsEnabled) return;
    float ex, ey, ez, pitch, yaw;
    if (!HudKit::Camera(ex, ey, ez, pitch, yaw)) {
        if (!edit) return;
        ex = 128.4f; ey = 65.62f; ez = -342.7f; yaw = 200.f; pitch = 0.f;   // apercu
    }
    const float scale = s.coordsScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##coords", s.coordsAnchor, s.coordsMargin, s.coordsHotbarY,
                               s.coordsX, s.coordsY, scale, true, edit, s.coordsBgAlpha)) { HudKit::End(); return; }
    const int x = (int)std::floor(ex), y = (int)std::floor(ey - 1.62f + 1e-3f), z = (int)std::floor(ez);
    const ImVec4 ac = Accent();
    const ImVec4 dim(1.f, 1.f, 1.f, 0.6f);
    auto axis = [&](const char* label, int v) {
        ImGui::TextColored(ac, "%s", label); ImGui::SameLine(0.f, 4.f * scale); ImGui::Text("%d", v);
    };
    axis("X", x); ImGui::SameLine(0.f, 10.f * scale);
    axis("Y", y); ImGui::SameLine(0.f, 10.f * scale);
    axis("Z", z);
    if (s.coordsShowDir) {
        const float b = Bearing(yaw);
        ImGui::TextColored(ac, "%s", DirName(b));
        ImGui::SameLine(0.f, 6.f * scale);
        ImGui::TextColored(dim, "%d\xC2\xB0  (%s)", (int)(b + 0.5f) % 360, AxisName(b));
    }
    if (s.coordsShowChunk) {
        ImGui::TextColored(dim, "Chunk %d, %d   dans le chunk %d, %d", x >> 4, z >> 4, x & 15, z & 15);
    }
    if (s.coordsShowNether) {
        // Equivalence Overworld <-> Nether (1 bloc du Nether = 8 blocs de l'Overworld).
        ImGui::TextColored(dim, "Nether : %d, %d   Monde : %d, %d",
                           (int)std::floor(ex / 8.f), (int)std::floor(ez / 8.f), x * 8, z * 8);
    }
    HudKit::End();
}

// =====================================================================================
//  Touches (keystrokes)
// =====================================================================================
void Hud::RenderKeystrokes(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.keysEnabled) return;
    if (!edit && !Game::LocalPlayer()) return;
    const float scale = s.keysScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##keys", s.keysAnchor, s.keysMargin, s.keysHotbarY,
                               s.keysX, s.keysY, scale, false, edit, s.keysBgAlpha)) { HudKit::End(); return; }

    // Touches par POSITION physique (codes de balayage de W A S D) : sur un clavier AZERTY on
    // affiche donc Z Q S D, comme les touches par defaut du jeu.
    struct K { unsigned sc; int vk; char label[8]; };
    K mv[4] = { { 0x11 }, { 0x1E }, { 0x1F }, { 0x20 } };
    for (K& k : mv) {
        k.vk = (int)MapVirtualKeyW(k.sc, MAPVK_VSC_TO_VK);
        const UINT ch = MapVirtualKeyW((UINT)k.vk, MAPVK_VK_TO_CHAR) & 0x7FFF;
        k.label[0] = (ch >= 'a' && ch <= 'z') ? char(ch - 32) : (ch > 32 && ch < 127 ? char(ch) : '?');
        k.label[1] = 0;
    }
    auto down = [&](int vk) { return !edit && vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; };

    const float u = 34.f * scale, gap = 3.f * scale, round = 5.f * scale;
    const float w = u * 3 + gap * 2;
    float h = u * 2 + gap;
    if (s.keysShowMouse) h += gap + u;
    if (s.keysShowSpace) h += gap + u * 0.55f;
    ImGui::Dummy(ImVec2(w, h));
    const ImVec2 p0 = ImGui::GetItemRectMin();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec4 ac = Accent();
    const float bgA = 0.45f * s.keysBgAlpha;
    auto box = [&](ImVec2 a, ImVec2 b, bool on, const char* top, const char* bottom) {
        dl->AddRectFilled(a, b, on ? ImGui::ColorConvertFloat4ToU32(ImVec4(ac.x, ac.y, ac.z, 0.85f))
                                   : IM_COL32(0, 0, 0, (int)(255 * bgA)), round);
        const ImU32 tc = on ? IM_COL32(15, 12, 22, 255) : IM_COL32(255, 255, 255, 235);
        ImFont* font = ImGui::GetFont();
        const float fs = ImGui::GetFontSize();
        const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        if (bottom && bottom[0]) {
            const ImVec2 t1 = font->CalcTextSizeA(fs, FLT_MAX, 0.f, top);
            const float fs2 = fs * 0.7f;
            const ImVec2 t2 = font->CalcTextSizeA(fs2, FLT_MAX, 0.f, bottom);
            const float total = t1.y + t2.y;
            dl->AddText(font, fs, ImVec2(c.x - t1.x * 0.5f, c.y - total * 0.5f), tc, top);
            dl->AddText(font, fs2, ImVec2(c.x - t2.x * 0.5f, c.y - total * 0.5f + t1.y), tc, bottom);
        } else {
            const ImVec2 t = font->CalcTextSizeA(fs, FLT_MAX, 0.f, top);
            dl->AddText(font, fs, ImVec2(c.x - t.x * 0.5f, c.y - t.y * 0.5f), tc, top);
        }
    };
    auto cell = [&](int col, float y) { return ImVec2(p0.x + col * (u + gap), p0.y + y); };
    // Ligne 1 : avant ; ligne 2 : gauche, arriere, droite.
    box(cell(1, 0.f), cell(1, 0.f) + ImVec2(u, u), down(mv[0].vk), mv[0].label, nullptr);
    box(cell(0, u + gap), cell(0, u + gap) + ImVec2(u, u), down(mv[1].vk), mv[1].label, nullptr);
    box(cell(1, u + gap), cell(1, u + gap) + ImVec2(u, u), down(mv[2].vk), mv[2].label, nullptr);
    box(cell(2, u + gap), cell(2, u + gap) + ImVec2(u, u), down(mv[3].vk), mv[3].label, nullptr);
    float y = (u + gap) * 2;
    if (s.keysShowMouse) {
        const float mw = (w - gap) * 0.5f;
        char l[16] = "", r[16] = "";
        if (s.keysShowCps) { snprintf(l, sizeof(l), "%d CPS", Stats::LeftCps()); snprintf(r, sizeof(r), "%d CPS", Stats::RightCps()); }
        // Boutons de souris : on lit l'etat logique (gere l'inversion gauche/droite de Windows).
        const bool swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
        box(ImVec2(p0.x, p0.y + y), ImVec2(p0.x + mw, p0.y + y + u), down(swap ? VK_RBUTTON : VK_LBUTTON), "LMB", l);
        box(ImVec2(p0.x + mw + gap, p0.y + y), ImVec2(p0.x + w, p0.y + y + u), down(swap ? VK_LBUTTON : VK_RBUTTON), "RMB", r);
        y += u + gap;
    }
    if (s.keysShowSpace) {
        const ImVec2 a(p0.x, p0.y + y), b(p0.x + w, p0.y + y + u * 0.55f);
        dl->AddRectFilled(a, b, down(VK_SPACE) ? ImGui::ColorConvertFloat4ToU32(ImVec4(ac.x, ac.y, ac.z, 0.85f))
                                               : IM_COL32(0, 0, 0, (int)(255 * bgA)), round);
        const float bw = w * 0.35f, cy = (a.y + b.y) * 0.5f;
        dl->AddLine(ImVec2(a.x + (w - bw) * 0.5f, cy), ImVec2(a.x + (w + bw) * 0.5f, cy),
                    down(VK_SPACE) ? IM_COL32(15, 12, 22, 255) : IM_COL32(255, 255, 255, 220), 2.f * scale);
    }
    HudKit::End();
}

// =====================================================================================
//  Horloge
// =====================================================================================
void Hud::RenderClock(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.clockEnabled) return;
    const float scale = s.clockScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##clock", s.clockAnchor, s.clockMargin, s.clockHotbarY,
                               s.clockX, s.clockY, scale, true, edit, s.clockBgAlpha)) { HudKit::End(); return; }
    SYSTEMTIME t; GetLocalTime(&t);
    char buf[32];
    if (s.clock24h) {
        if (s.clockSeconds) snprintf(buf, sizeof(buf), "%02d:%02d:%02d", t.wHour, t.wMinute, t.wSecond);
        else                snprintf(buf, sizeof(buf), "%02d:%02d", t.wHour, t.wMinute);
    } else {
        const int h12 = t.wHour % 12 == 0 ? 12 : t.wHour % 12;
        const char* ap = t.wHour < 12 ? "AM" : "PM";
        if (s.clockSeconds) snprintf(buf, sizeof(buf), "%d:%02d:%02d %s", h12, t.wMinute, t.wSecond, ap);
        else                snprintf(buf, sizeof(buf), "%d:%02d %s", h12, t.wMinute, ap);
    }
    ImGui::TextColored(Accent(), "%s", buf);
    if (s.clockSession) {
        unsigned long long secs = Session::Active() ? (unsigned long long)Session::Seconds() : (edit ? 754ULL : 0ULL);
        if (Session::Active() || edit) {
            ImGui::SameLine(0.f, 8.f * scale);
            const unsigned h = (unsigned)(secs / 3600), m = (unsigned)(secs / 60 % 60), sec = (unsigned)(secs % 60);
            if (h) ImGui::TextColored(ImVec4(1, 1, 1, 0.6f), "%uh%02u", h, m);
            else   ImGui::TextColored(ImVec4(1, 1, 1, 0.6f), "%u:%02u", m, sec);
        }
    }
    HudKit::End();
}

// =====================================================================================
//  Vitesse (blocs/s), moyenne sur ~0,4 s pour lisser les ticks du jeu (20/s)
// =====================================================================================
void Hud::RenderSpeed(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.speedEnabled) return;
    struct Sample { double t; float x, y, z; };
    static Sample ring[64]; static int head = 0, count = 0;
    static float shown = 0.f;
    float ex, ey, ez, pitch, yaw;
    const bool have = HudKit::Camera(ex, ey, ez, pitch, yaw);
    const double now = ImGui::GetTime();
    if (have) {
        // Teleportation (ou changement de monde) : on repart de zero.
        if (count) {
            const Sample& last = ring[(head + 63) & 63];
            const float dx = ex - last.x, dy = ey - last.y, dz = ez - last.z;
            if (dx * dx + dy * dy + dz * dz > 100.f * 100.f) count = 0;
        }
        ring[head] = { now, ex, ey, ez }; head = (head + 1) & 63; if (count < 64) ++count;
        // Echantillon le plus ancien de moins de 0,4 s.
        int oldest = (head + 63) & 63;
        for (int i = 1; i < count; ++i) {
            const int idx = (head + 63 - i) & 63;
            if (now - ring[idx].t > 0.4) break;
            oldest = idx;
        }
        const Sample& o = ring[oldest];
        const double dt = now - o.t;
        if (dt > 0.05) {
            const float dx = ex - o.x, dy = s.speedVertical ? ey - o.y : 0.f, dz = ez - o.z;
            shown = (float)(std::sqrt(dx * dx + dy * dy + dz * dz) / dt);
        }
    } else {
        count = 0; shown = 0.f;
        if (!edit) return;
    }
    const float scale = s.speedScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##speed", s.speedAnchor, s.speedMargin, s.speedHotbarY,
                               s.speedX, s.speedY, scale, true, edit, s.speedBgAlpha)) { HudKit::End(); return; }
    const float v = (edit && !have) ? 5.61f : shown;
    ImGui::TextColored(Accent(), "%.2f", v);
    ImGui::SameLine(0.f, 4.f * scale);
    ImGui::TextUnformatted("blocs/s");
    HudKit::End();
}

// =====================================================================================
//  Point de repere : distance + fleche vers le repere choisi (ou le plus proche)
// =====================================================================================
void Hud::RenderWaypoint(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.waypointsEnabled) return;
    float ex, ey, ez, pitch, yaw;
    const bool have = HudKit::Camera(ex, ey, ez, pitch, yaw);
    const auto idx = Waypoints::CurrentIndices();
    const auto& all = Waypoints::All();

    const Waypoints::Point* target = nullptr;
    if (have && !idx.empty()) {
        const bool selValid = std::find(idx.begin(), idx.end(), s.waypointSelected) != idx.end();
        if (selValid) target = &all[s.waypointSelected];
        else {
            float best = 1e30f;
            for (int i : idx) {
                const float dx = all[i].x + 0.5f - ex, dz = all[i].z + 0.5f - ez;
                const float d = dx * dx + dz * dz;
                if (d < best) { best = d; target = &all[i]; }
            }
        }
    }
    if (!target && !edit) return;

    const float scale = s.waypointScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##waypoint", s.waypointAnchor, s.waypointMargin, s.waypointHotbarY,
                               s.waypointX, s.waypointY, scale, true, edit, s.waypointBgAlpha)) { HudKit::End(); return; }
    const char* name = target ? target->name.c_str() : "Rep\xC3\xA8re 1";
    float dist = 42.f, rel = 30.f; int dy = 3;
    if (target) {
        const float dx = target->x + 0.5f - ex, dz = target->z + 0.5f - ez;
        dist = std::sqrt(dx * dx + dz * dz);
        // Direction vers la cible au format yaw Minecraft (0 = +Z, 90 = -X).
        const float targetYaw = std::atan2(-dx, dz) * 57.29578f;
        rel = Norm180(targetYaw - yaw);   // > 0 : a droite
        dy = target->y - (int)std::floor(ey - 1.62f + 1e-3f);
    }
    // Fleche orientee (haut = devant soi).
    const float sz = ImGui::GetFontSize() * 1.1f;
    ImGui::Dummy(ImVec2(sz, sz));
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 c(a.x + sz * 0.5f, a.y + sz * 0.5f);
    const float r = rel / 57.29578f;
    const ImVec2 f(std::sin(r), -std::cos(r)), p(-f.y, f.x);
    const float L = sz * 0.48f, W = sz * 0.3f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::ColorConvertFloat4ToU32(target && target->death ? ImVec4(0.94f, 0.33f, 0.31f, 1.f) : Accent());
    dl->AddTriangleFilled(ImVec2(c.x + f.x * L, c.y + f.y * L),
                          ImVec2(c.x - f.x * L * 0.6f + p.x * W, c.y - f.y * L * 0.6f + p.y * W),
                          ImVec2(c.x - f.x * L * 0.6f - p.x * W, c.y - f.y * L * 0.6f - p.y * W), col);
    ImGui::SameLine(0.f, 6.f * scale);
    ImGui::TextUnformatted(name);
    ImGui::SameLine(0.f, 8.f * scale);
    ImGui::TextColored(Accent(), "%.0f", dist);
    ImGui::SameLine(0.f, 3.f * scale);
    ImGui::TextColored(ImVec4(1, 1, 1, 0.6f), dy == 0 ? "blocs" : (dy > 0 ? "blocs  \xE2\x86\x91%d" : "blocs  \xE2\x86\x93%d"), dy < 0 ? -dy : dy);
    HudKit::End();
}

// =====================================================================================
//  Notifications : point de repere enregistre + alerte de durabilite
// =====================================================================================
namespace {
    struct Toast { unsigned long long tick = 0; char text[128] = ""; bool warn = false; };
    Toast g_toast;

    void PushToast(const char* text, bool warn) {
        g_toast.tick = GetTickCount64();
        g_toast.warn = warn;
        snprintf(g_toast.text, sizeof(g_toast.text), "%s", text);
    }

    void DrawToast() {
        if (!g_toast.tick) return;
        const double age = (double)(GetTickCount64() - g_toast.tick) / 1000.0;
        const double dur = 3.0;
        if (age > dur) return;
        float alpha = age < 0.15 ? (float)(age / 0.15) : (age > dur - 0.5 ? (float)((dur - age) / 0.5) : 1.f);
        alpha = std::clamp(alpha, 0.f, 1.f);
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        const ImVec2 disp = ImGui::GetIO().DisplaySize;
        const ImVec2 ts = ImGui::CalcTextSize(g_toast.text);
        const float pad = 14.f;
        const float boxW = ts.x + pad * 2.f, boxH = ts.y + pad * 1.4f;
        const float cx = disp.x * 0.5f, by = disp.y * 0.22f;
        const ImVec2 bmin(cx - boxW * 0.5f, by), bmax(cx + boxW * 0.5f, by + boxH);
        const ImU32 border = g_toast.warn ? IM_COL32(255, 170, 40, (int)(255 * alpha))
                                          : ImGui::ColorConvertFloat4ToU32(Ui::AccentColor(alpha));
        dl->AddRectFilled(bmin, bmax, IM_COL32(14, 12, 22, (int)(230 * alpha)), 10.f);
        dl->AddRect(bmin, bmax, border, 10.f, 0, 2.f);
        dl->AddText(ImVec2(bmin.x + pad, by + (boxH - ts.y) * 0.5f), IM_COL32(255, 255, 255, (int)(255 * alpha)), g_toast.text);
    }

    void CheckDurability() {
        static bool alerted[Game::SlotCount] = {};
        static char lastName[Game::SlotCount][48] = {};
        const Settings& s = Config::GetSettings();
        if (!s.duraAlertEnabled) { std::fill(std::begin(alerted), std::end(alerted), false); return; }
        const Game::Snapshot& snap = FrameSnapshot();
        if (!snap.inGame || snap.demo) return;
        static const char* kSlot[] = { "Ton casque", "Ton plastron", "Tes jambi\xC3\xA8res", "Tes bottes", "L'objet en main" };
        for (int i = 0; i < Game::SlotCount; ++i) {
            if (i == Game::Held && !s.duraAlertHeld) { alerted[i] = false; continue; }
            const Game::ItemInfo& it = snap.items[i];
            // Changement d'objet : on oublie l'alerte precedente.
            if (std::strncmp(lastName[i], it.name, sizeof(lastName[i])) != 0) {
                alerted[i] = false;
                snprintf(lastName[i], sizeof(lastName[i]), "%s", it.name);
            }
            if (!it.present || it.maxDamage <= 0) { alerted[i] = false; continue; }
            const int pct = (int)(it.Ratio() * 100.f + 0.5f);
            if (pct <= s.duraAlertPct && !alerted[i]) {
                alerted[i] = true;
                char buf[128];
                snprintf(buf, sizeof(buf), "%s %s presque cass\xC3\xA9%s : %d %% (%d restants)",
                         kSlot[i], i == Game::Leggings || i == Game::Boots ? "sont" : "est",
                         i == Game::Leggings || i == Game::Boots ? "es" : "", pct, it.Durability());
                PushToast(buf, true);
            } else if (pct > s.duraAlertPct + 5) {
                alerted[i] = false;   // reparee : l'alerte pourra se redeclencher
            }
        }
    }
}

namespace {
    // Rappel de pause + capture a la mort (evenements de session).
    void CheckSessionEvents() {
        const Settings& s = Config::GetSettings();
        // Rappel de pause : a chaque palier de N minutes de session.
        static long long lastStep = 0;
        if (!Session::Active()) lastStep = 0;
        else if (s.pauseReminderEnabled && s.pauseReminderMinutes > 0) {
            const long long step = (long long)(Session::Seconds() / (60.0 * s.pauseReminderMinutes));
            if (step > lastStep) {
                lastStep = step;
                const long long mins = step * s.pauseReminderMinutes;
                char buf[128];
                if (mins >= 60 && mins % 60 == 0) snprintf(buf, sizeof(buf), "Tu joues depuis %lld h : pense \xC3\xA0 faire une pause.", mins / 60);
                else if (mins >= 60) snprintf(buf, sizeof(buf), "Tu joues depuis %lld h %02lld : pense \xC3\xA0 faire une pause.", mins / 60, mins % 60);
                else snprintf(buf, sizeof(buf), "Tu joues depuis %lld min : pense \xC3\xA0 faire une pause.", mins);
                PushToast(buf, false);
            }
        } else {
            lastStep = (long long)(Session::Seconds() / 60.0 / (std::max)(1, s.pauseReminderMinutes));
        }

        // Capture a la mort : 0,6 s apres la mort (l'ecran de mort est alors affiche).
        static unsigned long long seen = Session::LastDeathTick();
        static unsigned long long pending = 0;
        const unsigned long long d = Session::LastDeathTick();
        if (d != seen) { seen = d; if (s.deathShotEnabled) pending = d + 600; }
        if (pending && GetTickCount64() >= pending) {
            pending = 0;
            int x, y, z; Session::LastDeathPos(x, y, z);
            wchar_t suffix[64];
            swprintf(suffix, 64, L"_mort_%d_%d_%d", x, y, z);
            Screenshot::RequestCaptureNamed(suffix);
        }
    }
}

namespace {
    // Alerte de lag : 2 mesures de suite au-dessus du seuil (ou sans reponse, si le serveur
    // repondait avant) -> notification ; puis une autre quand ca redevient normal.
    void CheckLag() {
        const Settings& s = Config::GetSettings();
        static unsigned seenSeq = 0;
        static int bad = 0;
        static bool lagging = false;
        static unsigned long long lastAlert = 0;
        static std::string server;
        const Network::ServerInfo srv = Network::GetServer();
        if (!s.lagAlertEnabled || !srv.active) { bad = 0; lagging = false; seenSeq = srv.pingSeq; server.clear(); return; }
        if (srv.ip != server) { server = srv.ip; bad = 0; lagging = false; seenSeq = srv.pingSeq; return; }
        if (srv.pingSeq == seenSeq) return;
        seenSeq = srv.pingSeq;
        const bool timeout = srv.pingMs < 0 && srv.pingEverOk;
        const bool high = srv.pingMs >= 0 && srv.pingMs >= s.lagAlertMs;
        if (timeout || high) {
            ++bad;
            const unsigned long long now = GetTickCount64();
            if (bad >= 2 && !lagging && now - lastAlert > 60000) {
                lagging = true; lastAlert = now;
                char buf[128];
                if (timeout) snprintf(buf, sizeof(buf), "Lag : le serveur ne r\xC3\xA9pond plus au ping");
                else snprintf(buf, sizeof(buf), "Lag d\xC3\xA9tect\xC3\xA9 : %d ms (seuil %d ms)", srv.pingMs, s.lagAlertMs);
                PushToast(buf, true);
            }
        } else if (srv.pingMs >= 0) {
            if (lagging && s.lagAlertRecovered) {
                char buf[96];
                snprintf(buf, sizeof(buf), "Connexion revenue \xC3\xA0 la normale : %d ms", srv.pingMs);
                PushToast(buf, false);
            }
            bad = 0; lagging = false;
        }
    }
}

void Hud::Toast(const char* text, bool warn) { PushToast(text, warn); }

void Hud::RenderNotifications() {
    static unsigned long long seenWaypoint = 0;
    const unsigned long long wp = Waypoints::LastAddedTick();
    if (wp && wp != seenWaypoint) {
        seenWaypoint = wp;
        char buf[128];
        snprintf(buf, sizeof(buf), "Point de rep\xC3\xA8re enregistr\xC3\xA9 : %s", Waypoints::LastAddedName().c_str());
        PushToast(buf, false);
    }
    CheckDurability();
    CheckSessionEvents();
    CheckLag();
    DrawToast();
}

// =====================================================================================
//  Temps de recharge des objets
// =====================================================================================
void Hud::RenderCooldowns(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.cooldownEnabled) { Cooldowns::Reset(); return; }
    const Game::Snapshot& snap = FrameSnapshot();
    const Game::ItemInfo& held = snap.items[Game::Held];
    if (snap.inGame && !snap.demo) Cooldowns::Update(held.name, held.present, held.count, edit);
    else Cooldowns::Reset();

    Cooldowns::Active list[8];
    int n = Cooldowns::List(list, 8);
    // « Pret » pour l'objet en main reconnu, s'il n'est pas deja en recharge.
    const char* heldName = Cooldowns::HeldName();
    bool heldListed = false;
    for (int i = 0; i < n; ++i) if (heldName && list[i].name == heldName) heldListed = true;
    const bool showReady = s.cooldownReady && heldName && !heldListed;
    if (edit && n == 0 && !showReady) {   // apercu pour placer le HUD
        list[0] = { "Perle de l'Ender", 0.6f, 1.f, 12 };
        n = 1;
    }
    if (n == 0 && !showReady) return;

    const float scale = s.cooldownScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##cooldowns", s.cooldownAnchor, s.cooldownMargin, s.cooldownHotbarY,
                               s.cooldownX, s.cooldownY, scale, true, edit, s.cooldownBgAlpha)) { HudKit::End(); return; }
    const ImVec4 ac = Accent();
    const ImVec4 dim(1.f, 1.f, 1.f, 0.6f);
    for (int i = 0; i < n; ++i) {
        const Cooldowns::Active& a = list[i];
        ImGui::TextUnformatted(a.name);
        if (s.cooldownCount && a.count >= 0) { ImGui::SameLine(0.f, 4.f * scale); ImGui::TextColored(dim, "x%d", a.count); }
        ImGui::SameLine(0.f, 8.f * scale);
        ImGui::TextColored(ac, "%.1f s", a.remaining);
        if (s.cooldownBar) {
            const float w = (std::max)(ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x - ImGui::GetStyle().WindowPadding.x, 90.f * scale);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float h = 3.f * scale;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float f = a.total > 0.f ? std::clamp(a.remaining / a.total, 0.f, 1.f) : 0.f;
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(255, 255, 255, 40), h);
            dl->AddRectFilled(p, ImVec2(p.x + w * f, p.y + h), ImGui::ColorConvertFloat4ToU32(ac), h);
            ImGui::Dummy(ImVec2(w, h + 2.f * scale));
        }
    }
    if (showReady) {
        ImGui::TextUnformatted(heldName);
        const int c = Cooldowns::HeldCount();
        if (s.cooldownCount && c >= 0) { ImGui::SameLine(0.f, 4.f * scale); ImGui::TextColored(dim, "x%d", c); }
        ImGui::SameLine(0.f, 8.f * scale);
        ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.40f, 1.f), "Pr\xC3\xAAt");
    }
    HudKit::End();
}

// =====================================================================================
//  Infos serveur : adresse, ping, joueurs connectes
// =====================================================================================
void Hud::RenderServerInfo(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.serverInfoEnabled) return;
    Network::ServerInfo srv = Network::GetServer();
    if (!srv.active) {
        if (!edit) return;
        srv.host = "play.exemple.net"; srv.pingMs = 42; srv.online = 120; srv.maxPlayers = 500;
    }
    if (!s.serverInfoAddress && !s.serverInfoPing && !s.serverInfoPlayers) return;
    const float scale = s.serverInfoScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##serverinfo", s.serverInfoAnchor, s.serverInfoMargin, s.serverInfoHotbarY,
                               s.serverInfoX, s.serverInfoY, scale, true, edit, s.serverInfoBgAlpha)) { HudKit::End(); return; }
    const ImVec4 dim(1.f, 1.f, 1.f, 0.6f);
    bool first = true;
    auto sep = [&]() { if (!first) ImGui::SameLine(0.f, 10.f * scale); first = false; };
    if (s.serverInfoAddress) {
        sep();
        ImGui::TextUnformatted(srv.host.empty() ? srv.ip.c_str() : srv.host.c_str());
    }
    if (s.serverInfoPing) {
        sep();
        if (srv.pingMs >= 0) {
            const ImVec4 col = srv.pingMs < 80 ? ImVec4(0.35f, 0.90f, 0.40f, 1.f)
                             : srv.pingMs < 150 ? ImVec4(1.f, 0.70f, 0.15f, 1.f)
                             : ImVec4(0.95f, 0.30f, 0.30f, 1.f);
            ImGui::TextColored(col, "%d", srv.pingMs);
            ImGui::SameLine(0.f, 3.f * scale);
            ImGui::TextColored(dim, "ms");
        } else {
            ImGui::TextColored(dim, "-- ms");
        }
    }
    if (s.serverInfoPlayers && srv.online >= 0) {
        sep();
        ImGui::TextColored(Accent(), "%d", srv.online);
        ImGui::SameLine(0.f, 3.f * scale);
        if (srv.maxPlayers > 0) ImGui::TextColored(dim, "/ %d joueurs", srv.maxPlayers);
        else                    ImGui::TextColored(dim, "joueurs");
    }
    HudKit::End();
}

// =====================================================================================
//  Reticule personnalise
// =====================================================================================
void Hud::RenderCrosshair(bool edit) {
    const Settings& s = Config::GetSettings();
    if (!s.crosshairEnabled) return;
    // En jeu seulement (pas dans l'inventaire, le chat, la pause) ; apercu quand le menu est ouvert.
    if (!edit && (!Game::LocalPlayer() || !ChatOverlay::GameHasMouse())) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float k = HudKit::ResFactor();
    // Tout est cale sur des pixels entiers : epaisseur, longueur et ecart arrondis, branches
    // symetriques autour du centre de l'ecran (sinon bords flous et croix decentree d'un pixel).
    const float th  = (std::max)(1.f, std::round(s.crosshairThickness * k));
    const float len = (std::max)(1.f, std::round(s.crosshairSize * k));
    const float gap = std::round(s.crosshairGap * k);
    const float ol  = (std::max)(1.f, std::round(k));          // epaisseur du contour
    // Centre : ligne de pixels du milieu si l'epaisseur est impaire, frontiere entre deux sinon.
    const float odd = std::fmod(th, 2.f) == 1.f ? 0.5f : 0.f;
    const ImVec2 c(std::floor(disp.x * 0.5f) + odd, std::floor(disp.y * 0.5f) + odd);
    const ImVec4 col4 = s.crosshairAccent ? Ui::AccentColor(s.crosshairColor[3])
                                          : ImVec4(s.crosshairColor[0], s.crosshairColor[1], s.crosshairColor[2], s.crosshairColor[3]);
    const ImU32 col = ImGui::ColorConvertFloat4ToU32(col4);
    const ImU32 out = IM_COL32(0, 0, 0, (int)(200 * col4.w));
    const int st = s.crosshairStyle;
    const bool cross = st == 0 || st == 3 || st == 4;      // 4 = T (sans branche du haut)
    const bool dot = st == 1 || st == 3 || st == 5;
    const bool circle = st == 2 || st == 5;
    const bool square = st == 6;
    const float h = th * 0.5f;
    // Deux passes : tous les contours d'abord, puis toutes les couleurs. Sinon le contour du point
    // central (ou d'une branche) mord sur les branches voisines et fait des encoches noires.
    for (int pass = 0; pass < 2; ++pass) {
        const bool outline = pass == 0;
        if (outline && !s.crosshairOutline) continue;
        const ImU32 cc = outline ? out : col;
        const float g = outline ? ol : 0.f;
        auto bar = [&](float x0, float y0, float x1, float y1) {
            dl->AddRectFilled(ImVec2(x0 - g, y0 - g), ImVec2(x1 + g, y1 + g), cc);
        };
        if (cross) {
            // floor a gauche / en haut, ceil a droite / en bas : bords sur des pixels entiers et
            // branches symetriques meme quand le centre tombe au milieu d'un pixel.
            auto lo = [](float v) { return std::floor(v); };
            auto hi = [](float v) { return std::ceil(v); };
            bar(lo(c.x - gap - len), c.y - h, lo(c.x - gap), c.y + h);
            bar(hi(c.x + gap), c.y - h, hi(c.x + gap + len), c.y + h);
            if (st != 4) bar(c.x - h, lo(c.y - gap - len), c.x + h, lo(c.y - gap));
            bar(c.x - h, hi(c.y + gap), c.x + h, hi(c.y + gap + len));
        }
        if (square) {
            const ImVec2 a(c.x - len, c.y - len), b(c.x + len, c.y + len);
            dl->AddRect(a, b, cc, 0.f, 0, th + 2.f * g);
        }
        if (dot) {
            // Point carre pour les petites tailles (un cercle de 2-3 px est une tache baveuse).
            const float r = (std::max)(1.f, h);
            if (r <= 2.f) bar(c.x - r, c.y - r, c.x + r, c.y + r);
            else          dl->AddCircleFilled(c, r + g, cc, 24);
        }
        if (circle) dl->AddCircle(c, len, cc, 48, th + 2.f * g);
    }
}

// =====================================================================================
//  Compteur d'objets (inventaire)
// =====================================================================================
namespace {
    std::string NormalizeId(std::string v) {
        if (auto p = v.find(':'); p != std::string::npos) v.erase(0, p + 1);
        for (char& ch : v) ch = ch == '_' ? ' ' : (char)std::tolower((unsigned char)ch);
        while (!v.empty() && v.back() == ' ') v.pop_back();
        while (!v.empty() && v.front() == ' ') v.erase(v.begin());
        return v;
    }
}

void Hud::RenderItemCounter(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.itemCountEnabled) return;
    struct Row { const char* label; const char* id; bool* on; };
    const std::string custom = NormalizeId(s.itemCountCustom);
    Row rows[] = {
        { "Totems",          "totem of undying",       &s.itemCountTotems },
        { "Perles",          "ender pearl",            &s.itemCountPearls },
        { "Fl\xC3\xA8" "ches", "arrow",                &s.itemCountArrows },
        { "Pommes dor\xC3\xA9" "es", "golden apple",   &s.itemCountGapples },
        { "Pommes enchant\xC3\xA9" "es", "enchanted golden apple", &s.itemCountGapples },
    };
    constexpr int kRows = sizeof(rows) / sizeof(rows[0]);
    const char* ids[kRows + 1];
    for (int i = 0; i < kRows; ++i) ids[i] = rows[i].id;
    ids[kRows] = custom.empty() ? nullptr : custom.c_str();

    // Lecture toutes les 0,4 s (36 cases a lire).
    static int counts[kRows + 1] = {};
    static int prev[kRows + 1];
    static bool havePrev = false;
    static double lastRead = -1.0;
    static bool ok = false;
    const double now = ImGui::GetTime();
    if (lastRead < 0.0 || now - lastRead > 0.4) {
        lastRead = now;
        ok = Game::LocalPlayer() && Game::CountItems(ids, kRows + 1, counts);
        if (ok && s.itemCountLow > 0) {
            // Alerte : on passe sous le seuil (et on en avait plus avant).
            if (havePrev)
                for (int i = 0; i <= kRows; ++i) {
                    const bool on = i < kRows ? *rows[i].on : ids[kRows] != nullptr;
                    if (!on) continue;
                    if (counts[i] <= s.itemCountLow && prev[i] > s.itemCountLow) {
                        char buf[128];
                        const char* label = i < kRows ? rows[i].label : s.itemCountCustom.c_str();
                        if (counts[i] == 0) snprintf(buf, sizeof(buf), "Plus aucun objet : %s", label);
                        else snprintf(buf, sizeof(buf), "Plus que %d : %s", counts[i], label);
                        PushToast(buf, true);
                    }
                }
            for (int i = 0; i <= kRows; ++i) prev[i] = counts[i];
            havePrev = true;
        }
        if (!ok) havePrev = false;
    }
    if (!ok && !edit) return;

    const float scale = s.itemCountScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##itemcount", s.itemCountAnchor, s.itemCountMargin, s.itemCountHotbarY,
                               s.itemCountX, s.itemCountY, scale, true, edit, s.itemCountBgAlpha)) { HudKit::End(); return; }
    static const int demo[kRows + 1] = { 2, 14, 63, 8, 1, 128 };
    bool any = false;
    for (int i = 0; i <= kRows; ++i) {
        const bool on = i < kRows ? *rows[i].on : ids[kRows] != nullptr;
        if (!on) continue;
        const int v = ok ? counts[i] : demo[i];
        if (s.itemCountHideZero && v == 0) continue;
        const bool low = s.itemCountLow > 0 && v <= s.itemCountLow;
        ImGui::TextColored(low ? ImVec4(0.95f, 0.35f, 0.32f, 1.f) : Accent(), "%d", v);
        ImGui::SameLine(0.f, 6.f * scale);
        ImGui::TextUnformatted(i < kRows ? rows[i].label : s.itemCountCustom.c_str());
        any = true;
    }
    if (!any) ImGui::TextDisabled("Aucun objet suivi");
    HudKit::End();
}

// =====================================================================================
//  Statistiques de session
// =====================================================================================
void Hud::RenderSessionStats(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.statsEnabled) return;
    if (!Session::Active() && !edit) return;
    if (!s.statsDistance && !s.statsDeaths && !s.statsTime) return;
    const float scale = s.statsScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##sessionstats", s.statsAnchor, s.statsMargin, s.statsHotbarY,
                               s.statsX, s.statsY, scale, true, edit, s.statsBgAlpha)) { HudKit::End(); return; }
    const bool live = Session::Active();
    const ImVec4 dim(1.f, 1.f, 1.f, 0.6f);
    if (s.statsTime) {
        const unsigned long long secs = live ? (unsigned long long)Session::Seconds() : 2712ULL;
        ImGui::TextColored(dim, "Session"); ImGui::SameLine(0.f, 6.f * scale);
        ImGui::TextColored(Accent(), "%llu:%02llu:%02llu", secs / 3600, secs / 60 % 60, secs % 60);
    }
    if (s.statsDistance) {
        const double d = live ? Session::Distance() : 1843.0;
        ImGui::TextColored(dim, "Distance"); ImGui::SameLine(0.f, 6.f * scale);
        if (d >= 1000.0) ImGui::TextColored(Accent(), "%.2f km", d / 1000.0);
        else             ImGui::TextColored(Accent(), "%.0f blocs", d);
    }
    if (s.statsDeaths) {
        ImGui::TextColored(dim, "Morts"); ImGui::SameLine(0.f, 6.f * scale);
        ImGui::TextColored(Accent(), "%d", live ? Session::Deaths() : 1);
    }
    HudKit::End();
}

// =====================================================================================
//  Chronometre
// =====================================================================================
void Hud::RenderStopwatch(bool edit) {
    Settings& s = Config::GetSettings();
    static bool running = false;
    static unsigned long long startTick = 0, accum = 0;
    static bool keyWas = false, resetWas = false;
    if (!s.stopwatchEnabled) { keyWas = resetWas = false; return; }

    const HWND game = InputHook::Window();
    const bool live = !edit && game && GetForegroundWindow() == game && !ChatOverlay::IsChatOpen();
    const bool k = live && s.stopwatchKey > 0 && (GetAsyncKeyState(s.stopwatchKey) & 0x8000) != 0;
    const bool r = live && s.stopwatchResetKey > 0 && (GetAsyncKeyState(s.stopwatchResetKey) & 0x8000) != 0;
    const unsigned long long now = GetTickCount64();
    if (k && !keyWas) {
        if (running) { accum += now - startTick; running = false; }
        else { startTick = now; running = true; }
    }
    if (r && !resetWas) { running = false; accum = 0; }
    keyWas = k; resetWas = r;

    const unsigned long long ms = accum + (running ? now - startTick : 0);
    if (!edit && ms == 0 && !running) return;   // cache tant qu'il n'a jamais tourne
    const float scale = s.stopwatchScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##stopwatch", s.stopwatchAnchor, s.stopwatchMargin, s.stopwatchHotbarY,
                               s.stopwatchX, s.stopwatchY, scale, true, edit, s.stopwatchBgAlpha)) { HudKit::End(); return; }
    const unsigned long long shown = (edit && ms == 0) ? 83420ULL : ms;
    const unsigned long long m = shown / 60000, sec = shown / 1000 % 60, cs = shown / 10 % 100;
    const ImVec4 col = running ? Accent() : ImVec4(1.f, 1.f, 1.f, 0.75f);
    if (m >= 60) ImGui::TextColored(col, "%llu:%02llu:%02llu.%02llu", m / 60, m % 60, sec, cs);
    else         ImGui::TextColored(col, "%02llu:%02llu.%02llu", m, sec, cs);
    if (!running && ms > 0) { ImGui::SameLine(0.f, 6.f * scale); ImGui::TextColored(ImVec4(1, 1, 1, 0.5f), "pause"); }
    HudKit::End();
}

// =====================================================================================
//  Liste des modules actifs
// =====================================================================================
void Hud::RenderModuleList(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.moduleListEnabled) return;
    if (!edit && !Game::LocalPlayer()) return;
    struct M { const char* name; bool on; };
    const M mods[] = {
        { "FPS", s.fpsEnabled }, { "CPS & Combo", s.cpsComboEnabled }, { "Armure", s.armorEnabled },
        { "Boussole", s.compassEnabled }, { "Mini-map", s.minimapEnabled }, { "Barres de vie", s.healthEnabled },
        { "Zoom", s.zoomEnabled }, { "Nametag F5", s.thirdPersonNametag }, { "Auto-sprint", s.autoSprint },
        { "Capture", s.screenshotEnabled }, { "Coordonn\xC3\xA9" "es", s.coordsEnabled }, { "Touches", s.keysEnabled },
        { "Horloge", s.clockEnabled }, { "Vitesse", s.speedEnabled }, { "Recharge", s.cooldownEnabled },
        { "Infos serveur", s.serverInfoEnabled }, { "Rep\xC3\xA8res", s.waypointsEnabled }, { "Alerte durabilit\xC3\xA9", s.duraAlertEnabled },
        { "R\xC3\xA9ticule", s.crosshairEnabled }, { "Compteur d'objets", s.itemCountEnabled }, { "Stats", s.statsEnabled },
        { "Chronom\xC3\xA8tre", s.stopwatchEnabled }, { "Rappel de pause", s.pauseReminderEnabled }, { "Capture \xC3\xA0 la mort", s.deathShotEnabled },
        { "Capture propre", s.cleanShotEnabled }, { "Alerte de lag", s.lagAlertEnabled }, { "Chrono BR", s.nexusTimerEnabled },
        { "R\xC3\xA9" "cap BR", s.nexusRecapEnabled }, { "Parties Nexus", s.nexusGamesEnabled },
    };
    std::vector<const char*> on;
    for (const M& m : mods) if (m.on) on.push_back(m.name);
    if (on.empty()) return;
    std::sort(on.begin(), on.end(), [](const char* a, const char* b) {
        return ImGui::CalcTextSize(a).x > ImGui::CalcTextSize(b).x;
    });
    const float scale = s.moduleListScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##modulelist", s.moduleListAnchor, s.moduleListMargin, s.moduleListHotbarY,
                               s.moduleListX, s.moduleListY, scale, s.moduleListBgAlpha > 0.01f, edit, s.moduleListBgAlpha)) { HudKit::End(); return; }
    // Aligne a droite si la liste est sur la moitie droite de l'ecran.
    const bool right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x * 0.5f > ImGui::GetIO().DisplaySize.x * 0.5f;
    const float w = ImGui::CalcTextSize(on[0]).x;
    const double t = ImGui::GetTime();
    for (size_t i = 0; i < on.size(); ++i) {
        const float tw = ImGui::CalcTextSize(on[i]).x;
        if (right) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (w - tw));
        // Degrade leger le long de la liste, a partir de l'accent.
        ImVec4 c = Accent();
        const float f = 0.75f + 0.25f * (float)std::sin(t * 2.0 - i * 0.5);
        c.x *= f; c.y *= f; c.z *= f;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + 1.f, p.y + 1.f), IM_COL32(0, 0, 0, 160), on[i]);
        ImGui::TextColored(c, "%s", on[i]);
    }
    HudKit::End();
}

// =====================================================================================
//  The Hive : stats du joueur (jeu choisi) et gains de la session
//  Chiffres de l'API publique de The Hive (comme sur le site), rien n'est lu dans le jeu.
// =====================================================================================
namespace {
    constexpr unsigned kHiveRefreshMs = 90000;   // l'API ne bouge qu'en fin de partie

    // Valeurs factices pour placer le panneau (mode edition) sans pseudo ni connexion.
    Hive::Player HiveDemo(int game) {
        Hive::Player p;
        p.state = Hive::State::Ok; p.name = "Pseudo"; p.rank = "PLUS";
        Hive::GameStats& g = p.games[game];
        g.present = true; g.xp = 215000; g.level = 54; g.prestige = 1; g.played = 2130; g.victories = 1234;
        g.kills = 8420; g.deaths = 4570; g.finalKills = 1980; g.extraLabel = "Lits détruits"; g.extra = 812;
        return p;
    }

    // "12 345" : espace entre les milliers, comme en francais (espace normale : la police du
    // HUD n'a pas forcement l'espace fine insecable).
    const char* Thousands(long long v, char* buf, size_t n) {
        char raw[32]; snprintf(raw, sizeof(raw), "%lld", v < 0 ? -v : v);
        const int len = (int)strlen(raw);
        size_t o = 0;
        if (v < 0 && o + 1 < n) buf[o++] = '-';
        for (int i = 0; i < len && o + 4 < n; ++i) {
            if (i > 0 && (len - i) % 3 == 0) buf[o++] = ' ';
            buf[o++] = raw[i];
        }
        buf[o] = 0;
        return buf;
    }

    bool HiveVisible(bool enabled, bool edit) {
        if (!enabled) return false;
        if (edit) return true;
        return !Config::GetSettings().hiveOnlyOnHive || Hive::OnHive();
    }

    // Ligne "libelle .... valeur" avec une colonne de valeurs alignee.
    void HiveRow(const char* label, float col, const ImVec4& valueCol, const char* fmt, ...) {
        ImGui::TextColored(ImVec4(1.f, 1.f, 1.f, 0.6f), "%s", label);
        ImGui::SameLine(col);
        char buf[96];
        va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
        ImGui::TextColored(valueCol, "%s", buf);
    }

    ImVec4 RatioColor(float r) {
        return r >= 2.f ? ImVec4(0.35f, 0.90f, 0.40f, 1.f) : r >= 1.f ? ImVec4(1.f, 1.f, 1.f, 1.f)
                                                                     : ImVec4(1.f, 0.55f, 0.35f, 1.f);
    }

    // Message d'etat (pas de pseudo, chargement, introuvable...). true si un message a ete affiche.
    bool HiveStatus(const Hive::Player& p, const std::string& name, int game) {
        const ImVec4 dim(1.f, 1.f, 1.f, 0.6f);
        if (name.empty())                              { ImGui::TextColored(dim, "Indique ton pseudo dans le menu (The Hive)"); return true; }
        if (p.state == Hive::State::Loading ||
            p.state == Hive::State::None)              { ImGui::TextColored(dim, "Chargement des stats..."); return true; }
        if (p.state == Hive::State::NotFound)          { ImGui::TextColored(dim, "%s : introuvable sur The Hive", name.c_str()); return true; }
        if (p.state == Hive::State::RateLimited)       { ImGui::TextColored(dim, "API de The Hive saturée, nouvel essai bientôt"); return true; }
        if (p.state == Hive::State::Error)             { ImGui::TextColored(dim, "API de The Hive injoignable"); return true; }
        if (!p.games[game].present)                    { ImGui::TextColored(dim, "Jamais joué à %s", Hive::GameAt(game).name); return true; }
        return false;
    }
}

void Hud::RenderHiveStats(bool edit) {
    Settings& s = Config::GetSettings();
    if (!HiveVisible(s.hiveStatsEnabled, edit)) return;
    const int game = std::clamp(s.hiveGame, 0, Hive::GameCount() - 1);
    const std::string name = Hive::MyName();
    Hive::Player p = name.empty() ? Hive::Player{} : Hive::Get(name, kHiveRefreshMs);
    if (edit && (p.state != Hive::State::Ok || !p.games[game].present)) p = HiveDemo(game);

    const float scale = s.hiveStatsScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##hivestats", s.hiveStatsAnchor, s.hiveStatsMargin, s.hiveStatsHotbarY,
                               s.hiveStatsX, s.hiveStatsY, scale, true, edit, s.hiveStatsBgAlpha)) { HudKit::End(); return; }
    const ImVec4 dim(1.f, 1.f, 1.f, 0.6f), white(1.f, 1.f, 1.f, 1.f);
    ImGui::TextColored(Accent(), "THE HIVE");
    ImGui::SameLine(0.f, 6.f * scale);
    ImGui::TextColored(dim, "%s", Hive::GameAt(game).name);
    if (!HiveStatus(p, name, game)) {
        const Hive::GameStats& g = p.games[game];
        // Colonne des valeurs : juste apres le libelle le plus long affiche
        float col = ImGui::CalcTextSize("Victoires").x;
        if (s.hiveShowExtra && g.extraLabel[0]) col = std::max(col, ImGui::CalcTextSize(g.extraLabel).x);
        col += ImGui::GetCursorPosX() + 10.f * scale;
        char a[32], b[32];
        if (s.hiveShowLevel) {
            if (g.prestige > 0) HiveRow("Niveau", col, white, "%d  (prestige %lld)", g.level, g.prestige);
            else                HiveRow("Niveau", col, white, "%d", g.level);
        }
        if (s.hiveShowWins && g.victories >= 0) {
            const float wr = g.WinRate();
            if (wr >= 0.f) HiveRow("Victoires", col, white, "%s  (%.0f %%)", Thousands(g.victories, a, sizeof(a)), wr);
            else           HiveRow("Victoires", col, white, "%s", Thousands(g.victories, a, sizeof(a)));
        }
        if (s.hiveShowKd && g.Kd() >= 0.f)
            HiveRow("K/D", col, RatioColor(g.Kd()), "%.2f  (%s / %s)", g.Kd(),
                    Thousands(g.kills, a, sizeof(a)), Thousands(g.deaths, b, sizeof(b)));
        if (s.hiveShowFkdr && g.Fkdr() >= 0.f)
            HiveRow("FKDR", col, RatioColor(g.Fkdr()), "%.2f", g.Fkdr());
        if (s.hiveShowPlayed && g.played >= 0)
            HiveRow("Parties", col, white, "%s", Thousands(g.played, a, sizeof(a)));
        if (s.hiveShowExtra && g.extraLabel[0] && g.extra >= 0)
            HiveRow(g.extraLabel, col, white, "%s", Thousands(g.extra, a, sizeof(a)));
    }
    HudKit::End();
}

void Hud::RenderHiveSession(bool edit) {
    Settings& s = Config::GetSettings();
    if (!HiveVisible(s.hiveSessionEnabled, edit)) return;
    const int game = std::clamp(s.hiveGame, 0, Hive::GameCount() - 1);
    const std::string name = Hive::MyName();
    Hive::Player cur = name.empty() ? Hive::Player{} : Hive::Get(name, kHiveRefreshMs);
    Hive::Player base;
    const bool haveBase = cur.state == Hive::State::Ok && Hive::SessionBaseline(name, base);
    bool demo = false;
    if (edit && (!haveBase || !cur.games[game].present)) {
        demo = true;
        base = HiveDemo(game); cur = base;
        Hive::GameStats& g = cur.games[game];
        g.played += 7; g.victories += 4; g.kills += 23; g.deaths += 6; g.finalKills += 5; g.xp += 1850;
        g.level += 1;
    }

    const float scale = s.hiveSessionScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##hivesession", s.hiveSessionAnchor, s.hiveSessionMargin, s.hiveSessionHotbarY,
                               s.hiveSessionX, s.hiveSessionY, scale, true, edit, s.hiveSessionBgAlpha)) { HudKit::End(); return; }
    const ImVec4 dim(1.f, 1.f, 1.f, 0.6f), white(1.f, 1.f, 1.f, 1.f);
    const ImVec4 up(0.35f, 0.90f, 0.40f, 1.f);
    ImGui::TextColored(Accent(), "SESSION");
    ImGui::SameLine(0.f, 6.f * scale);
    ImGui::TextColored(dim, "%s", Hive::GameAt(game).name);
    if (!demo && HiveStatus(cur, name, game)) { HudKit::End(); return; }
    const Hive::GameStats& c = cur.games[game];
    const Hive::GameStats& b0 = base.games[game];
    auto delta = [](long long now, long long then) { return now >= 0 && then >= 0 ? now - then : (now >= 0 ? now : 0); };
    const long long played = delta(c.played, b0.present ? b0.played : 0);
    const long long wins   = delta(c.victories, b0.present ? b0.victories : 0);
    const long long kills  = delta(c.kills, b0.present ? b0.kills : 0);
    const long long deaths = delta(c.deaths, b0.present ? b0.deaths : 0);
    const long long xp     = delta(c.xp, b0.present ? b0.xp : 0);
    const float col = ImGui::CalcTextSize("Victoires").x + ImGui::GetCursorPosX() + 10.f * scale;
    if (played <= 0 && wins <= 0 && kills <= 0) {
        ImGui::TextColored(dim, "Aucune partie terminée pour l'instant");
        ImGui::TextColored(dim, "(mis à jour en fin de partie)");
        HudKit::End();
        return;
    }
    HiveRow("Parties", col, white, "%lld", played);
    if (c.victories >= 0) HiveRow("Victoires", col, wins > 0 ? up : white, "+%lld  (%lld défaites)", wins, std::max(0LL, played - wins));
    if (c.kills >= 0) {
        const float kd = deaths > 0 ? (float)kills / deaths : (float)kills;
        if (c.deaths >= 0) HiveRow("Kills", col, RatioColor(kd), "+%lld  /  %lld morts  (K/D %.2f)", kills, deaths, kd);
        else               HiveRow("Kills", col, white, "+%lld", kills);
    }
    if (s.hiveSessionXp && xp > 0) {
        char a[32];
        const int lv = c.level - (b0.present ? b0.level : 1);
        if (lv > 0) HiveRow("XP", col, up, "+%s  (+%d niveau%s)", Thousands(xp, a, sizeof(a)), lv, lv > 1 ? "x" : "");
        else        HiveRow("XP", col, up, "+%s", Thousands(xp, a, sizeof(a)));
    }
    HudKit::End();
}
