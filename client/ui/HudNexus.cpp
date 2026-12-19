// Panneaux HUD de Nexus Network (nexusmcbe.net) : stats du joueur, partie de Battle Royale en
// direct et carte de l'ile avec la zone. Tout vient de l'API publique du serveur (NexusNet),
// sauf la fleche "moi" de la carte : ta propre position, lue comme le module Coordonnees.
// L'API ne donne jamais la position ni l'equipement des autres joueurs.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "Ui.h"
#include "HudKit.h"
#include "core/Config.h"
#include "modules/NexusNet.h"
#include "modules/ChatOverlay.h"
#include <windows.h>
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {
    constexpr unsigned kStatsRefreshMs = 60000;   // stats : changent en fin de partie
    constexpr unsigned kLiveRefreshMs  = 2000;    // partie en cours : la doc de l'API conseille /player toutes les 2 s
    constexpr unsigned kIdleRefreshMs  = 15000;   // sur Nexus hors partie : pour voir une partie commencer

    const ImVec4 kDim(1.f, 1.f, 1.f, 0.6f), kWhite(1.f, 1.f, 1.f, 1.f);
    const ImVec4 kGood(0.35f, 0.90f, 0.40f, 1.f), kWarn(1.f, 0.62f, 0.25f, 1.f), kBad(1.f, 0.40f, 0.40f, 1.f);

    ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

    bool Visible(bool enabled, bool edit) {
        if (!enabled) return false;
        if (edit) return true;
        return !Config::GetSettings().nexusOnlyOnNexus || NexusNet::OnNexus();
    }

    // ---- Donnees factices pour placer les panneaux (menu ouvert, sans pseudo ni partie) ----
    NexusNet::Player DemoPlayer() {
        NexusNet::Player p;
        p.state = NexusNet::State::Ok; p.name = "Pseudo"; p.rank = "VIP"; p.level = 23; p.online = true;
        p.br.present = true; p.br.played = 112; p.br.wins = 8; p.br.kills = 96; p.br.top10 = 34;
        p.br.winRate = 7.1f; p.br.killsPerGame = 0.86f;
        NexusNet::Match& m = p.match;
        m.present = true; m.game = "battle-royale"; m.gameName = "Battle Royale"; m.server = "battle-royale-2";
        m.state = "playing"; m.mode = "duo"; m.alive = 17; m.total = 24; m.max = 24;
        m.duration = 412; m.zoneState = "closing"; m.zonePhase = 3; m.zoneSeconds = 38; m.kills = 4;
        NexusNet::Match::Mate mate; mate.name = "Coequipier"; mate.kills = 2; mate.hasPos = true; mate.x = 95.f; mate.z = 20.f;
        m.teammates.push_back(mate);
        m.updated = static_cast<long long>(NexusNet::ServerNow());
        return p;
    }

    NexusNet::BrMap DemoMap() {
        NexusNet::BrMap m;
        m.state = NexusNet::State::Ok; m.hasBounds = true;
        m.minX = -500.f; m.minZ = -500.f; m.maxX = 500.f; m.maxZ = 500.f;
        m.places = { { "Port", -260.f, 210.f }, { "Château", 120.f, -230.f }, { "Mines", 260.f, 140.f }, { "Village", -150.f, -120.f } };
        m.zoneState = "closing"; m.zonePhase = 3;
        m.current = { true, 40.f, 20.f, 230.f };
        m.next = { true, 90.f, -30.f, 120.f };
        m.airship = true; m.airFromX = -460.f; m.airFromZ = 380.f; m.airToX = 440.f; m.airToZ = -360.f;
        return m;
    }

    // "12 345" (espace entre les milliers, comme en francais)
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

    // Nombre a virgule a la francaise : "7,1"
    const char* Dec(float v, int digits, char* buf, size_t n) {
        snprintf(buf, n, "%.*f", digits, v);
        for (char* c = buf; *c; ++c) if (*c == '.') *c = ',';
        return buf;
    }

    // "1:05" ou "12:30"
    const char* Clock(long long sec, char* buf, size_t n) {
        sec = std::max(0LL, sec);
        snprintf(buf, n, "%lld:%02lld", sec / 60, sec % 60);
        return buf;
    }

    // Tete du skin : pixels dessines un par un (net, sans lissage, et sans texture GPU).
    void DrawHead(ImDrawList* dl, const NexusNet::Image* img, ImVec2 p, float size) {
        if (!img || img->w <= 0 || img->h <= 0) {
            dl->AddRectFilled(p, p + ImVec2(size, size), IM_COL32(90, 80, 120, 255), size * 0.12f);
            return;
        }
        const int cells = std::min(16, std::min(img->w, img->h));   // 8x8 en general
        const float cs = size / cells;
        for (int y = 0; y < cells; ++y)
            for (int x = 0; x < cells; ++x) {
                const unsigned px = img->rgba[(size_t)(y * img->h / cells) * img->w + (x * img->w / cells)];
                if ((px >> 24) < 16) continue;
                dl->AddRectFilled(p + ImVec2(x * cs, y * cs), p + ImVec2((x + 1) * cs + 0.5f, (y + 1) * cs + 0.5f), px | 0xFF000000u);
            }
    }

    // Partie a afficher : celle du joueur, ou la demo en edition.
    NexusNet::Player PlayerForMatch(bool edit, bool& demo) {
        demo = false;
        const std::string name = NexusNet::MyName();
        NexusNet::Player p;
        if (!name.empty()) {
            // On ne demande la partie en direct que sur Nexus (inutile ailleurs)
            const bool on = NexusNet::OnNexus();
            NexusNet::Player cached = NexusNet::GetPlayer(name, 0);
            const unsigned age = cached.match.Live() ? kLiveRefreshMs : (on ? kIdleRefreshMs : kStatsRefreshMs);
            p = NexusNet::GetPlayer(name, age);
            // Retour au lobby : la partie n'est plus la tienne, meme si l'API la donne encore
            if (p.match.present && !p.InMatch()) p.match = {};
            // Reponse trop vieille (plus de reseau) : on ne montre pas une partie figee
            if (p.match.present && p.fetchedAt && GetTickCount64() - p.fetchedAt > 30000) p.match = {};
        }
        if (edit && (p.state != NexusNet::State::Ok || !p.match.present)) { p = DemoPlayer(); demo = true; }
        return p;
    }

    const char* ModeName(const std::string& m) {
        if (m == "solo")  return "Solo";
        if (m == "duo")   return "Duo";
        if (m == "squad") return "Escouade";
        return m.c_str();
    }

    // Secondes restantes pour la zone, en tenant compte du temps passe depuis la reponse.
    long long ZoneLeft(const NexusNet::Match& m) {
        if (m.zoneSeconds < 0) return -1;
        const double since = m.updated > 0 ? NexusNet::ServerNow() - static_cast<double>(m.updated) : 0.0;
        return std::max(0LL, m.zoneSeconds - static_cast<long long>(std::max(0.0, since)));
    }

}

// =====================================================================================
//  Habillage commun des panneaux Nexus : carte sombre arrondie, liseré d'accent, petites
//  tuiles de stats. Tout est dessiné avec ImDrawList, la mise en page réserve la place avec
//  des Dummy (la fenêtre du HUD garde donc sa taille automatique et son déplacement).
// =====================================================================================
namespace {
    struct Card {
        ImDrawList* dl = nullptr;
        float u = 1.f;          // echelle (1 = 1080p, taille 1x)
        float w = 0.f;          // largeur du contenu
        ImVec2 o;               // coin haut-gauche du contenu
    };

    ImU32 Col(int r, int g, int b, float a) { return IM_COL32(r, g, b, (int)(std::clamp(a, 0.f, 1.f) * 255.f)); }
    ImU32 AccentU(float a) { return U32(Ui::AccentColor(a)); }

    ImFont* Bold() { return Ui::TitleFont ? Ui::TitleFont : ImGui::GetFont(); }
    // Taille d'une police : base (en px a 1080p) * echelle
    void Text(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 col, const char* t) { dl->AddText(f, size, p, col, t); }
    ImVec2 Measure(ImFont* f, float size, const char* t) { return f->CalcTextSizeA(size, FLT_MAX, 0.f, t); }

    // Ouvre la carte : contenu de largeur w (deja a l'echelle). Le fond est dessine a la fin
    // (EndCard), sous le contenu, grace aux canaux de la liste de dessin.
    Card BeginCard(float w, float u) {
        Card c;
        c.dl = ImGui::GetWindowDrawList();
        c.u = u; c.w = w;
        c.dl->ChannelsSplit(2);
        c.dl->ChannelsSetCurrent(1);
        ImGui::BeginGroup();
        ImGui::Dummy({ w, 6.f * u });
        c.o = ImGui::GetCursorScreenPos();
        return c;
    }

    void EndCard(Card& c, float bgAlpha) {
        ImGui::Dummy({ c.w, 6.f * c.u });
        ImGui::EndGroup();
        const ImVec2 pad = ImGui::GetStyle().WindowPadding;
        const ImVec2 a = ImGui::GetItemRectMin() - pad, b = ImGui::GetItemRectMax() + pad;
        const float r = 10.f * c.u;
        c.dl->ChannelsSetCurrent(0);
        c.dl->PushClipRectFullScreen();
        // Ombre douce, fond sombre (opacite reglable), reflet en haut, liseré d'accent
        for (int i = 3; i >= 1; --i)
            c.dl->AddRectFilled(a + ImVec2(0, i * c.u), b + ImVec2(0, i * 1.5f * c.u), Col(0, 0, 0, 0.07f * bgAlpha), r + i * c.u);
        c.dl->AddRectFilled(a, b, Col(14, 12, 24, 0.86f * bgAlpha), r);
        c.dl->AddRectFilledMultiColor(a + ImVec2(r * 0.5f, 1.f), ImVec2(b.x - r * 0.5f, a.y + 26.f * c.u),
                                      AccentU(0.16f * bgAlpha), AccentU(0.05f * bgAlpha), Col(0, 0, 0, 0.f), Col(0, 0, 0, 0.f));
        c.dl->AddRect(a, b, AccentU(0.45f * std::max(bgAlpha, 0.3f)), r, 0, std::max(1.f, 1.f * c.u));
        c.dl->PopClipRect();
        c.dl->ChannelsMerge();
    }

