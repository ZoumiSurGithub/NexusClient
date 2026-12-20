#include "Ui.h"
#include "Credits.h"
#include "core/Config.h"
#include "modules/Network.h"
#include "game/Game.h"
#include "game/IconCache.h"
#include "game/ItemRender.h"
#include "modules/Stats.h"
#include "modules/Zoom.h"
#include "modules/Screenshot.h"
#include "modules/FpsBoost.h"
#include "modules/NexusNet.h"
#include <windows.h>
#include <imgui.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cfloat>
#include <unordered_map>

namespace {
    bool g_dragging = false;       // un element du HUD est deplace cette image

    // Camera (position/cap) mise en cache PAR IMAGE : la boussole et la mini-map la demandent
    // toutes les deux chaque frame -> une seule lecture memoire au lieu de deux.
    bool GetCamera(float& ex, float& ey, float& ez, float& pitch, float& yaw) {
        static int s_frame = -1; static bool s_ok = false;
        static float s_ex, s_ey, s_ez, s_pitch, s_yaw;
        const int f = ImGui::GetFrameCount();
        if (f != s_frame) { s_ok = Game::LocalPlayerCamera(s_ex, s_ey, s_ez, s_pitch, s_yaw); s_frame = f; }
        ex = s_ex; ey = s_ey; ez = s_ez; pitch = s_pitch; yaw = s_yaw;
        return s_ok;
    }

    // Compensation de resolution : les HUD sont dimensionnes en pixels, donc a haute resolution
    // ils paraissent plus petits (et inversement). On multiplie l'echelle par la hauteur d'ecran
    // rapportee a une reference 1080p, afin que les HUD gardent la MEME taille relative partout.
    float ResFactor() {
        const float h = ImGui::GetIO().DisplaySize.y;
        return h > 1.f ? h / 1080.f : 1.f;
    }

    const char* kLabels[Game::SlotCount] = { "Casque", "Plastron", "Jambières", "Bottes", "Main" };

