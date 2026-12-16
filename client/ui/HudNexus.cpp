// Panneaux HUD de Nexus Network (nexusmcbe.net) : stats du joueur, partie de Battle Royale en
// direct et carte de l'ile avec la zone. Tout vient de l'API publique du serveur (NexusNet),
// sauf la fleche "moi" de la carte : ta propre position, lue comme le module Coordonnees.
// L'API ne donne jamais la position ni l'equipement des autres joueurs.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "Ui.h"
#include "HudKit.h"
#include "core/Config.h"
#include "modules/NexusNet.h"
#include <imgui.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
    constexpr unsigned kStatsRefreshMs = 60000;   // stats : changent en fin de partie
    constexpr unsigned kLiveRefreshMs  = 5000;    // partie en cours : l'API se met a jour toutes les 5 s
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
        m.state = "playing"; m.mode = "solo"; m.alive = 17; m.total = 24; m.max = 24;
        m.duration = 412; m.zoneState = "closing"; m.zonePhase = 3; m.zoneSeconds = 38; m.kills = 4;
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

    // "libelle ..... valeur" avec une colonne de valeurs alignee
    void Row(const char* label, float col, const ImVec4& valueCol, const char* fmt, ...) {
        ImGui::TextColored(kDim, "%s", label);
        ImGui::SameLine(col);
        char buf[128];
        va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
        ImGui::TextColored(valueCol, "%s", buf);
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

    // Etat de chargement / erreur. true si un message a ete affiche.
    bool StatusLine(const NexusNet::Player& p, const std::string& name) {
        if (name.empty())                                  { ImGui::TextColored(kDim, "Indique ton pseudo dans le menu (Nexus Network)"); return true; }
        switch (p.state) {
            case NexusNet::State::None:
            case NexusNet::State::Loading:     ImGui::TextColored(kDim, "Chargement..."); return true;
            case NexusNet::State::NotFound:    ImGui::TextColored(kDim, "%s : jamais venu sur Nexus Network", name.c_str()); return true;
            case NexusNet::State::RateLimited: ImGui::TextColored(kDim, "API saturée, nouvel essai bientôt"); return true;
            case NexusNet::State::Error:       ImGui::TextColored(kDim, "API de Nexus Network injoignable"); return true;
            case NexusNet::State::Ok:          return false;
        }
        return false;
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

    // Texte de la zone ("Zone 3 : se referme (0:38)") + couleur.
    void ZoneText(const std::string& state, int phase, long long left, char* buf, size_t n, ImVec4& col) {
        char t[16]; Clock(left, t, sizeof(t));
        char ph[24] = "";
        if (phase > 0) snprintf(ph, sizeof(ph), " %d", phase);
        col = kWhite;
        if (state == "pending")      snprintf(buf, n, "Zone : pas encore active");
        else if (state == "waiting") { if (left >= 0) snprintf(buf, n, "Zone%s : se referme dans %s", ph, t); else snprintf(buf, n, "Zone%s : stable", ph); }
        else if (state == "closing") { col = kWarn; if (left >= 0) snprintf(buf, n, "Zone%s : se referme (%s)", ph, t); else snprintf(buf, n, "Zone%s : se referme", ph); }
        else if (state == "final")   { col = kBad; snprintf(buf, n, "Zone finale"); }
        else                         snprintf(buf, n, "%s", state.c_str());
    }
}

// =====================================================================================
//  Stats Nexus Network : grade, niveau et stats Battle Royale
// =====================================================================================
void Hud::RenderNexusStats(bool edit) {
    Settings& s = Config::GetSettings();
    if (!Visible(s.nexusStatsEnabled, edit)) return;
    const std::string name = NexusNet::MyName();
    NexusNet::Player p = name.empty() ? NexusNet::Player{} : NexusNet::GetPlayer(name, kStatsRefreshMs);
    if (edit && p.state != NexusNet::State::Ok) p = DemoPlayer();

    const float scale = s.nexusStatsScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##nexusstats", s.nexusStatsAnchor, s.nexusStatsMargin, s.nexusStatsHotbarY,
                               s.nexusStatsX, s.nexusStatsY, scale, true, edit, s.nexusStatsBgAlpha)) { HudKit::End(); return; }

    const bool ok = p.state == NexusNet::State::Ok;
    // En-tete : tete du skin + "NEXUS NETWORK" + grade / niveau
    const float lh = ImGui::GetTextLineHeight();
    if (s.nexusShowHead && ok) {
        const float hs = lh * 2.f + ImGui::GetStyle().ItemSpacing.y;
        const ImVec2 hp = ImGui::GetCursorScreenPos();
        DrawHead(ImGui::GetWindowDrawList(), NexusNet::GetImage(p.headUrl), hp, hs);
        ImGui::Dummy({ hs, hs });
        ImGui::SameLine(0.f, 6.f * scale);
    }
    ImGui::BeginGroup();
    ImGui::TextColored(Ui::AccentColor(), "NEXUS NETWORK");
    if (ok) {
        ImGui::TextColored(kWhite, "%s", p.name.c_str());
        if (s.nexusShowLevel) {
            if (!p.rank.empty()) { ImGui::SameLine(0.f, 5.f * scale); ImGui::TextColored(Ui::AccentColor(), "[%s]", p.rank.c_str()); }
            if (p.level >= 0)    { ImGui::SameLine(0.f, 5.f * scale); ImGui::TextColored(kDim, "niv. %d", p.level); }
        }
    }
    ImGui::EndGroup();

    if (!StatusLine(p, name)) {
        const NexusNet::BrStats& b = p.br;
        if (!b.present || b.played <= 0) {
            ImGui::TextColored(kDim, "Aucune partie de Battle Royale");
        } else {
            const float col = ImGui::CalcTextSize("Victoires").x + ImGui::GetCursorPosX() + 10.f * scale;
            char a[32], d[16];
            if (s.nexusShowWins && b.wins >= 0) {
                if (b.winRate >= 0.f) Row("Victoires", col, kWhite, "%s  (%s %%)", Thousands(b.wins, a, sizeof(a)), Dec(b.winRate, 1, d, sizeof(d)));
                else                  Row("Victoires", col, kWhite, "%s", Thousands(b.wins, a, sizeof(a)));
            }
            if (s.nexusShowKills && b.kills >= 0) {
                if (b.killsPerGame >= 0.f) Row("Kills", col, b.killsPerGame >= 1.f ? kGood : kWhite, "%s  (%s / partie)", Thousands(b.kills, a, sizeof(a)), Dec(b.killsPerGame, 2, d, sizeof(d)));
                else                       Row("Kills", col, kWhite, "%s", Thousands(b.kills, a, sizeof(a)));
            }
            if (s.nexusShowTop10 && b.top10 >= 0)  Row("Top 10", col, kWhite, "%s", Thousands(b.top10, a, sizeof(a)));
            if (s.nexusShowPlayed && b.played >= 0) Row("Parties", col, kWhite, "%s", Thousands(b.played, a, sizeof(a)));
        }
    }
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

    const float scale = s.nexusMatchScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##nexusmatch", s.nexusMatchAnchor, s.nexusMatchMargin, s.nexusMatchHotbarY,
                               s.nexusMatchX, s.nexusMatchY, scale, true, edit, s.nexusMatchBgAlpha)) { HudKit::End(); return; }

    ImGui::TextColored(Ui::AccentColor(), "%s", m.gameName.empty() ? "BATTLE ROYALE" : m.gameName.c_str());
    if (!m.mode.empty()) { ImGui::SameLine(0.f, 6.f * scale); ImGui::TextColored(kDim, "%s", ModeName(m.mode)); }

    const float col = ImGui::CalcTextSize("En vie").x + ImGui::GetCursorPosX() + 10.f * scale;
    char a[16];
    if (m.state == "waiting") {
        const int n = m.waiting >= 0 ? m.waiting : m.total;
        if (m.max > 0) ImGui::TextColored(kWhite, "En attente de joueurs  %d / %d", std::max(0, n), m.max);
        else           ImGui::TextColored(kWhite, "En attente de joueurs");
    } else if (m.state == "starting") {
        ImGui::TextColored(kWhite, "La partie va commencer");
    } else if (m.state == "flight") {
        ImGui::TextColored(kWhite, "Dans le dirigeable : saute quand tu veux");
    } else if (m.state == "ended") {
        ImGui::TextColored(kDim, "Partie terminée");
    }

    if (m.state == "flight" || m.state == "playing" || m.state == "ended") {
        if (m.alive >= 0 && m.total > 0) Row("En vie", col, kWhite, "%d / %d", m.alive, m.total);
        if (s.nexusMatchZone && !m.zoneState.empty() && m.state != "ended") {
            char z[96]; ImVec4 zc;
            ZoneText(m.zoneState, m.zonePhase, ZoneLeft(m), z, sizeof(z), zc);
            ImGui::TextColored(zc, "%s", z);
        }
        if (s.nexusMatchKills && m.kills >= 0) Row("Kills", col, m.kills > 0 ? kGood : kWhite, "%d", m.kills);
        if (s.nexusMatchTime && m.duration >= 0) {
            long long d = m.duration;
            if (m.state == "playing" && m.updated > 0) d += std::max(0LL, (long long)(NexusNet::ServerNow() - m.updated));
            Row("Durée", col, kWhite, "%s", Clock(d, a, sizeof(a)));
        }
    }
    if (!m.meAlive || m.place > 0) {
        if (m.place == 1)    ImGui::TextColored(kGood, "Victoire !");
        else if (m.place > 0) ImGui::TextColored(kDim, "Éliminé : %de place", m.place);
        else                  ImGui::TextColored(kDim, "Éliminé");
    }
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
        dl->AddRectFilled(p0, p0 + ImVec2(size, size), IM_COL32(38, 84, 128, 255));
        const ImVec2 c = p0 + ImVec2(size * 0.5f, size * 0.5f);
        ImVec2 pts[24];
        for (int i = 0; i < 24; ++i) {
            const float a = i / 24.f * 6.2831853f;
            const float r = size * (0.40f + 0.05f * std::sin(a * 3.f) + 0.03f * std::cos(a * 5.f));
            pts[i] = c + ImVec2(std::cos(a) * r, std::sin(a) * r);
        }
        dl->AddConvexPolyFilled(pts, 24, IM_COL32(214, 196, 140, 255));   // plage
        for (ImVec2& q : pts) q = c + (q - c) * 0.9f;
        dl->AddConvexPolyFilled(pts, 24, IM_COL32(86, 140, 70, 255));     // herbe
        dl->AddCircleFilled(c + ImVec2(size * 0.12f, -size * 0.10f), size * 0.1f, IM_COL32(110, 110, 105, 255), 12);
    }
}