    // Petit logo hexagonal de Nexus
    void Hex(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float th) {
        ImVec2 pts[6];
        for (int i = 0; i < 6; ++i) {
            const float a = (60.f * i - 90.f) * 3.14159265f / 180.f;
            pts[i] = c + ImVec2(std::cos(a) * r, std::sin(a) * r);
        }
        dl->AddPolyline(pts, 6, col, ImDrawFlags_Closed, th);
        dl->AddLine(c + ImVec2(-r * 0.38f, r * 0.42f), c + ImVec2(-r * 0.38f, -r * 0.42f), col, th);
        dl->AddLine(c + ImVec2(-r * 0.38f, -r * 0.42f), c + ImVec2(r * 0.38f, r * 0.42f), col, th);
        dl->AddLine(c + ImVec2(r * 0.38f, r * 0.42f), c + ImVec2(r * 0.38f, -r * 0.42f), col, th);
    }

    // Ligne de marque : hexagone + "NEXUS NETWORK" en petites capitales, texte a droite optionnel.
    // Renvoie la hauteur utilisee.
    float BrandRow(Card& c, ImVec2 p, const char* label, const char* right = nullptr, ImU32 rightCol = 0) {
        const float u = c.u, fs = 11.5f * u;
        ImFont* f = Bold();
        Hex(c.dl, p + ImVec2(6.f * u, 7.f * u), 5.8f * u, AccentU(1.f), std::max(1.f, 1.3f * u));
        Text(c.dl, f, fs, p + ImVec2(16.f * u, 0.5f * u), AccentU(1.f), label);
        if (right) {
            const ImVec2 ts = Measure(f, fs, right);
            Text(c.dl, f, fs, ImVec2(c.o.x + c.w - ts.x, p.y + 0.5f * u), rightCol ? rightCol : Col(255, 255, 255, 0.55f), right);
        }
        return 15.f * u;
    }

    // Pastille arrondie (grade, mode de jeu). Renvoie sa largeur.
    float Pill(ImDrawList* dl, ImVec2 p, float u, const char* t, ImU32 bg, ImU32 fg) {
        ImFont* f = Bold();
        const float fs = 11.f * u;
        const ImVec2 ts = Measure(f, fs, t);
        const ImVec2 b = p + ImVec2(ts.x + 12.f * u, 17.f * u);
        dl->AddRectFilled(p, b, bg, 8.5f * u);
        Text(dl, f, fs, p + ImVec2(6.f * u, (17.f * u - ts.y) * 0.5f), fg, t);
        return b.x - p.x;
    }

    // Tuile de stat : grande valeur, petite valeur a cote, libelle en capitales dessous.
    void Tile(ImDrawList* dl, ImVec2 p, ImVec2 sz, float u, const char* value, const char* sub,
              const char* label, ImU32 valueCol) {
        dl->AddRectFilled(p, p + sz, Col(255, 255, 255, 0.055f), 7.f * u);
        ImFont* b = Bold();
        const float vs = 22.f * u;
        Text(dl, b, vs, p + ImVec2(10.f * u, 6.f * u), valueCol, value);
        if (sub && sub[0]) {
            const float vw = Measure(b, vs, value).x;
            Text(dl, ImGui::GetFont(), 13.f * u, p + ImVec2(10.f * u + vw + 5.f * u, 12.f * u), Col(255, 255, 255, 0.65f), sub);
        }
        Text(dl, b, 11.f * u, p + ImVec2(10.f * u, sz.y - 18.f * u), Col(255, 255, 255, 0.5f), label);
    }

    // Barre de progression arrondie
    void Bar(ImDrawList* dl, ImVec2 p, float w, float h, float t, ImU32 fill) {
        dl->AddRectFilled(p, p + ImVec2(w, h), Col(255, 255, 255, 0.08f), h * 0.5f);
        t = std::clamp(t, 0.f, 1.f);
        if (t > 0.f) dl->AddRectFilled(p, p + ImVec2(std::max(h, w * t), h), fill, h * 0.5f);
    }

    // Message d'etat dans une carte (pas de pseudo, chargement...). Renvoie la hauteur.
    float CardMessage(Card& c, ImVec2 p, const char* msg) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + c.w);
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(14.f * c.u, FLT_MAX, c.w, msg);
        c.dl->AddText(ImGui::GetFont(), 14.f * c.u, p, Col(255, 255, 255, 0.6f), msg, nullptr, c.w);
        ImGui::PopTextWrapPos();
        return ts.y;
    }

    const char* StatusMessage(const NexusNet::Player& p, const std::string& name, char* buf, size_t n) {
        if (name.empty()) return "Indique ton pseudo dans le menu (Nexus Network)";
        switch (p.state) {
            case NexusNet::State::None:
            case NexusNet::State::Loading:     return "Chargement...";
            case NexusNet::State::NotFound:    snprintf(buf, n, "%s n'est jamais venu sur Nexus Network", name.c_str()); return buf;
            case NexusNet::State::RateLimited: return "API saturée, nouvel essai bientôt";
            case NexusNet::State::Error:       return "API de Nexus Network injoignable";
            case NexusNet::State::Ok:          return nullptr;
        }
        return nullptr;
    }
}

// =====================================================================================
//  Stats Nexus Network : tete du skin, pseudo, grade, niveau et tuiles Battle Royale
// =====================================================================================
void Hud::RenderNexusStats(bool edit) {
    Settings& s = Config::GetSettings();
    if (!Visible(s.nexusStatsEnabled, edit)) return;
    const std::string name = NexusNet::MyName();
    NexusNet::Player p = name.empty() ? NexusNet::Player{} : NexusNet::GetPlayer(name, kStatsRefreshMs);
    if (edit && p.state != NexusNet::State::Ok) p = DemoPlayer();

    const float u = s.nexusStatsScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##nexusstats", s.nexusStatsAnchor, s.nexusStatsMargin, s.nexusStatsHotbarY,
                               s.nexusStatsX, s.nexusStatsY, u, false, edit, s.nexusStatsBgAlpha)) { HudKit::End(); return; }
    Card c = BeginCard(236.f * u, u);
    ImDrawList* dl = c.dl;
    ImVec2 p0 = c.o;
    float y = 0.f;

    char msgBuf[96];
    if (const char* msg = StatusMessage(p, name, msgBuf, sizeof(msgBuf))) {
        y += BrandRow(c, p0, "NEXUS NETWORK") + 6.f * u;
        y += CardMessage(c, p0 + ImVec2(0, y), msg);
    } else {
        // En-tete : tete du skin a gauche, marque + pseudo + grade/niveau a droite
        float x = 0.f;
        const float hs = 46.f * u;
        if (s.nexusShowHead) {
            const ImVec2 hp = p0;
            dl->AddRectFilled(hp - ImVec2(2.f * u, 2.f * u), hp + ImVec2(hs + 2.f * u, hs + 2.f * u), AccentU(0.55f), 6.f * u);
            DrawHead(dl, NexusNet::GetImage(p.headUrl), hp, hs);
            x = hs + 12.f * u;
        }
        BrandRow(c, p0 + ImVec2(x, 0.f), "NEXUS NETWORK");
        // BrandRow aligne le texte de droite sur le bord : rien ici
        Text(dl, Bold(), 20.f * u, p0 + ImVec2(x, 14.f * u), IM_COL32_WHITE, p.name.c_str());
        float px = p0.x + x;
        const float py = p0.y + 38.f * u;
        if (s.nexusShowLevel) {
            if (!p.rank.empty()) px += Pill(dl, { px, py }, u, p.rank.c_str(), AccentU(0.28f), AccentU(1.f)) + 6.f * u;
            if (p.level >= 0) {
                char lv[24]; snprintf(lv, sizeof(lv), "Niv. %d", p.level);
                px += Pill(dl, { px, py }, u, lv, Col(255, 255, 255, 0.10f), Col(255, 255, 255, 0.85f)) + 6.f * u;
            }
        }
        if (p.online) dl->AddCircleFilled(ImVec2(c.o.x + c.w - 4.f * u, p0.y + 22.f * u), 3.5f * u, Col(80, 220, 110, 1.f));
        y = std::max(hs, 56.f * u) + 10.f * u;

        // Tuiles Battle Royale
        const NexusNet::BrStats& b = p.br;
        if (!b.present || b.played <= 0) {
            y += CardMessage(c, p0 + ImVec2(0, y), "Aucune partie de Battle Royale pour l'instant");
        } else {
            struct T { char v[24], sub[24]; const char* label; ImU32 col; };
            T tiles[4]; int n = 0;
            char d[16];
            if (s.nexusShowWins && b.wins >= 0) {
                T& t = tiles[n++]; Thousands(b.wins, t.v, sizeof(t.v));
                if (b.winRate >= 0.f) snprintf(t.sub, sizeof(t.sub), "%s %%", Dec(b.winRate, 1, d, sizeof(d))); else t.sub[0] = 0;
                t.label = "VICTOIRES"; t.col = IM_COL32_WHITE;
            }
            if (s.nexusShowKills && b.kills >= 0) {
                T& t = tiles[n++]; Thousands(b.kills, t.v, sizeof(t.v));
                if (b.killsPerGame >= 0.f) snprintf(t.sub, sizeof(t.sub), "%s/partie", Dec(b.killsPerGame, 2, d, sizeof(d))); else t.sub[0] = 0;
                t.label = "KILLS"; t.col = IM_COL32_WHITE;
            }
            if (s.nexusShowTop10 && b.top10 >= 0) {
                T& t = tiles[n++]; Thousands(b.top10, t.v, sizeof(t.v)); t.sub[0] = 0; t.label = "TOP 10"; t.col = IM_COL32_WHITE;
            }
            if (s.nexusShowPlayed && b.played >= 0) {
                T& t = tiles[n++]; Thousands(b.played, t.v, sizeof(t.v)); t.sub[0] = 0; t.label = "PARTIES"; t.col = IM_COL32_WHITE;
            }
            const float gap = 6.f * u, th = 50.f * u, tw = (c.w - gap) * 0.5f;
            for (int i = 0; i < n; ++i) {
                const bool full = (n % 2 == 1) && i == n - 1;   // derniere tuile seule : pleine largeur
                const ImVec2 tp = p0 + ImVec2((i % 2) * (tw + gap), y + (i / 2) * (th + gap));
                Tile(dl, tp, { full ? c.w : tw, th }, u, tiles[i].v, tiles[i].sub, tiles[i].label, tiles[i].col);
            }
            if (n) y += ((n + 1) / 2) * (th + gap) - gap;
        }
    }
    ImGui::Dummy({ c.w, y });
    EndCard(c, s.nexusStatsBgAlpha);
    HudKit::End();
}