    ImVec4 Lerp(const ImVec4& a, const ImVec4& b, float t) {
        return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t };
    }

    // rouge (0 %) -> orange (50 %) -> vert (100 %)
    ImVec4 DurabilityColor(float ratio) {
        const ImVec4 red(0.95f, 0.25f, 0.25f, 1.f), orange(1.f, 0.70f, 0.15f, 1.f), green(0.35f, 0.90f, 0.40f, 1.f);
        ratio = std::clamp(ratio, 0.f, 1.f);
        return ratio < 0.5f ? Lerp(red, orange, ratio * 2.f) : Lerp(orange, green, (ratio - 0.5f) * 2.f);
    }

    void FormatValue(const Game::ItemInfo& it, int mode, char* buf, size_t size) {
        if (!it.present)        { snprintf(buf, size, "vide"); return; }
        if (it.maxDamage <= 0)  { snprintf(buf, size, "-"); return; }
        const int pct = static_cast<int>(it.Ratio() * 100.f + 0.5f);
        switch (mode) {
            case 0:  snprintf(buf, size, "%d/%d", it.Durability(), it.maxDamage); break;
            case 1:  snprintf(buf, size, "%d%%", pct); break;
            default: snprintf(buf, size, "%d/%d (%d%%)", it.Durability(), it.maxDamage, pct); break;
        }
    }

    void DrawBar(float ratio, ImVec4 color, float width, float height) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float y = p.y + (ImGui::GetTextLineHeight() - height) * 0.5f;
        dl->AddRectFilled({ p.x, y }, { p.x + width, y + height }, IM_COL32(0, 0, 0, 160), height * 0.5f);
        if (ratio > 0.f)
            dl->AddRectFilled({ p.x, y }, { p.x + width * std::clamp(ratio, 0.f, 1.f), y + height },
                              ImGui::ColorConvertFloat4ToU32(color), height * 0.5f);
        ImGui::Dummy({ width, ImGui::GetTextLineHeight() });
    }

    // Placeholder d'icone pour l'apercu (menu) : petit carre teinte diamant + losange.
    // Apercu (hors-partie) : silhouette de la piece d'armure correspondante, pour que le HUD
    // d'apercu ressemble au vrai (casque / plastron / jambieres / bottes / objet en main).
    void DrawIconPlaceholder(float size, float scale, int slot = -1) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 o = ImGui::GetCursorScreenPos();
        const float s = size;
        auto X = [&](float fx) { return o.x + fx * s; };
        auto Y = [&](float fy) { return o.y + fy * s; };
        const ImU32 body = IM_COL32(150, 160, 175, 255);   // metal
        const ImU32 hi   = IM_COL32(205, 214, 226, 255);   // reflet clair
        const ImU32 edge = IM_COL32(60, 66, 78, 255);      // contour sombre
        const float rr = 3.f * scale;

        auto box = [&](float x0, float y0, float x1, float y1, float rad) {
            dl->AddRectFilled({ X(x0), Y(y0) }, { X(x1), Y(y1) }, body, rad);
            dl->AddRectFilled({ X(x0), Y(y0) }, { X(x1), Y(y0 + (y1 - y0) * 0.4f) }, hi, rad);
            dl->AddRect({ X(x0), Y(y0) }, { X(x1), Y(y1) }, edge, rad, 0, 1.3f * scale);
        };

        switch (slot) {
            case Game::Helmet:   // dome + visiere
                box(0.22f, 0.16f, 0.78f, 0.62f, s * 0.14f);
                dl->AddRectFilled({ X(0.30f), Y(0.44f) }, { X(0.70f), Y(0.56f) }, edge, rr);  // fente
                box(0.18f, 0.60f, 0.82f, 0.74f, rr);                                          // bord inferieur
                break;
            case Game::Chestplate:   // torse + epaules
                box(0.16f, 0.20f, 0.84f, 0.34f, rr);                 // epaules
                box(0.24f, 0.30f, 0.76f, 0.80f, s * 0.08f);          // torse
                dl->AddLine({ X(0.5f), Y(0.34f) }, { X(0.5f), Y(0.78f) }, edge, 1.2f * scale);
                break;
            case Game::Leggings:   // ceinture + deux jambes
                box(0.22f, 0.18f, 0.78f, 0.32f, rr);                 // ceinture
                box(0.24f, 0.30f, 0.46f, 0.82f, rr);                 // jambe gauche
                box(0.54f, 0.30f, 0.76f, 0.82f, rr);                 // jambe droite
                break;
            case Game::Boots:   // deux bottes (forme en L)
                box(0.20f, 0.30f, 0.44f, 0.64f, rr); box(0.20f, 0.60f, 0.52f, 0.78f, rr);
                box(0.56f, 0.30f, 0.80f, 0.64f, rr); box(0.56f, 0.60f, 0.88f, 0.78f, rr);
                break;
            case Game::Held: {  // epee generique
                dl->AddLine({ X(0.30f), Y(0.74f) }, { X(0.70f), Y(0.26f) }, hi, 4.f * scale);   // lame
                dl->AddLine({ X(0.28f), Y(0.66f) }, { X(0.40f), Y(0.78f) }, body, 5.f * scale);  // garde
                dl->AddCircleFilled({ X(0.26f), Y(0.76f) }, 2.4f * scale, edge);                 // pommeau
                break;
            }
            default: {          // generique : losange
                const ImVec2 c = { X(0.5f), Y(0.5f) }; const float d = s * 0.22f;
                dl->AddQuadFilled({ c.x, c.y - d }, { c.x + d, c.y }, { c.x, c.y + d }, { c.x - d, c.y }, hi);
                dl->AddRect({ X(0.2f), Y(0.2f) }, { X(0.8f), Y(0.8f) }, edge, rr, 0, 1.3f * scale);
                break;
            }
        }
        ImGui::Dummy({ size, size });
    }

    // Apercu (hors partie) : la VRAIE icone de l'objet, lue dans les fichiers du jeu et
    // redessinee pixel par pixel (meme taille que le rendu du jeu en partie : le sprite
    // 16x16 remplit la case). Sans texture trouvee : silhouette dessinee a la main.
    const char* kPreviewIcons[Game::SlotCount] = {
        "diamond_helmet", "diamond_chestplate", "diamond_leggings", "diamond_boots", "diamond_sword"
    };
    void DrawPreviewIcon(float size, float scale, int slot) {
        const IconPixels* ic = (slot >= 0 && slot < Game::SlotCount) ? IconPixelsFor(kPreviewIcons[slot]) : nullptr;
        if (!ic) { DrawIconPlaceholder(size, scale, slot); return; }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 o = ImGui::GetCursorScreenPos();
        const float px = size / float((std::max)(ic->w, ic->h));
        const float alpha = ImGui::GetStyle().Alpha;   // suit l'opacite du HUD
        for (int y = 0; y < ic->h; ++y) {
            int x = 0;
            while (x < ic->w) {
                const unsigned int c = ic->rgba[size_t(y) * ic->w + x];
                int run = 1;   // pixels identiques consecutifs -> un seul rectangle
                while (x + run < ic->w && ic->rgba[size_t(y) * ic->w + x + run] == c) ++run;
                const unsigned int a = (c >> IM_COL32_A_SHIFT) & 0xFF;
                if (a > 0) {
                    const unsigned int a2 = static_cast<unsigned int>(a * alpha + 0.5f);
                    const ImU32 col = (c & ~IM_COL32_A_MASK) | (a2 << IM_COL32_A_SHIFT);
                    // arrondi au pixel ecran : pas de fines lignes entre les pixels du sprite
                    const float x0 = floorf(o.x + x * px + 0.5f), x1 = floorf(o.x + (x + run) * px + 0.5f);
                    const float y0 = floorf(o.y + y * px + 0.5f), y1 = floorf(o.y + (y + 1) * px + 0.5f);
                    dl->AddRectFilled({ x0, y0 }, { x1, y1 }, col);
                }
                x += run;
            }
        }
        ImGui::Dummy({ size, size });
    }

    // Facon Minecraft, par-dessus l'icone (comme dans l'inventaire du jeu) : barre de durabilite
    // en bas de la case (13x2 pixels de sprite, fond noir + remplissage colore) des que l'objet
    // est abime, et quantite en bas a droite (blanc avec ombre). p = coin haut-gauche de l'icone.
    void DrawMcOverlay(ImVec2 p, float iconPx, bool bar, float ratio, ImVec4 color, const char* count) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float u = iconPx / 16.f;   // un pixel du sprite
        const float a = ImGui::GetStyle().Alpha;
        if (bar) {
            const float x0 = floorf(p.x + 2.f * u + 0.5f), x1 = floorf(p.x + 15.f * u + 0.5f);
            const float y0 = floorf(p.y + 13.f * u + 0.5f), ym = floorf(p.y + 14.f * u + 0.5f), y1 = floorf(p.y + 15.f * u + 0.5f);
            dl->AddRectFilled({ x0, y0 }, { x1, y1 }, IM_COL32(0, 0, 0, (int)(255 * a)));
            const float w = floorf((x1 - x0) * std::clamp(ratio, 0.f, 1.f) + 0.5f);
            if (w >= 1.f) {
                ImVec4 c = color; c.w *= a;
                dl->AddRectFilled({ x0, y0 }, { x0 + w, ym }, ImGui::ColorConvertFloat4ToU32(c));
            }
        }
        if (count && count[0]) {
            const ImVec2 ts = ImGui::CalcTextSize(count);
            const ImVec2 tp = { floorf(p.x + iconPx - ts.x + 1.f * u), floorf(p.y + iconPx - ts.y + 1.f * u) };
            const float o = (std::max)(1.f, floorf(u * 0.8f));
            dl->AddText({ tp.x + o, tp.y + o }, IM_COL32(62, 62, 62, (int)(255 * a)), count);   // ombre facon MC
            dl->AddText(tp, IM_COL32(255, 255, 255, (int)(255 * a)), count);
        }
    }

    // Texte a contour colore (valeur de durabilite sous / a cote de l'icone), avance le curseur.
    void OutlinedColorText(const char* txt, ImVec4 col) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float o = (std::max)(1.f, ImGui::GetFontSize() * 0.07f);
        const float a = ImGui::GetStyle().Alpha;
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                if (dx || dy) dl->AddText({ p.x + dx * o, p.y + dy * o }, IM_COL32(0, 0, 0, (int)(200 * a)), txt);
        col.w *= a;
        dl->AddText(p, ImGui::ColorConvertFloat4ToU32(col), txt);
        ImGui::Dummy(ImGui::CalcTextSize(txt));
    }

    // Durabilite compacte : une pilule arrondie, remplissage anime, valeur integree.
    // ratio = remplissage (deja lisse) ; pulse 0..1 pour l'effet "bas" ; value optionnel.
    void DrawDuraPill(float ratio, ImVec4 color, float width, float height,
                      const char* value, bool low, float pulse) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float r  = height * 0.5f;
        const ImVec2 a = p, b = { p.x + width, p.y + height };

        // fond de la pilule
        dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 150), r);

        // remplissage anime (+ eclat pulsant quand la durabilite est basse)
        ImVec4 c = color;
        if (low) { const float k = 0.5f * pulse; c.x += (1.f - c.x) * k; c.y += (1.f - c.y) * k; c.z += (1.f - c.z) * k; }
        const float w = width * std::clamp(ratio, 0.f, 1.f);
        if (w > 1.f) {
            dl->AddRectFilled(a, { p.x + w, b.y }, ImGui::ColorConvertFloat4ToU32(c), r);
            // liseret clair en haut pour le relief
            dl->AddRectFilled({ a.x + r * 0.4f, a.y + height * 0.18f },
                              { p.x + w - r * 0.4f, a.y + height * 0.42f }, IM_COL32(255, 255, 255, 40), height * 0.2f);
        }

        // valeur integree a droite, dans la pilule : contour sombre pour rester
        // lisible sur n'importe quelle couleur de remplissage.
        if (value && value[0]) {
            const ImVec2 ts = ImGui::CalcTextSize(value);
            const ImVec2 tp = { b.x - ts.x - r * 0.9f, p.y + (height - ts.y) * 0.5f };
            const float o = (std::max)(1.f, height * 0.07f);
            const ImU32 outline = IM_COL32(0, 0, 0, 230);
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    if (dx || dy) dl->AddText({ tp.x + dx * o, tp.y + dy * o }, outline, value);
            dl->AddText(tp, IM_COL32(255, 255, 255, 255), value);
        }
        ImGui::Dummy({ width, height });
    }

    // Texte blanc a contour noir (lisible sur n'importe quel fond), avance le curseur.
    void OutlinedText(const char* txt) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float o = std::max(1.f, ImGui::GetFontSize() * 0.08f);
        const ImU32 outline = IM_COL32(0, 0, 0, 230);
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                if (dx || dy) dl->AddText({ p.x + dx * o, p.y + dy * o }, outline, txt);
        dl->AddText(p, IM_COL32(255, 255, 255, 255), txt);
        ImGui::Dummy(ImGui::CalcTextSize(txt));
    }

    // Largeur totale d'une ligne de statistique (pour le centrage).
    float StatLineWidth(int value, const char* label, const char* secondary, float scale) {
        char num[16]; snprintf(num, sizeof(num), "%d", value);
        float w = ImGui::CalcTextSize(num).x + 4.f * scale + ImGui::CalcTextSize(label).x;
        if (secondary && secondary[0]) w += 8.f * scale + ImGui::CalcTextSize(secondary).x;
        return w;
    }

    // Affichage commun d'une statistique : grand nombre (accent si actif) + libelle,
    // + une valeur secondaire discrete optionnelle. Utilise par CPS et Combo (meme rendu).
    // centerWidth > 0 : centre la ligne dans cette largeur.
    void DrawStat(int value, bool active, const char* label, const char* secondary, float scale, float centerWidth = 0.f) {
        if (centerWidth > 0.f) {
            const float off = (centerWidth - StatLineWidth(value, label, secondary, scale)) * 0.5f;
            if (off > 0.f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + off);
        }
        const ImVec4 a_ = Ui::AccentColor(); const float a[3] = { a_.x, a_.y, a_.z };
        ImGui::TextColored(active ? ImVec4(a[0], a[1], a[2], 1.f) : ImVec4(0.6f, 0.6f, 0.6f, 1.f), "%d", value);
        ImGui::SameLine(0.f, 4.f * scale);
        ImGui::TextUnformatted(label);
        if (secondary && secondary[0]) {
            ImGui::SameLine(0.f, 8.f * scale);
            ImGui::TextDisabled("%s", secondary);
        }
    }

    // ---- Systeme de position HUD partage (ancres 1..6, hotbar 7/8, position libre 0) --------
    // anchor : 0 libre, 1..6 coins/bords, 7 gauche hotbar, 8 droite hotbar.
    // margin : marge du bord (1..6) OU ecart horizontal a la hotbar (7/8).
    // hotbarRaise : hauteur depuis le bas pour les positions hotbar.
    // Place la fenetre suivante ; renvoie true si en position libre. L'apercu se met a jour en
    // continu pour les positions ancrees (on ne laisse "Appearing" qu'en position libre).
    // mx = decalage horizontal SIGNE (negatif = gauche, positif = droite) applique a la position
    // de base de l'ancre. my = marge verticale (ecart depuis le bord haut/bas).
    // Derniere taille connue de chaque fenetre de HUD (memorisee apres Begin). Sert a resoudre
    // le pivot et a borner la position AVANT Begin : une fenetre placee entierement hors ecran
    // peut faire court-circuiter Begin (il renvoie false), donc tout clamp post-Begin serait
    // ignore. On clampe donc en amont, ici.
    std::unordered_map<std::string, ImVec2> g_hudSize;

    // Borne un coin haut-gauche pour que la fenetre (taille sz) reste entierement a l'ecran.
    // 'pad' est une marge de securite appliquee UNIQUEMENT au bord extreme (droite/bas) : les
    // HUD a contenu variable (CPS, FPS...) grandissent vers la droite/bas quand un chiffre
    // s'ajoute, et comme on clampe avec la taille de l'image precedente, le fond deborderait
    // d'un cran le temps d'une image. Le pad absorbe cette croissance sans decaler les positions
    // normales (il n'agit que lorsque la fenetre est deja collee au bord).
    ImVec2 ClampTopLeft(ImVec2 tl, ImVec2 sz, ImVec2 disp, float pad) {
        const float maxX = (std::max)(0.f, disp.x - sz.x - pad);
        const float maxY = (std::max)(0.f, disp.y - sz.y - pad);
        tl.x = tl.x < 0.f ? 0.f : (tl.x > maxX ? maxX : tl.x);
        tl.y = tl.y < 0.f ? 0.f : (tl.y > maxY ? maxY : tl.y);
        return tl;
    }

    bool HudPlaceNext(const char* id, int anchor, float mx, float my, float x, float y, bool edit, float pad) {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const bool hotbar = (anchor == 7 || anchor == 8);
        const bool freePos = !hotbar && (anchor <= 0 || anchor > 8);
        const ImGuiCond cond = (edit && freePos) ? ImGuiCond_Appearing : ImGuiCond_Always;

        // Taille connue a l'image precedente (0 si la fenetre n'a pas encore ete dessinee).
        ImVec2 sz(0.f, 0.f);
        auto it = g_hudSize.find(id);
        if (it != g_hudSize.end()) sz = it->second;

        // On resout le pivot nous-memes -> coin haut-gauche, puis on borne a l'ecran.
        ImVec2 tl;
        if (hotbar) {
            const float half = 91.f / ItemRender::GuiScaleFrac();   // demi-largeur de la hotbar (px)
            const float cx = display.x * 0.5f, by = display.y - my;
            if (anchor == 7) tl = ImVec2(cx - half + mx - sz.x, by - sz.y);   // base droite (pivot 1,1)
            else             tl = ImVec2(cx + half + mx,        by - sz.y);   // base gauche (pivot 0,1)
        } else if (freePos) {
            tl = ImVec2(x, y);
        } else {
            const int a = anchor - 1, col = a % 3, row = a / 3;
            const float baseX = (col == 0) ? 0.f : (col == 1) ? display.x * 0.5f : display.x;
            const float ax = baseX + mx, ay = (row == 0) ? my : display.y - my;
            tl = ImVec2(ax - col * 0.5f * sz.x, ay - (row == 0 ? 0.f : sz.y));
        }
        tl = ClampTopLeft(tl, sz, display, pad);      // jamais hors ecran, quelles que soient les marges
        ImGui::SetNextWindowPos(tl, cond, ImVec2(0.f, 0.f));
        return freePos;
    }

    // Empeche la fenetre HUD de sortir de l'ecran : on borne sa position pour qu'elle reste
    // entierement visible, quelles que soient l'ancre et les marges choisies.
    void HudClampToScreen() {
        const ImVec2 disp = ImGui::GetIO().DisplaySize;
        const ImVec2 ws = ImGui::GetWindowSize();
        const ImVec2 wp = ImGui::GetWindowPos();
        const float maxX = (std::max)(0.f, disp.x - ws.x);
        const float maxY = (std::max)(0.f, disp.y - ws.y);
        const float nx = wp.x < 0.f ? 0.f : (wp.x > maxX ? maxX : wp.x);
        const float ny = wp.y < 0.f ? 0.f : (wp.y > maxY ? maxY : wp.y);
        if (nx != wp.x || ny != wp.y) ImGui::SetWindowPos(ImVec2(nx, ny));
    }

    // Clic (sans glisser) sur un element du HUD en edition -> le menu ouvre ses reglages.
    std::string g_pressId;      // fenetre de HUD sous la souris au moment de l'appui
    std::string g_clickedId;    // fenetre cliquee, en attente d'etre lue par le menu
    std::string g_hoverId;      // fenetre survolee (pour l'info-bulle) et depuis quand
    double      g_hoverSince = 0.0;

    // Glisser une fenetre de HUD en edition -> position libre, et memorise sa position.
    // Un simple clic (relache sans avoir bouge) demande au menu d'afficher ses options.
    void HudDragToFree(const char* id, int* anchor, float& x, float& y, bool edit) {
        if (!edit) return;
        const bool hovered = ImGui::IsWindowHovered();
        if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            g_dragging = true; if (anchor) *anchor = 0;
        }
        if (!anchor || *anchor == 0) { const ImVec2 p = ImGui::GetWindowPos(); x = p.x; y = p.y; }

        const ImGuiIO& io = ImGui::GetIO();
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g_pressId = id;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && g_pressId == id) {
            const float th = io.MouseDragThreshold;
            if (hovered && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < th * th) g_clickedId = id;
            g_pressId.clear();
        }
        // Info-bulle apres un court survol (pas pendant un deplacement).
        if (hovered && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (g_hoverId != id) { g_hoverId = id; g_hoverSince = ImGui::GetTime(); }
            else if (ImGui::GetTime() - g_hoverSince > 0.6)
                ImGui::SetTooltip("Clic : réglages   ·   Glisser : déplacer");
        } else if (g_hoverId == id) {
            g_hoverId.clear();
        }
    }

    // Positionne et ouvre un element de HUD (ancres + hotbar, aperçu live). Utilise par FPS, CPS, Zoom.
    bool BeginHudAnchored(const char* id, int& anchor, float mx, float my, float& x, float& y,
                          float scale, bool background, bool edit, float bgAlpha) {
        const bool freePos = HudPlaceNext(id, anchor, mx, my, x, y, edit, 10.f * scale);
        Settings& s = Config::GetSettings();
        // 'bgAlpha' est l'opacite (0..1) qui agit UNIQUEMENT sur le fond et la bordure : le texte
        // et les icones restent pleinement opaques (donc le HUD reste toujours visible/deplacable,
        // meme a 0 %). Aucun plancher en edition -> l'APERCU suit exactement le slider (apercu = jeu).
        const float opacity = bgAlpha;
        // Fond : discret et proportionnel a l'opacite pour les modules a fond. Pour les modules
        // SANS fond, un leger reperage en edition (independant de l'opacite) pour les positionner.
        const float bg = background ? (0.25f * opacity) : (edit ? 0.3f : 0.f);
        const float borderA = background ? (0.9f * opacity) : (edit ? 0.5f : 0.f);
        ImGui::SetNextWindowBgAlpha(bg);

        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                 ImGuiWindowFlags_NoNav;
        if (!edit) flags |= ImGuiWindowFlags_NoInputs;
        if (!edit && !freePos) flags |= ImGuiWindowFlags_NoMove;   // en jeu : ancre fixe ; en edition : deplacable

        const float borderPx = background ? (std::max)(1.f, 1.5f * scale) : (edit ? 1.f : 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.f * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, borderPx);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 8.f * scale, 4.f * scale });
        ImGui::PushStyleColor(ImGuiCol_Border, Ui::AccentColor(borderA));
        const bool open = ImGui::Begin(id, nullptr, flags);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
        if (open) {
            ImGui::SetWindowFontScale(scale);
            g_hudSize[id] = ImGui::GetWindowSize();   // pour borner la position a l'image suivante
            HudClampToScreen();
            HudDragToFree(id, &anchor, x, y, edit);
        }
        return open;
    }

    bool BeginHudWindow(const char* id, float& x, float& y, bool edit, float bgAlpha,
                        bool showBorder = true, int* anchor = nullptr, float mx = 10.f, float my = 10.f,
                        float opacity = 1.f) {
        const bool freePos = HudPlaceNext(id, anchor ? *anchor : 0, mx, my, x, y, edit, 10.f * Config::GetSettings().scale);
        // L'opacite agit UNIQUEMENT sur le fond et la bordure (texte/icones restent pleins, donc
        // toujours visibles). Aucun plancher -> l'apercu suit exactement le slider.
        // bgAlpha = base du fond (0 en mode icone, ou l'overlay le dessine), multipliee par l'opacite.
        ImGui::SetNextWindowBgAlpha(bgAlpha * opacity);

        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                 ImGuiWindowFlags_NoNav;
        if (!edit) flags |= ImGuiWindowFlags_NoInputs;
        if (!edit && !freePos) flags |= ImGuiWindowFlags_NoMove;

        const float scale = Config::GetSettings().scale * ResFactor();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.f * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, showBorder ? 1.5f * scale : 0.f);
        const ImVec4 ac_ = Ui::AccentColor(); const float ac[3] = { ac_.x, ac_.y, ac_.z };
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(ac[0], ac[1], ac[2], 0.9f * opacity));
        const bool open = ImGui::Begin(id, nullptr, flags);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        if (open) { g_hudSize[id] = ImGui::GetWindowSize(); HudClampToScreen(); HudDragToFree(id, anchor, x, y, edit); }
        return open;
    }

    // Termine une fenetre de HUD ouverte par BeginHud*. (Wrapper conserve pour uniformite.)
    void HudEnd() { ImGui::End(); }
}