void Hud::RenderNexusMap(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.nexusMapEnabled) return;
    if (!edit && !NexusNet::OnNexus()) return;
    bool demo = false;
    const NexusNet::Player p = PlayerForMatch(edit, demo);
    const bool inBr = p.state == NexusNet::State::Ok && p.match.present && p.match.game == "battle-royale";
    if (!demo && !inBr) return;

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

    const float scale = s.nexusMapScale * HudKit::ResFactor();
    if (!HudKit::BeginAnchored("##nexusmap", s.nexusMapAnchor, s.nexusMapMargin, s.nexusMapHotbarY,
                               s.nexusMapX, s.nexusMapY, scale, true, edit, s.nexusMapBgAlpha)) { HudKit::End(); return; }

    const float size = std::clamp(s.nexusMapSize, 120.f, 480.f) * scale;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1 = p0 + ImVec2(size, size);
    ImGui::Dummy({ size, size });
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(p0, p1, true);

    // Monde -> carte : X vers la droite, Z vers le bas (le nord en haut, comme la mini-map).
    const float spanX = map.maxX - map.minX, spanZ = map.maxZ - map.minZ;
    const float span = std::max(spanX, spanZ);
    const float k = size / span;
    const ImVec2 off = p0 + ImVec2((span - spanX) * 0.5f * k, (span - spanZ) * 0.5f * k);
    auto W2M = [&](float x, float z) { return off + ImVec2((x - map.minX) * k, (z - map.minZ) * k); };

    // Fond : image de l'ile (texture du jeu) ou ile stylisee
    const unsigned long long tex = demo ? 0 : NexusNet::GetTexture(map.imageUrl);
    if (tex) dl->AddImage(static_cast<ImTextureID>(tex), W2M(map.minX, map.minZ), W2M(map.maxX, map.maxZ));
    else if (demo) DrawDemoIsland(dl, p0, size);
    else dl->AddRectFilled(p0, p1, IM_COL32(30, 40, 52, 255));

    // Lieux nommes
    if (s.nexusMapPlaces) {
        ImFont* f = ImGui::GetFont();
        const float fs = ImGui::GetFontSize() * 0.72f;
        for (const auto& pl : map.places) {
            const ImVec2 q = W2M(pl.x, pl.z);
            const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.f, pl.name.c_str());
            const ImVec2 tp = q - ImVec2(ts.x * 0.5f, ts.y * 0.5f);
            dl->AddText(f, fs, tp + ImVec2(1.f, 1.f), IM_COL32(0, 0, 0, 200), pl.name.c_str());
            dl->AddText(f, fs, tp, IM_COL32(255, 255, 255, 235), pl.name.c_str());
        }
    }

    const double now = NexusNet::ServerNow();
    const NexusNet::Circle zone = LiveZone(map, now);
    if (zone.valid) {
        // Tempete : tout ce qui est hors du cercle, en violet translucide
        const ImVec2 c = W2M(zone.x, zone.z);
        const float r = std::max(0.f, zone.r * k), R = size * 1.5f + std::abs(c.x - p0.x) + std::abs(c.y - p0.y);
        const ImU32 storm = IM_COL32(120, 60, 200, 70);
        constexpr int seg = 64;
        for (int i = 0; i < seg; ++i) {
            const float a0 = i * 6.2831853f / seg, a1 = (i + 1) * 6.2831853f / seg;
            const ImVec2 d0(std::cos(a0), std::sin(a0)), d1(std::cos(a1), std::sin(a1));
            dl->AddQuadFilled(c + d0 * r, c + d0 * R, c + d1 * R, c + d1 * r, storm);
        }
        dl->AddCircle(c, r, IM_COL32(255, 255, 255, 230), seg, std::max(1.f, 1.5f * scale));
    }
    if (s.nexusMapNextZone && map.next.valid && map.zoneState != "final") {
        // Prochain cercle en pointilles
        const ImVec2 c = W2M(map.next.x, map.next.z);
        const float r = map.next.r * k;
        constexpr int seg = 48;
        for (int i = 0; i < seg; i += 2) {
            const float a0 = i * 6.2831853f / seg, a1 = (i + 1) * 6.2831853f / seg;
            dl->AddLine(c + ImVec2(std::cos(a0), std::sin(a0)) * r, c + ImVec2(std::cos(a1), std::sin(a1)) * r,
                        IM_COL32(255, 255, 255, 200), std::max(1.f, 1.2f * scale));
        }
    }

    // Dirigeable : trajet en pointilles + position animee pendant le vol
    const std::string& st = p.match.state;
    const bool flightPhase = demo || st == "waiting" || st == "starting" || st == "flight" ||
                             (map.airEnd > 0 && now < map.airEnd);
    if (s.nexusMapAirship && map.airship && flightPhase) {
        const ImVec2 a = W2M(map.airFromX, map.airFromZ), b = W2M(map.airToX, map.airToZ);
        const ImU32 ac = IM_COL32(255, 214, 90, 230);
        constexpr int dashes = 24;
        for (int i = 0; i < dashes; i += 2)
            dl->AddLine(a + (b - a) * (i / float(dashes)), a + (b - a) * ((i + 1) / float(dashes)), ac, std::max(1.f, 1.5f * scale));
        float t = -1.f;
        if (map.airEnd > map.airStart && map.airStart > 0) t = static_cast<float>((now - map.airStart) / double(map.airEnd - map.airStart));
        else if (demo) t = 0.35f;
        if (t >= 0.f && t <= 1.f) {
            const ImVec2 q = a + (b - a) * t;
            dl->AddCircleFilled(q, 4.f * scale, ac);
            dl->AddCircle(q, 4.f * scale, IM_COL32(0, 0, 0, 200), 0, 1.f);
        }
    }

    // Moi : fleche a ma position (ma propre position, comme le module Coordonnees)
    if (s.nexusMapMe) {
        float ex = 0.f, ey = 0.f, ez = 0.f, pitch = 0.f, yaw = 0.f;
        bool have = !demo && HudKit::Camera(ex, ey, ez, pitch, yaw);
        if (demo) { ex = 60.f; ez = 60.f; yaw = 200.f; have = true; }
        if (have) {
            ImVec2 q = W2M(ex, ez);
            q.x = std::clamp(q.x, p0.x + 4.f, p1.x - 4.f);
            q.y = std::clamp(q.y, p0.y + 4.f, p1.y - 4.f);
            // yaw Minecraft : 0 = sud (+Z), 90 = ouest (-X)
            const float ry = yaw * 3.14159265f / 180.f;
            const ImVec2 f(-std::sin(ry), std::cos(ry)), rt(-f.y, f.x);
            const float L = 7.f * scale;
            const ImVec2 tip = q + f * L, l = q - f * (L * 0.6f) + rt * (L * 0.6f), r = q - f * (L * 0.6f) - rt * (L * 0.6f);
            dl->AddTriangleFilled(tip, l, r, IM_COL32(255, 255, 255, 255));
            dl->AddTriangle(tip, l, r, IM_COL32(0, 0, 0, 220), 1.2f);
        }
    }
    dl->PopClipRect();
    dl->AddRect(p0, p1, U32(Ui::AccentColor(0.8f)), 3.f * scale, 0, std::max(1.f, 1.2f * scale));

    // Ligne sous la carte : zone + chrono
    const std::string zs = !map.zoneState.empty() ? map.zoneState : p.match.zoneState;
    if (!zs.empty()) {
        long long left = ZoneLeft(p.match);
        if (map.zoneState == "closing" && map.stormEnd > 0) left = std::max(0LL, (long long)(map.stormEnd - now));
        char z[96]; ImVec4 zc;
        ZoneText(zs, map.zonePhase > 0 ? map.zonePhase : p.match.zonePhase, left, z, sizeof(z), zc);
        ImGui::TextColored(zc, "%s", z);
    }
    HudKit::End();
}