// =====================================================================================
//  Partie de Battle Royale en direct : joueurs en vie, zone, mes kills
// =====================================================================================
void Hud::RenderNexusMatch(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.nexusMatchEnabled) return;
    if (!edit && !NexusNet::OnNexus()) return;
    bool demo = false;
    const NexusNet::Player p = PlayerForMatch(edit, demo);
    if (!demo && (p.state != NexusNet::State::Ok || !p.match.present)) return;   // pas en partie : rien
    const NexusNet::Match& m = p.match;

    const float u = s.nexusMatchScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##nexusmatch", s.nexusMatchAnchor, s.nexusMatchMargin, s.nexusMatchHotbarY,
                               s.nexusMatchX, s.nexusMatchY, u, false, edit, s.nexusMatchBgAlpha)) { HudKit::End(); return; }
    Card c = BeginCard(236.f * u, u);
    ImDrawList* dl = c.dl;
    const ImVec2 p0 = c.o;
    ImFont* bf = Bold();
    float y = 0.f;

    // En-tete : point "en direct" qui pulse + mode de jeu
    const bool live = m.state == "playing" || m.state == "flight" || m.state == "starting";
    const char* head = live ? "EN DIRECT" : (m.state == "ended" ? "PARTIE TERMINÉE" : "EN ATTENTE");
    {
        const float pulse = 0.55f + 0.45f * std::sin((float)ImGui::GetTime() * 4.f);
        const ImVec2 dot = p0 + ImVec2(5.f * u, 7.f * u);
        if (live) {
            dl->AddCircleFilled(dot, 6.5f * u, Col(255, 70, 70, 0.25f * pulse));
            dl->AddCircleFilled(dot, 3.6f * u, Col(255, 80, 80, 1.f));
        } else {
            dl->AddCircleFilled(dot, 3.6f * u, Col(255, 255, 255, 0.4f));
        }
        Text(dl, bf, 11.5f * u, p0 + ImVec2(16.f * u, 0.5f * u), live ? Col(255, 120, 120, 1.f) : Col(255, 255, 255, 0.55f), head);
        if (!m.mode.empty()) {
            const char* mode = ModeName(m.mode);
            const float w = Measure(bf, 11.f * u, mode).x + 12.f * u;
            Pill(dl, ImVec2(p0.x + c.w - w, p0.y - 1.5f * u), u, mode, AccentU(0.28f), AccentU(1.f));
        }
        y += 20.f * u;
        Text(dl, bf, 19.f * u, p0 + ImVec2(0, y), IM_COL32_WHITE, m.gameName.empty() ? "Battle Royale" : m.gameName.c_str());
        y += 28.f * u;
    }

    // Joueurs en vie (ou en attente) : gros chiffre + barre
    if (m.state == "waiting" || m.state == "starting") {
        const int n = std::max(0, m.waiting >= 0 ? m.waiting : m.total);
        char a[16]; snprintf(a, sizeof(a), "%d", n);
        Text(dl, bf, 30.f * u, p0 + ImVec2(0, y), IM_COL32_WHITE, a);
        const float aw = Measure(bf, 30.f * u, a).x;
        char b[48];
        if (m.max > 0) snprintf(b, sizeof(b), "/ %d joueurs", m.max); else snprintf(b, sizeof(b), "joueurs");
        Text(dl, ImGui::GetFont(), 14.f * u, p0 + ImVec2(aw + 6.f * u, y + 13.f * u), Col(255, 255, 255, 0.55f), b);
        y += 38.f * u;
        if (m.max > 0) { Bar(dl, p0 + ImVec2(0, y), c.w, 6.f * u, n / (float)m.max, AccentU(1.f)); y += 14.f * u; }
        Text(dl, ImGui::GetFont(), 13.f * u, p0 + ImVec2(0, y), Col(255, 255, 255, 0.6f),
             m.state == "starting" ? "La partie va commencer" : "En attente de joueurs");
        y += 18.f * u;
    } else if (m.alive >= 0 && m.total > 0) {
        char a[16]; snprintf(a, sizeof(a), "%d", m.alive);
        Text(dl, bf, 30.f * u, p0 + ImVec2(0, y), IM_COL32_WHITE, a);
        const float aw = Measure(bf, 30.f * u, a).x;
        char b[32]; snprintf(b, sizeof(b), "/ %d en vie", m.total);
        Text(dl, ImGui::GetFont(), 14.f * u, p0 + ImVec2(aw + 6.f * u, y + 13.f * u), Col(255, 255, 255, 0.55f), b);
        if (m.state == "flight") {
            const char* f = "dans le dirigeable";
            const float fw = Measure(ImGui::GetFont(), 12.5f * u, f).x;
            Text(dl, ImGui::GetFont(), 12.5f * u, p0 + ImVec2(c.w - fw, y + 14.f * u), Col(255, 214, 90, 0.95f), f);
        }
        y += 38.f * u;
        Bar(dl, p0 + ImVec2(0, y), c.w, 6.f * u, m.alive / (float)m.total, AccentU(1.f));
        y += 14.f * u;
    }

    // Zone : tuile avec etat, chrono et progression de la tempete
    if (s.nexusMatchZone && !m.zoneState.empty() && m.state != "ended" && m.state != "waiting") {
        const long long left = ZoneLeft(m);
        const bool closing = m.zoneState == "closing", fin = m.zoneState == "final";
        const ImU32 zc = fin ? Col(255, 100, 100, 1.f) : closing ? Col(255, 165, 70, 1.f) : IM_COL32_WHITE;
        const float th = 46.f * u;
        const ImVec2 tp = p0 + ImVec2(0, y);
        dl->AddRectFilled(tp, tp + ImVec2(c.w, th), Col(255, 255, 255, 0.055f), 7.f * u);
        dl->AddRectFilled(tp, tp + ImVec2(3.f * u, th), zc, 7.f * u, ImDrawFlags_RoundCornersLeft);
        char zl[24];
        if (m.zonePhase > 0) snprintf(zl, sizeof(zl), "ZONE %d", m.zonePhase); else snprintf(zl, sizeof(zl), "ZONE");
        Text(dl, bf, 10.5f * u, tp + ImVec2(12.f * u, 7.f * u), Col(255, 255, 255, 0.45f), zl);
        const char* st = m.zoneState == "pending" ? "Pas encore active" : m.zoneState == "waiting" ? "Stable" :
                         closing ? "Se referme" : fin ? "Zone finale" : m.zoneState.c_str();
        Text(dl, bf, 15.f * u, tp + ImVec2(12.f * u, 21.f * u), zc, st);
        if (left >= 0 && !fin) {
            char t[16]; Clock(left, t, sizeof(t));
            const ImVec2 ts = Measure(bf, 24.f * u, t);
            Text(dl, bf, 24.f * u, tp + ImVec2(c.w - ts.x - 10.f * u, (th - ts.y) * 0.5f), zc, t);
        }
        // Progression de la tempete (closeStart -> closeEnd)
        if (closing && m.closeEnd > m.closeStart) {
            const float k = (float)((NexusNet::ServerNow() - m.closeStart) / double(m.closeEnd - m.closeStart));
            Bar(dl, tp + ImVec2(12.f * u, th - 7.f * u), c.w - 24.f * u, 3.f * u, k, zc);
        }
        y += th + 6.f * u;
    }

    // Tuiles : mes kills et duree
    {
        const bool showK = s.nexusMatchKills && m.kills >= 0;
        long long d = m.duration;
        if (d >= 0 && m.state == "playing" && m.updated > 0) d += std::max(0LL, (long long)(NexusNet::ServerNow() - m.updated));
        const bool showD = s.nexusMatchTime && d >= 0 && m.state != "waiting";
        const int n = (showK ? 1 : 0) + (showD ? 1 : 0);
        if (n) {
            const float gap = 6.f * u, th = 48.f * u, tw = n == 2 ? (c.w - gap) * 0.5f : c.w;
            float x = 0.f;
            if (showK) {
                char k[16]; snprintf(k, sizeof(k), "%d", m.kills);
                Tile(dl, p0 + ImVec2(x, y), { tw, th }, u, k, "", "MES KILLS", m.kills > 0 ? Col(110, 230, 130, 1.f) : IM_COL32_WHITE);
                x += tw + gap;
            }
            if (showD) {
                char t[16]; Clock(d, t, sizeof(t));
                Tile(dl, p0 + ImVec2(x, y), { tw, th }, u, t, "", "DURÉE", IM_COL32_WHITE);
            }
            y += th + 6.f * u;
        }
    }

    // Elimine / victoire
    if (!m.meAlive || m.place > 0) {
        const bool win = m.place == 1;
        char t[48];
        if (win)              snprintf(t, sizeof(t), "VICTOIRE ROYALE !");
        else if (m.place > 0) snprintf(t, sizeof(t), "Éliminé · %de place", m.place);
        else                  snprintf(t, sizeof(t), "Éliminé");
        const ImVec2 tp = p0 + ImVec2(0, y);
        const float th = 30.f * u;
        dl->AddRectFilled(tp, tp + ImVec2(c.w, th), win ? Col(255, 200, 60, 0.22f) : Col(255, 90, 90, 0.16f), 7.f * u);
        const ImVec2 ts = Measure(bf, 15.f * u, t);
        Text(dl, bf, 15.f * u, tp + ImVec2((c.w - ts.x) * 0.5f, (th - ts.y) * 0.5f), win ? Col(255, 214, 90, 1.f) : Col(255, 140, 140, 1.f), t);
        y += th + 6.f * u;
    }
    ImGui::Dummy({ c.w, std::max(0.f, y - 6.f * u) });
    EndCard(c, s.nexusMatchBgAlpha);
    HudKit::End();
}

// =====================================================================================
//  Carte du Battle Royale : ile, lieux, zone animee, dirigeable, ma position
// =====================================================================================
namespace {
    // Zone a l'instant present : interpolee entre le cercle de depart et d'arrivee de la phase.
    NexusNet::Circle LiveZone(const NexusNet::BrMap& m, double now) {
        // k = (t - closeStart) / (closeEnd - closeStart), borne a [0, 1] (doc de l'API)
        if (m.current.valid && m.next.valid && m.stormEnd > m.stormStart) {
            const float t = std::clamp(static_cast<float>((now - m.stormStart) / double(m.stormEnd - m.stormStart)), 0.f, 1.f);
            NexusNet::Circle c;
            c.valid = true;
            c.x = m.current.x + (m.next.x - m.current.x) * t;
            c.z = m.current.z + (m.next.z - m.current.z) * t;
            c.r = m.current.r + (m.next.r - m.current.r) * t;
            return c;
        }
        return m.current;
    }