bool Hud::IsDragging() { return g_dragging; }
void Hud::ResetDrag() { g_dragging = false; }   // appele en debut d'image
std::string Hud::TakeClicked() { std::string r; r.swap(g_clickedId); return r; }

void Hud::RenderArmor(bool edit) {
    Settings& s = Config::GetSettings();
    // Echelle compensee par la resolution (taille constante quelle que soit la definition).
    const float armScale = Config::GetSettings().scale * ResFactor();
    ItemRender::ClearIcons();   // repart d'une file vide chaque image (avant tout retour)
    if (!s.armorEnabled) return;

    Game::Snapshot snap = Game::Read();
    bool preview = false;
    if (!snap.inGame) {
        if (!edit) return;          // dans les menus du jeu : rien a afficher
        snap = Game::Demo();        // menu ouvert hors partie : apercu pour placer le HUD
        preview = true;
    }

    // En jeu (hors edition/apercu/demo) : si aucune piece d'armure n'est portee (et pas
    // d'objet en main a afficher), on n'affiche pas du tout le panneau -> HUD plus propre.
    if (!preview && !snap.demo && !edit) {
        bool any = false;
        for (int k = 0; k < Game::SlotCount; ++k) {
            const Game::ItemInfo& itk = snap.items[k];
            if (k == Game::Held) { if (s.showHeldItem && itk.present) any = true; }
            else if (itk.present) any = true;
        }
        if (!any) return;
    }

    // En mode icone, les icones sont dessinees par le jeu SOUS l'overlay : le fond
    // est donc lui aussi dessine par le jeu (meme rendu en partie ET en apercu),
    // et la fenetre ImGui reste transparente.
    const bool gameBg = ItemRender::Active();   // panneau dessine par le jeu (icone ET texte)
    // Base du fond (constante, identique en edition et en jeu pour que l'apercu corresponde) ;
    // l'opacite (s.armorBgAlpha) la multiplie dans BeginHudWindow.
    const float winBg = gameBg ? 0.f : 0.25f;   // 0 en mode icone (le jeu dessine le fond)
    // Si le jeu dessine le fond+bordure, pas de bordure ImGui (evite la double bordure).
    if (!BeginHudWindow("##armor", s.armorX, s.armorY, edit, winBg, !gameBg, &s.armorAnchor, s.armorMargin, s.armorHotbarY, s.armorBgAlpha)) { HudEnd(); return; }
    ImGui::SetWindowFontScale(armScale);

    // Mode demo seulement : en apercu (menu ouvert hors partie), pas de titre, pour que
    // le panneau ait exactement la taille et l'allure qu'il aura en partie.
    if (snap.demo && !preview)
    {
        const ImVec4 ac_ = Ui::AccentColor(); const float ac[3] = { ac_.x, ac_.y, ac_.z };
        ImGui::TextColored(ImVec4(ac[0], ac[1], ac[2], 1.f), "DÉMO");
    }

    const float lineH0 = ImGui::GetTextLineHeight();
    const float barW   = 52.f * armScale;
    const float barH   = lineH0 + 4.f * armScale;        // pilule compacte (valeur integree)

    // Largeur de la colonne de gauche en mode texte = plus long nom affiche (aligne
    // les pilules et evite qu'elles chevauchent le texte).
    float labelW = 0.f;
    for (int k = 0; k < Game::SlotCount; ++k) {
        const Game::ItemInfo& itk = snap.items[k];
        if (k == Game::Held) { if (!s.showHeldItem || !itk.present) continue; }
        else if (!itk.present) continue;
        const char* lk = (itk.present && itk.name[0]) ? itk.name : kLabels[k];
        labelW = (std::max)(labelW, ImGui::CalcTextSize(lk).x);
    }
    labelW += 10.f * armScale;

    // Animations : remplissage lisse par piece + pulsation pour les pieces basses.
    const float dt    = ImGui::GetIO().DeltaTime;
    const bool  noFx  = FpsBoost::ReducedFx();   // Boost FPS : ni pulsation ni remplissage anime
    const float pulse = noFx ? 0.f : 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 9.4248f);   // ~1.5 Hz
    static float animR[Game::SlotCount];
    static bool  animInit = false;
    if (!animInit) { for (int k = 0; k < Game::SlotCount; ++k) animR[k] = 0.f; animInit = true; }
    bool first = true;

    for (int i = 0; i < Game::SlotCount; ++i) {
        const Game::ItemInfo& it = snap.items[i];
        if (i == Game::Held) {
            if (!s.showHeldItem || !it.present) continue;   // tout objet en main, meme sans durabilite
        } else if (!it.present) {
            continue;                 // slot d'armure vide : jamais affiche
        }

        const float ratio = it.Ratio();
        const bool hasDura = it.present && it.maxDamage > 0;
        const bool low = hasDura && ratio * 100.f < float(s.lowThreshold);
        // remplissage lisse vers la valeur cible
        const float target = hasDura ? ratio : 0.f;
        if (noFx) animR[i] = target;
        else      animR[i] += (target - animR[i]) * (1.f - expf(-dt * 10.f));
        const ImVec4 color = it.present ? DurabilityColor(animR[i]) : ImVec4(0.6f, 0.6f, 0.6f, 1.f);

        // Libelle = nom reel de l'objet (ex. "Casque en diamant") sinon libelle generique.
        const char* lbl = (it.present && it.name[0]) ? it.name : kLabels[i];

        // Objet en main : on affiche TOUJOURS le compte (total du meme item dans l'inventaire),
        // meme s'il n'y en a qu'un. Pour l'armure, le compte ne s'affiche que s'il depasse 1.
        // Exception : un objet a durabilite (epee, outil) n'est jamais empile -> "x1" n'apprend
        // rien et encombre, on ne l'affiche qu'au-dela de 1.
        const bool held = (i == Game::Held);
        const bool showCount = it.count > 1 || (held && it.count >= 1 && it.maxDamage <= 0);
        char value[48];       // texte de la pilule (durabilite) OU compteur seul si pas de dura
        char countStr[16];    // compteur affiche A COTE de la pilule quand il y a une durabilite
        countStr[0] = '\0';
        if (it.present && it.maxDamage > 0) {
            FormatValue(it, s.valueMode, value, sizeof(value));
            // Le compteur n'est PAS integre a la pilule (il deborderait et serait rogne par le
            // bord de la fenetre) : on le garde a part pour le dessiner a cote, dans la mise en page.
            if (showCount) snprintf(countStr, sizeof(countStr), "x%d", it.count);
        } else if (it.present && showCount) {
            snprintf(value, sizeof(value), "x%d", it.count);
        } else {
            value[0] = '\0';
        }

        // Mode icone : on reserve l'emplacement (Dummy) et on transmet la position
        // + le pointeur d'item a ItemRender, qui dessine la vraie texture via le jeu.
        // Sinon (ou apercu) : le nom en texte.
        const bool canIcon = s.armorDisplayMode == 1 && it.present && !preview && !snap.demo && ItemRender::Active();
        // Apercu (menu, pas de joueur) : pas d'ItemStack a rendre -> vraie icone lue dans le jeu.
        const bool previewIcon = s.armorDisplayMode == 1 && it.present && (preview || snap.demo);
        const float iconPx = 42.f * armScale;
        auto drawLabelOrIcon = [&]() {
            if (canIcon) {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                void* raw = (i == Game::Held) ? Game::HeldStack() : Game::ArmorStack(i);
                ItemRender::QueueIcon(raw, p.x, p.y, iconPx);
                ImGui::Dummy(ImVec2(iconPx, iconPx));
            } else if (previewIcon) {
                DrawPreviewIcon(iconPx, armScale, i);
            } else {
                ImGui::TextUnformatted(lbl);
            }
        };

        const float x0 = ImGui::GetCursorPosX();
        if (canIcon || previewIcon) {
            // Mode icone, facon Minecraft : barre de durabilite et quantite SUR l'icone (comme
            // dans l'inventaire), et seulement la valeur en texte, sans pilule.
            const ImVec4 txtCol = low ? Lerp(color, ImVec4(1.f, 1.f, 1.f, 1.f), 0.5f * pulse) : color;
            const char* mcCount = countStr[0] ? countStr + 1 : (hasDura ? "" : value + (value[0] == 'x' ? 1 : 0));
            const bool  bar = hasDura && it.damage > 0;
            const float textW = hasDura ? ImGui::CalcTextSize(value).x : 0.f;
            if (s.layout == 1) {                 // horizontal : icone, valeur centree dessous
                if (!first) ImGui::SameLine(0.f, 10.f * armScale);
                const float colW = (std::max)(iconPx, textW);
                const float cx0  = ImGui::GetCursorPosX();
                ImGui::BeginGroup();
                ImGui::SetCursorPosX(cx0 + (colW - iconPx) * 0.5f);
                const ImVec2 ip = ImGui::GetCursorScreenPos();
                drawLabelOrIcon();
                DrawMcOverlay(ip, iconPx, bar, animR[i], color, mcCount);
                if (hasDura) {
                    ImGui::SetCursorPosX(cx0 + (colW - textW) * 0.5f);
                    OutlinedColorText(value, txtCol);
                }
                ImGui::EndGroup();
            } else {                             // vertical : icone a gauche, valeur a droite
                const float y0 = ImGui::GetCursorPosY();
                ImGui::SetCursorPos(ImVec2(x0, y0));
                const ImVec2 ip = ImGui::GetCursorScreenPos();
                drawLabelOrIcon();
                DrawMcOverlay(ip, iconPx, bar, animR[i], color, mcCount);
                if (hasDura) {
                    ImGui::SetCursorPos(ImVec2(x0 + iconPx + 6.f * armScale, y0 + (iconPx - lineH0) * 0.5f));
                    OutlinedColorText(value, txtCol);
                }
                ImGui::SetCursorPos(ImVec2(x0, y0 + iconPx + 2.f * armScale));
            }
        } else if (s.layout == 1) {              // horizontal : une colonne par piece (elements centres)
            if (!first) ImGui::SameLine(0.f, 14.f * armScale);
            const bool  iconElem = canIcon || previewIcon;
            const float topW = iconElem ? iconPx : ImGui::CalcTextSize(lbl).x;
            const float countW = countStr[0] ? (4.f * armScale + ImGui::CalcTextSize(countStr).x) : 0.f;
            const float botW = hasDura ? (barW + countW) : (value[0] ? ImGui::CalcTextSize(value).x : 0.f);
            const float colW = (std::max)(topW, botW);
            const float cx0  = ImGui::GetCursorPosX();
            ImGui::BeginGroup();
            ImGui::SetCursorPosX(cx0 + (colW - topW) * 0.5f);      // element du haut centre
            drawLabelOrIcon();
            if (hasDura) {
                ImGui::SetCursorPosX(cx0 + (colW - botW) * 0.5f);  // pilule (+ compteur) centree sous le nom
                DrawDuraPill(animR[i], color, barW, barH, value, low, pulse);
                if (countStr[0]) {                                 // compteur a droite de la pilule, centre vertical
                    ImGui::SameLine(0.f, 4.f * armScale);
                    const float cy = ImGui::GetCursorPosY();
                    ImGui::SetCursorPosY(cy + (barH - ImGui::GetTextLineHeight()) * 0.5f);
                    OutlinedText(countStr);
                }
            } else if (value[0]) {
                ImGui::SetCursorPosX(cx0 + (colW - botW) * 0.5f);  // valeur centree
                OutlinedText(value);
            }
            ImGui::EndGroup();
        } else {                                 // vertical : une ligne par piece (icone/libelle a gauche, valeur a droite)
            const bool  iconElem = canIcon || previewIcon;               // element gauche = icone/placeholder
            const float elemH  = iconElem ? iconPx : lineH0;             // hauteur de l'element gauche
            const float rowH   = iconElem ? iconPx : (std::max)(lineH0, barH);
            const float y0     = ImGui::GetCursorPosY();

            // colonne gauche : icone ou libelle, centree verticalement dans la ligne
            ImGui::SetCursorPos(ImVec2(x0, y0 + (rowH - elemH) * 0.5f));
            drawLabelOrIcon();

            // colonne droite : pilule de durabilite (ou compteur), alignee pour toutes les
            // lignes (meme x) et centree verticalement sur la ligne.
            const float colW = iconElem ? (iconPx + 8.f * armScale)
                                        : (std::max)(labelW, iconPx + 8.f * armScale);
            // Centre optique de l'icone : le sprite MC occupe surtout le centre de sa boite,
            // on aligne donc la valeur sur ce centre (petit decalage pour les icones).
            const float centerY = y0 + rowH * 0.5f + (iconElem ? 1.5f * armScale : 0.f);
            if (hasDura) {
                ImGui::SetCursorPos(ImVec2(x0 + colW, centerY - barH * 0.5f));
                DrawDuraPill(animR[i], color, barW, barH, value, low, pulse);
                if (countStr[0]) {                                 // compteur a droite de la pilule
                    ImGui::SameLine(0.f, 4.f * armScale);
                    ImGui::SetCursorPosY(centerY - ImGui::GetTextLineHeight() * 0.5f);
                    OutlinedText(countStr);                        // blanc a bordure, jamais rogne
                }
            } else if (value[0]) {
                ImGui::SetCursorPos(ImVec2(x0 + colW, centerY - lineH0 * 0.5f));
                OutlinedText(value);                               // nombre d'item : blanc a bordure
            }

            // ligne suivante (espacement compact)
            ImGui::SetCursorPos(ImVec2(x0, y0 + rowH + 4.f * armScale));
        }
        first = false;
    }

    if (first && (preview || snap.demo || edit)) ImGui::TextDisabled("Aucune armure");

    // Fond dessine par le jeu, sous les icones/placeholders : identique en partie
    // et en apercu (meme teinte, meme taille).
    if (gameBg) {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const float pad = 6.f * armScale;
        const ImVec4 bgc = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);  // teinte du HUD FPS (violet tres sombre)
        const ImVec4 ac_ = Ui::AccentColor(); const float ac[3] = { ac_.x, ac_.y, ac_.z };                                       // bordure violette (accent)
        const float rad = 6.f * armScale;                                 // coins arrondis
        // Fond dessine par le jeu -> non affecte par style.Alpha : on attenue manuellement par
        // l'opacite globale. Fond discret (0.25) + bordure, le tout multiplie par s.armorBgAlpha.
        const float op = s.armorBgAlpha;        // pas de plancher : l'apercu suit le slider
        ItemRender::QueueBackground(wp.x - pad, wp.y - pad, ws.x + 2.f * pad, ws.y + 2.f * pad, rad,
                                    bgc.x, bgc.y, bgc.z, 0.25f * op,        // remplissage discret, attenue
                                    ac[0], ac[1], ac[2], 0.9f * op, 1.5f * armScale);  // bordure attenuee
    }
    HudEnd();
}