    // Ile stylisee pour l'apercu (pas d'image dans la demo)
    void DrawDemoIsland(ImDrawList* dl, ImVec2 p0, float size) {
        dl->AddRectFilled(p0, p0 + ImVec2(size, size), IM_COL32(28, 70, 112, 255));
        const ImVec2 c = p0 + ImVec2(size * 0.5f, size * 0.5f);
        ImVec2 pts[32];
        for (int i = 0; i < 32; ++i) {
            const float a = i / 32.f * 6.2831853f;
            const float r = size * (0.41f + 0.04f * std::sin(a * 3.f) + 0.025f * std::cos(a * 5.f));
            pts[i] = c + ImVec2(std::cos(a) * r, std::sin(a) * r);
        }
        dl->AddConvexPolyFilled(pts, 32, IM_COL32(222, 204, 150, 255));   // plage
        for (ImVec2& q : pts) q = c + (q - c) * 0.91f;
        dl->AddConvexPolyFilled(pts, 32, IM_COL32(92, 148, 74, 255));     // herbe
        for (ImVec2& q : pts) q = c + (q - c) * 0.55f + ImVec2(size * 0.06f, -size * 0.04f);
        dl->AddConvexPolyFilled(pts, 32, IM_COL32(74, 124, 62, 255));     // foret
        dl->AddCircleFilled(c + ImVec2(size * 0.14f, -size * 0.12f), size * 0.09f, IM_COL32(128, 126, 118, 255), 16);   // montagne
        dl->AddCircleFilled(c + ImVec2(-size * 0.18f, size * 0.12f), size * 0.05f, IM_COL32(64, 120, 170, 255), 14);    // lac
    }

}

namespace {
    // Grande carte : lettres/chiffres du quadrillage, en-tete, panneau de la zone (gauche),
    // panneau de l'equipe (droite) et rappel de la touche en bas.
    void RenderBigMapPanels(ImDrawList* dl, const NexusNet::Player& p, const NexusNet::BrMap& map,
                            ImVec2 p0, ImVec2 p1, float u, double now, const char* zoneText, ImU32 zoneCol, bool demo) {
        ImFont* bf = Bold();
        ImFont* f = ImGui::GetFont();
        const NexusNet::Match& m = p.match;
        const float size = p1.x - p0.x;
        static const ImU32 kMateCol[4] = { IM_COL32(80, 200, 255, 255), IM_COL32(110, 230, 120, 255),
                                           IM_COL32(255, 150, 70, 255), IM_COL32(255, 110, 200, 255) };

        // Coordonnees du quadrillage
        for (int i = 0; i < 10; ++i) {
            char l[2] = { static_cast<char>('A' + i), 0 }, n[4];
            snprintf(n, sizeof(n), "%d", i + 1);
            const float t = size * (i + 0.5f) / 10.f;
            ImVec2 ts = Measure(bf, 13.f * u, l);
            dl->AddText(bf, 13.f * u, ImVec2(p0.x + t - ts.x * 0.5f, p0.y - ts.y - 5.f * u), Col(255, 255, 255, 0.55f), l);
            ts = Measure(bf, 13.f * u, n);
            dl->AddText(bf, 13.f * u, ImVec2(p0.x - ts.x - 8.f * u, p0.y + t - ts.y * 0.5f), Col(255, 255, 255, 0.55f), n);
        }

        // En-tete au-dessus de la carte : marque + mode
        {
            const ImVec2 h(p0.x, p0.y - 52.f * u);
            Hex(dl, h + ImVec2(9.f * u, 10.f * u), 8.5f * u, AccentU(1.f), std::max(1.f, 1.8f * u));
            dl->AddText(bf, 18.f * u, h + ImVec2(25.f * u, 0.f), IM_COL32_WHITE, "BATTLE ROYALE");
            const float w = Measure(bf, 18.f * u, "BATTLE ROYALE").x;
            if (!m.mode.empty()) Pill(dl, h + ImVec2(33.f * u + w, 1.f * u), u, ModeName(m.mode), AccentU(0.3f), IM_COL32_WHITE);
            const char* key = "NEXUS NETWORK";
            const ImVec2 ks = Measure(bf, 12.f * u, key);
            dl->AddText(bf, 12.f * u, ImVec2(p1.x - ks.x, h.y + 4.f * u), AccentU(0.9f), key);
        }

        // Panneau gauche : zone, joueurs, kills, duree
        const float pw = 250.f * u, gap = 28.f * u;
        {
            ImVec2 q(p0.x - gap - pw - 22.f * u, p0.y);
            const int rows = (m.alive >= 0) + (m.zonePhase > 0) + (m.kills >= 0) + (m.duration >= 0);
            const float ph = ((zoneText && zoneText[0]) ? 136.f : 90.f) * u + rows * 30.f * u + 4.f * u;
            dl->AddRectFilled(q, q + ImVec2(pw, ph), Col(14, 12, 24, 0.72f), 12.f * u);
            dl->AddRect(q, q + ImVec2(pw, ph), AccentU(0.35f), 12.f * u, 0, std::max(1.f, u));
            ImVec2 c = q + ImVec2(16.f * u, 14.f * u);
            const float iw = pw - 32.f * u;
            dl->AddText(bf, 12.f * u, c, Col(255, 255, 255, 0.5f), "ZONE");
            c.y += 18.f * u;
            const std::string& zs = map.zoneState;
            const char* zt = zs == "final" ? "Zone finale" : zs == "closing" ? "Se referme" : zs == "waiting" ? "Prochaine fermeture" : "En attente";
            dl->AddText(bf, 20.f * u, c, zoneCol ? zoneCol : IM_COL32_WHITE, zt);
            c.y += 26.f * u;
            if (zoneText && zoneText[0]) {
                // "ZONE n  m:ss" -> on garde le chrono en grand
                const char* sp = std::strrchr(zoneText, ' ');
                const char* clock = sp ? sp + 1 : zoneText;
                dl->AddText(bf, 38.f * u, c, IM_COL32_WHITE, clock);
                c.y += 46.f * u;
            }
            float t = 0.f;
            if (zs == "closing" && map.stormEnd > map.stormStart)
                t = static_cast<float>((now - map.stormStart) / double(map.stormEnd - map.stormStart));
            Bar(dl, c, iw, 6.f * u, t, zs == "closing" ? Col(255, 165, 70, 1.f) : AccentU(1.f));
            c.y += 22.f * u;
            char v[32];
            auto Row = [&](const char* label, const char* val, ImU32 col) {
                dl->AddText(f, 15.f * u, c, Col(255, 255, 255, 0.6f), label);
                const ImVec2 vs = Measure(bf, 17.f * u, val);
                dl->AddText(bf, 17.f * u, ImVec2(c.x + iw - vs.x, c.y - 1.f * u), col, val);
                c.y += 30.f * u;
            };
            if (m.alive >= 0) { snprintf(v, sizeof(v), "%d / %d", m.alive, std::max(m.total, m.alive)); Row("Joueurs en vie", v, IM_COL32_WHITE); }
            if (m.zonePhase > 0) { snprintf(v, sizeof(v), "%d", m.zonePhase); Row("Phase de zone", v, IM_COL32_WHITE); }
            if (m.kills >= 0) { snprintf(v, sizeof(v), "%d", m.kills); Row("Mes kills", v, m.kills > 0 ? Col(110, 230, 130, 1.f) : IM_COL32_WHITE); }
            if (m.duration >= 0) {
                long long d = m.duration;
                if (m.state == "playing" && m.updated > 0) d += std::max(0LL, (long long)(now - m.updated));
                Clock(d, v, sizeof(v)); Row("Durée", v, IM_COL32_WHITE);
            }
        }

        // Panneau droit : mon equipe
        {
            ImVec2 q(p1.x + gap + 22.f * u, p0.y);
            const int n = 1 + static_cast<int>(m.teammates.size());
            const float rh = 44.f * u, ph = 44.f * u + n * rh;
            dl->AddRectFilled(q, q + ImVec2(pw, ph), Col(14, 12, 24, 0.72f), 12.f * u);
            dl->AddRect(q, q + ImVec2(pw, ph), AccentU(0.35f), 12.f * u, 0, std::max(1.f, u));
            ImVec2 c = q + ImVec2(16.f * u, 14.f * u);
            dl->AddText(bf, 12.f * u, c, Col(255, 255, 255, 0.5f), n > 1 ? "MON ÉQUIPE" : "MOI");
            c.y += 24.f * u;
            auto Member = [&](const char* name, ImU32 col, bool alive, bool down, int kills, bool me, bool hasPos) {
                dl->AddCircleFilled(c + ImVec2(12.f * u, 15.f * u), 12.f * u, alive ? (down ? Col(255, 90, 90, 1.f) : col) : Col(255, 255, 255, 0.15f));
                const char ini[2] = { name[0] ? static_cast<char>(std::toupper(static_cast<unsigned char>(name[0]))) : '?', 0 };
                const ImVec2 is = Measure(bf, 13.f * u, ini);
                dl->AddText(bf, 13.f * u, c + ImVec2(12.f * u - is.x * 0.5f, 15.f * u - is.y * 0.5f), IM_COL32(15, 13, 25, 255), ini);
                dl->AddText(bf, 15.f * u, c + ImVec2(32.f * u, 0.f), alive ? IM_COL32_WHITE : Col(255, 255, 255, 0.4f), me ? "Toi" : name);
                char st[40];
                if (!alive)      snprintf(st, sizeof(st), "Éliminé");
                else if (down)   snprintf(st, sizeof(st), "À terre");
                else if (!me && !hasPos) snprintf(st, sizeof(st), "En vie · position inconnue");
                else             snprintf(st, sizeof(st), "En vie");
                if (kills >= 0) { const size_t l = std::strlen(st); snprintf(st + l, sizeof(st) - l, " · %d kill%s", kills, kills > 1 ? "s" : ""); }
                dl->AddText(f, 12.5f * u, c + ImVec2(32.f * u, 19.f * u), (!alive || down) ? Col(255, 120, 120, 1.f) : Col(255, 255, 255, 0.55f), st);
                c.y += rh;
            };
            Member("Toi", AccentU(1.f), m.meAlive, false, m.kills, true, true);
            int i = 0;
            for (const auto& mt : m.teammates)
                Member(mt.name.c_str(), kMateCol[i++ % 4], mt.alive, mt.down, mt.kills, false, mt.hasPos);
            if (n > 1 && m.positions != "ok" && !demo) {
                const char* hint = "Ajoute ta clé d'API (menu Nexus) pour voir tes coéquipiers.";
                dl->AddText(f, 12.f * u, q + ImVec2(16.f * u, ph + 8.f * u), Col(255, 255, 255, 0.5f), hint, nullptr);
            }
        }

        // Legende + touche, sous la carte
        {
            const float y = p1.y + 14.f * u;
            float x = p0.x;
            auto Legend = [&](ImU32 col, const char* t, bool ring) {
                if (ring) dl->AddCircle(ImVec2(x + 6.f * u, y + 8.f * u), 6.f * u, col, 24, 2.f * u);
                else      dl->AddCircleFilled(ImVec2(x + 6.f * u, y + 8.f * u), 5.f * u, col);
                dl->AddText(f, 13.f * u, ImVec2(x + 17.f * u, y), Col(255, 255, 255, 0.7f), t);
                x += 17.f * u + Measure(f, 13.f * u, t).x + 20.f * u;
            };
            Legend(IM_COL32_WHITE, "Zone", true);
            Legend(Col(110, 50, 200, 1.f), "Tempête", false);
            Legend(IM_COL32(255, 214, 90, 255), "Dirigeable", false);
            Legend(AccentU(1.f), "Toi", false);
            if (!m.teammates.empty()) Legend(kMateCol[0], "Coéquipiers", false);
            const Settings& s = Config::GetSettings();
            char hint[64];
            snprintf(hint, sizeof(hint), s.nexusMapBigMode == 1 ? "Appuie sur %s pour fermer" : "Relâche %s pour fermer",
                     s.nexusMapBigKey >= 'A' && s.nexusMapBigKey <= 'Z' ? std::string(1, static_cast<char>(s.nexusMapBigKey)).c_str() : "la touche");
            const ImVec2 hs = Measure(f, 13.f * u, hint);
            dl->AddText(f, 13.f * u, ImVec2(p1.x - hs.x, y), Col(255, 255, 255, 0.45f), hint);
        }
    }
}

namespace {
    // Grande carte : touche (M par defaut), en jeu seulement (curseur masque, menu et chat fermes)
    bool g_bigToggled = false, g_bigKeyWas = false;
    bool BigMapWanted(const Settings& s, bool edit) {
        DWORD pid = 0;
        if (HWND fg = GetForegroundWindow()) GetWindowThreadProcessId(fg, &pid);
        CURSORINFO ci; ci.cbSize = sizeof(ci);
        const bool inGame = GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING);
        const bool usable = !edit && s.nexusMapBigKey > 0 && inGame && !Ui::IsMenuOpen() &&
                            !ChatOverlay::IsChatOpen() && pid == GetCurrentProcessId();
        const bool down = usable && (GetAsyncKeyState(s.nexusMapBigKey) & 0x8000) != 0;
        if (s.nexusMapBigMode == 1) {          // bascule : un appui ouvre, un autre ferme
            if (down && !g_bigKeyWas) g_bigToggled = !g_bigToggled;
            if (edit || s.nexusMapBigKey <= 0 || Ui::IsMenuOpen()) g_bigToggled = false;
        }
        g_bigKeyWas = down;
        return s.nexusMapBigMode == 1 ? g_bigToggled : down;
    }
}

void Hud::CloseBigMap() { g_bigToggled = false; }