void Hud::RenderFps(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.fpsEnabled) return;
    const float fpsScale = Config::GetSettings().fpsScale * ResFactor();  // echelle compensee resolution

    // Valeur rafraichie a intervalle regulier (plus lisible qu'un chiffre qui change a chaque image)
    static float shownFps = 0.f;
    static double lastUpdate = -1.0;
    const double now = ImGui::GetTime();
    if (lastUpdate < 0.0 || now - lastUpdate >= std::max(0.05f, s.fpsInterval)) {
        shownFps = ImGui::GetIO().Framerate;
        lastUpdate = now;
    }

    // Position unifiee (ancres + hotbar + ecart + hauteur + apercu live), comme l'armure.
    if (!BeginHudAnchored("##fps", s.fpsAnchor, s.fpsMargin, s.fpsHotbarY, s.fpsX, s.fpsY, fpsScale,
                          s.fpsBackground, edit, s.fpsBgAlpha)) { HudEnd(); return; }

    // Couleur
    ImVec4 valueColor(1.f, 1.f, 1.f, 1.f);
    const ImVec4 accent = Ui::AccentColor();
    if (s.fpsColorMode == 0) valueColor = accent;
    else if (s.fpsColorMode == 1) {
        const float target = float(std::max(1, s.fpsTarget));
        valueColor = shownFps >= target ? ImVec4(0.35f, 0.90f, 0.40f, 1.f)
                   : shownFps >= target * 0.5f ? ImVec4(1.f, 0.70f, 0.15f, 1.f)
                   : ImVec4(0.95f, 0.30f, 0.30f, 1.f);
    }
    const ImVec4 labelColor = s.fpsColorMode == 0 ? ImVec4(1.f, 1.f, 1.f, 0.85f) : ImVec4(1.f, 1.f, 1.f, 0.6f);

    ImGui::TextColored(valueColor, "%.0f", shownFps);
    if (s.fpsShowLabel) {
        ImGui::SameLine(0.f, 4.f * fpsScale);
        ImGui::TextColored(labelColor, "FPS");
    }
    if (s.fpsShowMs) {
        ImGui::SameLine(0.f, 8.f * fpsScale);
        ImGui::TextColored(ImVec4(1.f, 1.f, 1.f, 0.5f), "%.1f ms", shownFps > 0.f ? 1000.f / shownFps : 0.f);
    }
    HudEnd();
}

// CPS et Combo reunis dans UN seul panneau (meme position, meme taille, meme style).
void Hud::RenderCpsCombo(bool edit) {
    Settings& s = Config::GetSettings();
    const float cpsScale = Config::GetSettings().cpsScale * ResFactor();  // echelle compensee resolution
    if (!s.cpsComboEnabled) return;              // interrupteur maitre du module
    if (!s.cpsEnabled && !s.comboEnabled && !s.reachEnabled && !s.reachTakenEnabled) return;
    if (!edit && !Game::LocalPlayer()) return;   // seulement en jeu (hors edition)
    if (!BeginHudAnchored("##cpscombo", s.cpsAnchor, s.cpsMargin, s.cpsHotbarY, s.cpsX, s.cpsY, cpsScale, true, edit, s.cpsBgAlpha)) { HudEnd(); return; }

    // Prepare les deux lignes pour pouvoir les centrer sur la plus large.
    // Apercu en edition (rien n'est clique) : valeurs typiques d'un combat, pas des zeros.
    const bool demo = edit && Stats::LeftCps() == 0 && Stats::RightCps() == 0;
    const int leftCps  = demo ? 9 : Stats::LeftCps();
    const int rightCps = demo ? 2 : Stats::RightCps();
    char cpsSec[24] = "";
    if (s.cpsEnabled && s.cpsShowRight) snprintf(cpsSec, sizeof(cpsSec), "| %d D", rightCps);
    const int combo = edit && Stats::Combo() == 0 ? 3 : Stats::Combo();   // apercu en edition
    const int maxCombo = (edit && Stats::MaxCombo() == 0) ? 7 : Stats::MaxCombo();
    char cboSec[24] = "";
    if (s.comboEnabled && s.comboShowMax) snprintf(cboSec, sizeof(cboSec), "(max %d)", maxCombo);

    // Valeurs de reach (avec apercu en edition).
    // (portee d'attaque max en survie : 3 blocs -> valeurs d'apercu sous ce plafond)
    const float reachV  = (edit && Stats::Reach() == 0.f) ? 2.87f : Stats::Reach();
    const float reachTV = (edit && Stats::ReachTaken() == 0.f) ? 2.64f : Stats::ReachTaken();
    auto reachLineW = [&](float v, const char* label) {
        char num[16]; snprintf(num, sizeof(num), "%.2f", v);
        return ImGui::CalcTextSize(num).x + 4.f * cpsScale + ImGui::CalcTextSize(label).x;
    };

    // Largeur cible = la plus large des lignes affichees (toutes centrees dessus).
    float targetW = 0.f;
    if (s.cpsEnabled)        targetW = (std::max)(targetW, StatLineWidth(leftCps, "CPS", cpsSec, cpsScale));
    if (s.comboEnabled)      targetW = (std::max)(targetW, StatLineWidth(combo, combo > 1 ? "combo" : "coup", cboSec, cpsScale));
    if (s.reachEnabled)      targetW = (std::max)(targetW, reachLineW(reachV, "blocs"));
    if (s.reachTakenEnabled) targetW = (std::max)(targetW, reachLineW(reachTV, "blocs reçus"));

    if (s.cpsEnabled)
        DrawStat(leftCps, true, "CPS", cpsSec, cpsScale, targetW);
    if (s.comboEnabled)
        DrawStat(combo, true, combo > 1 ? "combo" : "coup", cboSec, cpsScale, targetW);
    auto drawReach = [&](float v, const char* label) {
        const float off = (targetW - reachLineW(v, label)) * 0.5f;     // centrage sur targetW
        if (off > 0.f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + off);
        const ImVec4 a_ = Ui::AccentColor(); const float a[3] = { a_.x, a_.y, a_.z };
        ImGui::TextColored(ImVec4(a[0], a[1], a[2], 1.f), "%.2f", v);   // nombre en accent (comme le CPS)
        ImGui::SameLine(0.f, 4.f * cpsScale);
        ImGui::TextColored(ImVec4(1.f, 1.f, 1.f, 1.f), "%s", label);    // libelle en blanc
    };
    if (s.reachEnabled)      drawReach(reachV, "blocs");
    if (s.reachTakenEnabled) drawReach(reachTV, "blocs reçus");
    HudEnd();
}

// Indicateur de zoom : element HUD au style unifie, deplacable comme le FPS.
// En jeu : visible uniquement pendant le zoom. Menu ouvert : apercu pour le placer.
void Hud::RenderZoom(bool edit) {
    Settings& s = Config::GetSettings();
    const float zoomHudScale = Config::GetSettings().zoomHudScale * ResFactor();  // echelle compensee resolution
    if (!s.zoomIndicator) return;
    const bool active = Zoom::CurrentFactor() > 1.05f;
    if (!edit && !active) return;
    if (!BeginHudAnchored("##zoomind", s.zoomAnchor, s.zoomHudMargin, s.zoomHotbarY, s.zoomHudX, s.zoomHudY,
                          zoomHudScale, true, edit, s.zoomBgAlpha)) { HudEnd(); return; }

    const float f = active ? Zoom::CurrentFactor() : std::max(1.f, s.zoomFactor);
    const ImVec4 ac_ = Ui::AccentColor(); const float ac[3] = { ac_.x, ac_.y, ac_.z };
    ImGui::TextColored(ImVec4(ac[0], ac[1], ac[2], 1.f), "ZOOM");
    ImGui::SameLine(0.f, 6.f * zoomHudScale);
    ImGui::Text("x%.1f", f);
    HudEnd();
}

// =====================================================================================
//  Boussole : bande horizontale en haut de l'ecran indiquant N / E / S / O selon le cap.
//  Le centre de la bande = la direction regardee ; les reperes defilent avec le regard.
// =====================================================================================
void Hud::RenderCompass(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.compassEnabled) return;
    const float scale = s.compassScale * ResFactor();

    float ex, ey, ez, pitch, yaw;
    const bool haveCam = GetCamera(ex, ey, ez, pitch, yaw);
    if (!haveCam) { if (!edit) return; yaw = 200.f; }   // apercu en edition : meme cap que Coordonnees et Mini-map

    const float W = (std::max)(120.f, s.compassWidth) * scale;
    const float H = 44.f * scale;   // + de hauteur : fleche en haut, degres en bas

    if (!BeginHudAnchored("##compass", s.compassAnchor, s.compassMargin, s.compassHotbarY,
                          s.compassX, s.compassY, scale, true, edit, s.compassBgAlpha)) { HudEnd(); return; }
    ImGui::Dummy(ImVec2(W, H));
    const ImVec2 p0 = ImGui::GetItemRectMin();
    const ImVec2 p1 = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float cx = (p0.x + p1.x) * 0.5f;
    const float topY = p0.y;
    const float halfFov = (std::max)(30.f, s.compassFov) * 0.5f;
    const float halfW = W * 0.5f - 6.f * scale;

    const ImU32 white  = IM_COL32(255, 255, 255, 235);
    const ImU32 dim    = IM_COL32(255, 255, 255, 110);
    const ImU32 red    = IM_COL32(239, 83, 80, 255);
    const ImU32 accent = ImGui::ColorConvertFloat4ToU32(Ui::AccentColor());

    dl->PushClipRect(ImVec2(p0.x - 1.f, p0.y - 1.f), ImVec2(p1.x + 1.f, p1.y + 1.f), true);

    auto norm180 = [](float a) { while (a > 180.f) a -= 360.f; while (a < -180.f) a += 360.f; return a; };
    auto text = [&](float x, float y, ImU32 col, float fs, const char* t) {
        ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.f, t);
        dl->AddText(font, fs, ImVec2(x - ts.x * 0.5f, y), col, t);
    };

    // Reperes mineurs tous les 15 degres.
    for (int d = 0; d < 360; d += 15) {
        const float rel = norm180((float)d - yaw);
        if (fabsf(rel) > halfFov) continue;
        const float x = cx + (rel / halfFov) * halfW;
        const bool big = (d % 45 == 0);
        dl->AddLine(ImVec2(x, topY + 14.f * scale), ImVec2(x, topY + (big ? 20.f : 18.f) * scale), dim, 1.f);
    }

    // Marques cardinales (majeures) et intercardinales (mineures).
    struct Mark { float wy; const char* txt; bool major; };
    const Mark marks[] = {
        { 0.f,"S",true }, { 90.f,"O",true }, { 180.f,"N",true }, { 270.f,"E",true },
        { 45.f,"SO",false }, { 135.f,"NO",false }, { 225.f,"NE",false }, { 315.f,"SE",false },
    };
    for (const auto& m : marks) {
        if (!s.compassShowInter && !m.major) continue;
        const float rel = norm180(m.wy - yaw);
        if (fabsf(rel) > halfFov) continue;
        const float x = cx + (rel / halfFov) * halfW;
        const ImU32 col = m.major ? (strcmp(m.txt, "N") == 0 ? red : white) : dim;
        text(x, topY + 19.f * scale, col, (m.major ? 14.f : 10.f) * scale, m.txt);
    }

    // Indicateur central : FLECHE (triangle) EN HAUT + trait d'accent qui descend vers les reperes.
    const float tw = 4.f * scale;
    dl->AddTriangleFilled(ImVec2(cx - tw, topY + 2.f * scale), ImVec2(cx + tw, topY + 2.f * scale),
                          ImVec2(cx, topY + 8.f * scale), accent);
    dl->AddLine(ImVec2(cx, topY + 9.f * scale), ImVec2(cx, topY + 30.f * scale), accent, 1.6f * scale);

    // Cap en degres (N = 0) EN BAS de la bande, centre, avec un petit fond pour rester lisible.
    if (s.compassShowDegrees) {
        float bearing = fmodf(yaw - 180.f + 360.f, 360.f);
        char buf[16]; snprintf(buf, sizeof(buf), "%d\xC2\xB0", (int)(bearing + 0.5f) % 360);
        const float fs = 12.f * scale;
        ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.f, buf);
        const float ty = p1.y - ts.y - 2.f * scale;                 // ancre au bas de la bande
        dl->AddText(font, fs, ImVec2(cx - ts.x * 0.5f, ty), accent, buf);
    }
    dl->PopClipRect();
    HudEnd();
}

// =====================================================================================
//  Mini-map : vrai terrain en relief (hauteurs reelles echantillonnees et ombrees),
//  grille alignee sur les chunks (16 blocs) et marqueurs des mobs/joueurs autour de soi.
//  Orientation "selon la vue" (le haut de la carte = la direction regardee) ou nord en haut.
//  NB : couleurs = relief par hauteur (pas encore la couleur par type de bloc).
// =====================================================================================
namespace {
    inline long long MmKey(int x, int z) { return ((long long)(int)x << 32) | (unsigned int)(int)z; }

    // ---- Visages pixel-art des mobs (8x8) ------------------------------------------------
    // Dessines a la main facon Minecraft (PAS les textures de Mojang, pour le copyright) :
    // pal[0] = couleur de fond de la tete ; '1'..'5' = details (yeux, bouche, museau...).
    // '0' = fond (saute). Un seul petit sprite par type, rendu en quelques rects -> leger.
    struct FaceSprite { ImU32 pal[6]; const char* px; };

    // (les px sont 8 lignes de 8 caracteres concatenees)
    static const FaceSprite F_CREEPER  = { { IM_COL32(94,124,71,255),  IM_COL32(20,30,20,255) },
        "00000000" "01100110" "01100110" "00111100" "01100110" "01100110" "01011010" "00000000" };
    static const FaceSprite F_ZOMBIE   = { { IM_COL32(76,130,74,255),  IM_COL32(26,42,28,255), IM_COL32(40,56,40,255) },
        "00000000" "00000000" "01100110" "01100110" "00000000" "00222200" "00000000" "00000000" };
    static const FaceSprite F_SKELETON = { { IM_COL32(202,202,196,255),IM_COL32(44,44,44,255) },
        "00000000" "00000000" "01100110" "01100110" "00011000" "01111110" "00000000" "00000000" };
    static const FaceSprite F_WSKEL    = { { IM_COL32(62,62,60,255),   IM_COL32(200,70,60,255) },
        "00000000" "00000000" "01100110" "01100110" "00011000" "01111110" "00000000" "00000000" };
    static const FaceSprite F_SPIDER   = { { IM_COL32(54,48,42,255),   IM_COL32(205,52,46,255), IM_COL32(26,22,18,255) },
        "00000000" "10000001" "01000010" "00000000" "00022000" "00200200" "00000000" "00000000" };
    static const FaceSprite F_ENDER    = { { IM_COL32(18,18,24,255),   IM_COL32(192,112,232,255) },
        "00000000" "00000000" "00000000" "01111110" "00000000" "00000000" "00000000" "00000000" };
    static const FaceSprite F_COW      = { { IM_COL32(110,74,50,255),  IM_COL32(228,226,220,255), IM_COL32(40,30,24,255) },
        "11000011" "11000011" "00200200" "00000000" "00022000" "00222200" "00022000" "00000000" };
    static const FaceSprite F_PIG      = { { IM_COL32(230,152,162,255),IM_COL32(212,120,136,255), IM_COL32(60,40,46,255) },
        "00000000" "00000000" "02000020" "00000000" "00111100" "00121200" "00111100" "00000000" };
    static const FaceSprite F_SHEEP    = { { IM_COL32(234,230,220,255),IM_COL32(220,200,184,255), IM_COL32(50,44,40,255) },
        "00000000" "00000000" "00111100" "01222210" "01211210" "00111100" "00000000" "00000000" };
    static const FaceSprite F_CHICKEN  = { { IM_COL32(236,236,230,255),IM_COL32(230,152,60,255),  IM_COL32(202,54,54,255), IM_COL32(40,40,40,255) },
        "00022000" "00000000" "30000003" "00011000" "00000000" "00000000" "00000000" "00000000" };
    static const FaceSprite F_VILLAGER = { { IM_COL32(190,152,120,255),IM_COL32(150,112,88,255),  IM_COL32(50,40,34,255), IM_COL32(80,60,44,255) },
        "00000000" "33000033" "00000000" "02000020" "00011000" "00011000" "00000000" "00000000" };
    static const FaceSprite F_WOLF     = { { IM_COL32(216,210,200,255),IM_COL32(60,52,44,255),    IM_COL32(32,28,24,255) },
        "10000001" "11000011" "01100110" "00000000" "00022000" "00200200" "00000000" "00000000" };
    static const FaceSprite F_SLIME    = { { IM_COL32(120,200,110,255),IM_COL32(46,92,46,255) },
        "00000000" "00000000" "01000010" "00000000" "00000000" "00011000" "00000000" "00000000" };
    static const FaceSprite F_PLAYER   = { { IM_COL32(224,178,140,255),IM_COL32(74,48,30,255), IM_COL32(240,240,240,255), IM_COL32(74,96,160,255), IM_COL32(150,96,86,255) },
        "11111111" "11111111" "00000000" "02200220" "03300330" "00000000" "00044000" "00000000" };
    static const FaceSprite F_MONSTER  = { { IM_COL32(150,92,92,255),  IM_COL32(222,70,60,255) },
        "00000000" "00000000" "01100110" "00000000" "00011000" "00000000" "00000000" "00000000" };
    static const FaceSprite F_ANIMAL   = { { IM_COL32(200,180,150,255),IM_COL32(58,46,38,255) },
        "00000000" "00000000" "01000010" "00000000" "00011000" "00000000" "00000000" "00000000" };

    // true = entite NON vivante (item, projectile, vehicule, deco...) : a NE PAS afficher sur la
    // carte. Les flags de vtable (EntityCategory) renvoient parfois "mob" a tort pour ces entites,
    // donc on filtre par le TYPE reel. t est deja en minuscules.
    inline bool IsNonCreatureType(const char* t) {
        if (!t || !t[0]) return false;   // type illisible : on ne filtre pas (laisse passer)
        static const char* bl[] = {
            // items / orbes
            "item", "xp_orb", "experience", "xp_bottle",
            // projectiles
            "arrow", "trident", "snowball", "egg", "ender_pearl", "eye_of_ender", "potion",
            "fireball", "wither_skull", "shulker_bullet", "llama_spit", "fishing", "bobber",
            "firework", "dragon_breath", "thrown",
            // vehicules / blocs
            "boat", "minecart", "tnt", "falling_block", "command_block",
            // deco / effets
            "armor_stand", "painting", "leash", "item_frame", "crystal", "fang",
            "area_effect", "lightning", "marker", "npc", "agent", "balloon", "chalkboard",
        };
        for (const char* k : bl) if (std::strstr(t, k)) return true;
        return false;
    }