void Hud::RenderNexusMap(bool edit) {
    Settings& s = Config::GetSettings();
    const bool big = BigMapWanted(s, edit);
    if (!s.nexusMapEnabled && !big) return;
    if (!edit && !NexusNet::OnNexus()) { g_bigToggled = false; return; }
    bool demo = false;
    const NexusNet::Player p = PlayerForMatch(edit, demo);
    const bool inBr = p.state == NexusNet::State::Ok && p.match.present && p.match.game == "battle-royale";
    if (!demo && !inBr) { g_bigToggled = false; return; }

    NexusNet::BrMap map;
    if (inBr && !demo) map = NexusNet::GetMap(0);   // l'ile est la meme a chaque partie
    if (!(map.state == NexusNet::State::Ok && map.hasBounds)) {
        if (!edit) return;          // carte pas encore recue (ou route indisponible) : rien
        map = DemoMap(); demo = true;
    } else {
        // Zone et dirigeable : donnes par la partie (/player/{pseudo}, objet match)
        const NexusNet::Match& m = p.match;
        map.zoneState = m.zoneState;
        map.zonePhase = m.zonePhase;
        map.current = m.zoneFrom.valid ? m.zoneFrom : m.zoneCurrent;
        map.next = m.zoneTo;
        map.stormStart = m.closeStart;
        map.stormEnd = m.closeEnd;
        map.airship = m.airship;
        map.airFromX = m.airFromX; map.airFromZ = m.airFromZ; map.airToX = m.airToX; map.airToZ = m.airToZ;
        map.airStart = m.airStart; map.airEnd = m.airEnd;
    }

    float u = s.nexusMapScale * HudKit::ResFactor();
    float size = std::clamp(s.nexusMapSize, 120.f, 480.f) * u;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    if (big) {
        // Grande carte plein ecran : fond assombri, ile au centre, panneaux de chaque cote
        u = std::max(0.9f, 1.2f * HudKit::ResFactor());
        size = std::min(ds.y * 0.84f, ds.x - 2.f * 330.f * u);
        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ds, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::Begin("##nexusmapbig", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar(2);
    } else if (!HudKit::BeginAnchored("##nexusmap", s.nexusMapAnchor, s.nexusMapMargin, s.nexusMapHotbarY,
                                      s.nexusMapX, s.nexusMapY, u, false, edit, s.nexusMapBgAlpha)) { HudKit::End(); return; }
    Card c;
    if (big) { c.dl = ImGui::GetWindowDrawList(); c.u = u; c.w = size; }
    else c = BeginCard(size, u);
    ImDrawList* dl = c.dl;
    ImFont* bf = Bold();
    const double now = NexusNet::ServerNow();

    // En-tete : marque + phase/chrono de la zone a droite
    char right[48] = "";
    ImU32 rc = 0;
    {
        const std::string& zs = map.zoneState;
        long long left = ZoneLeft(p.match);
        if (zs == "closing" && map.stormEnd > 0) left = std::max(0LL, (long long)(map.stormEnd - now));
        char t[16]; Clock(left, t, sizeof(t));
        if (zs == "final")                      { snprintf(right, sizeof(right), "ZONE FINALE"); rc = Col(255, 100, 100, 1.f); }
        else if (zs == "closing" && left >= 0)  { snprintf(right, sizeof(right), "ZONE %d  %s", std::max(1, map.zonePhase), t); rc = Col(255, 165, 70, 1.f); }
        else if (zs == "waiting" && left >= 0)  { snprintf(right, sizeof(right), "ZONE %d  %s", std::max(1, map.zonePhase), t); rc = Col(255, 255, 255, 0.8f); }
    }
    const float top = 20.f * u;
    ImVec2 p0;
    if (big) {
        // Fond : tout l'ecran assombri, degrade violet tres leger
        dl->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(8, 6, 16, 120));   // le jeu reste visible derriere
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(ds.x, ds.y * 0.5f), AccentU(0.10f), AccentU(0.10f), AccentU(0.f), AccentU(0.f));
        p0 = ImVec2(std::floor((ds.x - size) * 0.5f), std::floor((ds.y - size) * 0.5f + 8.f * u));
        c.o = p0;
    } else {
        BrandRow(c, c.o, "BATTLE ROYALE", right[0] ? right : nullptr, rc);
        p0 = c.o + ImVec2(0, top);
        ImGui::Dummy({ size, top + size });
    }
    const ImVec2 p1 = p0 + ImVec2(size, size);

    dl->PushClipRect(p0, p1, true);
    // Ma position (ma propre position, lue comme le module Coordonnees)
    float meX = 0.f, meY = 0.f, meZ = 0.f, mePitch = 0.f, meYaw = 0.f;
    bool haveMe = !demo && HudKit::Camera(meX, meY, meZ, mePitch, meYaw);
    if (demo) { meX = 60.f; meZ = 60.f; meYaw = 200.f; haveMe = true; }

    // Monde -> carte : X vers la droite, Z vers le bas (nord en haut, comme sur l'image du serveur).
    // Zoom > 1 : la vue est centree sur moi (bornee aux limites de l'ile).
    const float spanX = map.maxX - map.minX, spanZ = map.maxZ - map.minZ;
    const float zoom = big ? 1.f : std::clamp(s.nexusMapZoom, 1.f, 6.f);   // grande carte : ile entiere
    const float view = std::max(spanX, spanZ) / zoom;          // blocs visibles sur un cote
    float cx = (map.minX + map.maxX) * 0.5f, cz = (map.minZ + map.maxZ) * 0.5f;
    if (zoom > 1.01f && haveMe) {
        const float hx = std::max(0.f, (spanX - view) * 0.5f), hz = std::max(0.f, (spanZ - view) * 0.5f);
        cx = std::clamp(meX, (map.minX + map.maxX) * 0.5f - hx, (map.minX + map.maxX) * 0.5f + hx);
        cz = std::clamp(meZ, (map.minZ + map.maxZ) * 0.5f - hz, (map.minZ + map.maxZ) * 0.5f + hz);
    }
    const float k = size / view;
    const ImVec2 mid = p0 + ImVec2(size * 0.5f, size * 0.5f);
    auto W2M = [&](float x, float z) { return mid + ImVec2((x - cx) * k, (z - cz) * k); };

    // Fond : image de l'ile (texture) ou ile stylisee
    const unsigned long long tex = demo ? 0 : NexusNet::GetTexture(map.imageUrl);
    dl->AddRectFilled(p0, p1, IM_COL32(24, 52, 86, 255));
    if (tex) dl->AddImage(static_cast<ImTextureID>(tex), W2M(map.minX, map.minZ), W2M(map.maxX, map.maxZ));
    else if (demo) {
        const ImVec2 a = W2M(map.minX, map.minZ);
        DrawDemoIsland(dl, a, std::max(spanX, spanZ) * k);
    }

    // Tempete : tout ce qui est hors du cercle, violet translucide ; cercle blanc avec halo
    const NexusNet::Circle zone = LiveZone(map, now);
    if (zone.valid) {
        const ImVec2 zc = W2M(zone.x, zone.z);
        const float r = std::max(0.f, zone.r * k), R = size * 2.f + std::abs(zc.x - p0.x) + std::abs(zc.y - p0.y);
        constexpr int seg = 72;
        for (int i = 0; i < seg; ++i) {
            const float a0 = i * 6.2831853f / seg, a1 = (i + 1) * 6.2831853f / seg;
            const ImVec2 d0(std::cos(a0), std::sin(a0)), d1(std::cos(a1), std::sin(a1));
            dl->AddQuadFilled(zc + d0 * r, zc + d0 * R, zc + d1 * R, zc + d1 * r, IM_COL32(110, 50, 200, 90));
        }
        dl->AddCircle(zc, r + 1.5f * u, IM_COL32(170, 120, 255, 120), seg, 3.f * u);
        dl->AddCircle(zc, r, IM_COL32(255, 255, 255, 240), seg, std::max(1.f, 1.6f * u));
    }
    if (s.nexusMapNextZone && map.next.valid && map.zoneState != "final") {
        const ImVec2 nc = W2M(map.next.x, map.next.z);
        const float r = map.next.r * k;
        constexpr int seg = 56;
        for (int i = 0; i < seg; i += 2) {
            const float a0 = i * 6.2831853f / seg, a1 = (i + 1) * 6.2831853f / seg;
            dl->AddLine(nc + ImVec2(std::cos(a0), std::sin(a0)) * r, nc + ImVec2(std::cos(a1), std::sin(a1)) * r,
                        IM_COL32(255, 255, 255, 190), std::max(1.f, 1.3f * u));
        }
    }

    // Lieux nommes : point + nom avec ombre
    if (s.nexusMapPlaces) {
        ImFont* f = bf;
        const float fs = 10.5f * u;
        for (const auto& pl : map.places) {
            const ImVec2 q = W2M(pl.x, pl.z);
            dl->AddCircleFilled(q, 2.2f * u, IM_COL32(255, 255, 255, 220));
            const ImVec2 ts = Measure(f, fs, pl.name.c_str());
            const ImVec2 tp = q + ImVec2(-ts.x * 0.5f, 3.f * u);
            dl->AddText(f, fs, tp + ImVec2(1.f, 1.f), IM_COL32(0, 0, 0, 190), pl.name.c_str());
            dl->AddText(f, fs, tp, IM_COL32(255, 255, 255, 240), pl.name.c_str());
        }
    }

    // Dirigeable : trajet en pointilles + position animee pendant le vol
    const std::string& st = p.match.state;
    const bool flightPhase = demo || st == "waiting" || st == "starting" || st == "flight" ||
                             (map.airEnd > 0 && now < map.airEnd);
    if (s.nexusMapAirship && map.airship && flightPhase) {
        const ImVec2 a = W2M(map.airFromX, map.airFromZ), b = W2M(map.airToX, map.airToZ);
        const ImU32 ac = IM_COL32(255, 214, 90, 235);
        constexpr int dashes = 28;
        for (int i = 0; i < dashes; i += 2)
            dl->AddLine(a + (b - a) * (i / float(dashes)), a + (b - a) * ((i + 1) / float(dashes)), ac, std::max(1.f, 1.6f * u));
        float t = -1.f;
        if (map.airEnd > map.airStart && map.airStart > 0) t = static_cast<float>((now - map.airStart) / double(map.airEnd - map.airStart));
        else if (demo) t = 0.35f;
        if (t >= 0.f && t <= 1.f) {
            const ImVec2 q = a + (b - a) * t;
            dl->AddCircleFilled(q, 5.f * u, IM_COL32(20, 18, 30, 230));
            dl->AddCircleFilled(q, 3.5f * u, ac);
        }
    }

    const float mu = big ? u * 1.7f : u;   // marqueurs plus gros sur la grande carte
    // Coequipiers : point de couleur + initiale (seulement si le serveur donne leur position)
    static const ImU32 kMateCol[4] = { IM_COL32(80, 200, 255, 255), IM_COL32(110, 230, 120, 255),
                                       IM_COL32(255, 150, 70, 255), IM_COL32(255, 110, 200, 255) };
    if (s.nexusMapAllies) {
        int i = 0;
        for (const auto& mt : p.match.teammates) {
            const ImU32 mc = kMateCol[i++ % 4];
            if (!mt.hasPos || !mt.alive) continue;
            ImVec2 q = W2M(mt.x, mt.z);
            q.x = std::clamp(q.x, p0.x + 5.f * mu, p1.x - 5.f * mu);
            q.y = std::clamp(q.y, p0.y + 5.f * mu, p1.y - 5.f * mu);
            dl->AddCircleFilled(q, 5.5f * mu, IM_COL32(15, 13, 25, 230));
            dl->AddCircleFilled(q, 4.f * mu, mt.down ? IM_COL32(255, 90, 90, 255) : mc);
            const char ini[2] = { mt.name.empty() ? '?' : static_cast<char>(std::toupper(static_cast<unsigned char>(mt.name[0]))), 0 };
            const ImVec2 ts = Measure(bf, 10.f * mu, ini);
            dl->AddText(bf, 10.f * mu, q + ImVec2(-ts.x * 0.5f, -14.f * mu) + ImVec2(1.f, 1.f), IM_COL32(0, 0, 0, 200), ini);
            dl->AddText(bf, 10.f * mu, q + ImVec2(-ts.x * 0.5f, -14.f * mu), mc, ini);
        }
    }

    // Moi : fleche a ma position
    if (s.nexusMapMe && haveMe) {
        ImVec2 q = W2M(meX, meZ);
        q.x = std::clamp(q.x, p0.x + 6.f, p1.x - 6.f);
        q.y = std::clamp(q.y, p0.y + 6.f, p1.y - 6.f);
        // yaw Minecraft : 0 = sud (+Z), 90 = ouest (-X)
        const float ry = meYaw * 3.14159265f / 180.f;
        const ImVec2 f(-std::sin(ry), std::cos(ry)), rt(-f.y, f.x);
        const float L = 8.f * mu;
        const ImVec2 tip = q + f * L, l = q - f * (L * 0.7f) + rt * (L * 0.65f), r = q - f * (L * 0.7f) - rt * (L * 0.65f), back = q - f * (L * 0.3f);
        dl->AddCircleFilled(q, L * 1.3f, AccentU(0.25f));
        dl->AddTriangleFilled(tip, l, back, IM_COL32_WHITE);
        dl->AddTriangleFilled(tip, back, r, IM_COL32_WHITE);
        dl->AddPolyline(std::array<ImVec2, 4>{ tip, l, back, r }.data(), 4, AccentU(1.f), ImDrawFlags_Closed, std::max(1.f, 1.3f * mu));
    }
    // Grande carte : quadrillage A-J / 1-10 et trajet en pointilles jusqu'a la prochaine zone
    if (big) {
        for (int i = 1; i < 10; ++i) {
            const float t = size * i / 10.f;
            dl->AddLine(ImVec2(p0.x + t, p0.y), ImVec2(p0.x + t, p1.y), IM_COL32(255, 255, 255, 28), 1.f);
            dl->AddLine(ImVec2(p0.x, p0.y + t), ImVec2(p1.x, p0.y + t), IM_COL32(255, 255, 255, 28), 1.f);
        }
        const NexusNet::Circle& tgt = map.next.valid ? map.next : map.current;
        if (haveMe && tgt.valid && p.match.meAlive) {
            const float dx = meX - tgt.x, dz = meZ - tgt.z, d = std::sqrt(dx * dx + dz * dz);
            if (d > tgt.r) {                                    // hors de la zone : chemin le plus court
                const float t = (d - tgt.r) / d;
                const ImVec2 a = W2M(meX, meZ), b = W2M(meX - dx * t, meZ - dz * t);
                const float len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
                const int n = std::max(2, static_cast<int>(len / (9.f * u)));
                for (int i = 0; i < n; i += 2)
                    dl->AddLine(a + (b - a) * (i / float(n)), a + (b - a) * (std::min(i + 1, n) / float(n)),
                                IM_COL32(255, 255, 255, 220), std::max(1.5f, 2.2f * u));
                dl->AddCircleFilled(b, 4.f * u, IM_COL32(255, 255, 255, 235));
            }
        }
    }
    // Niveau de zoom, coin bas-droit
    if (zoom > 1.01f) {
        char zt[16]; snprintf(zt, sizeof(zt), "x%.1f", zoom);
        for (char* ch = zt; *ch; ++ch) if (*ch == '.') *ch = ',';
        const ImVec2 ts = Measure(bf, 10.5f * u, zt);
        const ImVec2 zp = p1 - ts - ImVec2(9.f * u, 7.f * u);
        dl->AddRectFilled(zp - ImVec2(4.f * u, 2.f * u), zp + ts + ImVec2(4.f * u, 2.f * u), IM_COL32(15, 13, 25, 200), 4.f * u);
        dl->AddText(bf, 10.5f * u, zp, IM_COL32(255, 255, 255, 220), zt);
    }
    dl->PopClipRect();
    // Bordure de la carte
    dl->AddRect(p0 - ImVec2(1.f, 1.f), p1 + ImVec2(1.f, 1.f), Col(255, 255, 255, 0.22f), 3.f * u, 0, std::max(1.f, 1.f * u));

    if (big) RenderBigMapPanels(dl, p, map, p0, p1, u, now, right, rc, demo);

    // Infos sous la carte : petites tuiles (joueurs restants, equipe, kills, duree)
    if (!big) {
        const NexusNet::Match& m = p.match;
        struct I { char v[24]; const char* label; ImU32 col; };
        I it[4]; int n = 0;
        if (s.nexusMapInfoPlayers && m.alive >= 0 && m.total > 0) {
            I& t = it[n++]; snprintf(t.v, sizeof(t.v), "%d/%d", m.alive, m.total); t.label = "JOUEURS"; t.col = IM_COL32_WHITE;
        }
        if (s.nexusMapInfoTeam && !m.teammates.empty()) {
            int alive = m.meAlive ? 1 : 0;
            for (const auto& mt : m.teammates) alive += mt.alive ? 1 : 0;
            const int tot = 1 + static_cast<int>(m.teammates.size());
            I& t = it[n++]; snprintf(t.v, sizeof(t.v), "%d/%d", alive, tot); t.label = "ÉQUIPE";
            t.col = alive == tot ? Col(110, 230, 130, 1.f) : alive > 0 ? Col(255, 190, 90, 1.f) : Col(255, 110, 110, 1.f);
        }
        if (s.nexusMapInfoKills && m.kills >= 0) {
            I& t = it[n++]; snprintf(t.v, sizeof(t.v), "%d", m.kills); t.label = "KILLS"; t.col = m.kills > 0 ? Col(110, 230, 130, 1.f) : IM_COL32_WHITE;
        }
        if (s.nexusMapInfoTime && m.duration >= 0) {
            long long d = m.duration;
            if (m.state == "playing" && m.updated > 0) d += std::max(0LL, (long long)(now - m.updated));
            I& t = it[n++]; Clock(d, t.v, sizeof(t.v)); t.label = "DURÉE"; t.col = IM_COL32_WHITE;
        }
        float extra = 0.f;
        if (n) {
            const float gap = 5.f * u, th = 38.f * u, tw = (size - gap * (n - 1)) / n;
            const float ty = p1.y + 7.f * u;
            for (int i = 0; i < n; ++i) {
                const ImVec2 tp(p0.x + i * (tw + gap), ty);
                dl->AddRectFilled(tp, tp + ImVec2(tw, th), Col(255, 255, 255, 0.055f), 6.f * u);
                const ImVec2 vs = Measure(bf, 16.f * u, it[i].v), ls = Measure(bf, 9.5f * u, it[i].label);
                dl->AddText(bf, 16.f * u, tp + ImVec2((tw - vs.x) * 0.5f, 4.f * u), it[i].col, it[i].v);
                dl->AddText(bf, 9.5f * u, tp + ImVec2((tw - ls.x) * 0.5f, th - ls.y - 4.f * u), Col(255, 255, 255, 0.5f), it[i].label);
            }
            extra += 7.f * u + th;
        }
        if (extra > 0.f) ImGui::Dummy({ size, extra });
    }
    if (big) { ImGui::End(); return; }
    EndCard(c, s.nexusMapBgAlpha);
    HudKit::End();
}