    // Choisit le visage selon le TYPE reel de l'entite (ReadEntityType : "Zombie", "Cow"...).
    inline const FaceSprite& PickFace(const char* t, int cat, bool isPlayer) {
        if (isPlayer) return F_PLAYER;
        char n[40]; int i = 0; for (; t[i] && i < 39; ++i) { char ch = t[i]; n[i] = (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch; } n[i] = 0;
        auto has = [&](const char* k) { return std::strstr(n, k) != nullptr; };
        if (has("creeper"))                                     return F_CREEPER;
        if (has("wither"))                                      return F_WSKEL;     // avant "skeleton"
        if (has("skeleton") || has("stray"))                    return F_SKELETON;
        if (has("zombie") || has("drowned") || has("husk") || has("zombi")) return F_ZOMBIE;
        if (has("spider"))                                      return F_SPIDER;
        if (has("enderman"))                                    return F_ENDER;
        if (has("cow") || has("mooshroom"))                     return F_COW;
        if (has("pig") || has("hoglin"))                        return F_PIG;
        if (has("sheep"))                                       return F_SHEEP;
        if (has("chicken"))                                     return F_CHICKEN;
        if (has("villager") || has("wandering") || has("piglin")) return F_VILLAGER;
        if (has("wolf") || has("fox") || has("dog"))            return F_WOLF;
        if (has("slime") || has("cube"))                        return F_SLIME;
        return (cat == 3) ? F_MONSTER : F_ANIMAL;   // type inconnu : fallback par categorie
    }

    // Dessine un visage pixel-art centre en (cx,cy), demi-cote = half.
    inline void DrawFace(ImDrawList* dl, float cx, float cy, float half, const FaceSprite& f) {
        dl->AddRectFilled(ImVec2(cx - half, cy - half + 1.f), ImVec2(cx + half + 1.f, cy + half + 1.f), IM_COL32(0, 0, 0, 120), 1.5f); // ombre
        dl->AddRectFilled(ImVec2(cx - half, cy - half), ImVec2(cx + half, cy + half), f.pal[0], 1.5f);                                 // fond
        const float cell = (2.f * half) / 8.f;
        for (int r = 0; r < 8; ++r) for (int cc = 0; cc < 8; ++cc) {
            const char ch = f.px[r * 8 + cc];
            if (ch <= '0' || ch > '5') continue;
            const ImU32 col = f.pal[ch - '0'];
            const float x0 = cx - half + cc * cell, y0 = cy - half + r * cell;
            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + cell + 0.5f, y0 + cell + 0.5f), col);
        }
        dl->AddRect(ImVec2(cx - half, cy - half), ImVec2(cx + half, cy + half), IM_COL32(0, 0, 0, 180), 1.5f, 0, 1.f);                  // contour
    }

    // Contour de la carte ronde : MEME polygone que le fond et la bordure (AddCircle* a 54
    // segments, sommets sur le rayon). Les cellules du bord sont decoupees sur ce polygone :
    // plus de cases qui depassent de l'anneau, plus de trous noirs entre terrain et bordure.
    constexpr int kMmCircleSeg = 54;

    // Dessine une case (quadrilatere convexe q[0..3], deja tourne avec la carte) decoupee au
    // disque (centre c, rayon r). Cases entierement dedans : dessinees telles quelles ; sur le
    // bord : Sutherland-Hodgman sur les cotes du polygone (seulement ~1 % des cases).
    void MmCellInCircle(ImDrawList* dl, const ImVec2& c, float r, const ImVec2 q[4], ImU32 col) {
        const float cx = (q[0].x + q[2].x) * 0.5f - c.x, cy = (q[0].y + q[2].y) * 0.5f - c.y;
        const float hx = (q[2].x - q[0].x) * 0.5f, hy = (q[2].y - q[0].y) * 0.5f;
        const float d = sqrtf(cx * cx + cy * cy), diag = sqrtf(hx * hx + hy * hy);
        // Apotheme du polygone (distance du centre au milieu d'un cote) : dedans si d+diag <= apo.
        static const float kApo = cosf(3.14159265f / kMmCircleSeg);
        if (d + diag <= r * kApo) { dl->AddConvexPolyFilled(q, 4, col); return; }
        if (d - diag >= r) return;                                   // entierement dehors
        static ImVec2 dir[kMmCircleSeg];                             // sommets du polygone unite
        static bool init = false;
        if (!init) {
            for (int i = 0; i < kMmCircleSeg; ++i) {
                const float a = (float)i / kMmCircleSeg * 2.f * 3.14159265f;   // comme PathArcTo d'ImGui
                dir[i] = ImVec2(cosf(a), sinf(a));
            }
            init = true;
        }
        ImVec2 bufA[kMmCircleSeg + 8], bufB[kMmCircleSeg + 8];
        ImVec2* in = bufA; ImVec2* out = bufB;
        int n = 4;
        for (int k = 0; k < 4; ++k) in[k] = q[k];
        for (int i = 0; i < kMmCircleSeg && n >= 3; ++i) {
            const ImVec2 a(c.x + dir[i].x * r, c.y + dir[i].y * r);
            const ImVec2& dn = dir[(i + 1) % kMmCircleSeg];
            const ImVec2 b(c.x + dn.x * r, c.y + dn.y * r);
            // Normale interieure de l'arete a->b (vers le centre).
            const float nx = -(b.y - a.y), ny = b.x - a.x;
            const float sgn = ((c.x - a.x) * nx + (c.y - a.y) * ny) >= 0.f ? 1.f : -1.f;
            auto side = [&](const ImVec2& p) { return ((p.x - a.x) * nx + (p.y - a.y) * ny) * sgn; };
            bool allIn = true;                                       // cote qui ne coupe pas la case
            for (int k = 0; k < n; ++k) if (side(in[k]) < 0.f) { allIn = false; break; }
            if (allIn) continue;
            int m = 0;
            for (int k = 0; k < n; ++k) {
                const ImVec2& p = in[k]; const ImVec2& qq = in[(k + 1) % n];
                const float sp = side(p), sq = side(qq);
                if (sp >= 0.f) out[m++] = p;
                if ((sp >= 0.f) != (sq >= 0.f)) {
                    const float t = sp / (sp - sq);
                    out[m++] = ImVec2(p.x + (qq.x - p.x) * t, p.y + (qq.y - p.y) * t);
                }
                if (m >= kMmCircleSeg + 6) break;
            }
            ImVec2* tmp = in; in = out; out = tmp; n = m;
        }
        if (n >= 3) dl->AddConvexPolyFilled(in, n, col);
    }

    inline ImVec4 MmLerp(const ImVec4& a, const ImVec4& b, float t) {
        return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.f);
    }
}

void Hud::RenderMinimap(bool edit) {
    Settings& s = Config::GetSettings();
    if (!s.minimapEnabled) { Game::MinimapSetActive(false, 0); return; }   // stoppe le sampler
    const float scale = s.minimapScale * ResFactor();

    float ex, ey, ez, pitch, yaw;
    const bool haveCam = GetCamera(ex, ey, ez, pitch, yaw);
    if (!haveCam && !edit) return;
    // Apercu en edition (hors partie) : memes coordonnees que l'apercu du module Coordonnees.
    if (!haveCam) { ex = 128.4f; ey = 65.62f; ez = -342.7f; yaw = 200.f; }

    // --- Stabilisation du centre et du cap (anti-tremblement) ---
    // La position de l'oeil est interpolee et, sur serveur, recoit des micro-corrections : utilisee
    // brute, TOUTE la carte (terrain + entites) tremble alors qu'on ne bouge pas. Filtre passe-bas
    // base sur le temps + zone morte : immobile -> carte figee ; vrai deplacement -> suivi fluide.
    if (haveCam) {
        static bool sInit = false; static float sEx = 0.f, sEz = 0.f, sYaw = 0.f;
        const float dt = ImGui::GetIO().DeltaTime > 0.f ? ImGui::GetIO().DeltaTime : 0.016f;
        if (!sInit || fabsf(ex - sEx) > 24.f || fabsf(ez - sEz) > 24.f) {   // init / teleport -> saut direct
            sEx = ex; sEz = ez; sYaw = yaw; sInit = true;
        } else {
            auto lp = [&](float cur, float& st, float tau, float dead) {
                const float d = cur - st; if (fabsf(d) < dead) return;     // zone morte : ignore le micro-jitter
                float a = dt / (tau + dt); if (a > 1.f) a = 1.f;           // passe-bas (constante de temps tau)
                st += d * a;
            };
            lp(ex, sEx, 0.14f, 0.05f);
            lp(ez, sEz, 0.14f, 0.05f);
            float dy = yaw - sYaw; while (dy > 180.f) dy -= 360.f; while (dy < -180.f) dy += 360.f;
            if (fabsf(dy) >= 0.8f) { float a = dt / (0.08f + dt); if (a > 1.f) a = 1.f; sYaw += dy * a; }
            while (sYaw > 180.f) sYaw -= 360.f; while (sYaw < -180.f) sYaw += 360.f;
        }
        ex = sEx; ez = sEz; yaw = sYaw;
    }

    const float SZ = (std::max)(90.f, s.minimapSize) * scale;
    const bool circle = s.minimapCircle;
    const float coordH = s.minimapCoords ? 16.f * scale : 0.f;   // apercu compris (memes dimensions qu'en jeu)

    if (!BeginHudAnchored("##minimap", s.minimapAnchor, s.minimapMargin, s.minimapHotbarY,
                          s.minimapX, s.minimapY, scale, false, edit, s.minimapBgAlpha)) { HudEnd(); return; }
    ImGui::Dummy(ImVec2(SZ, SZ + coordH));
    const ImVec2 p0 = ImGui::GetItemRectMin();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const ImVec2 mapP1(p0.x + SZ, p0.y + SZ);                 // coin bas-droit de la CARTE (hors coords)
    const ImVec2 c((p0.x + mapP1.x) * 0.5f, (p0.y + mapP1.y) * 0.5f);
    const float radius = SZ * 0.5f;
    const float rounding = circle ? 0.f : 8.f * scale;
    const ImU32 accent = ImGui::ColorConvertFloat4ToU32(Ui::AccentColor());
    const int bgA = (int)(210 * s.minimapBgAlpha);

    // Fond (rond ou carre).
    if (circle) dl->AddCircleFilled(c, radius, IM_COL32(10, 11, 18, bgA), kMmCircleSeg);
    else        dl->AddRectFilled(p0, mapP1, IM_COL32(10, 11, 18, bgA), rounding);

    const bool rotate = s.minimapRotate;
    const float yawR = yaw * 3.14159265f / 180.f;
    // Rotation qui envoie la direction regardee vers le haut de l'ecran (mode "selon la vue").
    const float ang = atan2f(cosf(yawR), -sinf(yawR));
    const float rot = (-3.14159265f * 0.5f) - ang;
    const float rc = cosf(rot), rs = sinf(rot);
    // (dx,dz) monde -> offset ecran en blocs (y ecran vers le bas).
    auto toMap = [&](float dx, float dz, float& mx, float& my) {
        if (rotate) { mx = dx * rc - dz * rs; my = dx * rs + dz * rc; }
        else        { mx = dx;                my = dz; }
    };

    int Rs = s.minimapRadius; if (Rs < 8) Rs = 8; if (Rs > 48) Rs = 48;
    const float blockPx = SZ / (2.f * Rs);

    // Le terrain est echantillonne sur le THREAD DU JEU (sur) ; ici on active juste le sampler
    // et on lit son cache. Aucun getBlock sur le thread de rendu -> plus de course/crash.
    Game::MinimapSetActive(true, Rs);   // terrain (vraies couleurs) toujours actif

    // Masque de forme. Carte ronde : chaque case est decoupee au disque (MmCellInCircle), donc
    // rien ne depasse de la bordure et il n'y a plus de trous le long du bord. Carte carree :
    // le PushClipRect ci-dessous suffit.
    const float cellHalf = blockPx * 0.72f + 0.5f;   // cellules un peu plus pleines -> rendu plus lisse
    const float cullR = radius + cellHalf * 1.4143f;         // au-dela, la case est hors de la carte
    auto inShape = [&](float px, float py) -> bool {
        const float ddx = px - c.x, ddy = py - c.y;
        if (circle) return ddx * ddx + ddy * ddy <= cullR * cullR;
        return fabsf(ddx) <= radius + cellHalf && fabsf(ddy) <= radius + cellHalf;
    };
    // Une case = le VRAI carre du bloc, tourne avec la carte (avant : carre droit agrandi de
    // 44 % qui ne tournait pas -> blocs qui se chevauchent, bords en escalier, routes en dents
    // de scie quand la carte n'est pas alignee nord/sud). Axes du bloc a l'ecran :
    float uxx, uxy, uzx, uzy; toMap(1.f, 0.f, uxx, uxy); toMap(0.f, 1.f, uzx, uzy);
    {   // demi-cotes + ~0.4 px pour qu'aucune fente ne reste entre deux cases voisines
        const float h = 0.5f * blockPx + 0.4f, k = h / (std::max)(1e-3f, sqrtf(uxx * uxx + uxy * uxy));
        uxx *= k; uxy *= k; uzx *= k; uzy *= k;
    }
    auto drawCell = [&](float px, float py, ImU32 col) {
        const ImVec2 q[4] = { ImVec2(px - uxx - uzx, py - uxy - uzy), ImVec2(px + uxx - uzx, py + uxy - uzy),
                              ImVec2(px + uxx + uzx, py + uxy + uzy), ImVec2(px - uxx + uzx, py - uxy + uzy) };
        // Sans anti-crenelage : sinon chaque case a un liseré transparent -> grille de fines lignes.
        const ImDrawListFlags fl = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        if (circle) MmCellInCircle(dl, c, radius, q, col);
        else        dl->AddConvexPolyFilled(q, 4, col);
        dl->Flags = fl;
    };

    dl->PushClipRect(ImVec2(p0.x, p0.y), ImVec2(mapP1.x, mapP1.y), true);

    if (haveCam) {
        const int exi = (int)floorf(ex), ezi = (int)floorf(ez);
        const int sampR = rotate ? (int)(Rs * 1.45f) + 2 : Rs + 2;

        // --- Terrain (EXPERIMENTAL) ---
        // Le cache est rempli par le THREAD DU JEU (Game::MinimapSetActive + sampler dans le
        // hook joueur). Ici, le rendu copie juste ce cache (une seule prise de verrou) et le
        // dessine : aucun acces aux blocs du monde sur le thread de rendu.
        {   // terrain (vraies couleurs) toujours actif
            static std::unordered_map<long long, int> g_h;
            static std::unordered_map<long long, uint32_t> g_c;   // vraies couleurs (0 = inconnue)
            static uint64_t g_snapVer = (uint64_t)-1;
            Game::MinimapSnapshot(g_snapVer, g_h, g_c);           // ne recopie que si le cache a change

            // Rendu des cellules. Si la vraie couleur du bloc est connue, on l'utilise (avec un
            // leger ombrage de pente) ; sinon relief par hauteur, et eau (y<=62) en bleu.
            const int kSeaLevel = 62;
            const ImVec4 lo(0.16f, 0.22f, 0.16f, 1.f), mid(0.33f, 0.44f, 0.26f, 1.f), hi(0.80f, 0.82f, 0.74f, 1.f);
            // Ombrage de pente (compare au voisin NO) : facteur de luminosite.
            auto slope = [&](int h, int dx, int dz) {
                auto itn = g_h.find(MmKey(exi + dx - 1, ezi + dz - 1));
                if (itn == g_h.end() || itn->second <= -1000) return 1.f;
                float sh = 1.f + (float)(h - itn->second) * 0.055f;   // ombrage leger (moins "bruité")
                return sh < 0.8f ? 0.8f : (sh > 1.2f ? 1.2f : sh);
            };
            auto shadeU = [](ImU32 c, float sh) {
                int r = (int)((c & 0xFF) * sh), g = (int)(((c >> 8) & 0xFF) * sh), b = (int)(((c >> 16) & 0xFF) * sh);
                if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
                return IM_COL32(r, g, b, 255);
            };
            for (int dz = -sampR; dz <= sampR; ++dz) {
                for (int dx = -sampR; dx <= sampR; ++dx) {
                    const long long key = MmKey(exi + dx, ezi + dz);
                    auto it = g_h.find(key);
                    if (it == g_h.end() || it->second <= -1000) continue;
                    const int h = it->second;
                    float mx, my; toMap((float)(exi + dx) + 0.5f - ex, (float)(ezi + dz) + 0.5f - ez, mx, my);
                    const float px = c.x + mx * blockPx, py = c.y + my * blockPx;
                    if (!inShape(px, py)) continue;

                    ImU32 col;
                    auto itc = g_c.find(key);
                    const uint32_t real = (itc != g_c.end()) ? itc->second : 0u;
                    if (real != 0u) {
                        col = shadeU(real, slope(h, dx, dz));           // vraie couleur du bloc
                    } else if (h <= kSeaLevel) {
                        col = IM_COL32(42, 98, 170, 255);               // eau (relief) -> bleu
                    } else {
                        float t = ((float)h - (ey - 20.f)) / 44.f; if (t < 0.f) t = 0.f; if (t > 1.f) t = 1.f;
                        ImVec4 base = t < 0.5f ? MmLerp(lo, mid, t * 2.f) : MmLerp(mid, hi, (t - 0.5f) * 2.f);
                        const float sh = slope(h, dx, dz);
                        col = IM_COL32((int)(base.x * sh * 255) > 255 ? 255 : (int)(base.x * sh * 255),
                                       (int)(base.y * sh * 255) > 255 ? 255 : (int)(base.y * sh * 255),
                                       (int)(base.z * sh * 255) > 255 ? 255 : (int)(base.z * sh * 255), 255);
                    }
                    drawCell(px, py, col);
                }
            }
        }

        // --- Grille des chunks (lignes tous les 16 blocs) : seulement en carte carree ---
        if (s.minimapGrid && !circle) {
            const ImU32 gcol = IM_COL32(255, 255, 255, 36);
            const int x0 = ((exi - sampR) / 16) * 16, x1 = exi + sampR;
            for (int gx = x0; gx <= x1; gx += 16) {
                float ax, ay, bx, by; toMap((float)gx - ex, (float)(ezi - sampR) - ez, ax, ay);
                toMap((float)gx - ex, (float)(ezi + sampR) - ez, bx, by);
                dl->AddLine(ImVec2(c.x + ax * blockPx, c.y + ay * blockPx),
                            ImVec2(c.x + bx * blockPx, c.y + by * blockPx), gcol, 1.f);
            }
            const int z0 = ((ezi - sampR) / 16) * 16, z1 = ezi + sampR;
            for (int gz = z0; gz <= z1; gz += 16) {
                float ax, ay, bx, by; toMap((float)(exi - sampR) - ex, (float)gz - ez, ax, ay);
                toMap((float)(exi + sampR) - ex, (float)gz - ez, bx, by);
                dl->AddLine(ImVec2(c.x + ax * blockPx, c.y + ay * blockPx),
                            ImVec2(c.x + bx * blockPx, c.y + by * blockPx), gcol, 1.f);
            }
        }

        // --- Entites (mobs / joueurs) ---
        // Mobs / joueurs sur la carte (effet radar) : solo uniquement.
        if (s.minimapEntities && Network::SoloFeaturesAllowed()) {
            // La RESOLUTION (categorie via vtable + lecture du type + filtres) est COUTEUSE : on
            // ne la fait qu'a ~20 Hz et on met en cache la liste a dessiner. Le rendu (chaque
            // frame) ne fait que positionner les marqueurs avec le centre courant -> bien moins
            // de travail par image sur les petits PC.
            struct REnt { float x, z; int cat; bool isPlayer; char etype[40]; };
            static REnt rents[256]; static int rn = 0; static uint64_t lastCol = 0;
            const uint64_t nowMs = GetTickCount64();
            if (nowMs - lastCol >= 50) {
                lastCol = nowMs;
                static Game::EntityInfo ents[256];
                const int n = Game::CollectEntities(ents, 256);
                void* self = Game::LocalPlayer();
                rn = 0;
                for (int i = 0; i < n && rn < 256; ++i) {
                    if (ents[i].actor == self) continue;                // pas de marqueur sur soi
                    const int cat = Game::EntityCategory(ents[i].actor);
                    const bool isPlayer = (cat == 1) || ents[i].isPlayer;
                    char etype[40] = "";
                    if (!isPlayer) {
                        Game::ReadEntityType(ents[i].actor, etype, sizeof(etype));
                        char norm[40]; int k = 0;
                        for (; etype[k] && k < 39; ++k) { char ch = etype[k]; if (ch == ' ') ch = '_'; else if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32); norm[k] = ch; }
                        norm[k] = 0;
                        if (IsNonCreatureType(norm)) continue;          // item / projectile / vehicule / deco
                        if (cat != 2 && cat != 3) continue;             // pas une creature reconnue
                        if (cat == 2 && !s.minimapAnimals) continue;    // animaux (passifs)
                        if (cat == 3 && !s.minimapMonsters) continue;   // monstres (hostiles)
                    } else if (!s.minimapPlayers) continue;             // joueurs
                    REnt& e = rents[rn++];
                    e.x = ents[i].x; e.z = ents[i].z; e.cat = cat; e.isPlayer = isPlayer;
                    int c2 = 0; for (; etype[c2] && c2 < 39; ++c2) e.etype[c2] = etype[c2]; e.etype[c2] = 0;
                }
            }
            const float dotR = (std::max)(2.2f, 2.6f * scale);
            for (int j = 0; j < rn; ++j) {
                const float dx = rents[j].x - ex, dz = rents[j].z - ez;
                if (dx * dx + dz * dz < 2.5f) continue;                 // trop proche du centre
                if (fabsf(dx) > Rs || fabsf(dz) > Rs) continue;
                float mx, my; toMap(dx, dz, mx, my);
                const float px = c.x + mx * blockPx, py = c.y + my * blockPx;
                { const float ddx = px - c.x, ddy = py - c.y;
                  if (circle) { if (ddx * ddx + ddy * ddy > (radius - 3.f) * (radius - 3.f)) continue; }
                  else if (fabsf(ddx) > radius - 2.f || fabsf(ddy) > radius - 2.f) continue; }
                const bool isPlayer = rents[j].isPlayer; const int cat = rents[j].cat;
                if (s.minimapHeads) {
                    const float hs = (isPlayer ? 6.2f : 5.8f) * scale;
                    DrawFace(dl, px, py, hs, PickFace(rents[j].etype, cat, isPlayer));
                } else {
                    ImU32 col = isPlayer ? IM_COL32(255, 255, 255, 255)
                              : cat == 3 ? IM_COL32(239, 83, 80, 255)
                                         : IM_COL32(118, 209, 110, 255);
                    dl->AddCircleFilled(ImVec2(px, py), dotR + (isPlayer ? 0.8f : 0.f), col, 8);
                    dl->AddCircle(ImVec2(px, py), dotR + (isPlayer ? 0.8f : 0.f), IM_COL32(0, 0, 0, 170), 8, 1.f);
                }
            }
        }
    } else {
        // Apercu en edition hors partie : un petit paysage invente (herbe, lac, plage, arbres,
        // chemin) dessine comme le vrai terrain, + quelques marqueurs, pour voir la carte
        // telle qu'elle sera en partie (et pas un cadre vide).
        const int exi = (int)floorf(ex), ezi = (int)floorf(ez);
        auto hash = [](int x, int z) { unsigned h = (unsigned)x * 73856093u ^ (unsigned)z * 19349663u; h ^= h >> 13; h *= 0x5bd1e995u; return h ^ (h >> 15); };
        auto relief = [](int x, int z) {   // -2..2 environ, varie doucement
            return sinf(x * 0.21f) + cosf(z * 0.17f) + 0.5f * sinf((x + z) * 0.33f);
        };
        auto isTree = [&](int x, int z) {   // feuillage en croix autour de troncs rares
            static const int kOff[5][2] = { { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (const auto& o : kOff)
                if (hash(x + o[0], z + o[1]) % 53u == 0u && relief(x + o[0], z + o[1]) > -0.9f) return true;
            return false;
        };
        const int sampR = Rs + 2;
        for (int dz = -sampR; dz <= sampR; ++dz) {
            for (int dx = -sampR; dx <= sampR; ++dx) {
                const int wx = exi + dx, wz = ezi + dz;
                float mx, my; toMap((float)wx + 0.5f - ex, (float)wz + 0.5f - ez, mx, my);
                const float px = c.x + mx * blockPx, py = c.y + my * blockPx;
                if (!inShape(px, py)) continue;
                const float n = relief(wx, wz);
                ImU32 col;
                if (n < -1.45f)                   col = IM_COL32(51, 91, 197, 255);    // eau
                else if (n < -1.2f)               col = IM_COL32(219, 207, 163, 255);  // sable
                else if (wz == ezi + 3 || wz == ezi + 4) col = IM_COL32(148, 122, 65, 255);  // chemin
                else if (isTree(wx, wz))          col = IM_COL32(56, 104, 38, 255);    // feuilles
                else {                                                                 // herbe ombree
                    const float sh = 0.9f + 0.12f * (n - relief(wx - 1, wz - 1));
                    const int k = (int)(hash(wx, wz) % 9u) - 4;                        // grain
                    col = IM_COL32((int)((96 + k) * sh), (int)((158 + k) * sh), (int)((58 + k) * sh), 255);
                }
                drawCell(px, py, col);
            }
        }
        // Marqueurs d'exemple (memes regles d'affichage qu'en partie).
        if (s.minimapEntities && Network::SoloFeaturesAllowed()) {
            struct Demo { float dx, dz; int cat; bool player; const char* type; };
            const Demo demos[] = { { 6.f, -7.f, 2, false, "cow" }, { -9.f, 4.f, 3, false, "zombie" }, { 4.f, 9.f, 1, true, "" } };
            const float dotR = (std::max)(2.2f, 2.6f * scale);
            for (const Demo& d : demos) {
                if (d.player ? !s.minimapPlayers : (d.cat == 2 ? !s.minimapAnimals : !s.minimapMonsters)) continue;
                if (fabsf(d.dx) > Rs || fabsf(d.dz) > Rs) continue;
                float mx, my; toMap(d.dx, d.dz, mx, my);
                const float px = c.x + mx * blockPx, py = c.y + my * blockPx;
                if (s.minimapHeads) {
                    DrawFace(dl, px, py, (d.player ? 6.2f : 5.8f) * scale, PickFace(d.type, d.cat, d.player));
                } else {
                    const ImU32 col = d.player ? IM_COL32(255, 255, 255, 255)
                                    : d.cat == 3 ? IM_COL32(239, 83, 80, 255) : IM_COL32(118, 209, 110, 255);
                    const float r = dotR + (d.player ? 0.8f : 0.f);
                    dl->AddCircleFilled(ImVec2(px, py), r, col, 8);
                    dl->AddCircle(ImVec2(px, py), r, IM_COL32(0, 0, 0, 170), 8, 1.f);
                }
            }
        }
    }

    dl->PopClipRect();   // fleche, N et bordure dessines PAR-DESSUS le masque (toujours lisibles)

    // --- Fleche du joueur au centre (contour noir + accent) ---
    float fx, fy;
    if (rotate) { fx = 0.f; fy = -1.f; }                  // regarde toujours vers le haut
    else { fx = -sinf(yawR); fy = cosf(yawR); }           // nord en haut : oriente selon le cap
    const float aL = 8.f * scale, aW = 5.f * scale;
    const float pxx = -fy, pyy = fx;                       // perpendiculaire
    const ImVec2 a0(c.x + fx * aL, c.y + fy * aL);
    const ImVec2 a1(c.x - fx * aL * 0.5f + pxx * aW, c.y - fy * aL * 0.5f + pyy * aW);
    const ImVec2 a2(c.x - fx * aL * 0.5f - pxx * aW, c.y - fy * aL * 0.5f - pyy * aW);
    dl->AddTriangleFilled(a0, a1, a2, accent);
    dl->AddTriangle(a0, a1, a2, IM_COL32(0, 0, 0, 200), 1.4f * scale);

    // --- Points cardinaux N / E / S / O sur le bord (tournent avec la carte) ---
    {
        const float fs = 11.f * scale;
        const float rr = radius - 9.f * scale;
        auto card = [&](float wx, float wz, const char* t, ImU32 col) {
            float mx, my; toMap(wx, wz, mx, my);
            const float len = sqrtf(mx * mx + my * my); if (len > 0.001f) { mx /= len; my /= len; }
            ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.f, t);
            const ImVec2 np(c.x + mx * rr - ts.x * 0.5f, c.y + my * rr - ts.y * 0.5f);
            for (int ox = -1; ox <= 1; ++ox) for (int oy = -1; oy <= 1; ++oy)
                if (ox || oy) dl->AddText(font, fs, ImVec2(np.x + (float)ox, np.y + (float)oy), IM_COL32(0, 0, 0, 215), t);
            dl->AddText(font, fs, np, col, t);
        };
        card(0.f, -1.f, "N", IM_COL32(239, 83, 80, 255));      // nord en rouge
        card(1.f,  0.f, "E", IM_COL32(235, 235, 240, 255));
        card(0.f,  1.f, "S", IM_COL32(235, 235, 240, 255));
        card(-1.f, 0.f, "O", IM_COL32(235, 235, 240, 255));
    }

    // Bordure du cadre (double anneau propre, style Xaero).
    const ImU32 acBorder = ImGui::ColorConvertFloat4ToU32(Ui::AccentColor(0.95f));
    if (circle) {
        dl->AddCircle(c, radius, IM_COL32(0, 0, 0, 200), kMmCircleSeg, 3.2f * scale);
        dl->AddCircle(c, radius, acBorder, kMmCircleSeg, 1.6f * scale);
    } else {
        dl->AddRect(p0, mapP1, IM_COL32(0, 0, 0, 200), rounding, 0, 3.2f * scale);
        dl->AddRect(p0, mapP1, acBorder, rounding, 0, 1.6f * scale);
    }

    // --- Coordonnees X Y Z sous la carte ---
    if (s.minimapCoords) {
        char buf[64];
        snprintf(buf, sizeof(buf), "X: %d  Y: %d  Z: %d", (int)floorf(ex), (int)floorf(ey), (int)floorf(ez));
        const float fs = 11.f * scale;
        ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.f, buf);
        const float tx = c.x - ts.x * 0.5f, ty = mapP1.y + (coordH - ts.y) * 0.5f;
        for (int ox = -1; ox <= 1; ++ox) for (int oy = -1; oy <= 1; ++oy)
            if (ox || oy) dl->AddText(font, fs, ImVec2(tx + (float)ox, ty + (float)oy), IM_COL32(0, 0, 0, 210), buf);
        dl->AddText(font, fs, ImVec2(tx, ty), IM_COL32(236, 238, 248, 240), buf);
    }
    HudEnd();
}