// =====================================================================================
//  Suivi de la partie de Battle Royale (pour le chrono et le recap de fin de partie)
//  Tout vient de /player : debut de la partie (match.started), mort, place, kills.
// =====================================================================================
namespace {
    struct MatchTrack {
        std::string key;                 // serveur + debut : identifie une partie
        long long started = 0;
        bool active = false;             // une partie suivie (en cours ou terminee)
        bool done = false;               // elimine, vainqueur ou partie quittee
        bool win = false, left = false;
        int kills = -1, place = -1, total = -1, survival = 0;
        std::string mode, gameName;
        bool newBestSurvival = false, newBestWin = false;
        unsigned long long doneTick = 0;     // GetTickCount64 de la fin (pour le recap)
        unsigned long long lostTick = 0;     // partie plus visible dans l'API depuis...
    };
    MatchTrack g_track;

    void FinishTrack(MatchTrack& t, double endAt) {
        if (t.done) return;
        t.done = true;
        t.doneTick = GetTickCount64();
        t.survival = (int)std::max(0.0, endAt - (double)t.started);
        Settings& s = Config::GetSettings();
        if (t.survival > 0 && !t.left) {
            if (t.survival > s.nexusBestSurvival) { s.nexusBestSurvival = t.survival; t.newBestSurvival = true; }
            if (t.win && (s.nexusBestWin <= 0 || t.survival < s.nexusBestWin)) { s.nexusBestWin = t.survival; t.newBestWin = true; }
            if (t.newBestSurvival || t.newBestWin) Config::SaveSettings();
        }
    }

    // A appeler a chaque image par les modules qui en ont besoin (une seule mise a jour par image).
    const MatchTrack& TrackMatch() {
        static int frame = -1;
        if (frame == ImGui::GetFrameCount()) return g_track;
        frame = ImGui::GetFrameCount();
        MatchTrack& t = g_track;
        bool demo = false;
        const NexusNet::Player p = NexusNet::OnNexus() ? PlayerForMatch(false, demo) : NexusNet::Player{};
        const NexusNet::Match& m = p.match;
        const bool running = m.present && m.started > 0 &&
                             (m.state == "flight" || m.state == "playing" || m.state == "ended");
        if (running) {
            const std::string key = m.server + "#" + std::to_string(m.started);
            if (key != t.key) {
                // Nouvelle partie : la precedente, si elle etait encore suivie, est consideree quittee
                if (t.active && !t.done) { t.left = true; FinishTrack(t, NexusNet::ServerNow()); }
                t = MatchTrack{};
                t.key = key; t.started = m.started; t.active = true;
            }
            t.lostTick = 0;
            if (t.done) {
                // Apres ta mort, l'API peut encore donner ta place finale (ex. victoire de ton equipe)
                if (m.place > 0) { t.place = m.place; if (m.place == 1) t.win = true; }
                if (m.kills > t.kills) t.kills = m.kills;
                return t;
            }
            t.kills = m.kills; t.place = m.place; t.total = m.total; t.mode = m.mode; t.gameName = m.gameName;
            const bool dead = !m.meAlive || (m.place > 1);
            const bool won = m.place == 1 || (m.state == "ended" && m.meAlive);
            if (dead || won || m.state == "ended") {
                t.win = won && !dead;
                // Heure de la mort : celle de la reponse de l'API (au plus pres), sinon maintenant
                const double end = m.updated > m.started ? (double)m.updated : NexusNet::ServerNow();
                FinishTrack(t, end);
            }
        } else if (t.active && !t.done) {
            // Plus de partie dans l'API (retour au lobby, deconnexion) : quittee apres 6 s
            const unsigned long long now = GetTickCount64();
            if (!t.lostTick) t.lostTick = now;
            else if (now - t.lostTick > 6000) { t.left = true; FinishTrack(t, NexusNet::ServerNow() - 6.0); }
        }
        return t;
    }

    // "1:02:03" ou "12:34"
    const char* LongClock(long long sec, char* buf, size_t n) {
        sec = std::max(0LL, sec);
        if (sec >= 3600) snprintf(buf, n, "%lld:%02lld:%02lld", sec / 3600, sec / 60 % 60, sec % 60);
        else snprintf(buf, n, "%lld:%02lld", sec / 60, sec % 60);
        return buf;
    }
}

// =====================================================================================
//  Chronometre de partie Battle Royale : temps depuis le debut + records
// =====================================================================================
void Hud::RenderNexusTimer(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.nexusTimerEnabled) return;
    const MatchTrack& t = TrackMatch();
    long long secs = -1;
    bool frozen = false;
    if (t.active && !t.done) secs = (long long)(NexusNet::ServerNow() - (double)t.started);
    else if (t.active && t.done && GetTickCount64() - t.doneTick < 30000) { secs = t.survival; frozen = true; }
    if (secs < 0 && !edit) return;
    if (secs < 0) secs = 754;   // apercu

    const float u = s.nexusTimerScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##nexustimer", s.nexusTimerAnchor, s.nexusTimerMargin, s.nexusTimerHotbarY,
                               s.nexusTimerX, s.nexusTimerY, u, false, edit, s.nexusTimerBgAlpha)) { HudKit::End(); return; }
    ImFont* bf = Bold();
    char tbuf[24]; LongClock(secs, tbuf, sizeof(tbuf));
    const float bigFs = 28.f * u;
    const ImVec2 ts = Measure(bf, bigFs, tbuf);
    // Ligne des records
    char rec[96] = "";
    if (s.nexusTimerShowBest) {
        char a[24], b[24];
        if (s.nexusBestSurvival > 0 && s.nexusBestWin > 0)
            snprintf(rec, sizeof(rec), "Record %s  \xC2\xB7  Top 1 en %s", LongClock(s.nexusBestSurvival, a, sizeof(a)), LongClock(s.nexusBestWin, b, sizeof(b)));
        else if (s.nexusBestSurvival > 0)
            snprintf(rec, sizeof(rec), "Record de survie %s", LongClock(s.nexusBestSurvival, a, sizeof(a)));
        else if (edit)
            snprintf(rec, sizeof(rec), "Record 18:42  \xC2\xB7  Top 1 en 16:05");
    }
    const float recW = rec[0] ? Measure(ImGui::GetFont(), 12.5f * u, rec).x : 0.f;
    Card c = BeginCard(std::max({ 150.f * u, ts.x, recW }), u);
    float y = BrandRow(c, c.o, frozen ? "SURVIE" : "CHRONO BR") + 2.f * u;
    // Record battu en direct : le chrono passe en dore
    const bool beating = !frozen && s.nexusBestSurvival > 0 && secs > s.nexusBestSurvival;
    const ImU32 col = (frozen && (t.newBestSurvival || t.newBestWin)) || beating ? Col(255, 214, 90, 1.f) : IM_COL32_WHITE;
    Text(c.dl, bf, bigFs, c.o + ImVec2(0, y), col, tbuf);
    y += ts.y + 2.f * u;
    if (rec[0]) {
        Text(c.dl, ImGui::GetFont(), 12.5f * u, c.o + ImVec2(0, y), Col(255, 255, 255, 0.55f), rec);
        y += 16.f * u;
    }
    ImGui::Dummy({ c.w, y });
    EndCard(c, s.nexusTimerBgAlpha);
    HudKit::End();
}

// =====================================================================================
//  Recap de fin de partie : place, kills, temps de survie, records battus
// =====================================================================================
void Hud::RenderNexusRecap(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.nexusRecapEnabled) return;
    MatchTrack t = TrackMatch();
    const unsigned long long showMs = (unsigned long long)std::clamp(s.nexusRecapSeconds, 3, 60) * 1000ULL;
    const bool showing = t.active && t.done && GetTickCount64() - t.doneTick < showMs;
    if (!showing) {
        if (!edit) return;
        t = MatchTrack{}; t.active = t.done = true; t.place = 3; t.total = 50; t.kills = 6; t.survival = 1012;
        t.mode = "solo"; t.gameName = "Battle Royale"; t.newBestSurvival = true;
    }

    const float u = s.nexusRecapScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##nexusrecap", s.nexusRecapAnchor, s.nexusRecapMargin, s.nexusRecapHotbarY,
                               s.nexusRecapX, s.nexusRecapY, u, false, edit, s.nexusRecapBgAlpha)) { HudKit::End(); return; }
    Card c = BeginCard(300.f * u, u);
    ImDrawList* dl = c.dl;
    const ImVec2 p0 = c.o;
    ImFont* bf = Bold();
    float y = BrandRow(c, p0, "FIN DE PARTIE", t.mode.empty() ? nullptr : ModeName(t.mode)) + 6.f * u;

    // Titre
    char title[64];
    if (t.win)                         snprintf(title, sizeof(title), "VICTOIRE ROYALE !");
    else if (t.left && t.place <= 0)   snprintf(title, sizeof(title), "Partie quitt\xC3\xA9" "e");
    else if (t.place > 0)              snprintf(title, sizeof(title), "%d%s place", t.place, t.place == 1 ? "re" : "e");
    else                               snprintf(title, sizeof(title), "\xC3\x89limin\xC3\xA9");
    const ImU32 tc = t.win ? Col(255, 214, 90, 1.f) : IM_COL32_WHITE;
    Text(dl, bf, 24.f * u, p0 + ImVec2(0, y), tc, title);
    if (!t.win && t.place > 0 && t.total > 0) {
        const float tw = Measure(bf, 24.f * u, title).x;
        char sub[24]; snprintf(sub, sizeof(sub), "sur %d", t.total);
        Text(dl, ImGui::GetFont(), 14.f * u, p0 + ImVec2(tw + 6.f * u, y + 9.f * u), Col(255, 255, 255, 0.55f), sub);
    }
    y += 34.f * u;

    // Tuiles : place, kills, survie
    {
        const float gap = 6.f * u, th = 50.f * u, tw = (c.w - 2.f * gap) / 3.f;
        char pl[16], k[16], sv[24];
        if (t.place > 0) snprintf(pl, sizeof(pl), "#%d", t.place); else snprintf(pl, sizeof(pl), t.win ? "#1" : "-");
        if (t.kills >= 0) snprintf(k, sizeof(k), "%d", t.kills); else snprintf(k, sizeof(k), "-");
        LongClock(t.survival, sv, sizeof(sv));
        Tile(dl, p0 + ImVec2(0, y), { tw, th }, u, pl, "", "PLACE", t.win || (t.place > 0 && t.place <= 10) ? Col(255, 214, 90, 1.f) : IM_COL32_WHITE);
        Tile(dl, p0 + ImVec2(tw + gap, y), { tw, th }, u, k, "", "KILLS", t.kills > 0 ? Col(110, 230, 130, 1.f) : IM_COL32_WHITE);
        Tile(dl, p0 + ImVec2(2.f * (tw + gap), y), { tw, th }, u, sv, "", "SURVIE", IM_COL32_WHITE);
        y += th + 6.f * u;
    }

    // Records battus
    if (t.newBestSurvival || t.newBestWin) {
        const char* msg = t.newBestWin ? "Nouveau record : victoire la plus rapide !" : "Nouveau record de survie !";
        const ImVec2 tp = p0 + ImVec2(0, y);
        const float th = 26.f * u;
        dl->AddRectFilled(tp, tp + ImVec2(c.w, th), Col(255, 200, 60, 0.20f), 7.f * u);
        const ImVec2 ts = Measure(bf, 13.5f * u, msg);
        Text(dl, bf, 13.5f * u, tp + ImVec2((c.w - ts.x) * 0.5f, (th - ts.y) * 0.5f), Col(255, 214, 90, 1.f), msg);
        y += th + 6.f * u;
    }
    // Barre de temps restant avant disparition
    if (showing) {
        const float k = 1.f - (float)(GetTickCount64() - t.doneTick) / (float)showMs;
        Bar(dl, p0 + ImVec2(0, y), c.w, 3.f * u, k, AccentU(0.8f));
        y += 9.f * u;
    }
    ImGui::Dummy({ c.w, std::max(0.f, y - 6.f * u) });
    EndCard(c, s.nexusRecapBgAlpha);
    HudKit::End();
}

// =====================================================================================
//  Parties Nexus : parties qui se remplissent (a rejoindre) et parties en cours (/matches)
// =====================================================================================
namespace {
    // Ordre : la partie qui va commencer, puis celles qui se remplissent (les plus pleines
    // d'abord), puis celles en cours.
    int GameRank(const NexusNet::LiveMatch& m) {
        if (m.state == "starting") return 0;
        if (m.state == "waiting") return 1;
        return 2;
    }

    void CheckGamesAlert(const NexusNet::MatchList& l) {
        static std::map<std::string, bool> alerted;   // serveur -> deja signale pour ce remplissage
        static unsigned long long lastToast = 0;
        for (const auto& m : l.matches) {
            const bool filling = m.Open() && m.waiting >= 2;
            bool& was = alerted[m.server];
            if (filling && !was) {
                was = true;
                const unsigned long long now = GetTickCount64();
                if (now - lastToast < 30000) continue;
                lastToast = now;
                char buf[160];
                if (m.max > 0) snprintf(buf, sizeof(buf), "Nexus Network : une partie de %s (%s) se remplit, %d/%d joueurs",
                                         m.gameName.c_str(), ModeName(m.mode), m.waiting, m.max);
                else snprintf(buf, sizeof(buf), "Nexus Network : une partie de %s (%s) se remplit", m.gameName.c_str(), ModeName(m.mode));
                Hud::Toast(buf, false);
            } else if (!m.Open()) {
                was = false;   // partie lancee : la prochaine du meme serveur sera signalee
            }
        }
    }
}

void Hud::RenderNexusGames(bool edit) {
    Settings& s = Config::GetSettings();
    if (!Visible(s.nexusGamesEnabled, edit)) return;
    if (!edit && s.nexusGamesHideInMatch) {
        const MatchTrack& t = TrackMatch();
        if (t.active && !t.done) return;
    }
    NexusNet::MatchList l = NexusNet::GetMatches(10000);
    if (!edit && l.state == NexusNet::State::Ok && s.nexusGamesAlert) CheckGamesAlert(l);
    if (edit && (l.state != NexusNet::State::Ok || l.matches.empty())) {
        l.state = NexusNet::State::Ok; l.matches.clear();
        NexusNet::LiveMatch a; a.server = "br-1"; a.gameName = "Battle Royale"; a.mode = "solo"; a.state = "waiting"; a.waiting = 18; a.max = 50;
        NexusNet::LiveMatch b; b.server = "br-2"; b.gameName = "Battle Royale"; b.mode = "duo"; b.state = "playing"; b.alive = 23; b.total = 48; b.duration = 312;
        l.matches = { a, b };
    }
    if (!edit && (l.state != NexusNet::State::Ok)) return;
    std::vector<NexusNet::LiveMatch> list = l.matches;
    std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        const int ra = GameRank(a), rb = GameRank(b);
        if (ra != rb) return ra < rb;
        return a.waiting > b.waiting;
    });
    if ((int)list.size() > std::clamp(s.nexusGamesMax, 1, 8)) list.resize(std::clamp(s.nexusGamesMax, 1, 8));

    const float u = s.nexusGamesScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##nexusgames", s.nexusGamesAnchor, s.nexusGamesMargin, s.nexusGamesHotbarY,
                               s.nexusGamesX, s.nexusGamesY, u, false, edit, s.nexusGamesBgAlpha)) { HudKit::End(); return; }
    Card c = BeginCard(236.f * u, u);
    ImDrawList* dl = c.dl;
    const ImVec2 p0 = c.o;
    ImFont* bf = Bold();
    float y = BrandRow(c, p0, "PARTIES NEXUS") + 6.f * u;
    if (list.empty()) {
        y += CardMessage(c, p0 + ImVec2(0, y), "Aucune partie ouverte pour l'instant");
    }
    for (const auto& m : list) {
        const ImVec2 tp = p0 + ImVec2(0, y);
        const float th = 42.f * u;
        const bool open = m.Open();
        dl->AddRectFilled(tp, tp + ImVec2(c.w, th), Col(255, 255, 255, 0.055f), 7.f * u);
        const ImU32 side = m.state == "starting" ? Col(110, 230, 130, 1.f) : open ? AccentU(1.f) : Col(255, 120, 120, 0.9f);
        dl->AddRectFilled(tp, tp + ImVec2(3.f * u, th), side, 7.f * u, ImDrawFlags_RoundCornersLeft);
        Text(dl, bf, 14.f * u, tp + ImVec2(12.f * u, 5.f * u), IM_COL32_WHITE, m.gameName.empty() ? "Partie" : m.gameName.c_str());
        if (!m.mode.empty()) {
            const char* mode = ModeName(m.mode);
            const float w = Measure(bf, 11.f * u, mode).x + 12.f * u;
            Pill(dl, tp + ImVec2(c.w - w - 6.f * u, 5.f * u), u, mode, AccentU(0.28f), AccentU(1.f));
        }
        char line[64];
        if (m.state == "starting")      snprintf(line, sizeof(line), "D\xC3\xA9marre maintenant !");
        else if (open && m.max > 0)     snprintf(line, sizeof(line), "En attente \xC2\xB7 %d/%d joueurs", std::max(0, m.waiting), m.max);
        else if (open)                  snprintf(line, sizeof(line), "En attente de joueurs");
        else if (m.state == "flight")   snprintf(line, sizeof(line), "Dirigeable \xC2\xB7 %d joueurs", std::max(0, m.total));
        else if (m.alive >= 0) {
            char d[16]; Clock(m.duration, d, sizeof(d));
            if (m.duration >= 0) snprintf(line, sizeof(line), "En cours \xC2\xB7 %d en vie \xC2\xB7 %s", m.alive, d);
            else snprintf(line, sizeof(line), "En cours \xC2\xB7 %d en vie", m.alive);
        } else snprintf(line, sizeof(line), "En cours");
        Text(dl, ImGui::GetFont(), 12.5f * u, tp + ImVec2(12.f * u, 23.f * u), Col(255, 255, 255, 0.6f), line);
        if (open && m.max > 0)
            Bar(dl, tp + ImVec2(12.f * u, th - 5.f * u), c.w - 24.f * u, 2.5f * u, std::max(0, m.waiting) / (float)m.max, side);
        y += th + 5.f * u;
    }
    ImGui::Dummy({ c.w, std::max(0.f, y - 5.f * u) });
    EndCard(c, s.nexusGamesBgAlpha);
    HudKit::End();
}