// Message d'accueil : toast affiche quelques secondes a l'arrivee dans un monde/serveur
// (transition "pas de joueur local" -> "joueur local present"). Explique comment ouvrir le
// menu et rappelle la version. Dessine par-dessus tout, independamment du HUD.
void Hud::RenderWelcome() {
    const Settings& s = Config::GetSettings();
    // On suit l'IDENTITE du joueur (adresse du LocalPlayer, stable tant qu'on reste dans le
    // meme monde/serveur). LocalPlayer() peut renvoyer nullptr par intermittence pendant les
    // chargements : en comparant le pointeur, on n'affiche qu'une fois par monde, sans spam.
    static void*  shownFor = nullptr;  // joueur pour lequel le message a deja ete declenche
    static double showAt = -1.0;

    void* lp = Game::LocalPlayer();
    if (lp && lp != shownFor) {         // nouveau LocalPlayer -> nouveau monde/serveur
        shownFor = lp;
        if (s.welcomeMessage) showAt = ImGui::GetTime();
    }
    if (showAt < 0.0) return;

    const double dur = 6.0;
    const double t = ImGui::GetTime() - showAt;
    if (t > dur) { showAt = -1.0; return; }
    float alpha = 1.f;                                                 // fondu entree/sortie
    if (t < 0.3)            alpha = (float)(t / 0.3);
    else if (t > dur - 0.7) alpha = (float)((dur - t) / 0.7);
    alpha = alpha < 0.f ? 0.f : (alpha > 1.f ? 1.f : alpha);

    char line1[160];
    std::snprintf(line1, sizeof(line1), "Bienvenue sur Nexus v%s", Credits::kVersion);
    const char* line2 = "Appuie sur INSER pour ouvrir le menu";
    // Rappel du serveur de Nexus (desactivable : Nexus Network > Options)
    const char* line3 = nullptr;
    if (s.nexusPromo) {
        const Network::ServerInfo srv = Network::GetServer();
        if (NexusNet::OnNexus())  line3 = "Bon jeu sur Nexus Network !";
        else if (!srv.active)     line3 = "Viens jouer sur Nexus Network : nexusmcbe.net";
    }

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImFont* tf = Ui::TitleFont;
    const ImVec2 s1 = tf ? tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0.f, line1)
                         : ImGui::CalcTextSize(line1);
    const ImVec2 s2 = ImGui::CalcTextSize(line2);
    const ImVec2 s3 = line3 ? ImGui::CalcTextSize(line3) : ImVec2(0.f, 0.f);

    const float pad = 16.f, gap = 6.f;
    const float boxW = (std::max)((std::max)(s1.x, s2.x), s3.x) + pad * 2.f;
    const float boxH = s1.y + gap + s2.y + (line3 ? gap + s3.y : 0.f) + pad * 2.f;
    const float cx = disp.x * 0.5f;
    const float top = disp.y * 0.11f;
    const ImVec2 bmin(cx - boxW * 0.5f, top), bmax(cx + boxW * 0.5f, top + boxH);

    const ImVec4 ac = Ui::AccentColor(alpha);
    const ImU32  acU = ImGui::ColorConvertFloat4ToU32(ac);
    dl->AddRectFilled(bmin, bmax, IM_COL32(14, 12, 22, (int)(225 * alpha)), 10.f);
    dl->AddRect(bmin, bmax, acU, 10.f, 0, 2.f);

    float ty = top + pad;
    if (tf) dl->AddText(tf, tf->FontSize, ImVec2(cx - s1.x * 0.5f, ty), acU, line1);
    else    dl->AddText(ImVec2(cx - s1.x * 0.5f, ty), acU, line1);
    ty += s1.y + gap;
    dl->AddText(ImVec2(cx - s2.x * 0.5f, ty), IM_COL32(255, 255, 255, (int)(255 * alpha)), line2);
    if (line3) {
        ty += s2.y + gap;
        dl->AddText(ImVec2(cx - s3.x * 0.5f, ty), ImGui::ColorConvertFloat4ToU32(Ui::AccentColor(alpha * 0.9f)), line3);
    }
}

// Confirmation apres une capture d'ecran : bref flash blanc facon appareil photo + toast en bas.
void Hud::RenderScreenshotToast() {
    const unsigned long long shot = Screenshot::LastShotTick();
    if (shot == 0) return;
    const unsigned long long now = GetTickCount64();
    if (now < shot) return;
    const double age = (double)(now - shot) / 1000.0;
    const double dur = 1.8;
    if (age > dur) return;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 disp = ImGui::GetIO().DisplaySize;

    // Flash plein ecran, tres bref.
    const double flashDur = 0.14;
    if (age < flashDur) {
        const float a = (float)(1.0 - age / flashDur);
        dl->AddRectFilled(ImVec2(0, 0), disp, IM_COL32(255, 255, 255, (int)(150 * a)));
    }

    float alpha = 1.f;
    if (age < 0.15)           alpha = (float)(age / 0.15);
    else if (age > dur - 0.5) alpha = (float)((dur - age) / 0.5);
    alpha = alpha < 0.f ? 0.f : (alpha > 1.f ? 1.f : alpha);

    const char* txt = "Capture enregistrée";
    const ImVec2 ts = ImGui::CalcTextSize(txt);
    const float pad = 14.f, icon = 20.f, gap = 10.f;
    const float boxW = icon + gap + ts.x + pad * 2.f;
    const float boxH = (std::max)(ts.y, icon) + pad * 1.4f;
    const float cx = disp.x * 0.5f, by = disp.y * 0.88f;
    const ImVec2 bmin(cx - boxW * 0.5f, by), bmax(cx + boxW * 0.5f, by + boxH);
    const ImU32 acU = ImGui::ColorConvertFloat4ToU32(Ui::AccentColor(alpha));
    dl->AddRectFilled(bmin, bmax, IM_COL32(14, 12, 22, (int)(230 * alpha)), 10.f);
    dl->AddRect(bmin, bmax, acU, 10.f, 0, 2.f);
    // petite icone appareil photo
    const float ix = bmin.x + pad, iy = by + (boxH - icon) * 0.5f;
    dl->AddRectFilled(ImVec2(ix, iy + 4.f), ImVec2(ix + icon, iy + icon), acU, 3.f);
    dl->AddRectFilled(ImVec2(ix + icon * 0.32f, iy), ImVec2(ix + icon * 0.68f, iy + 5.f), acU, 1.f);
    dl->AddCircleFilled(ImVec2(ix + icon * 0.5f, iy + 4.f + (icon - 4.f) * 0.5f), icon * 0.24f,
                        IM_COL32(14, 12, 22, (int)(230 * alpha)), 14);
    dl->AddText(ImVec2(ix + icon + gap, by + (boxH - ts.y) * 0.5f),
                IM_COL32(255, 255, 255, (int)(255 * alpha)), txt);
}

// ---- Outils partages avec HudExtra.cpp (voir HudKit.h) ---------------------------------
#include "HudKit.h"
bool HudKit::BeginAnchored(const char* id, int& anchor, float mx, float my, float& x, float& y,
                           float scale, bool background, bool edit, float bgAlpha) {
    return BeginHudAnchored(id, anchor, mx, my, x, y, scale, background, edit, bgAlpha);
}
void HudKit::End() { HudEnd(); }
float HudKit::ResFactor() { return ::ResFactor(); }   // :: = celle de l'espace anonyme
bool HudKit::Camera(float& ex, float& ey, float& ez, float& pitch, float& yaw) {
    return GetCamera(ex, ey, ez, pitch, yaw);
}
