// Menu Nexus : barre laterale de categories, barre du haut (recherche, statut serveur,
// detacher), liste des modules avec interrupteurs et panneau de reglages a droite.
// Le menu peut aussi s'afficher dans sa propre fenetre Windows (voir DetachedMenu.cpp).
#define IMGUI_DEFINE_MATH_OPERATORS
#include "Ui.h"
#include "HudKit.h"
#include "modules/Waypoints.h"
#include "modules/Session.h"
#include "Client.h"
#include "Credits.h"
#include "core/Config.h"
#include "core/Logger.h"
#include "game/Game.h"
#include "modules/AutoSprint.h"
#include "hooks/MouseBlock.h"
#include "hooks/InputHook.h"
#include "hooks/FocusGrab.h"
#include "ui/DetachedMenu.h"
#include "modules/HealthBars.h"
#include "modules/Stats.h"
#include "modules/Zoom.h"
#include "modules/OwnNametag.h"
#include "modules/ThirdPersonNametag.h"
#include "modules/ChatSender.h"
#include "modules/ChatOverlay.h"
#include "modules/DiscordRPC.h"
#include "core/DiscordIpc.h"
#include "modules/Network.h"
#include "modules/Screenshot.h"
#include "modules/FpsBoost.h"
#include "modules/LiveOptions.h"
#include "core/GameOptions.h"
#include "modules/Hive.h"
#include "modules/NexusNet.h"
#include <windows.h>
#include <shellapi.h>   // apres windows.h (ShellExecuteW)
#include <imgui.h>
#include <imgui_stdlib.h>   // apres imgui.h
#include <atomic>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <string>

namespace {
    std::atomic<bool> g_menuOpen{ false };
    bool g_wasOpen = false;

    float g_cardX0 = 0.f, g_cardW = 0.f; // geometrie de la carte en cours (pour aligner les lignes)

    // Echelle du menu : suit la taille de la fenetre du jeu (1920x1080 = 100 %). Fixee au
    // debut de Menu::Render ; S(x) convertit une taille "en pixels a 100 %".
    float g_ui = 1.f;
    inline float S(float v) { return v * g_ui; }

    // ---- Couleurs ---------------------------------------------------------------
    // Couleur d'accent : delegue a Ui::AccentColor (partagee avec le HUD, rainbow-aware).
    ImVec4 Accent(float a = 1.f) { return Ui::AccentColor(a); }
    ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) {
        return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t };
    }
    ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

    // Logo Nexus facon "hero" : hexagone pointu a contour degrade + "N" + deux noeuds (violet / rose).
    void DrawNexusMark(ImDrawList* dl, ImVec2 c, float r) {
        auto L = [](ImU32 a, ImU32 b, float t){ ImVec4 A=ImGui::ColorConvertU32ToFloat4(a),B=ImGui::ColorConvertU32ToFloat4(b);
            return ImGui::ColorConvertFloat4ToU32(ImVec4(A.x+(B.x-A.x)*t,A.y+(B.y-A.y)*t,A.z+(B.z-A.z)*t,A.w+(B.w-A.w)*t)); };
        const ImU32 cTL=IM_COL32(167,139,250,255), cMid=IM_COL32(139,92,246,255),
                    cBR=IM_COL32(109,40,217,255),  cPink=IM_COL32(236,72,153,255);
        auto grad=[&](float t){ t=t<0?0:(t>1?1:t); return t<0.5f?L(cTL,cMid,t*2.f):L(cMid,cBR,(t-0.5f)*2.f); };
        ImVec2 hx[6]; float tv[6];
        for(int i=0;i<6;i++){ const float a=-1.5707963f+1.0471976f*i; hx[i]={c.x+std::cos(a)*r,c.y+std::sin(a)*r};
            tv[i]=0.5f+((hx[i].x-c.x)+(hx[i].y-c.y))/(2.4f*r); }
        const float hw=std::fmax(1.5f,r*0.11f);
        for(int i=0;i<6;i++){ const int j=(i+1)%6; dl->AddLine(hx[i],hx[j],grad((tv[i]+tv[j])*0.5f),hw); }
        const float s=r/46.f, w=8.f*s;
        const ImVec2 nBL=c+ImVec2(-16*s,22*s), nTL=c+ImVec2(-16*s,-16*s), nBR=c+ImVec2(16*s,16*s), nTR=c+ImVec2(16*s,-22*s);
        dl->AddLine(nBL,nTL,cMid,w); dl->AddLine(nTL,nBR,grad(0.62f),w); dl->AddLine(nBR,nTR,grad(0.8f),w);
        dl->AddCircleFilled(nBL,w*0.5f,cMid,12); dl->AddCircleFilled(nTR,w*0.5f,grad(0.8f),12);
        dl->AddCircleFilled(nTL,6.f*s,cTL,16);  dl->AddCircleFilled(nBR,6.f*s,cPink,16);
    }

    // Palette Nexus : fonds sombres legerement teintes de violet
    const ImVec4 kBg       (0.066f, 0.058f, 0.094f, 0.97f);
    const ImVec4 kSidebar  (0.047f, 0.040f, 0.072f, 1.00f);
    const ImVec4 kCard     (0.102f, 0.090f, 0.148f, 1.00f);
    const ImVec4 kFrame    (0.160f, 0.142f, 0.225f, 1.00f);
    const ImVec4 kFrameHov (0.205f, 0.182f, 0.285f, 1.00f);
    const ImVec4 kText     (0.945f, 0.935f, 0.975f, 1.00f);
    const ImVec4 kTextDim  (0.565f, 0.540f, 0.665f, 1.00f);

    void ApplyTheme() {
        ImGuiStyle& s = ImGui::GetStyle();
        s.WindowRounding = 12.f; s.ChildRounding = 10.f; s.FrameRounding = 6.f;
        s.GrabRounding = 6.f; s.PopupRounding = 8.f; s.ScrollbarRounding = 6.f;
        s.WindowBorderSize = 0.f; s.ChildBorderSize = 0.f; s.FrameBorderSize = 0.f;
        s.ItemSpacing = { 8.f, 8.f }; s.FramePadding = { 10.f, 6.f };
        s.GrabMinSize = 12.f; s.ScrollbarSize = 10.f;

        ImVec4* c = s.Colors;
        c[ImGuiCol_Text]                 = kText;
        c[ImGuiCol_TextDisabled]         = kTextDim;
        c[ImGuiCol_WindowBg]             = kBg;
        c[ImGuiCol_ChildBg]              = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_PopupBg]              = kCard;
        c[ImGuiCol_Border]               = ImVec4(1, 1, 1, 0.06f);
        c[ImGuiCol_FrameBg]              = kFrame;
        c[ImGuiCol_FrameBgHovered]       = kFrameHov;
        c[ImGuiCol_FrameBgActive]        = kFrameHov;
        c[ImGuiCol_SliderGrab]           = Accent();
        c[ImGuiCol_SliderGrabActive]     = Mix(Accent(), ImVec4(1, 1, 1, 1), 0.25f);
        c[ImGuiCol_CheckMark]            = Accent();
        c[ImGuiCol_Button]               = kFrame;
        c[ImGuiCol_ButtonHovered]        = kFrameHov;
        c[ImGuiCol_ButtonActive]         = Accent(0.8f);
        c[ImGuiCol_Header]               = Accent(0.25f);
        c[ImGuiCol_HeaderHovered]        = Accent(0.35f);
        c[ImGuiCol_HeaderActive]         = Accent(0.45f);
        c[ImGuiCol_Separator]            = ImVec4(1, 1, 1, 0.07f);
        c[ImGuiCol_ScrollbarBg]          = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_ScrollbarGrab]        = kFrame;
        c[ImGuiCol_ScrollbarGrabHovered] = kFrameHov;
        c[ImGuiCol_ScrollbarGrabActive]  = Accent(0.8f);
    }

    // ---- Widgets ----------------------------------------------------------------
    // Interrupteur anime facon smartphone
    bool ToggleSwitch(const char* id, bool* v, bool enabled = true) {
        const float h = ImGui::GetFrameHeight() * 0.82f, w = h * 1.8f;
        const ImVec2 p = ImGui::GetCursorScreenPos();

        bool clicked = ImGui::InvisibleButton(id, { w, h }) && enabled;
        if (clicked) *v = !*v;
        const bool hovered = enabled && ImGui::IsItemHovered();

        float* t = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID(), *v ? 1.f : 0.f);
        if (FpsBoost::ReducedFx()) *t = *v ? 1.f : 0.f;   // Boost FPS : bascule sans animation
        else *t += ((*v ? 1.f : 0.f) - *t) * std::min(1.f, ImGui::GetIO().DeltaTime * 14.f);

        const float a = enabled ? 1.f : 0.35f;
        ImVec4 bg = Mix(ImVec4(0.24f, 0.25f, 0.29f, a), Accent(a), *t);
        if (hovered) bg = Mix(bg, ImVec4(1, 1, 1, a), 0.08f);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, p + ImVec2(w, h), U32(bg), h * 0.5f);
        const float r = h * 0.5f - 3.f;
        dl->AddCircleFilled({ p.x + h * 0.5f + (w - h) * *t, p.y + h * 0.5f }, r, IM_COL32(255, 255, 255, int(255 * a)));
        return clicked;
    }

    // Selecteur a boutons (remplace les listes deroulantes)
    bool Segmented(const char* id, int* v, const char* const* items, int n) {
        ImGui::PushID(id);
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float totalW = ImGui::GetContentRegionAvail().x;
        const float gap = 6.f;
        const float h = ImGui::GetFrameHeight();
        const float cellW = (totalW - gap * (n - 1)) / n;   // chaque bouton + un ecart net entre eux
        bool changed = false;
        for (int i = 0; i < n; ++i) {
            ImGui::SetCursorScreenPos({ start.x + i * (cellW + gap), start.y });   // position absolue : pas de chevauchement
            const bool sel = *v == i;
            ImGui::PushStyleColor(ImGuiCol_Button, sel ? Accent(0.85f) : kFrame);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, sel ? Accent() : kFrameHov);
            ImGui::PushStyleColor(ImGuiCol_Text, sel ? ImVec4(0.05f, 0.05f, 0.06f, 1.f) : kText);
            if (ImGui::Button(items[i], { cellW, h })) { *v = i; changed = true; }
            ImGui::PopStyleColor(3);
        }
        // Reserve la hauteur de la rangee pour que la suite se place en dessous.
        ImGui::SetCursorScreenPos(start);
        ImGui::Dummy({ totalW, h });
        ImGui::PopID();
        return changed;
    }

    // Carte de module : titre, description, interrupteur a droite.
    // Renvoie true si le contenu (reglages) doit etre affiche.
    std::unordered_map<std::string, bool> g_expanded;   // etat deplie/replie par carte

    // Carte de module : clic sur l'en-tete = deplier/replier les reglages ; l'interrupteur
    // ne fait qu'activer/desactiver. Les cartes sans interrupteur (reglages generaux) restent
    // toujours ouvertes.
    // perfCost : 0 = aucun badge, 1 = impact moyen, 2 = impact lourd (petit PC).
    bool BeginCard(const char* id, const char* title, const char* desc, bool* toggle = nullptr, bool available = true, bool hasSettings = true, bool collapsibleNoToggle = false, int perfCost = 0) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { S(16.f), S(14.f) });
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kCard);
        ImGui::BeginChild(id, { 0.f, 0.f }, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        g_cardX0 = ImGui::GetCursorPosX();
        g_cardW = ImGui::GetContentRegionAvail().x;

        const bool hasSwitch   = (toggle != nullptr);                                         // interrupteur maitre (independant)
        const bool collapsible = hasSettings && (toggle != nullptr || collapsibleNoToggle);   // fleche + corps dépliable
        bool& expanded = g_expanded[id];

        const float switchW = hasSwitch ? ImGui::GetFrameHeight() * 0.82f * 1.8f : 0.f;
        const float chevronW = collapsible ? S(20.f) : 0.f;
        const ImVec2 headerPos = ImGui::GetCursorScreenPos();

        // Contenu de l'en-tete (titre + description), dessine comme du texte non cliquable.
        ImGui::BeginGroup();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + chevronW);
        ImGui::TextUnformatted(title);
        const ImVec2 titleMin = ImGui::GetItemRectMin(), titleMax = ImGui::GetItemRectMax();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + chevronW);
        ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
        ImGui::PushTextWrapPos(g_cardX0 + g_cardW - switchW - 10.f);
        ImGui::TextUnformatted(desc);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::EndGroup();
        const float headerH = ImGui::GetItemRectSize().y;

        // Badge d'avertissement perf, a droite du titre (ne perturbe pas la mise en page).
        if (perfCost > 0) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const char* txt = perfCost >= 2 ? "LOURD" : "MOYEN";
            const ImU32 bg  = perfCost >= 2 ? IM_COL32(220, 70, 70, 55)  : IM_COL32(230, 170, 60, 50);
            const ImU32 fg  = perfCost >= 2 ? IM_COL32(255, 150, 150, 255) : IM_COL32(255, 212, 130, 255);
            const ImVec2 ts = ImGui::CalcTextSize(txt);
            const float padx = 5.f;
            const ImVec2 p0(titleMax.x + 8.f, titleMin.y - 1.f);
            const ImVec2 p1(p0.x + ts.x + padx * 2.f, titleMax.y + 1.f);
            dl->AddRectFilled(p0, p1, bg, 4.f);
            dl->AddText(ImVec2(p0.x + padx, (p0.y + p1.y - ts.y) * 0.5f), fg, txt);
        }

        // Interrupteur a droite (capture ses clics en premier).
        if (hasSwitch) {
            ImGui::SameLine(g_cardX0 + g_cardW - switchW);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (headerH - ImGui::GetFrameHeight() * 0.82f) * 0.5f);
            ToggleSwitch("##toggle", toggle, available);
        }

        // Zone cliquable de l'en-tete (titre/description) : deplie / replie.
        if (collapsible) {
            ImGui::SetCursorScreenPos(headerPos);
            if (ImGui::InvisibleButton("##hdr", { g_cardW - switchW - 8.f, headerH })) expanded = !expanded;
            const bool hov = ImGui::IsItemHovered();
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

            // Chevron
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 c = headerPos + ImVec2(6.f, ImGui::GetTextLineHeight() * 0.5f + 1.f);
            const ImU32 col = U32(hov ? kText : kTextDim);
            if (expanded) {   // v
                dl->AddLine(c + ImVec2(-4, -2), c + ImVec2(0, 2), col, 1.8f);
                dl->AddLine(c + ImVec2(0, 2), c + ImVec2(4, -2), col, 1.8f);
            } else {          // >
                dl->AddLine(c + ImVec2(-2, -4), c + ImVec2(2, 0), col, 1.8f);
                dl->AddLine(c + ImVec2(2, 0), c + ImVec2(-2, 4), col, 1.8f);
            }
        }

        // Dépliable -> suit l'etat ; interrupteur seul -> pas de corps ; carte info -> toujours visible.
        const bool showContent = collapsible ? expanded : (hasSwitch ? false : true);
        if (showContent && collapsible) {
            ImGui::Dummy({ 0.f, 2.f });
            ImGui::Separator();
            ImGui::Dummy({ 0.f, 2.f });
        }
        return showContent;
    }

    void EndCard() {
        ImGui::EndChild();
        ImGui::Dummy({ 0.f, 4.f });
    }

    // Ligne "libelle .......... widget" dans une carte
    void RowLabel(const char* label) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(g_cardX0 + g_cardW * 0.42f);
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    // Petit "!" d'aide : affiche une infobulle au survol.
    void HelpMarker(const char* desc) {
        const auto& ac = Config::GetSettings().accent;
        ImGui::TextColored(ImVec4(ac[0], ac[1], ac[2], 1.f), "(!)");
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 20.f);
            ImGui::TextUnformatted(desc);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    // Comme RowLabel mais avec un "!" d'aide (infobulle) juste apres le libelle.
    void RowLabelHelp(const char* label, const char* help) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(0.f, 5.f);
        HelpMarker(help);
        ImGui::SameLine(g_cardX0 + g_cardW * 0.42f);
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    // Note sous une fonction "solo uniquement" : explication + etat actuel (bloque ou actif).
    void SoloOnlyNote(const char* text) {
        const bool allowed = Network::SoloFeaturesAllowed();
        ImGui::PushTextWrapPos(0.f);
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 180, 60, 255));
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
        if (allowed) ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1.f), "Actif (monde solo).");
        else         ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1.f), "Bloqué : %s.", Network::SoloFeaturesReason());
        ImGui::PopTextWrapPos();
        ImGui::Dummy({ 0.f, 3.f });
    }

    void RowToggle(const char* label, bool* v) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        const float w = ImGui::GetFrameHeight() * 0.82f * 1.8f;
        ImGui::SameLine(g_cardX0 + g_cardW - w);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetFrameHeight() * 0.09f);
        ImGui::PushID(label);
        ToggleSwitch("##t", v);
        ImGui::PopID();
    }

    // Repere jaune "recommande petit PC" sur le dernier slider dessine : une marque a la
    // valeur conseillee + une infobulle jaune nommant cette valeur au survol.
    void RecoMarker(float reco, float lo, float hi, const char* valueText) {
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        const ImGuiStyle& st = ImGui::GetStyle();
        const float grab = st.GrabMinSize * 0.5f + st.FramePadding.x;
        float t = (reco - lo) / (hi - lo); t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        const float x = mn.x + grab + t * (mx.x - mn.x - 2.f * grab);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 yel = IM_COL32(255, 205, 70, 255);
        dl->AddLine(ImVec2(x, mn.y + 1.f), ImVec2(x, mx.y - 1.f), IM_COL32(255, 205, 70, 150), 2.f);
        dl->AddCircleFilled(ImVec2(x, mn.y - 1.f), 3.f, yel, 12);
        if (ImGui::IsItemHovered()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.80f, 0.27f, 1.f));
            ImGui::SetTooltip("Recommandé petit PC : %s", valueText);
            ImGui::PopStyleColor();
        }
    }
    bool RecoSliderInt(const char* id, int* v, int lo, int hi, const char* fmt, int reco, const char* recoText) {
        const bool r = ImGui::SliderInt(id, v, lo, hi, fmt);
        RecoMarker((float)reco, (float)lo, (float)hi, recoText);
        return r;
    }
    bool RecoSliderFloat(const char* id, float* v, float lo, float hi, const char* fmt, float reco,
                         const char* recoText, ImGuiSliderFlags flags = 0) {
        const bool r = ImGui::SliderFloat(id, v, lo, hi, fmt, flags);
        RecoMarker(reco, lo, hi, recoText);
        return r;
    }

    // Mini ecran cliquable : 6 positions predefinies (coins et centres haut/bas)
    // withHotbar : ajoute deux points en bas (de part et d'autre du centre) representant
    // "a gauche / a droite de la hotbar" (ancres 7 et 8).
    void AnchorPicker(int* anchor, bool withHotbar = false) {
        const float w = S(168.f), h = S(94.f);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy({ w, h });
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, p + ImVec2(w, h), U32(kFrame), 8.f);
        dl->AddRect(p, p + ImVec2(w, h), U32(ImVec4(1, 1, 1, 0.10f)), 8.f, 0, 1.5f);

        const float pad = S(14.f), r = S(8.f);
        const float left = p.x + pad, span = w - 2 * pad;
        const float botY = p.y + h - pad;

        // Petite "hotbar" dessinee en bas-centre pour reperer les positions 7/8.
        if (withHotbar) {
            const float hbw = span * 0.34f, hbh = 7.f;
            dl->AddRectFilled({ p.x + w * 0.5f - hbw * 0.5f, botY - hbh * 0.5f },
                              { p.x + w * 0.5f + hbw * 0.5f, botY + hbh * 0.5f }, U32(ImVec4(1, 1, 1, 0.22f)), 2.f);
        }

        auto point = [&](int id, ImVec2 c, float rad) {
            ImGui::SetCursorScreenPos(c - ImVec2(rad + 4, rad + 4));
            ImGui::PushID(id);
            if (ImGui::InvisibleButton("##a", { 2 * rad + 8, 2 * rad + 8 })) *anchor = id;
            const bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            const bool sel = *anchor == id;
            dl->AddCircleFilled(c, sel ? rad : rad - 2.f, U32(sel ? Accent() : (hov ? kTextDim : ImVec4(1, 1, 1, 0.18f))));
            if (sel) dl->AddCircle(c, rad + 3.f, U32(Accent(0.5f)), 0, 1.5f);
        };

        for (int i = 0; i < 6; ++i) {
            const int col = i % 3, row = i / 3;
            point(i + 1, ImVec2(left + span * 0.5f * col, row == 0 ? p.y + pad : botY), r);
        }
        if (withHotbar) {                                   // 7 = gauche hotbar, 8 = droite hotbar
            point(7, ImVec2(left + span * 0.30f, botY), r - 1.f);
            point(8, ImVec2(left + span * 0.70f, botY), r - 1.f);
        }
        ImGui::SetCursorScreenPos({ p.x, p.y + h + ImGui::GetStyle().ItemSpacing.y });
    }

    // Bloc de controles de position unifie (tous les HUD) : libelle "Position" + rectangle
    // (picker avec points hotbar) centre a cote, puis position libre, ecart/marge et hauteur.
    // 'tag' unique par module.
    // scale (optionnel) : taille du HUD, heritee du systeme de position. minScale depend du
    // contenu du module (texte seul -> petit mini ; icones -> mini plus grand) pour qu'il reste
    // toujours lisible. Passer scale=nullptr pour un module sans reglage de taille.
    void PosControls(const char* tag, int& anchor, float& marginX, float& marginY,
                     float* scale = nullptr, float minScale = 0.6f, float maxScale = 3.0f,
                     float* bgAlpha = nullptr) {
        char id[48];
        const bool free = (anchor == 0);

        // Libelle a gauche, rectangle centre dans l'espace a droite.
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Position");
        const float availX0 = g_cardX0 + g_cardW * 0.42f;
        const float availW  = g_cardW - g_cardW * 0.42f;
        const float pickerW = S(168.f);
        const float off = (availW - pickerW) * 0.5f;
        ImGui::SameLine(availX0 + (off > 0.f ? off : 0.f));
        ImGui::BeginGroup();
        AnchorPicker(&anchor, true);   // 6 ancres + 2 points hotbar (7/8)
        snprintf(id, sizeof(id), "Position libre (à faire glisser)##%s", tag);
        if (ImGui::RadioButton(id, free)) anchor = 0;
        ImGui::EndGroup();

        // Horizontal : decalage SIGNE centre sur 0 (gauche < 0 < droite). Vertical : marge depuis
        // le bord. Slider visible + Ctrl+clic pour saisir une valeur exacte au clavier.
        //
        // IMPORTANT : la saisie clavier native d'ImGui (Ctrl+clic) repose sur l'etat des
        // modificateurs, qu'ImGui lit via GetKeyState -- or notre hook clavier bas-niveau BLOQUE
        // les touches, donc ImGui croit toujours Ctrl relache. On gere donc tout nous-memes :
        // on lit le Ctrl PHYSIQUE (GetAsyncKeyState) et on bascule le slider en InputFloat.
        static char g_editId[64] = "";   // id du slider en cours de saisie (vide = aucun)
        static int  g_editFrames = 0;    // images ecoulees depuis l'ouverture (laisse le focus s'etablir)
        auto marginSlider = [&](const char* label, const char* sid, float* v, float lo, float hi) {
            RowLabel(label);
            snprintf(id, sizeof(id), "%s%s", sid, tag);
            const bool editing = (strcmp(g_editId, id) == 0);
            if (editing) {
                if (g_editFrames == 0) ImGui::SetKeyboardFocusHere();
                ++g_editFrames;
                const bool enter = ImGui::InputFloat(id, v, 0.f, 0.f, "%.0f",
                    ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
                const bool active = ImGui::IsItemActive();
                // Valide sur Entree, ou quand le champ perd le focus (clic ailleurs). Le delai de
                // 2 images evite de fermer avant que le focus clavier ne soit reellement pris.
                if (enter || (g_editFrames > 2 && !active)) {
                    if (*v < lo) *v = lo; else if (*v > hi) *v = hi;   // borne au min/max
                    g_editId[0] = '\0'; g_editFrames = 0;
                }
            } else {
                const float before = *v;
                ImGui::SliderFloat(id, v, lo, hi, "%.0f px",
                    ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
                if (*v < lo) *v = lo; else if (*v > hi) *v = hi;
                // Ctrl + clic sur le slider -> bascule en saisie clavier (sans laisser le clic
                // deplacer la valeur : on restaure la valeur d'avant le clic). On lit le Ctrl via
                // notre hook clavier (g_kb), car GetAsyncKeyState ne voit pas une touche bloquee.
                const bool ctrl = FocusGrab::IsCtrlDown();
                if (ctrl && ImGui::IsItemClicked()) {
                    *v = before;
                    strncpy(g_editId, id, sizeof(g_editId) - 1); g_editId[sizeof(g_editId) - 1] = '\0';
                    g_editFrames = 0;
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Ctrl+clic pour saisir une valeur exacte (bornee au min/max)");
            }
        };
        if (!free) {
            marginSlider("Décalage horizontal", "##mgx", &marginX, -2000.f, 2000.f);
            marginSlider("Marge verticale",     "##mgy", &marginY, 0.f, 2000.f);
        }
        // Taille du HUD (heritee, comme la position). Le minimum depend du contenu du module :
        // on borne pour que le HUD ne descende jamais sous une taille lisible.
        if (scale) {
            RowLabel("Taille");
            snprintf(id, sizeof(id), "##size%s", tag);
            ImGui::SliderFloat(id, scale, minScale, maxScale, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
            if (*scale < minScale) *scale = minScale; else if (*scale > maxScale) *scale = maxScale;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Taille du HUD (minimum adapte au contenu pour rester lisible)");
        }
        // Opacite du fond et de la bordure (heritee, comme la position). Le texte et les icones
        // restent pleinement opaques. 0 % = fond/bordure invisibles, 100 % = pleinement visibles.
        if (bgAlpha) {
            RowLabel("Opacité du fond");
            snprintf(id, sizeof(id), "##bga%s", tag);
            float pct = *bgAlpha * 100.f;
            if (ImGui::SliderFloat(id, &pct, 0.f, 100.f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp))
                *bgAlpha = std::clamp(pct / 100.f, 0.f, 1.f);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Opacite du fond et de la bordure (le texte reste opaque)");
        }
        // Barre de separation entre le bloc Position (herite) et les options propres au module.
        ImGui::Dummy({ 0.f, 4.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 4.f });
    }

    // ---- Choix d'une touche ------------------------------------------------------------
    std::string KeyName(int vk) {
        switch (vk) {
            case 0:          return "Aucune";
            case VK_LBUTTON: return "Clic gauche";
            case VK_RBUTTON: return "Clic droit";
            case VK_MBUTTON: return "Clic molette";
            case VK_XBUTTON1: return "Souris 4";
            case VK_XBUTTON2: return "Souris 5";
        }
        UINT sc = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
        if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN || vk == VK_INSERT || vk == VK_DELETE ||
            vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT || vk == VK_RCONTROL || vk == VK_RMENU)
            sc |= 0x100;   // touche etendue
        wchar_t wname[64] = L"";
        if (GetKeyNameTextW(static_cast<LONG>(sc << 16), wname, 64) > 0) {
            char name[128];
            WideCharToMultiByte(CP_UTF8, 0, wname, -1, name, sizeof(name), nullptr, nullptr);
            return name;
        }
        char buf[16];
        snprintf(buf, sizeof(buf), "Touche %d", vk);
        return buf;
    }

    // Bouton "touche" : clic, puis appui sur la touche voulue (Echap = annuler)
    bool KeyBindButton(const char* id, int* vk) {
        static const char* capturing = nullptr;
        static bool waitRelease = false;
        const bool active = capturing == id;
        bool changed = false;

        std::string label = active ? "Appuie sur une touche..." : KeyName(*vk);
        label += "##";
        label += id;
        ImGui::PushStyleColor(ImGuiCol_Button, active ? Accent(0.85f) : kFrame);
        ImGui::PushStyleColor(ImGuiCol_Text, active ? ImVec4(0.05f, 0.04f, 0.08f, 1.f) : kText);
        if (ImGui::Button(label.c_str(), { -FLT_MIN, 0.f }) && !active) { capturing = id; waitRelease = true; }
        ImGui::PopStyleColor(2);

        if (capturing == id) {
            // On attend que le clic qui a lance la capture soit relache, puis on lit la 1re touche appuyee
            bool any = false;
            for (int k = 1; k < 255; ++k) if (GetAsyncKeyState(k) & 0x8000) { any = true; break; }
            if (waitRelease) { if (!any) waitRelease = false; }
            else {
                for (int k = 1; k < 255; ++k) {
                    if (k == VK_SHIFT || k == VK_CONTROL || k == VK_MENU) continue;   // versions G/D utilisees
                    if (!(GetAsyncKeyState(k) & 0x8000)) continue;
                    if (k == VK_ESCAPE) { capturing = nullptr; break; }
                    if (k == VK_INSERT || k == VK_END) continue;                    // touches de Nexus
                    if (k == VK_LBUTTON || k == VK_RBUTTON) continue;               // clics jeu : jamais une touche
                    *vk = k == VK_LSHIFT || k == VK_RSHIFT ? VK_SHIFT : k == VK_LCONTROL || k == VK_RCONTROL ? VK_CONTROL
                        : k == VK_LMENU || k == VK_RMENU ? VK_MENU : k;
                    capturing = nullptr;
                    changed = true;
                    break;
                }
            }
        }
        return changed;
    }

    void ColorSwatches(float* accent) {
        static const float presets[][3] = {
            { 0.62f, 0.46f, 1.00f }, { 0.30f, 0.62f, 1.00f }, { 0.30f, 0.82f, 0.55f },
            { 1.00f, 0.42f, 0.64f }, { 1.00f, 0.63f, 0.25f }, { 0.95f, 0.34f, 0.34f },
        };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float d = ImGui::GetFrameHeight();
        for (int i = 0; i < IM_ARRAYSIZE(presets); ++i) {
            if (i) ImGui::SameLine(0.f, 8.f);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##sw", { d, d })) std::copy(presets[i], presets[i] + 3, accent);
            ImGui::PopID();
            const ImVec2 c = p + ImVec2(d * 0.5f, d * 0.5f);
            const bool sel = std::abs(accent[0] - presets[i][0]) + std::abs(accent[1] - presets[i][1]) +
                             std::abs(accent[2] - presets[i][2]) < 0.01f;
            dl->AddCircleFilled(c, d * 0.5f - 3.f, U32(ImVec4(presets[i][0], presets[i][1], presets[i][2], 1.f)));
            if (sel || ImGui::IsItemHovered())
                dl->AddCircle(c, d * 0.5f - 0.5f, IM_COL32(255, 255, 255, sel ? 230 : 90), 0, 2.f);
        }
        ImGui::SameLine(0.f, 12.f);
        ImGui::ColorEdit3("##custom", accent, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
    }


    // ---- Modules vanilla : reglages (corps des cartes) ------------------------------
    // Chaque Body* ne dessine que les reglages ; la carte (titre, interrupteur) est autour.
    void BodyCoords(Settings& s) {
        PosControls("coords", s.coordsAnchor, s.coordsMargin, s.coordsHotbarY, &s.coordsScale, 0.6f, 3.0f, &s.coordsBgAlpha);
        RowToggle("Direction et cap", &s.coordsShowDir);
        RowToggle("Chunk", &s.coordsShowChunk);
        RowToggle("Équivalent Nether / Monde (portails)", &s.coordsShowNether);
    }

    void BodyKeystrokes(Settings& s) {
        PosControls("keys", s.keysAnchor, s.keysMargin, s.keysHotbarY, &s.keysScale, 0.5f, 2.5f, &s.keysBgAlpha);
        RowToggle("Clics souris", &s.keysShowMouse);
        if (s.keysShowMouse) RowToggle("CPS sur les clics", &s.keysShowCps);
        RowToggle("Barre d'espace", &s.keysShowSpace);
        ImGui::TextDisabled("Les lettres suivent ton clavier (ZQSD en AZERTY).");
    }

    void BodyClock(Settings& s) {
        PosControls("clock", s.clockAnchor, s.clockMargin, s.clockHotbarY, &s.clockScale, 0.6f, 3.0f, &s.clockBgAlpha);
        static const char* fmts[] = { "24 h", "12 h" };
        int f = s.clock24h ? 0 : 1;
        RowLabel("Format");
        if (Segmented("clockfmt", &f, fmts, 2)) s.clock24h = (f == 0);
        RowToggle("Secondes", &s.clockSeconds);
        RowToggle("Durée de la session", &s.clockSession);
    }

    void BodySpeed(Settings& s) {
        PosControls("speed", s.speedAnchor, s.speedMargin, s.speedHotbarY, &s.speedScale, 0.6f, 3.0f, &s.speedBgAlpha);
        RowToggle("Compter la vitesse verticale", &s.speedVertical);
    }

    void BodyWaypoints(Settings& s) {
        PosControls("waypoint", s.waypointAnchor, s.waypointMargin, s.waypointHotbarY, &s.waypointScale, 0.6f, 3.0f, &s.waypointBgAlpha);
        RowLabel("Touche « enregistrer »");  KeyBindButton("wpkey", &s.waypointKey);
        RowToggle("Enregistrer le point de mort", &s.waypointDeath);
        ImGui::Dummy({ 0.f, 2.f });
        ImGui::Separator();
        ImGui::Dummy({ 0.f, 2.f });

        const std::string world = Waypoints::CurrentWorld();
        ImGui::TextDisabled("Monde : %s", world == "solo" ? "solo" : world.c_str());
        auto& all = Waypoints::All();
        const auto idx = Waypoints::CurrentIndices();
        const bool inGame = Game::LocalPlayer() != nullptr;
        ImGui::BeginDisabled(!inGame);
        if (ImGui::Button("+ Enregistrer ma position", { -FLT_MIN, 0.f })) Waypoints::AddCurrent(nullptr, false);
        ImGui::EndDisabled();
        if (idx.empty()) { ImGui::TextDisabled("Aucun repère dans ce monde."); return; }

        // Cible du HUD : le plus proche, ou un repere choisi (bouton rond).
        if (ImGui::RadioButton("Le plus proche##wpnear", s.waypointSelected < 0 ||
                               std::find(idx.begin(), idx.end(), s.waypointSelected) == idx.end()))
            s.waypointSelected = -1;
        int toDelete = -1;
        const float avail = ImGui::GetContentRegionAvail().x;
        for (int i : idx) {
            ImGui::PushID(i);
            if (ImGui::RadioButton("##sel", s.waypointSelected == i)) s.waypointSelected = i;
            ImGui::SameLine();
            ImGui::SetNextItemWidth(avail * 0.42f);
            ImGui::InputTextWithHint("##name", "Nom", &all[i].name);
            if (ImGui::IsItemDeactivatedAfterEdit()) Waypoints::Save();
            ImGui::SameLine();
            ImGui::TextDisabled("%d %d %d", all[i].x, all[i].y, all[i].z);
            ImGui::SameLine(avail - 36.f);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.14f, 0.22f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.65f, 0.18f, 0.28f, 1.f));
            if (ImGui::Button("X", { 36.f, 0.f })) toDelete = i;
            ImGui::PopStyleColor(2);
            ImGui::PopID();
        }
        if (toDelete >= 0) Waypoints::Remove(toDelete);
    }

    void BodyDurabilityAlert(Settings& s) {
        RowLabel("Alerte sous");  ImGui::SliderInt("##duraalert", &s.duraAlertPct, 1, 50, "%d %%");
        RowToggle("Surveiller l'objet en main", &s.duraAlertHeld);
        ImGui::TextDisabled("Une notification apparaît une fois par objet, jusqu'à sa réparation.");
    }

    // Boost FPS : reglages du jeu (appliques par le launcher) + allegements Nexus.
    void BoostNote(const char* text) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("%s", text);
        ImGui::PopTextWrapPos();
    }
    void BodyFpsBoost(Settings& s) {
        auto& b = s.fpsBoost;
        // Etat dans le jeu : options.txt n'est relu par Minecraft qu'au lancement.
        ImGui::PushTextWrapPos(0.f);
        const ImVec4 green(0.45f, 0.85f, 0.45f, 1.f), orange(1.f, 0.70f, 0.25f, 1.f);
        if (FpsBoost::OptionsFiles() == 0)
            ImGui::TextColored(orange, "Réglages de Minecraft introuvables : seuls les allègements de Nexus s'appliquent.");
        else if (FpsBoost::PendingRestart())
            ImGui::TextColored(orange, "Ferme puis relance Minecraft pour appliquer les réglages du jeu (Minecraft ne les lit qu'au démarrage).");
        else if (b.enabled)
            ImGui::TextColored(green, "Actif dans le jeu.");
        ImGui::PopTextWrapPos();
        ImGui::Dummy({ 0.f, 4.f });

        ImGui::TextUnformatted("Coupé dans le jeu");
        RowToggle("Graphismes Fancy et éclatants", &b.simpleGraphics);
        RowToggle("Particules lointaines", &b.particles);
        RowToggle("Animations (menus, astuces, vue)", &b.animations);
        RowToggle("Nuages", &b.clouds);
        RowToggle("Ciel détaillé", &b.fancySky);
        RowToggle("Feuilles transparentes", &b.leaves);
        RowToggle("Éclairage lisse", &b.smoothLighting);
        RowToggle("Bulles sous l'eau", &b.waterParticles);
        RowToggle("Anticrénelage", &b.antialiasing);
        RowToggle("Ombres et reflets des Graphismes éclatants", &b.vibrantLight);
        RowToggle("Particules et animations de textures (pack Nexus)", &b.pack);
        RowToggle("Synchro verticale (VSync)", &b.vsync);
        BoostNote("Activé = coupé. « Graphismes Fancy », « Feuilles transparentes » et « Éclairage lisse » peuvent faire PERDRE des FPS "
                  "sur certaines cartes graphiques : désactivés par défaut, à tester chez toi. « Ombres et reflets » baisse seulement la qualité des ombres, reflets et brouillard des Graphismes éclatants. Le pack retire les particules décoratives (feuilles, fumées, gouttes, flammes de torche, portails…) et fige les textures animées (eau, lave, feu, algues, lanternes…), mais garde les particules utiles (coups critiques, totems, potions, perles). Sans VSync, les FPS ne sont plus bloqués mais l'image peut se « déchirer » : à essayer. "
                  "Tout revient comme avant si tu désactives le boost.");
        ImGui::Dummy({ 0.f, 4.f });

        // Distance de rendu : le plus gros levier, mais on voit moins loin -> au choix du joueur.
        {
            static const char* dists[] = { "Inchangée", "16 chunks", "12 chunks", "8 chunks" };
            static const int   vals[]  = { 0, 16, 12, 8 };
            int sel = 0;
            for (int i = 0; i < 4; ++i) if (b.renderDistance == vals[i]) sel = i;
            RowLabel("Distance de rendu max");
            if (Segmented("bstdist", &sel, dists, 4)) b.renderDistance = vals[sel];
            BoostNote("Le réglage qui fait gagner le plus, surtout avec beaucoup d'arbres ou de relief. "
                      "Tu vois moins loin, donc c'est à toi de choisir. Ne monte jamais au-dessus de ta distance actuelle.");
        }
        ImGui::Dummy({ 0.f, 4.f });

        ImGui::TextUnformatted("Nexus");
        RowToggle("Priorité haute pour Minecraft", &s.fpsBoostPriority);
        BoostNote("Windows donne plus de temps processeur à Minecraft et ne le bride plus en mode économie d'énergie. "
                  "Les animations du menu et du HUD de Nexus sont aussi coupées. Effet immédiat.");
    }

    void BodyCrosshair(Settings& s) {
        // Preregles : un clic donne un reticule complet, a ajuster ensuite
        struct Preset { const char* name; int style; float size, th, gap; float col[4]; bool outline; };
        static const Preset presets[] = {
            { "Classique",   0, 8.f, 2.f, 3.f, { 1.f, 1.f, 1.f, 1.f },    true  },
            { "Compétitif",  3, 5.f, 1.5f, 2.f, { 0.2f, 1.f, 0.4f, 1.f }, true  },
            { "Point rouge", 1, 4.f, 3.f, 0.f, { 1.f, 0.25f, 0.25f, 1.f }, true  },
            { "Cercle",      5, 9.f, 1.5f, 0.f, { 0.3f, 0.9f, 1.f, 1.f },  false },
        };
        ImGui::TextDisabled("Préréglages");
        for (int i = 0; i < IM_ARRAYSIZE(presets); ++i) {
            if (i) ImGui::SameLine(0.f, 4.f);
            if (ImGui::Button(presets[i].name)) {
                const Preset& p = presets[i];
                s.crosshairStyle = p.style; s.crosshairSize = p.size; s.crosshairThickness = p.th; s.crosshairGap = p.gap;
                for (int k = 0; k < 4; ++k) s.crosshairColor[k] = p.col[k];
                s.crosshairOutline = p.outline; s.crosshairAccent = false;
            }
        }
        ImGui::Dummy({ 0.f, 2.f });
        static const char* styles[] = { "Croix", "Point", "Cercle", "Croix + point", "T", "Cercle + point", "Carré" };
        RowLabel("Forme");
        if (s.crosshairStyle < 0 || s.crosshairStyle >= IM_ARRAYSIZE(styles)) s.crosshairStyle = 0;
        ImGui::Combo("##chstyle", &s.crosshairStyle, styles, IM_ARRAYSIZE(styles));
        RowLabel("Taille");      ImGui::SliderFloat("##chsize", &s.crosshairSize, 2.f, 30.f, "%.0f px");
        RowLabel("Épaisseur");   ImGui::SliderFloat("##chth", &s.crosshairThickness, 1.f, 6.f, "%.1f px");
        if (s.crosshairStyle == 0 || s.crosshairStyle == 3 || s.crosshairStyle == 4) {
            RowLabel("Écart");   ImGui::SliderFloat("##chgap", &s.crosshairGap, 0.f, 15.f, "%.0f px");
        }
        RowToggle("Couleur d'accent", &s.crosshairAccent);
        if (!s.crosshairAccent) {
            RowLabel("Couleur");
            ImGui::ColorEdit4("##chcol", s.crosshairColor, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar);
        } else {
            RowLabel("Opacité"); ImGui::SliderFloat("##chalpha", &s.crosshairColor[3], 0.2f, 1.f, "%.2f");
        }
        RowToggle("Contour noir", &s.crosshairOutline);
        RowToggle("Masquer le réticule du jeu", &s.crosshairHideVanilla);
        ImGui::PushTextWrapPos(0.f);
        if (s.crosshairHideVanilla && !FpsBoost::CrosshairHiddenAtLaunch())
            ImGui::TextColored(ImVec4(1.f, 0.78f, 0.3f, 1.f), "Relance Minecraft (via le launcher) pour retirer le réticule du jeu.");
        else if (!s.crosshairHideVanilla && FpsBoost::CrosshairHiddenAtLaunch())
            ImGui::TextColored(ImVec4(1.f, 0.78f, 0.3f, 1.f), "Le réticule du jeu reviendra au prochain lancement de Minecraft.");
        ImGui::TextDisabled("Affiché seulement en jeu (pas dans l'inventaire ni le chat).");
        ImGui::PopTextWrapPos();
    }

    void BodyItemCounter(Settings& s) {
        PosControls("itemcount", s.itemCountAnchor, s.itemCountMargin, s.itemCountHotbarY, &s.itemCountScale, 0.6f, 3.0f, &s.itemCountBgAlpha);
        RowToggle("Totems d'immortalité", &s.itemCountTotems);
        RowToggle("Perles de l'Ender", &s.itemCountPearls);
        RowToggle("Flèches", &s.itemCountArrows);
        RowToggle("Pommes dorées (et enchantées)", &s.itemCountGapples);
        RowLabel("Autre objet (id)");
        ImGui::InputTextWithHint("##itemcustom", "ex. cobblestone", &s.itemCountCustom);
        RowLabel("Alerte à");    ImGui::SliderInt("##itemlow", &s.itemCountLow, 0, 16, s.itemCountLow == 0 ? "jamais" : "%d ou moins");
        RowToggle("Masquer les objets absents", &s.itemCountHideZero);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Compte les 36 cases de l'inventaire (pas la seconde main).");
        ImGui::PopTextWrapPos();
    }

    void BodySessionStats(Settings& s) {
        PosControls("stats", s.statsAnchor, s.statsMargin, s.statsHotbarY, &s.statsScale, 0.6f, 3.0f, &s.statsBgAlpha);
        RowToggle("Durée", &s.statsTime);
        RowToggle("Distance parcourue", &s.statsDistance);
        RowToggle("Morts", &s.statsDeaths);
        ImGui::TextDisabled("Remis à zéro à chaque entrée dans un monde.");
    }

    void BodyStopwatch(Settings& s) {
        PosControls("stopwatch", s.stopwatchAnchor, s.stopwatchMargin, s.stopwatchHotbarY, &s.stopwatchScale, 0.6f, 3.0f, &s.stopwatchBgAlpha);
        RowLabel("Démarrer / arrêter");  KeyBindButton("swkey", &s.stopwatchKey);
        RowLabel("Remettre à zéro");     KeyBindButton("swreset", &s.stopwatchResetKey);
    }

    void BodyModuleList(Settings& s) {
        PosControls("modulelist", s.moduleListAnchor, s.moduleListMargin, s.moduleListHotbarY, &s.moduleListScale, 0.6f, 3.0f, &s.moduleListBgAlpha);
        ImGui::TextDisabled("Alignée à droite quand elle est sur la moitié droite de l'écran.");
    }

    void BodyPauseReminder(Settings& s) {
        RowLabel("Toutes les");  ImGui::SliderInt("##pausemin", &s.pauseReminderMinutes, 15, 180, "%d min");
    }

    void BodyCooldowns(Settings& s) {
        PosControls("cooldown", s.cooldownAnchor, s.cooldownMargin, s.cooldownHotbarY, &s.cooldownScale, 0.6f, 3.0f, &s.cooldownBgAlpha);
        RowToggle("Barre de progression", &s.cooldownBar);
        RowToggle("Nombre restant (x12)", &s.cooldownCount);
        RowToggle("Afficher « Prêt » pour l'objet en main", &s.cooldownReady);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Perle de l'Ender 1 s, charge de vent 0,5 s, fruit de chorus 1 s, corne de chèvre 7 s, "
                            "boule de neige et œufs 0,2 s, lances 0,65 à 1,15 s (durées de Bedrock).");
        ImGui::PopTextWrapPos();
    }

    void BodyServerInfo(Settings& s) {
        PosControls("serverinfo", s.serverInfoAnchor, s.serverInfoMargin, s.serverInfoHotbarY, &s.serverInfoScale, 0.6f, 3.0f, &s.serverInfoBgAlpha);
        RowToggle("Adresse", &s.serverInfoAddress);
        RowToggle("Ping", &s.serverInfoPing);
        RowToggle("Joueurs connectés", &s.serverInfoPlayers);
        ImGui::TextDisabled("Caché en solo.");
    }

    // Pseudo detecte automatiquement (compte Minecraft lu dans options.txt, pseudo donne par
    // l'API de Nexus Network). Detecte : une simple ligne, pas de champ. Le champ ne sert plus
    // que de repli (detection impossible) ou si un autre pseudo a deja ete tape.
    bool SameName(const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
        return true;
    }
    void NameRow(const char* id, std::string& name, std::string inherited, const char* inheritedNote) {
        const std::string detected = NexusNet::AutoName();
        if (!detected.empty() && SameName(inherited, detected)) inherited.clear();
        if (!detected.empty() && SameName(name, detected)) name.clear();   // tape a la main avant la detection
        if (name.empty() && (!detected.empty() || !inherited.empty())) {
            RowLabel("Compte");
            ImGui::TextUnformatted(inherited.empty() ? detected.c_str() : inherited.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled(inherited.empty() ? "(détecté)" : inheritedNote);
            return;
        }
        RowLabel("Pseudo");
        ImGui::InputTextWithHint(id, detected.empty() ? "Ton pseudo Xbox" : detected.c_str(), &name);
        ImGui::PushTextWrapPos(0.f);
        if (!detected.empty()) {
            ImGui::TextDisabled("Ton compte détecté : %s.", detected.c_str());
            ImGui::SameLine();
            std::string btn = std::string("Utiliser##") + id;
            if (ImGui::SmallButton(btn.c_str())) name.clear();
        } else if (name.empty()) {
            ImGui::TextDisabled("Pseudo pas encore détecté. %s Tu peux le taper en attendant.", NexusNet::AutoNameStatus().c_str());
        }
        ImGui::PopTextWrapPos();
    }

    // ---- The Hive -----------------------------------------------------------------
    // Pseudo + jeu, partages par les deux panneaux (stats et session).
    void HiveCommon(Settings& s) {
        NameRow("##hivename", s.hiveName, std::string(), "");
        RowLabel("Jeu");
        s.hiveGame = std::clamp(s.hiveGame, 0, Hive::GameCount() - 1);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##hivegame", Hive::GameAt(s.hiveGame).name)) {
            for (int i = 0; i < Hive::GameCount(); ++i)
                if (ImGui::Selectable(Hive::GameAt(i).name, i == s.hiveGame)) s.hiveGame = i;
            ImGui::EndCombo();
        }
        RowToggle("Seulement sur The Hive", &s.hiveOnlyOnHive);
    }

    // "il y a 42 s" / "il y a 3 min"
    void HiveAge(const Hive::Player& p) {
        if (p.state != Hive::State::Ok || !p.fetchedAt) return;
        const unsigned long long sec = (GetTickCount64() - p.fetchedAt) / 1000;
        if (sec < 60) ImGui::TextDisabled("Mis à jour il y a %llu s", sec);
        else          ImGui::TextDisabled("Mis à jour il y a %llu min", sec / 60);
    }

    void BodyHiveStats(Settings& s) {
        HiveCommon(s);
        ImGui::Dummy({ 0.f, 2.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        PosControls("hivestats", s.hiveStatsAnchor, s.hiveStatsMargin, s.hiveStatsHotbarY, &s.hiveStatsScale, 0.6f, 3.0f, &s.hiveStatsBgAlpha);
        RowToggle("Niveau", &s.hiveShowLevel);
        RowToggle("Victoires et taux", &s.hiveShowWins);
        RowToggle("K/D (kills / morts)", &s.hiveShowKd);
        RowToggle("FKDR (BedWars, Treasure Wars)", &s.hiveShowFkdr);
        RowToggle("Parties jouées", &s.hiveShowPlayed);
        RowToggle("Stat du jeu (lits, drapeaux...)", &s.hiveShowExtra);
        const std::string name = Hive::MyName();
        if (!name.empty()) {
            const Hive::Player p = Hive::Get(name, 0);
            HiveAge(p);
            ImGui::SameLine();
            if (ImGui::SmallButton("Actualiser")) Hive::Refresh(name);
        }
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Chiffres de l'API publique de The Hive (les mêmes que sur leur site), "
                            "mis à jour par The Hive à la fin de chaque partie.");
        ImGui::PopTextWrapPos();
    }

    void BodyHiveSession(Settings& s) {
        HiveCommon(s);
        ImGui::Dummy({ 0.f, 2.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        PosControls("hivesession", s.hiveSessionAnchor, s.hiveSessionMargin, s.hiveSessionHotbarY, &s.hiveSessionScale, 0.6f, 3.0f, &s.hiveSessionBgAlpha);
        RowToggle("XP gagnée", &s.hiveSessionXp);
        if (ImGui::Button("Remettre la session à zéro", { -FLT_MIN, 0.f })) Hive::ResetSession();
        ImGui::TextDisabled("La session démarre au lancement de Nexus.");
    }

    // Recherche : stats de n'importe quel joueur, tous les jeux, dans le panneau du menu.
    void BodyHiveLookup(Settings&) {
        static std::string query, shown;
        ImGui::SetNextItemWidth(-90.f);
        const bool enter = ImGui::InputTextWithHint("##hivelookup", "Pseudo d'un joueur", &query,
                                                    ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("Chercher", { -FLT_MIN, 0.f }) || enter) && !query.empty()) {
            shown = query;
            Hive::Refresh(shown);
        }
        if (shown.empty()) {
            const std::string me = Hive::MyName();
            if (!me.empty() && ImGui::SmallButton(("Voir mes stats (" + me + ")").c_str())) { shown = me; Hive::Refresh(me); }
            return;
        }
        const Hive::Player p = Hive::Get(shown, 0);
        switch (p.state) {
            case Hive::State::None:
            case Hive::State::Loading:     ImGui::TextDisabled("Chargement..."); return;
            case Hive::State::NotFound:    ImGui::TextDisabled("« %s » est introuvable sur The Hive.", shown.c_str()); return;
            case Hive::State::RateLimited: ImGui::TextDisabled("Trop de recherches : réessaie dans une minute."); return;
            case Hive::State::Error:       ImGui::TextDisabled("API de The Hive injoignable."); return;
            case Hive::State::Ok: break;
        }
        ImGui::Text("%s", p.name.c_str());
        if (!p.rank.empty()) { ImGui::SameLine(); ImGui::TextColored(Ui::AccentColor(), "[%s]", p.rank.c_str()); }
        ImGui::SameLine(); HiveAge(p);
        const ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp;
        if (ImGui::BeginTable("##hivetable", 5, tf)) {
            ImGui::TableSetupColumn("Jeu", ImGuiTableColumnFlags_WidthStretch, 2.2f);
            ImGui::TableSetupColumn("Niv.", ImGuiTableColumnFlags_WidthStretch, 0.8f);
            ImGui::TableSetupColumn("Victoires", ImGuiTableColumnFlags_WidthStretch, 1.2f);
            ImGui::TableSetupColumn("Taux", ImGuiTableColumnFlags_WidthStretch, 0.9f);
            ImGui::TableSetupColumn("K/D", ImGuiTableColumnFlags_WidthStretch, 0.9f);
            ImGui::TableHeadersRow();
            int rows = 0;
            for (int i = 0; i < Hive::GameCount(); ++i) {
                const Hive::GameStats& g = p.games[i];
                if (!g.present || g.played <= 0) continue;
                ++rows;
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextUnformatted(Hive::GameAt(i).name);
                ImGui::TableNextColumn();
                if (g.prestige > 0) ImGui::Text("%d *%lld", g.level, g.prestige); else ImGui::Text("%d", g.level);
                ImGui::TableNextColumn(); ImGui::Text("%lld", std::max(0LL, g.victories));
                ImGui::TableNextColumn();
                if (g.WinRate() >= 0.f) ImGui::Text("%.0f %%", g.WinRate()); else ImGui::TextDisabled("-");
                ImGui::TableNextColumn();
                if (g.Kd() >= 0.f) ImGui::Text("%.2f", g.Kd()); else ImGui::TextDisabled("-");
            }
            ImGui::EndTable();
            if (!rows) ImGui::TextDisabled("Aucune partie jouée.");
        }
    }

    const char* DescHiveStats()   { return "Ton niveau, tes victoires et ton K/D sur The Hive, pour le jeu choisi."; }
    const char* DescHiveSession() { return "Ce que tu as gagné sur The Hive depuis le lancement : victoires, kills, XP."; }
    const char* DescHiveLookup()  { return "Cherche les stats The Hive de n'importe quel joueur, jeu par jeu."; }

    // ---- Nexus Network (nexusmcbe.net, le serveur du client) ------------------------------
    // Pseudo et options partages par les panneaux Nexus.
    void NexusCommon(Settings& s) {
        NameRow("##nexusname", s.nexusName, s.hiveName, "(comme pour The Hive)");
        RowLabel("Clé d'API");
        {
            const float bw = ImGui::CalcTextSize("Coller").x + ImGui::GetStyle().FramePadding.x * 2.f;
            ImGui::SetNextItemWidth(-(bw + ImGui::GetStyle().ItemSpacing.x));
            ImGui::InputTextWithHint("##nexusapikey", "Facultative", &s.nexusApiKey, ImGuiInputTextFlags_Password);
            ImGui::SameLine();
            if (ImGui::Button("Coller##nexusapikey")) {
                std::string k = ImGui::GetClipboardText() ? ImGui::GetClipboardText() : "";
                while (!k.empty() && std::isspace(static_cast<unsigned char>(k.back()))) k.pop_back();
                while (!k.empty() && std::isspace(static_cast<unsigned char>(k.front()))) k.erase(k.begin());
                if (!k.empty()) s.nexusApiKey = k;
            }
        }
        ImGui::PushTextWrapPos(0.f);
        if (s.nexusApiKey.empty()) {
            ImGui::TextDisabled("Pour voir tes coéquipiers sur la carte : crée ta clé sur nexusmcbe.net, page Compte (compte lié avec /link en jeu).");
        } else {
            const std::string me = NexusNet::MyName();
            const NexusNet::Player p = me.empty() ? NexusNet::Player{} : NexusNet::GetPlayer(me, 0);
            const std::string& pos = p.match.positions;
            if (!p.match.present)               ImGui::TextDisabled("Clé vérifiée à ta prochaine partie.");
            else if (pos == "ok" || (pos.empty() && p.match.priv))
                                                ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.5f, 1.f), "Clé acceptée : tes coéquipiers sont sur la carte.");
            else if (pos == "invalid_key")      ImGui::TextColored(ImVec4(1.f, 0.45f, 0.45f, 1.f), "Clé inconnue ou remplacée : recopie-la depuis ta page Compte.");
            else if (pos == "not_your_key")     ImGui::TextColored(ImVec4(1.f, 0.45f, 0.45f, 1.f), "Cette clé est celle d'un autre joueur.");
            else                                ImGui::TextDisabled("Clé pas encore reçue par le serveur.");
        }
        ImGui::TextDisabled("Elle reste sur ton PC (client.ini) et n'est envoyée qu'à nexusmcbe.net, pour ta propre fiche.");
        ImGui::PopTextWrapPos();
    }

    void NexusAge(unsigned long long fetchedAt) {
        if (!fetchedAt) return;
        const unsigned long long sec = (GetTickCount64() - fetchedAt) / 1000;
        if (sec < 60) ImGui::TextDisabled("Mis à jour il y a %llu s", sec);
        else          ImGui::TextDisabled("Mis à jour il y a %llu min", sec / 60);
    }

    // Tete du skin dessinee pixel par pixel (fonctionne aussi dans la fenetre detachee).
    void NexusHead(const std::string& url, float size) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const NexusNet::Image* img = NexusNet::GetImage(url);
        if (!img || img->w <= 0 || img->h <= 0) {
            dl->AddRectFilled(p, p + ImVec2(size, size), U32(Accent(0.25f)), size * 0.12f);
        } else {
            const int cells = std::min(16, std::min(img->w, img->h));
            const float cs = size / cells;
            for (int y = 0; y < cells; ++y)
                for (int x = 0; x < cells; ++x) {
                    const unsigned px = img->rgba[(size_t)(y * img->h / cells) * img->w + (x * img->w / cells)];
                    if ((px >> 24) < 16) continue;
                    dl->AddRectFilled(p + ImVec2(x * cs, y * cs), p + ImVec2((x + 1) * cs + 0.5f, (y + 1) * cs + 0.5f), px | 0xFF000000u);
                }
        }
        ImGui::Dummy({ size, size });
    }

    const char* NexusStateName(const std::string& st) {
        if (st == "open")        return "Ouvert";
        if (st == "whitelist")   return "Liste blanche";
        if (st == "development") return "En développement";
        if (st == "maintenance") return "Maintenance";
        return st.c_str();
    }

    // Fiche d'un joueur : tete, grade, niveau, en ligne, stats Battle Royale.
    void NexusPlayerCard(const NexusNet::Player& p) {
        NexusHead(p.headUrl, S(44.f));
        ImGui::SameLine(0.f, S(10.f));
        ImGui::BeginGroup();
        ImGui::TextUnformatted(p.name.c_str());
        if (!p.rank.empty()) { ImGui::SameLine(); ImGui::TextColored(Ui::AccentColor(), "[%s]", p.rank.c_str()); }
        if (p.level >= 0)    { ImGui::SameLine(); ImGui::TextDisabled("niveau %d", p.level); }
        if (p.online) {
            const std::string where = !p.gameName.empty() ? p.gameName : (!p.game.empty() ? p.game : std::string("en ligne"));
            ImGui::TextColored(ImVec4(0.35f, 0.88f, 0.50f, 1.f), "En ligne : %s", where.c_str());
            if (p.match.present && p.match.alive >= 0 && p.match.total > 0) {
                ImGui::SameLine();
                ImGui::TextDisabled("(%d / %d en vie)", p.match.alive, p.match.total);
            }
        } else if (p.lastSeen > 0) {
            const double days = (NexusNet::ServerNow() - static_cast<double>(p.lastSeen)) / 86400.0;
            if (days < 1.0)      ImGui::TextDisabled("Hors ligne (vu aujourd'hui)");
            else                 ImGui::TextDisabled("Hors ligne (vu il y a %d jour%s)", (int)days, (int)days > 1 ? "s" : "");
        } else {
            ImGui::TextDisabled("Hors ligne");
        }
        ImGui::EndGroup();

        const NexusNet::BrStats& b = p.br;
        if (!b.present || b.played <= 0) { ImGui::TextDisabled("Aucune partie de Battle Royale."); return; }
        const ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchSame;
        if (ImGui::BeginTable("##nexusbr", 5, tf)) {
            ImGui::TableSetupColumn("Parties");
            ImGui::TableSetupColumn("Victoires");
            ImGui::TableSetupColumn("Kills");
            ImGui::TableSetupColumn("Top 10");
            ImGui::TableSetupColumn("Kills / partie");
            ImGui::TableHeadersRow();
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::Text("%lld", std::max(0LL, b.played));
            ImGui::TableNextColumn();
            if (b.winRate >= 0.f) ImGui::Text("%lld (%.1f %%)", std::max(0LL, b.wins), b.winRate); else ImGui::Text("%lld", std::max(0LL, b.wins));
            ImGui::TableNextColumn(); ImGui::Text("%lld", std::max(0LL, b.kills));
            ImGui::TableNextColumn(); ImGui::Text("%lld", std::max(0LL, b.top10));
            ImGui::TableNextColumn();
            if (b.killsPerGame >= 0.f) ImGui::Text("%.2f", b.killsPerGame); else ImGui::TextDisabled("-");
            ImGui::EndTable();
        }
        if (p.votes >= 0) ImGui::TextDisabled("%d vote%s pour le serveur", p.votes, p.votes > 1 ? "s" : "");
    }

    void BodyNexusStats(Settings& s) {
        NexusCommon(s);
        RowToggle("Seulement sur Nexus Network", &s.nexusOnlyOnNexus);
        ImGui::Dummy({ 0.f, 2.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        PosControls("nexusstats", s.nexusStatsAnchor, s.nexusStatsMargin, s.nexusStatsHotbarY, &s.nexusStatsScale, 0.6f, 3.0f, &s.nexusStatsBgAlpha);
        RowToggle("Tête du skin", &s.nexusShowHead);
        RowToggle("Grade et niveau", &s.nexusShowLevel);
        RowToggle("Victoires et taux", &s.nexusShowWins);
        RowToggle("Kills et kills par partie", &s.nexusShowKills);
        RowToggle("Top 10", &s.nexusShowTop10);
        RowToggle("Parties jouées", &s.nexusShowPlayed);
        const std::string name = NexusNet::MyName();
        if (!name.empty()) {
            const NexusNet::Player p = NexusNet::GetPlayer(name, 0);
            if (p.state == NexusNet::State::Ok) NexusAge(p.fetchedAt);
            ImGui::SameLine();
            if (ImGui::SmallButton("Actualiser")) NexusNet::RefreshPlayer(name);
        }
    }

    void BodyNexusMatch(Settings& s) {
        NexusCommon(s);
        ImGui::Dummy({ 0.f, 2.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        PosControls("nexusmatch", s.nexusMatchAnchor, s.nexusMatchMargin, s.nexusMatchHotbarY, &s.nexusMatchScale, 0.6f, 3.0f, &s.nexusMatchBgAlpha);
        RowToggle("Zone et chrono", &s.nexusMatchZone);
        RowToggle("Mes kills", &s.nexusMatchKills);
        RowToggle("Durée de la partie", &s.nexusMatchTime);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Visible seulement pendant une partie sur Nexus Network. "
                            "Mis à jour toutes les 5 s et à chaque élimination.");
        ImGui::PopTextWrapPos();
    }

    void BodyNexusMap(Settings& s) {
        NexusCommon(s);
        ImGui::Dummy({ 0.f, 2.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        PosControls("nexusmap", s.nexusMapAnchor, s.nexusMapMargin, s.nexusMapHotbarY, &s.nexusMapScale, 0.6f, 3.0f, &s.nexusMapBgAlpha);
        RowLabel("Taille");  ImGui::SliderFloat("##nexusmapsize", &s.nexusMapSize, 120.f, 400.f, "%.0f px");
        RowToggle("Noms des lieux", &s.nexusMapPlaces);
        RowToggle("Prochaine zone", &s.nexusMapNextZone);
        RowToggle("Trajet du dirigeable", &s.nexusMapAirship);
        RowToggle("Ma position", &s.nexusMapMe);
        RowLabel("Zoom");    ImGui::SliderFloat("##nexusmapzoom", &s.nexusMapZoom, 1.f, 4.f, s.nexusMapZoom < 1.05f ? "Île entière" : "x%.1f");
        if (s.nexusMapZoom > 1.05f) ImGui::TextDisabled("La carte suit ta position.");
        RowToggle("Coéquipiers sur la carte", &s.nexusMapAllies);
        ImGui::Dummy({ 0.f, 2.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        ImGui::TextDisabled("Grande carte");
        RowLabel("Touche");  KeyBindButton("nexusmapbigkey", &s.nexusMapBigKey);
        {
            static const char* modes[] = { "Maintenir", "Basculer" };
            RowLabel("Mode");    Segmented("nexusmapbigmode", &s.nexusMapBigMode, modes, 2);
        }
        ImGui::Dummy({ 0.f, 2.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        ImGui::TextDisabled("Sous la carte");
        RowToggle("Joueurs restants", &s.nexusMapInfoPlayers);
        RowToggle("Mon équipe (duo, escouade)", &s.nexusMapInfoTeam);
        RowToggle("Mes kills", &s.nexusMapInfoKills);
        RowToggle("Durée de la partie", &s.nexusMapInfoTime);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Carte de l'île donnée par le serveur : zone, dirigeable et tes coéquipiers "
                            "quand le serveur partage leur position. Jamais les adversaires.");
        ImGui::PopTextWrapPos();
    }

    // Recherche : fiche de n'importe quel joueur de Nexus Network.
    void BodyNexusLookup(Settings&) {
        static std::string query, shown;
        ImGui::SetNextItemWidth(-90.f);
        const bool enter = ImGui::InputTextWithHint("##nexuslookup", "Pseudo d'un joueur", &query,
                                                    ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("Chercher", { -FLT_MIN, 0.f }) || enter) && !query.empty()) {
            shown = query;
            NexusNet::RefreshPlayer(shown);
        }
        if (shown.empty()) {
            const std::string me = NexusNet::MyName();
            if (!me.empty() && ImGui::SmallButton(("Voir ma fiche (" + me + ")").c_str())) { shown = me; NexusNet::RefreshPlayer(me); }
            return;
        }
        const NexusNet::Player p = NexusNet::GetPlayer(shown, 0);
        switch (p.state) {
            case NexusNet::State::None:
            case NexusNet::State::Loading:     ImGui::TextDisabled("Chargement..."); return;
            case NexusNet::State::NotFound:    ImGui::TextDisabled("« %s » n'est jamais venu sur Nexus Network.", shown.c_str()); return;
            case NexusNet::State::RateLimited: ImGui::TextDisabled("Trop de recherches : réessaie dans une minute."); return;
            case NexusNet::State::Error:       ImGui::TextDisabled("API de Nexus Network injoignable."); return;
            case NexusNet::State::Ok: break;
        }
        NexusPlayerCard(p);
        NexusAge(p.fetchedAt);
    }

    // Compte utilise par les modules de partie (le reglage complet est dans « Stats Nexus Network »)
    void NexusAccountLine() {
        const std::string me = NexusNet::MyName();
        ImGui::PushTextWrapPos(0.f);
        if (me.empty()) ImGui::TextDisabled("Pseudo inconnu : indique-le dans « Stats Nexus Network ».");
        else ImGui::TextDisabled("Compte : %s (réglable dans « Stats Nexus Network »)", me.c_str());
        ImGui::PopTextWrapPos();
    }

    void FormatDuration(int sec, char* buf, size_t n) {
        if (sec <= 0) { snprintf(buf, n, "aucun"); return; }
        if (sec >= 3600) snprintf(buf, n, "%d:%02d:%02d", sec / 3600, sec / 60 % 60, sec % 60);
        else snprintf(buf, n, "%d:%02d", sec / 60, sec % 60);
    }

    void BodyNexusTimer(Settings& s) {
        NexusAccountLine();
        PosControls("nexustimer", s.nexusTimerAnchor, s.nexusTimerMargin, s.nexusTimerHotbarY, &s.nexusTimerScale, 0.6f, 3.0f, &s.nexusTimerBgAlpha);
        RowToggle("Afficher mes records", &s.nexusTimerShowBest);
        char a[24], b[24];
        FormatDuration(s.nexusBestSurvival, a, sizeof(a));
        FormatDuration(s.nexusBestWin, b, sizeof(b));
        RowLabel("Plus longue survie");     ImGui::TextUnformatted(a);
        RowLabel("Victoire la plus rapide"); ImGui::TextUnformatted(b);
        if ((s.nexusBestSurvival > 0 || s.nexusBestWin > 0) && ImGui::SmallButton("Effacer mes records")) {
            s.nexusBestSurvival = 0; s.nexusBestWin = 0; Config::SaveSettings();
        }
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Démarre tout seul au début de chaque partie de Battle Royale (heure donnée par le serveur) "
                            "et s'arrête à ta mort. Le chrono passe en doré quand tu bats ton record.");
        ImGui::PopTextWrapPos();
    }

    void BodyNexusRecap(Settings& s) {
        NexusAccountLine();
        PosControls("nexusrecap", s.nexusRecapAnchor, s.nexusRecapMargin, s.nexusRecapHotbarY, &s.nexusRecapScale, 0.6f, 3.0f, &s.nexusRecapBgAlpha);
        RowLabel("Affiché pendant");  ImGui::SliderInt("##recapsec", &s.nexusRecapSeconds, 3, 60, "%d s");
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("À ta mort ou à ta victoire : ta place, tes kills et ton temps de survie, "
                            "avec les records battus (ceux du Chrono BR).");
        ImGui::PopTextWrapPos();
    }

    void BodyNexusGames(Settings& s) {
        PosControls("nexusgames", s.nexusGamesAnchor, s.nexusGamesMargin, s.nexusGamesHotbarY, &s.nexusGamesScale, 0.6f, 3.0f, &s.nexusGamesBgAlpha);
        RowLabel("Parties affichées");  ImGui::SliderInt("##gamesmax", &s.nexusGamesMax, 1, 8, "%d");
        RowToggle("Cacher pendant mes parties", &s.nexusGamesHideInMatch);
        RowToggle("Prévenir quand une partie se remplit", &s.nexusGamesAlert);
        RowToggle("Seulement sur Nexus Network", &s.nexusOnlyOnNexus);
        if (ImGui::Button("Rejoindre Nexus Network")) NexusNet::OpenJoin();
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Les parties ouvertes du serveur (API /matches, toutes les 10 s) : "
                            "celles qui se remplissent d'abord, puis celles en cours.");
        ImGui::PopTextWrapPos();
    }

    const char* DescNexusTimer() { return "Temps écoulé depuis le début de ta partie de Battle Royale, avec tes records."; }
    const char* DescNexusRecap() { return "Résumé de fin de partie : place, kills et temps de survie."; }
    const char* DescNexusGames() { return "Les parties de Nexus Network qui se remplissent et celles en cours."; }

    const char* DescNexusStats()  { return "Ton grade, ton niveau et tes stats Battle Royale sur Nexus Network."; }
    const char* DescNexusMatch()  { return "Ta partie de Battle Royale en direct : joueurs en vie, zone, tes kills."; }
    const char* DescNexusMap()    { return "Carte de l'île du Battle Royale avec la zone qui se referme et le dirigeable."; }
    const char* DescNexusLookup() { return "La fiche Nexus Network de n'importe quel joueur : grade, niveau, stats."; }

    // Page "Nexus Network" de la barre laterale : le serveur du client.
    void PageNexus(Settings& s) {
        const NexusNet::Status st = NexusNet::GetStatus(30000);
        const bool onNexus = NexusNet::OnNexus();

        if (BeginCard("##nexusjoin", "Rejoindre Nexus Network",
                      "Le serveur de Nexus : Battle Royale et plus. Adresse nexusmcbe.net, port 19132.")) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const bool up = st.state == NexusNet::State::Ok;
            const ImVec4 dot = onNexus ? ImVec4(0.35f, 0.88f, 0.50f, 1.f)
                             : up ? ImVec4(0.35f, 0.70f, 1.f, 1.f) : ImVec4(0.6f, 0.6f, 0.65f, 1.f);
            ImGui::GetWindowDrawList()->AddCircleFilled({ p.x + 5.f, p.y + ImGui::GetTextLineHeight() * 0.5f + 1.f }, 4.f, U32(dot));
            ImGui::Dummy({ 14.f, ImGui::GetTextLineHeight() });
            ImGui::SameLine();
            if (onNexus)                     ImGui::TextUnformatted("Tu joues sur Nexus Network");
            else if (up && st.online >= 0)   ImGui::Text("%d joueur%s connecté%s", st.online, st.online > 1 ? "s" : "", st.online > 1 ? "s" : "");
            else if (st.state == NexusNet::State::Loading || st.state == NexusNet::State::None) ImGui::TextDisabled("Chargement...");
            else                             ImGui::TextDisabled("Statut indisponible");
            ImGui::Dummy({ 0.f, 4.f });
            const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2.f) / 3.f;
            ImGui::PushStyleColor(ImGuiCol_Button, Accent(0.85f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Accent(1.f));
            if (ImGui::Button("Ajouter à Minecraft", { bw, 0.f })) NexusNet::OpenJoin();
            ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Ouvre Minecraft et propose d'ajouter le serveur à ta liste.");
            ImGui::SameLine();
            if (ImGui::Button("Copier l'adresse", { bw, 0.f })) ImGui::SetClipboardText("nexusmcbe.net:19132");
            ImGui::SameLine();
            if (ImGui::Button("Site web", { bw, 0.f })) NexusNet::OpenSite();
        }
        EndCard();

        if (BeginCard("##nexusgames", "Jeux", "Joueurs par jeu, mis à jour toutes les 30 s.")) {
            if (st.games.empty()) ImGui::TextDisabled(st.state == NexusNet::State::Ok ? "Aucun jeu." : "Chargement...");
            else if (ImGui::BeginTable("##nexusgamestable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Jeu", ImGuiTableColumnFlags_WidthStretch, 2.f);
                ImGui::TableSetupColumn("État", ImGuiTableColumnFlags_WidthStretch, 1.6f);
                ImGui::TableSetupColumn("Joueurs", ImGuiTableColumnFlags_WidthStretch, 1.f);
                ImGui::TableHeadersRow();
                for (const auto& g : st.games) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(g.name.c_str());
                    ImGui::TableNextColumn();
                    if (g.state == "open" && g.online) ImGui::TextColored(ImVec4(0.35f, 0.88f, 0.50f, 1.f), "%s", NexusStateName(g.state));
                    else                               ImGui::TextDisabled("%s", NexusStateName(g.state));
                    ImGui::TableNextColumn();
                    if (g.players >= 0) ImGui::Text("%d", g.players); else ImGui::TextDisabled("-");
                }
                ImGui::EndTable();
            }
        }
        EndCard();

        if (BeginCard("##nexusme", "Ma fiche", "Ton grade, ton niveau et tes stats sur le serveur.")) {
            NexusCommon(s);
            const std::string me = NexusNet::MyName();
            if (!me.empty()) {
                const NexusNet::Player p = NexusNet::GetPlayer(me, 60000);
                if (p.state == NexusNet::State::Ok) NexusPlayerCard(p);
                else if (p.state == NexusNet::State::NotFound) ImGui::TextDisabled("« %s » n'est encore jamais venu sur Nexus Network.", me.c_str());
                else if (p.state == NexusNet::State::Error)    ImGui::TextDisabled("API de Nexus Network injoignable.");
                else                                            ImGui::TextDisabled("Chargement...");
            }
        }
        EndCard();

        if (BeginCard("##nexuslb", "Classements", "Top 10 du Battle Royale et des votes.")) {
            struct Board { const char* label; const char* game; const char* stat; };
            static const Board boards[] = {
                { "Victoires", "battle-royale", "wins" }, { "Kills", "battle-royale", "kills" },
                { "Top 10", "battle-royale", "top10" },   { "Parties", "battle-royale", "played" },
                { "Votes", "votes", "votes" },
            };
            static int sel = 0;
            const char* labels[IM_ARRAYSIZE(boards)];
            for (int i = 0; i < IM_ARRAYSIZE(boards); ++i) labels[i] = boards[i].label;
            Segmented("nexuslbsel", &sel, labels, IM_ARRAYSIZE(boards));
            const NexusNet::Leaderboard lb = NexusNet::GetLeaderboard(boards[sel].game, boards[sel].stat, 10, 120000);
            const std::string me = NexusNet::MyName();
            if (lb.state != NexusNet::State::Ok)  ImGui::TextDisabled(lb.state == NexusNet::State::Error ? "Classement indisponible." : "Chargement...");
            else if (lb.entries.empty())          ImGui::TextDisabled("Personne pour l'instant : à toi de jouer !");
            else if (ImGui::BeginTable("##nexuslbtable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthStretch, 0.4f);
                ImGui::TableSetupColumn("Joueur", ImGuiTableColumnFlags_WidthStretch, 2.4f);
                ImGui::TableSetupColumn(boards[sel].label, ImGuiTableColumnFlags_WidthStretch, 1.f);
                ImGui::TableHeadersRow();
                for (const auto& e : lb.entries) {
                    const bool mine = !me.empty() && _stricmp(e.name.c_str(), me.c_str()) == 0;
                    ImGui::TableNextRow();
                    if (mine) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, U32(Accent(0.22f)));
                    ImGui::TableNextColumn(); ImGui::Text("%d", e.position);
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(e.name.c_str());
                    if (!e.rank.empty()) { ImGui::SameLine(); ImGui::TextColored(Ui::AccentColor(), "[%s]", e.rank.c_str()); }
                    ImGui::TableNextColumn(); ImGui::Text("%lld", e.value);
                }
                ImGui::EndTable();
            }
        }
        EndCard();

        if (BeginCard("##nexusopts", "Options", "Rappels de Nexus Network dans le client.", nullptr, true, true)) {
            RowToggle("Rappel dans le message d'accueil", &s.nexusPromo);
            ImGui::TextDisabled("Sur Discord, ta partie Nexus s'affiche quand tu y joues.");
        }
        EndCard();

        ImGui::TextDisabled("Données de l'API publique de nexusmcbe.net/api.");
    }

    const char* DescCoords()    { return "Ta position X Y Z et la direction regardée, comme l'option du jeu."; }
    const char* DescKeys()      { return "Touches de déplacement, saut et clics enfoncés (ZQSD en AZERTY)."; }
    const char* DescClock()     { return "Heure réelle et durée de ta session en jeu."; }
    const char* DescSpeed()     { return "Ta vitesse de déplacement en blocs par seconde."; }
    const char* DescCooldowns() { return "Secondes restantes avant de pouvoir réutiliser une perle, une corne, une lance..."; }
    const char* DescServer()    { return "Adresse, ping et nombre de joueurs du serveur."; }
    const char* DescWaypoints() { return "Enregistre des positions avec une touche et suis la flèche pour y revenir."; }
    const char* DescCrosshair() { return "Réticule à ton goût : 7 formes, préréglages, taille, couleur et contour."; }
    const char* DescItemCount() { return "Nombre de totems, perles, flèches et pommes dorées dans ton inventaire."; }
    const char* DescStats()     { return "Durée, distance parcourue et morts de la session."; }
    const char* DescStopwatch() { return "Chronomètre au clavier, pour un parcours ou un speedrun."; }
    const char* DescModList()   { return "Liste des modules activés, dans un coin de l'écran."; }
    const char* DescCleanShot() { return "Une touche pour une capture du jeu seul, sans le HUD de Nexus."; }
    void BodyCleanShot(Settings& s) {
        RowLabel("Touche"); KeyBindButton("##cleankey", &s.cleanShotKey);
        ImGui::Dummy({ 0.f, 4.f });
        if (ImGui::Button("Ouvrir le dossier##clean"))
            ShellExecuteW(nullptr, L"open", Screenshot::Folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Même dossier que les captures, nom en « _propre ». Pour cacher aussi l'interface "
                            "de Minecraft, appuie d'abord sur F1.");
        ImGui::PopTextWrapPos();
    }

    const char* DescLagAlert() { return "Te prévient quand le ping du serveur monte trop (lag)."; }
    void BodyLagAlert(Settings& s) {
        RowLabel("Seuil");  RecoSliderInt("##lagms", &s.lagAlertMs, 60, 500, "%d ms", 150, "150 ms");
        RowToggle("Prévenir quand ça revient", &s.lagAlertRecovered);
        const Network::ServerInfo srv = Network::GetServer();
        RowLabel("Ping actuel");
        if (!srv.active) ImGui::TextDisabled("pas sur un serveur");
        else if (srv.pingMs >= 0) ImGui::Text("%d ms", srv.pingMs);
        else ImGui::TextDisabled("en attente");
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Ping mesuré toutes les 5 s. Alerte après 2 mesures de suite au-dessus du seuil, "
                            "au plus une par minute. Pour voir le ping en permanence : « Infos serveur ».");
        ImGui::PopTextWrapPos();
    }

    // ---- HUD pre-faits ----------------------------------------------------------------
    // Dispositions toutes pretes. Les marges sont donnees en pixels a 1080p puis mises a
    // l'echelle de l'ecran (comme la taille des panneaux), pour ne pas se chevaucher en 1440p/4K.
    void ClearHudModules(Settings& s) {
        for (bool* b : { &s.fpsEnabled, &s.cpsComboEnabled, &s.armorEnabled, &s.compassEnabled, &s.minimapEnabled,
                         &s.coordsEnabled, &s.keysEnabled, &s.clockEnabled, &s.speedEnabled, &s.cooldownEnabled,
                         &s.serverInfoEnabled, &s.hiveStatsEnabled, &s.hiveSessionEnabled, &s.nexusStatsEnabled,
                         &s.nexusMatchEnabled, &s.nexusMapEnabled, &s.nexusTimerEnabled, &s.nexusRecapEnabled,
                         &s.nexusGamesEnabled, &s.crosshairEnabled, &s.itemCountEnabled, &s.statsEnabled,
                         &s.stopwatchEnabled, &s.moduleListEnabled })
            *b = false;
    }

    void Place(int& anchor, float& mx, float& my, float* scale, int a, float x, float y) {
        const float k = HudKit::ResFactor();
        anchor = a; mx = x * k; my = y * k;
        if (scale) *scale = 1.f;
    }

    void PresetPvp(Settings& s) {
        ClearHudModules(s);
        s.fpsEnabled = true;        Place(s.fpsAnchor, s.fpsMargin, s.fpsHotbarY, &s.fpsScale, 1, 0.f, 0.f);
        s.serverInfoEnabled = true; Place(s.serverInfoAnchor, s.serverInfoMargin, s.serverInfoHotbarY, &s.serverInfoScale, 1, 0.f, 38.f);
        s.serverInfoAddress = false; s.serverInfoPing = true; s.serverInfoPlayers = false;
        s.cpsComboEnabled = true;   Place(s.cpsAnchor, s.cpsMargin, s.cpsHotbarY, &s.cpsScale, 7, -8.f, 4.f);
        s.cpsEnabled = true; s.comboEnabled = true; s.reachEnabled = true;
        s.armorEnabled = true;      Place(s.armorAnchor, s.armorMargin, s.armorHotbarY, &s.scale, 8, 8.f, 4.f);
        s.layout = 1;
        s.keysEnabled = true;       Place(s.keysAnchor, s.keysMargin, s.keysHotbarY, &s.keysScale, 4, 10.f, 10.f);
        s.itemCountEnabled = true;  Place(s.itemCountAnchor, s.itemCountMargin, s.itemCountHotbarY, &s.itemCountScale, 6, 10.f, 10.f);
        s.cooldownEnabled = true;   Place(s.cooldownAnchor, s.cooldownMargin, s.cooldownHotbarY, &s.cooldownScale, 3, -10.f, 10.f);
        s.crosshairEnabled = true;  s.crosshairStyle = 3; s.crosshairSize = 5.f; s.crosshairThickness = 1.5f; s.crosshairGap = 2.f;
        s.crosshairColor[0] = 0.2f; s.crosshairColor[1] = 1.f; s.crosshairColor[2] = 0.4f; s.crosshairColor[3] = 1.f;
        s.crosshairOutline = true; s.crosshairAccent = false;
    }

    void PresetBattleRoyale(Settings& s) {
        ClearHudModules(s);
        s.nexusMatchEnabled = true; Place(s.nexusMatchAnchor, s.nexusMatchMargin, s.nexusMatchHotbarY, &s.nexusMatchScale, 1, 0.f, 0.f);
        s.nexusMapEnabled = true;   Place(s.nexusMapAnchor, s.nexusMapMargin, s.nexusMapHotbarY, &s.nexusMapScale, 3, 0.f, 0.f);
        s.nexusTimerEnabled = true; Place(s.nexusTimerAnchor, s.nexusTimerMargin, s.nexusTimerHotbarY, &s.nexusTimerScale, 2, 0.f, 0.f);
        s.nexusRecapEnabled = true; Place(s.nexusRecapAnchor, s.nexusRecapMargin, s.nexusRecapHotbarY, &s.nexusRecapScale, 5, 0.f, 150.f);
        s.armorEnabled = true;      Place(s.armorAnchor, s.armorMargin, s.armorHotbarY, &s.scale, 8, 8.f, 4.f);
        s.layout = 1;
        s.itemCountEnabled = true;  Place(s.itemCountAnchor, s.itemCountMargin, s.itemCountHotbarY, &s.itemCountScale, 6, 10.f, 10.f);
        s.fpsEnabled = true;        Place(s.fpsAnchor, s.fpsMargin, s.fpsHotbarY, &s.fpsScale, 4, 10.f, 10.f);
        s.serverInfoEnabled = true; Place(s.serverInfoAnchor, s.serverInfoMargin, s.serverInfoHotbarY, &s.serverInfoScale, 4, 10.f, 46.f);
        s.serverInfoAddress = false; s.serverInfoPing = true; s.serverInfoPlayers = false;
        s.crosshairEnabled = true;  s.crosshairStyle = 0; s.crosshairSize = 8.f; s.crosshairThickness = 2.f; s.crosshairGap = 3.f;
        s.crosshairColor[0] = s.crosshairColor[1] = s.crosshairColor[2] = s.crosshairColor[3] = 1.f;
        s.crosshairOutline = true; s.crosshairAccent = false;
        s.nexusOnlyOnNexus = true;
    }

    void PresetVideo(Settings& s) {
        ClearHudModules(s);   // ecran propre : rien de Nexus a l'image
    }

    void PresetMinimal(Settings& s) {
        ClearHudModules(s);
        s.fpsEnabled = true;    Place(s.fpsAnchor, s.fpsMargin, s.fpsHotbarY, &s.fpsScale, 1, 0.f, 0.f);
        s.coordsEnabled = true; Place(s.coordsAnchor, s.coordsMargin, s.coordsHotbarY, &s.coordsScale, 1, 0.f, 38.f);
        s.armorEnabled = true;  Place(s.armorAnchor, s.armorMargin, s.armorHotbarY, &s.scale, 8, 8.f, 4.f);
        s.layout = 1;
    }

    struct HudPreset { const char* name; const char* desc; void (*apply)(Settings&); };
    const HudPreset kHudPresets[] = {
        { "PvP",           "FPS et ping, CPS/combo/portée, armure, touches, objets, recharges, réticule compétitif", PresetPvp },
        { "Battle Royale", "Partie en direct, carte, chrono, récap, armure, objets, FPS et ping",               PresetBattleRoyale },
        { "Vidéo",         "Écran propre : aucun élément de Nexus à l'image",                                    PresetVideo },
        { "Minimal",       "FPS, coordonnées et armure, rien d'autre",                                           PresetMinimal },
    };

    const char* DescHudProfiles() { return "Sauvegarde ton HUD sous un nom, recharge-le d'un coup et partage-le avec un code."; }
    void BodyHudProfiles(Settings& s) {
        static std::string newName, importCode, importName, renameFrom, renameTo, status;
        static bool statusBad = false;
        static unsigned long long statusTick = 0;
        auto say = [&](const std::string& t, bool bad) { status = t; statusBad = bad; statusTick = GetTickCount64(); };

        // --- Sauvegarder le HUD actuel
        ImGui::TextUnformatted("Sauvegarder le HUD actuel");
        {
            const float bw = ImGui::CalcTextSize("Sauvegarder").x + ImGui::GetStyle().FramePadding.x * 2.f;
            ImGui::SetNextItemWidth(-(bw + ImGui::GetStyle().ItemSpacing.x));
            const bool enter = ImGui::InputTextWithHint("##hudnew", "Nom (ex. PvP, Battle Royale, Vidéo)", &newName,
                                                        ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if (ImGui::Button("Sauvegarder") || enter) {
                const std::string n = Config::CleanHudName(newName);
                if (n.empty()) say("Donne un nom à ton HUD.", true);
                else if (Config::SaveHud(n)) { say("HUD « " + n + " » sauvegardé.", false); newName.clear(); }
                else say("Impossible d'enregistrer ce HUD.", true);
            }
        }
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Garde les modules activés, leurs positions et leurs réglages. Un nom déjà pris est remplacé.");
        ImGui::PopTextWrapPos();

        // --- HUD pre-faits
        ImGui::Dummy({ 0.f, 4.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        ImGui::TextUnformatted("HUD prêts à l'emploi");
        for (const HudPreset& p : kHudPresets) {
            ImGui::PushID(p.name);
            if (ImGui::SmallButton("Charger")) {
                Config::SaveHud("HUD précédent");   // annulation possible : l'ancien HUD est gardé
                p.apply(s);
                s.hudProfileCurrent.clear();
                Config::SaveSettings();
                say(std::string("HUD « ") + p.name + " » chargé. Ton ancien HUD est dans « HUD précédent ».", false);
            }
            ImGui::SameLine();
            ImGui::TextUnformatted(p.name);
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextDisabled("%s", p.desc);
            ImGui::PopTextWrapPos();
            ImGui::PopID();
        }
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Charge-en un, déplace ce que tu veux (menu ouvert), puis sauvegarde-le sous ton nom.");
        ImGui::PopTextWrapPos();

        // --- Mes HUD
        ImGui::Dummy({ 0.f, 4.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        const std::vector<std::string> saves = Config::HudSaves();
        ImGui::Text("Mes HUD (%d)", (int)saves.size());
        if (saves.empty()) ImGui::TextDisabled("Aucun HUD sauvegardé pour l'instant.");
        for (const std::string& n : saves) {
            ImGui::PushID(n.c_str());
            const bool current = s.hudProfileCurrent == n;
            ImGui::TextColored(current ? Ui::AccentColor() : ImVec4(1.f, 1.f, 1.f, 0.25f), "\xE2\x97\x8F");   // pastille : HUD actif
            ImGui::SameLine();
            if (renameFrom == n) {
                ImGui::SetNextItemWidth(150.f);
                const bool enter = ImGui::InputText("##ren", &renameTo, ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::SameLine();
                if (ImGui::SmallButton("OK") || enter) {
                    if (Config::RenameHud(n, renameTo)) say("HUD renommé.", false);
                    else say("Nom invalide ou déjà pris.", true);
                    renameFrom.clear();
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Annuler")) renameFrom.clear();
            } else {
                ImGui::TextUnformatted(n.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Charger")) {
                    if (Config::LoadHud(n)) say("HUD « " + n + " » chargé.", false); else say("Ce HUD est introuvable.", true);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Remplacer")) { Config::SaveHud(n); say("HUD « " + n + " » mis à jour avec ton HUD actuel.", false); }
                ImGui::SameLine();
                if (ImGui::SmallButton("Partager")) {
                    const std::string code = Config::HudShareCode(n);
                    if (code.empty()) say("Ce HUD est introuvable.", true);
                    else { ImGui::SetClipboardText(code.c_str()); say("Code de « " + n + " » copié : colle-le à un ami (Discord...).", false); }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Renommer")) { renameFrom = n; renameTo = n; }
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.45f, 0.45f, 1.f));
                if (ImGui::SmallButton("Supprimer")) {
                    if (ImGui::GetIO().KeyShift) { Config::DeleteHud(n); say("HUD « " + n + " » supprimé.", false); }
                    else say("Maintiens Maj et clique sur Supprimer pour confirmer.", true);
                }
                ImGui::PopStyleColor();
            }
            ImGui::PopID();
        }

        // --- Importer le HUD d'un ami
        ImGui::Dummy({ 0.f, 4.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        ImGui::TextUnformatted("Importer le HUD d'un ami");
        {
            const float bw = ImGui::CalcTextSize("Coller").x + ImGui::GetStyle().FramePadding.x * 2.f;
            ImGui::SetNextItemWidth(-(bw + ImGui::GetStyle().ItemSpacing.x));
            ImGui::InputTextWithHint("##hudcode", "Code NEXUSHUD1...", &importCode);
            ImGui::SameLine();
            if (ImGui::Button("Coller##hudcode")) {
                const char* clip = ImGui::GetClipboardText();
                importCode = clip ? clip : "";
            }
            const float iw = ImGui::CalcTextSize("Importer").x + ImGui::GetStyle().FramePadding.x * 2.f;
            ImGui::SetNextItemWidth(-(iw + ImGui::GetStyle().ItemSpacing.x));
            ImGui::InputTextWithHint("##hudimpname", "Nom à lui donner", &importName);
            ImGui::SameLine();
            if (ImGui::Button("Importer")) {
                const std::string n = Config::CleanHudName(importName.empty() ? std::string("HUD importé") : importName);
                if (importCode.empty()) say("Colle d'abord le code reçu.", true);
                else if (Config::ImportHudCode(importCode, n)) {
                    say("HUD « " + n + " » importé : clique sur Charger pour l'utiliser.", false);
                    importCode.clear(); importName.clear();
                } else say("Ce code n'est pas un HUD Nexus valide.", true);
            }
        }
        if (ImGui::SmallButton("Ouvrir le dossier des HUD"))
            ShellExecuteW(nullptr, L"open", Config::HudFolder().wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Le code et les fichiers .ini du dossier se partagent tels quels. Ta clé d'API n'y est jamais, "
                            "et charger un HUD ne change pas tes comptes, tes records ni les couleurs du menu.");
        ImGui::PopTextWrapPos();

        ImGui::Dummy({ 0.f, 4.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        RowLabel("HUD suivant (touche)");  KeyBindButton("hudprofkey", &s.hudProfileKey);
        ImGui::TextDisabled("En jeu, passe au HUD sauvegardé suivant.");

        if (!status.empty() && GetTickCount64() - statusTick < 6000) {
            ImGui::Dummy({ 0.f, 2.f });
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextColored(statusBad ? ImVec4(1.f, 0.6f, 0.3f, 1.f) : ImVec4(0.45f, 0.9f, 0.5f, 1.f), "%s", status.c_str());
            ImGui::PopTextWrapPos();
        }
    }

    const char* DescPause()     { return "Notification qui te rappelle de faire une pause."; }
    const char* DescDeathShot() { return "Capture d'écran automatique à ta mort, coordonnées dans le nom du fichier."; }
    const char* DescFpsBoost()  { return "Coupe les effets graphiques et animations qui coûtent des FPS, sans changer le gameplay."; }
    const char* DescDura()      { return "Notification quand ton armure ou ton outil est presque cassé."; }

    // ---- Pages ------------------------------------------------------------------
    // ---- Modules : textes et reglages (panneau de droite) ------------------------
    // Chaque module a une fiche dans kModules (plus bas) : description, interrupteur, et
    // une fonction "Body" qui dessine ses reglages dans le panneau de droite.
    const char* DescArmor() {
        return Game::IsConfigured() ? "Usure de chaque pièce et de l'objet en main."
                                    : "Offsets à compléter : visible seulement en mode démo.";
    }
    void BodyArmor(Settings& s) {
        static const char* layouts[] = { "Vertical", "Horizontal" };
        static const char* modes[] = { "Valeur", "%", "Les deux" };
        static const char* idmodes[] = { "Nom", "Icône" };
        PosControls("armor", s.armorAnchor, s.armorMargin, s.armorHotbarY, &s.scale, 0.5f, 2.5f, &s.armorBgAlpha);
        RowLabel("Disposition");   Segmented("layout", &s.layout, layouts, 2);
        RowLabel("Libellé");       Segmented("armidmode", &s.armorDisplayMode, idmodes, 2);
        RowLabel("Affichage");     Segmented("mode", &s.valueMode, modes, 3);
        RowLabel("Alerte sous");   ImGui::SliderInt("##low", &s.lowThreshold, 0, 50, "%d %%");
        RowToggle("Objet en main", &s.showHeldItem);
    }

    const char* DescHealth() {
        static char desc[320];
        if (HealthBars::IsConfigured()) return "Barre de vie au-dessus des entités proches.";
        snprintf(desc, sizeof(desc), "Manque dans offsets.ini [entities] : %s", HealthBars::MissingText());
        return desc;
    }
    void BodyHealth(Settings& s) {
        SoloOnlyNote("Solo uniquement : les barres sont coupées automatiquement dès que tu es sur un serveur.");
        ImGui::TextDisabled("Afficher pour");
        RowToggle("Animaux", &s.hpAnimals);
        RowToggle("Monstres", &s.hpMonsters);
        RowToggle("Autres (villageois...)", &s.hpOthers);
        ImGui::Dummy({ 0.f, 2.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 2.f });
        RowLabel("Distance max");  RecoSliderFloat("##hpdist", &s.hpMaxDistance, 4.f, 64.f, "%.0f blocs", 16.f, "16 blocs");
        RowLabel("Taille");        ImGui::SliderFloat("##hpscale", &s.hpBarScale, 0.5f, 2.f, "%.2fx");
        RowToggle("Valeur (15/20)", &s.hpShowValue);
        RowToggle("Nom de l'entité", &s.hpShowName);
        RowToggle("Masquer si vie pleine", &s.hpHideFull);
    }

    const char* DescNametag() {
        return ThirdPersonNametag::IsConfigured()
            ? "Ton propre pseudo au-dessus de ta tête en vue à la troisième personne (F5)."
            : "Signature introuvable sur cette version.";
    }

    const char* DescZoom() {
        return Zoom::IsConfigured() ? "Maintiens la touche pour zoomer, comme avec une longue-vue."
                                    : "Section [zoom] de offsets.ini à compléter.";
    }
    void BodyZoom(Settings& s) {
        RowLabel("Touche");  KeyBindButton("zoomkey", &s.zoomKey);
        static const char* modes[] = { "Maintenir", "Basculer" };
        RowLabel("Mode");    Segmented("zoommode", &s.zoomMode, modes, 2);
        RowLabel("Niveau");  ImGui::SliderFloat("##zoomfactor", &s.zoomFactor, 2.f, 10.f, "x%.1f");
        RowToggle("Zoom fluide", &s.zoomSmooth);
        RowToggle("Indicateur à l'écran", &s.zoomIndicator);
        ImGui::Dummy({ 0.f, 4.f }); ImGui::Separator(); ImGui::Dummy({ 0.f, 4.f });
        PosControls("zoom", s.zoomAnchor, s.zoomHudMargin, s.zoomHotbarY, &s.zoomHudScale, 0.6f, 3.0f, &s.zoomBgAlpha);
        ImGui::TextDisabled("Le zoom est désactivé quand le chat ou ce menu est ouvert.");
    }

    const char* DescFps() { return "Images par seconde, en temps réel."; }
    void BodyFps(Settings& s) {
        PosControls("fps", s.fpsAnchor, s.fpsMargin, s.fpsHotbarY, &s.fpsScale, 0.6f, 3.0f, &s.fpsBgAlpha);
        static const char* colorModes[] = { "Accent", "Selon perf.", "Blanc" };
        RowLabel("Couleur");        Segmented("fpscolor", &s.fpsColorMode, colorModes, 3);
        if (s.fpsColorMode == 1) {
            RowLabel("FPS visés");  RecoSliderInt("##fpstarget", &s.fpsTarget, 30, 240, "%d", 60, "60");
        }
        static const char* rates[] = { "Rapide", "Normal", "Lent" };
        int rate = s.fpsInterval <= 0.15f ? 0 : s.fpsInterval <= 0.4f ? 1 : 2;
        RowLabel("Mise à jour");
        if (Segmented("fpsrate", &rate, rates, 3)) s.fpsInterval = rate == 0 ? 0.1f : rate == 1 ? 0.25f : 1.f;
        RowToggle("Afficher « FPS »", &s.fpsShowLabel);
        RowToggle("Temps par image (ms)", &s.fpsShowMs);
        RowToggle("Fond", &s.fpsBackground);
    }

    const char* DescCps() { return "Clics par seconde, série de coups et portée, dans un même panneau."; }
    void BodyCps(Settings& s) {
        PosControls("cps", s.cpsAnchor, s.cpsMargin, s.cpsHotbarY, &s.cpsScale, 0.6f, 2.5f, &s.cpsBgAlpha);
        RowToggle("Afficher le CPS", &s.cpsEnabled);
        if (s.cpsEnabled) RowToggle("Inclure le clic droit", &s.cpsShowRight);
        RowToggle("Afficher le combo", &s.comboEnabled);
        if (s.comboEnabled) RowToggle("Afficher le record", &s.comboShowMax);
        RowToggle("Portée (reach)", &s.reachEnabled);
        RowToggle("Portée reçue", &s.reachTakenEnabled);
        if (s.reachTakenEnabled) ImGui::TextDisabled("Portée des coups reçus (surtout fiable en monde local).");
        if (s.comboEnabled || s.reachEnabled || s.reachTakenEnabled) {
            RowLabelHelp("Pause (ms)", "Délai d'inactivité au bout duquel le combo ET les "
                         "valeurs de portée (reach / reach reçue) retombent à zéro. "
                         "Ex. 1000 ms = tout s'efface si rien ne se passe pendant 1 seconde.");
            ImGui::SliderInt("##comboreset", &s.comboResetMs, 250, 3000, "%d ms");
        }
    }

    const char* DescScreenshot() { return "Enregistre une image du jeu dans %APPDATA%\\Nexus\\screenshots."; }
    void BodyScreenshot(Settings& s) {
        RowLabel("Touche"); KeyBindButton("##sskey", &s.screenshotKey);
        ImGui::Dummy({ 0.f, 4.f });
        if (ImGui::Button("Ouvrir le dossier"))
            ShellExecuteW(nullptr, L"open", Screenshot::Folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    const char* DescCompass() { return "Bande N/E/S/O en haut de l'écran, selon la direction regardée."; }
    void BodyCompass(Settings& s) {
        PosControls("compass", s.compassAnchor, s.compassMargin, s.compassHotbarY, &s.compassScale, 0.6f, 2.5f, &s.compassBgAlpha);
        RowLabel("Largeur");       ImGui::SliderFloat("##compw", &s.compassWidth, 180.f, 640.f, "%.0f px");
        RowLabel("Champ visible"); ImGui::SliderFloat("##compfov", &s.compassFov, 60.f, 180.f, "%.0f\xC2\xB0");
        RowToggle("Afficher le cap (°)", &s.compassShowDegrees);
        RowToggle("Afficher NE / SE / SO / NO", &s.compassShowInter);
    }

    const char* DescMinimap() { return "Carte des environs avec les vraies couleurs des blocs."; }
    void BodyMinimap(Settings& s) {
        SoloOnlyNote("Grottes, mobs et joueurs : solo uniquement, coupés automatiquement sur un serveur (le terrain reste).");
        PosControls("minimap", s.minimapAnchor, s.minimapMargin, s.minimapHotbarY, &s.minimapScale, 0.6f, 2.0f, &s.minimapBgAlpha);
        RowLabel("Taille");  ImGui::SliderFloat("##mmsize", &s.minimapSize, 110.f, 260.f, "%.0f px");
        RowLabel("Rayon");   ImGui::SliderInt("##mmrad", &s.minimapRadius, 12, 48, "%d blocs");
        static const char* shapes[] = { "Ronde", "Carrée" };
        int shp = s.minimapCircle ? 0 : 1;
        RowLabel("Forme"); if (Segmented("mmshape", &shp, shapes, 2)) s.minimapCircle = (shp == 0);
        static const char* oris[] = { "Selon vue", "Nord en haut" };
        int ori = s.minimapRotate ? 0 : 1;
        RowLabel("Orientation"); if (Segmented("mmori", &ori, oris, 2)) s.minimapRotate = (ori == 0);
        RowToggle("Coordonnées (X: Y: Z:)", &s.minimapCoords);
        RowToggle("Grottes (vue en coupe)", &s.minimapCaves);
        ImGui::Dummy({ 0.f, 2.f });
        ImGui::TextDisabled("Entités affichées");
        RowToggle("Joueurs",  &s.minimapPlayers);
        RowToggle("Monstres", &s.minimapMonsters);
        RowToggle("Animaux",  &s.minimapAnimals);
    }

    const char* DescSprint() {
        return AutoSprint::IsConfigured() ? "Sprinte automatiquement quand tu avances (faim, etc. respectées)."
                                          : "Indisponible sur cette version.";
    }

    bool AccentButton(const char* label, const ImVec2& size) {
        ImGui::PushStyleColor(ImGuiCol_Button, Accent(0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Accent());
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, Mix(Accent(), ImVec4(1, 1, 1, 1), 0.2f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.05f, 0.04f, 0.08f, 1.f));
        const bool pressed = ImGui::Button(label, size);
        ImGui::PopStyleColor(4);
        return pressed;
    }

    const char* DescQuick() { return "Un clic pour envoyer une commande ou un message."; }
    void BodyQuick(Settings&) {
        const bool busy = ChatSender::Busy();
        static bool edit = false;
        auto& cmds = Config::Commands();
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled(edit ? "Modifie le nom et le texte de chaque bouton."
                                 : "Les commandes demandent que les cheats soient activés dans le monde.");
        ImGui::PopTextWrapPos();
        ImGui::Dummy({ 0.f, 2.f });
        if (!edit) {
            const int cols = 2;
            const float w = (ImGui::GetContentRegionAvail().x - 8.f * (cols - 1)) / cols;
            ImGui::BeginDisabled(busy);
            for (int i = 0; i < (int)cmds.size(); ++i) {
                if (i % cols) ImGui::SameLine();
                ImGui::PushID(i);
                if (ImGui::Button(cmds[i].label.c_str(), { w, 36.f })) ChatSender::Send(cmds[i].text.c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", cmds[i].text.c_str());
                ImGui::PopID();
            }
            ImGui::EndDisabled();
            if (cmds.empty()) ImGui::TextDisabled("Aucune commande. Clique sur Modifier pour en ajouter.");
        } else {
            int toDelete = -1;
            const float avail = ImGui::GetContentRegionAvail().x;
            for (int i = 0; i < (int)cmds.size(); ++i) {
                ImGui::PushID(i);
                ImGui::SetNextItemWidth(avail * 0.34f);
                ImGui::InputTextWithHint("##label", "Nom", &cmds[i].label);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(avail * 0.66f - 8.f - 32.f - 8.f);
                ImGui::InputTextWithHint("##text", "/commande", &cmds[i].text);
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.14f, 0.22f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.65f, 0.18f, 0.28f, 1.f));
                if (ImGui::Button("X", { 32.f, 0.f })) toDelete = i;
                ImGui::PopStyleColor(2);
                ImGui::PopID();
            }
            if (toDelete >= 0) { cmds.erase(cmds.begin() + toDelete); Config::SaveCommands(); }
            if (ImGui::Button("+ Ajouter une commande", { -FLT_MIN, 0.f })) cmds.push_back({ "Nouvelle", "/" });
        }
        ImGui::Dummy({ 0.f, 2.f });
        if (AccentButton(edit ? "Terminé" : "Modifier", { 120.f, 0.f })) {
            if (edit) Config::SaveCommands();
            edit = !edit;
        }
        ImGui::Dummy({ 0.f, 4.f });
        ImGui::TextDisabled("Si ta touche de chat n'est pas T, change open_key dans client.ini.");
    }

    const char* DescOverlay() { return "Tes commandes s'affichent à côté du chat du jeu et se filtrent pendant que tu tapes."; }
    void BodyOverlay(Settings& st) {
        // "Gauche" a gauche, "Droite" a droite (le reglage enregistre reste 0 = droite, 1 = gauche)
        static const char* sides[] = { "Gauche", "Droite" };
        int sideUi = st.chatOverlaySide == 1 ? 0 : 1;
        RowLabel("Côté");
        if (Segmented("side", &sideUi, sides, 2)) st.chatOverlaySide = sideUi == 0 ? 1 : 0;
        RowLabel("Hauteur");  ImGui::SliderFloat("##ovb", &st.chatOverlayBottom, 40.f, 400.f, "%.0f px");
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("Un texte qui finit par un espace (ex : « /tp ») est inséré pour que tu le complètes ; "
                            "sinon il est envoyé directement.");
        ImGui::PopTextWrapPos();
        const bool chatOpen = ChatOverlay::IsChatOpen();
        ImGui::TextDisabled("Chat du jeu détecté :");
        ImGui::SameLine();
        ImGui::TextColored(chatOpen ? Accent() : kTextDim, chatOpen ? "ouvert" : "fermé");
    }
    void PageDiscord(Settings& s) {
        const std::string status = DiscordRPC::Status();
        const bool connected = status.rfind("Connecté", 0) == 0;

        if (BeginCard("##rpc", "Rich Presence", "Affiche sur ton profil Discord ce que tu fais dans Minecraft.", &s.discordEnabled)) {
            RowToggle("Afficher l'adresse du serveur", &s.discordShowIp);
            RowToggle("Afficher les joueurs connectés", &s.discordShowPlayers);
            RowToggle("Afficher le ping (ms)", &s.discordShowPing);
            RowToggle("Message du serveur au survol de l'image", &s.discordShowMotd);
            RowToggle("Boutons « Discord Nexus Client » et « Nexus Network »", &s.discordButtons);
            ImGui::TextDisabled("Joueurs connectés et ping s'affichent au survol de l'image.");

            ImGui::Dummy({ 0.f, 2.f });
            const ImVec4 col = connected ? ImVec4(0.35f, 0.88f, 0.50f, 1.f) : ImVec4(0.95f, 0.70f, 0.25f, 1.f);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled({ p.x + 5.f, p.y + ImGui::GetTextLineHeight() * 0.5f + 1.f }, 4.f, U32(col));
            ImGui::Dummy({ 14.f, ImGui::GetTextLineHeight() });
            ImGui::SameLine();
            ImGui::TextUnformatted(status.c_str());
        }
        EndCard();

        // Apercu facon carte Discord
        if (BeginCard("##rpcpreview", "Aperçu", "Ce que tes amis voient (mis à jour toutes les quelques secondes).")) {
            std::string details, state, hover;
            DiscordRPC::Preview(details, state, hover);
            ImGui::Dummy({ 0.f, 2.f });
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float lhBtn = ImGui::GetTextLineHeight();
            const float btnH = lhBtn + 12.f, btnZone = s.discordButtons ? DiscordIpc::kButtonCount * (btnH + 6.f) + 4.f : 0.f;
            const float w = ImGui::GetContentRegionAvail().x, h = 92.f + btnZone;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, p + ImVec2(w, h), IM_COL32(30, 31, 34, 255), 8.f);   // fond Discord
            // Image : logo Nexus tel qu'il apparait sur Discord (carre arrondi + hexagone)
            const ImVec2 c = p + ImVec2(46.f, 46.f);
            dl->AddRectFilled(c - ImVec2(36.f, 36.f), c + ImVec2(36.f, 36.f), IM_COL32(20, 19, 30, 255), 14.f);
            DrawNexusMark(dl, c, 30.f);

            const float tx = p.x + 92.f, lh = ImGui::GetTextLineHeight();
            dl->AddText({ tx, p.y + 12.f }, IM_COL32(242, 243, 245, 255), "Nexus");
            dl->AddText({ tx, p.y + 14.f + lh }, IM_COL32(219, 222, 225, 255), details.empty() ? "..." : details.c_str());
            if (!state.empty()) dl->AddText({ tx, p.y + 16.f + 2 * lh }, IM_COL32(181, 186, 193, 255), state.c_str());
            // Boutons, empiles comme sur le profil Discord (visibles seulement par tes amis)
            if (s.discordButtons) {
                const DiscordIpc::Button* b = DiscordIpc::Buttons();
                float by = p.y + 92.f;
                for (int i = 0; i < DiscordIpc::kButtonCount; ++i, by += btnH + 6.f) {
                    const ImVec2 b0(p.x + 10.f, by), b1(p.x + w - 10.f, by + btnH);
                    dl->AddRectFilled(b0, b1, IM_COL32(78, 80, 88, 255), 4.f);
                    const ImVec2 ts = ImGui::CalcTextSize(b[i].label);
                    dl->AddText({ (b0.x + b1.x - ts.x) * 0.5f, by + (btnH - ts.y) * 0.5f }, IM_COL32(255, 255, 255, 255), b[i].label);
                    if (ImGui::IsMouseHoveringRect(b0, b1)) ImGui::SetTooltip("%s", b[i].url);
                }
            }
            ImGui::Dummy({ w, h });
            // Survol de l'image (comme sur Discord)
            if (ImGui::IsMouseHoveringRect(c - ImVec2(36.f, 36.f), c + ImVec2(36.f, 36.f)) && !hover.empty())
                ImGui::SetTooltip("%s", hover.c_str());
            ImGui::TextDisabled("Survol de l'image : %s", hover.c_str());
            ImGui::TextDisabled("%s", Network::DebugText().c_str());
        }
        EndCard();

        ImGui::TextDisabled("Discord doit être ouvert sur ce PC, avec « Partager mon activité » activé.");
        if (s.discordButtons) ImGui::TextDisabled("Discord n'affiche les boutons qu'à tes amis, pas sur ton propre profil.");
    }

    void PageLogs(Settings&) {
        static std::vector<Logger::Entry> entries;
        static size_t version = static_cast<size_t>(-1);
        static int minLevel = 0;          // 0 tout, 1 avertissements et erreurs, 2 erreurs
        static char search[128] = "";
        static bool autoScroll = true;

        if (Logger::Version() != version) { version = Logger::Version(); Logger::Snapshot(entries); }

        int warns = 0, errors = 0;
        for (const auto& e : entries) {
            if (e.level == Logger::Level::Warn) ++warns;
            else if (e.level == Logger::Level::Error) ++errors;
        }

        char desc[160];
        snprintf(desc, sizeof(desc), "%zu lignes · %d avertissement%s · %d erreur%s", entries.size(),
                 warns, warns > 1 ? "s" : "", errors, errors > 1 ? "s" : "");
        if (BeginCard("##logs", "Journal du client", desc)) {
            ImGui::Dummy({ 0.f, 2.f });

            // Filtres : recherche a gauche, niveau a droite (largeur fixe, libelles courts)
            static const char* levels[] = { "Tout", "Alertes", "Erreurs" };
            const float segW = S(250.f);
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - segW - 8.f);
            ImGui::InputTextWithHint("##logsearch", "Rechercher dans le journal...", search, sizeof(search));
            ImGui::SameLine(0.f, 8.f);
            ImGui::BeginChild("##logseg", { segW, ImGui::GetFrameHeight() }, ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
            Segmented("loglevel", &minLevel, levels, 3);
            ImGui::EndChild();
            ImGui::Dummy({ 0.f, 2.f });

            // Lignes : heure | badge de niveau | message (retour a la ligne)
            const ImVec4 colWarn(1.f, 0.72f, 0.25f, 1.f), colErr(0.98f, 0.40f, 0.40f, 1.f);
            std::string filter = search;
            for (auto& ch : filter) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

            ImGui::PushStyleColor(ImGuiCol_ChildBg, kSidebar);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 6.f, 6.f });
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.f);
            ImGui::BeginChild("##loglines", { 0.f, S(330.f) }, ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::PopStyleVar(2);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 8.f, 0.f });

            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float x0 = ImGui::GetCursorPosX();
            const float timeW = ImGui::CalcTextSize("00:00:00").x;
            const float badgeW = ImGui::CalcTextSize("ERREUR").x + 14.f;
            const float msgX = x0 + 8.f + timeW + 10.f + badgeW + 10.f;
            const float rowPadY = 5.f;
            std::string all;   // texte visible, pour "Copier"
            int row = 0;

            for (const auto& e : entries) {
                if (static_cast<int>(e.level) < minLevel) continue;
                if (!filter.empty()) {
                    std::string low = e.message;
                    for (auto& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (low.find(filter) == std::string::npos) continue;
                }
                const bool err = e.level == Logger::Level::Error, warn = e.level == Logger::Level::Warn;
                const char* tag = err ? "ERREUR" : warn ? "ALERTE" : "INFO";
                const ImVec4 tagCol = err ? colErr : warn ? colWarn : Accent();
                const ImVec4 msgCol = err ? colErr : warn ? colWarn : kText;

                // Ligne mise en page dans un groupe, puis fond (survol / alternance) dessine dessous
                dl->ChannelsSplit(2);
                dl->ChannelsSetCurrent(1);
                const ImVec2 rowStart = ImGui::GetCursorScreenPos();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + rowPadY);
                ImGui::BeginGroup();
                ImGui::SetCursorPosX(x0 + 8.f);
                ImGui::TextColored(kTextDim, "%s", e.time.c_str());
                ImGui::SameLine(x0 + 8.f + timeW + 10.f);
                {   // badge
                    const ImVec2 bp = ImGui::GetCursorScreenPos();
                    const ImVec2 ts = ImGui::CalcTextSize(tag);
                    const float bh = ImGui::GetTextLineHeight();
                    dl->AddRectFilled(bp, bp + ImVec2(badgeW, bh), U32(ImVec4(tagCol.x, tagCol.y, tagCol.z, 0.16f)), bh * 0.5f);
                    dl->AddText(bp + ImVec2((badgeW - ts.x) * 0.5f, 0.f), U32(tagCol), tag);
                    ImGui::Dummy({ badgeW, bh });
                }
                ImGui::SameLine(msgX);
                ImGui::PushStyleColor(ImGuiCol_Text, msgCol);
                ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - 8.f);
                ImGui::TextUnformatted(e.message.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                ImGui::EndGroup();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + rowPadY);

                const ImVec2 rowEnd(ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x,
                                    ImGui::GetCursorScreenPos().y);
                const bool hovered = ImGui::IsMouseHoveringRect(rowStart, rowEnd) && ImGui::IsWindowHovered();
                dl->ChannelsSetCurrent(0);
                if (hovered)          dl->AddRectFilled(rowStart, rowEnd, U32(Accent(0.14f)), 6.f);
                else if (row % 2)     dl->AddRectFilled(rowStart, rowEnd, IM_COL32(255, 255, 255, 6), 6.f);
                dl->ChannelsMerge();

                if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    ImGui::SetClipboardText((e.time + " [" + tag + "] " + e.message).c_str());
                all += e.time + " [" + tag + "] " + e.message + "\n";
                ++row;
            }
            if (row == 0) {
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 12.f);
                ImGui::SetCursorPosX(x0 + 8.f);
                ImGui::TextDisabled(entries.empty() ? "Journal vide." : "Aucune ligne ne correspond au filtre.");
            }
            ImGui::PopStyleVar();
            if (autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 40.f) ImGui::SetScrollHereY(1.f);
            ImGui::EndChild();
            ImGui::PopStyleColor();

            // Actions
            ImGui::Dummy({ 0.f, 2.f });
            ImGui::Checkbox("Défilement auto", &autoScroll);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clic sur une ligne du journal : la copier");
            const float bw = S(110.f);
            ImGui::SameLine(g_cardX0 + g_cardW - bw * 3 - 16.f);
            if (ImGui::Button("Copier", { bw, 0.f })) ImGui::SetClipboardText(all.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copie toutes les lignes affichées\n(clic sur une ligne : copie cette ligne seule)");
            ImGui::SameLine();
            if (ImGui::Button("Effacer", { bw, 0.f })) Logger::ClearView();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Vide l'affichage ; le fichier Nexus.log est conservé");
            ImGui::SameLine();
            if (AccentButton("Ouvrir le fichier", { bw, 0.f }))
                ShellExecuteW(nullptr, L"open", Logger::FilePath().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        EndCard();
    }

    void PageSettings(Settings& s) {
        // --- Apparence ---------------------------------------------------------------
        if (BeginCard("##appearance", "Apparence", "Taille, transparence et couleur de l'interface.")) {
            ImGui::Dummy({ 0.f, 2.f });
            RowLabel("Taille du HUD");    ImGui::SliderFloat("##scale", &s.scale, 0.5f, 2.5f, "%.2fx");
            RowLabel("Couleur d'accent"); ColorSwatches(s.accent);
            RowToggle("Rainbow (accent animé)", &s.accentRainbow);
            if (s.accentRainbow) {
                RowLabel("Vitesse du rainbow");
                int pct = (int)(s.accentRainbowSpeed * 100.f + 0.5f);
                if (ImGui::SliderInt("##rbspeed", &pct, 5, 100, "%d%%")) s.accentRainbowSpeed = pct / 100.f;
            }
        }
        EndCard();

        // --- Comportement du menu ----------------------------------------------------
        if (BeginCard("##behavior", "Comportement du menu", "Comment le jeu est bloqué quand le menu est ouvert.")) {
            // Plus de choix ici : le jeu est toujours bloque quand le menu est ouvert
            // (l'option "Desactive" laissait le jeu recevoir les clics et les touches).
            ImGui::Dummy({ 0.f, 2.f });
            ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextUnformatted("Caméra, clics et touches sont bloqués pour le jeu tant que le menu est ouvert, sans le mettre en pause.");
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();

            ImGui::Dummy({ 0.f, 6.f });
            RowToggle("Message d'accueil", &s.welcomeMessage);
            ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextUnformatted("À l'arrivée dans un monde ou un serveur, affiche quelques secondes comment ouvrir le menu et la version de Nexus.");
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();

            ImGui::Dummy({ 0.f, 6.f });
            RowToggle("Fermer le menu à la téléportation", &s.menuCloseOnTeleport);
            ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextUnformatted("Quand tu es téléporté (/tp, début de partie, changement de serveur ou de dimension), le menu et la grande carte se ferment pour que tu voies l'animation d'arrivée.");
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();

            // Option reservee aux builds de developpement ("-dev").
            if (std::strstr(Credits::kVersion, "-dev") != nullptr) {
                ImGui::Dummy({ 0.f, 6.f });
                RowToggle("Garder le menu visible hors du jeu (dev)", &s.devMenuOnBlur);
                ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
                ImGui::PushTextWrapPos(0.f);
                ImGui::TextUnformatted("Continue de dessiner le menu même quand tu passes sur une autre application (ex. l'éditeur). Réservé aux builds de développement.");
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
        }
        EndCard();

        // --- Données & session -------------------------------------------------------
        if (BeginCard("##data", "Données & session", "Tes réglages sont dans %APPDATA%\\Nexus (conservés même après désinstallation).")) {
            ImGui::Dummy({ 0.f, 2.f });
            const float w3 = (ImGui::GetContentRegionAvail().x - 16.f) / 3.f;
            if (AccentButton("Sauvegarder", { w3, 0.f })) Config::SaveSettings();
            ImGui::SameLine();
            if (ImGui::Button("Dossier des réglages", { w3, 0.f }))
                ShellExecuteW(nullptr, L"open", Config::DataFolder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.14f, 0.22f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.65f, 0.18f, 0.28f, 1.f));
            if (ImGui::Button("Réinitialiser", { w3, 0.f })) ImGui::OpenPopup("##resetconfirm");
            ImGui::PopStyleColor(2);

            if (ImGui::BeginPopup("##resetconfirm")) {
                ImGui::TextUnformatted("Remettre tous les réglages par défaut ?");
                ImGui::Dummy({ 0.f, 4.f });
                if (AccentButton("Oui, réinitialiser", { 160.f, 0.f })) { Config::ResetSettings(); ImGui::CloseCurrentPopup(); }
                ImGui::SameLine();
                if (ImGui::Button("Annuler", { 90.f, 0.f })) ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
            ImGui::Dummy({ 0.f, 2.f });
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.16f, 0.18f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.20f, 0.22f, 1.f));
            if (ImGui::Button("Décharger Nexus (FIN)", { -FLT_MIN, 0.f })) Client::RequestUnload();
            ImGui::PopStyleColor(2);
        }
        EndCard();

        // --- A propos ----------------------------------------------------------------
        if (BeginCard("##about", "À propos", "Nexus · client Minecraft Bedrock")) {
            ImGui::Dummy({ 0.f, 2.f });
            RowLabel("Version");    ImGui::TextColored(Accent(), "%s", Credits::kVersion);
            for (int i = 0; i < Credits::kPeopleCount; ++i) {
                const Credits::Person& pp = Credits::kPeople[i];
                RowLabel(pp.role);
                {   // avatar rond (texture du jeu ; dans la fenetre detachee : initiale)
                    const float as = ImGui::GetFrameHeight() - 2.f;
                    const ImVec2 ap = ImGui::GetCursorScreenPos() + ImVec2(0.f, 1.f);
                    ImDrawList* adl = ImGui::GetWindowDrawList();
                    const unsigned long long tex = (pp.avatar && !DetachedMenu::IsDetached()) ? NexusNet::GetTexture(pp.avatar) : 0;
                    if (tex) adl->AddImageRounded((ImTextureID)tex, ap, ap + ImVec2(as, as), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, as * 0.5f);
                    else {
                        adl->AddCircleFilled(ap + ImVec2(as * 0.5f, as * 0.5f), as * 0.5f, U32(Accent(0.35f)), 24);
                        const char ini[2] = { pp.name[0], 0 };
                        const ImVec2 ts = ImGui::CalcTextSize(ini);
                        adl->AddText(ap + ImVec2((as - ts.x) * 0.5f, (as - ts.y) * 0.5f), IM_COL32_WHITE, ini);
                    }
                    ImGui::Dummy({ as, as });
                    ImGui::SameLine(0.f, 8.f);
                }
                if (ImGui::TextLink(pp.name)) ShellExecuteA(nullptr, "open", pp.url, nullptr, nullptr, SW_SHOWNORMAL);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", pp.what, pp.url);
            }
            ImGui::Dummy({ 0.f, 2.f });
            if (ImGui::TextLink("GitHub de Nexus")) ShellExecuteA(nullptr, "open", Credits::kRepoUrl, nullptr, nullptr, SW_SHOWNORMAL);
            ImGui::SameLine(0.f, 16.f);
            if (ImGui::TextLink("Discord")) ShellExecuteA(nullptr, "open", Credits::kDiscordUrl, nullptr, nullptr, SW_SHOWNORMAL);
        }
        EndCard();
    }

    void PageDiagnostic(Settings& s) {
        if (BeginCard("##funcs", "Fonctions du jeu", "Signatures trouvées dans Minecraft.Windows.exe.")) {
            ImGui::Dummy({ 0.f, 2.f });
            ImDrawList* dl = ImGui::GetWindowDrawList();
            for (const auto& f : Game::GetFunctionStatus()) {
                const ImVec4 col = f.found ? ImVec4(0.35f, 0.88f, 0.50f, 1.f)
                                           : (f.required ? ImVec4(0.95f, 0.33f, 0.33f, 1.f) : ImVec4(0.95f, 0.70f, 0.25f, 1.f));
                const ImVec2 p = ImGui::GetCursorScreenPos();
                dl->AddCircleFilled({ p.x + 5.f, p.y + ImGui::GetTextLineHeight() * 0.5f + 1.f }, 4.f, U32(col));
                ImGui::Dummy({ 14.f, ImGui::GetTextLineHeight() });
                ImGui::SameLine();
                ImGui::TextUnformatted(f.name);
                ImGui::SameLine(g_cardX0 + g_cardW - S(110.f));
                ImGui::TextColored(col, f.found ? "trouvée" : (f.required ? "manquante" : "optionnelle"));
            }
            const bool sprintOk = AutoSprint::IsConfigured();
            const ImVec4 col = sprintOk ? ImVec4(0.35f, 0.88f, 0.50f, 1.f) : ImVec4(0.95f, 0.70f, 0.25f, 1.f);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddCircleFilled({ p.x + 5.f, p.y + ImGui::GetTextLineHeight() * 0.5f + 1.f }, 4.f, U32(col));
            ImGui::Dummy({ 14.f, ImGui::GetTextLineHeight() });
            ImGui::SameLine();
            ImGui::TextUnformatted("Auto-sprint (hook + offset)");
            ImGui::SameLine(g_cardX0 + g_cardW - S(110.f));
            ImGui::TextColored(col, sprintOk ? "trouvée" : "optionnelle");
        }
        EndCard();

        if (BeginCard("##mouse", "Blocage de la caméra", "Empêche la vue de bouger quand ce menu est ouvert.")) {
            ImGui::Dummy({ 0.f, 2.f });
            const bool ok = MouseBlock::GameInputHooked();
            const ImVec4 col = ok ? ImVec4(0.35f, 0.88f, 0.50f, 1.f) : ImVec4(0.95f, 0.70f, 0.25f, 1.f);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled({ p.x + 5.f, p.y + ImGui::GetTextLineHeight() * 0.5f + 1.f }, 4.f, U32(col));
            ImGui::Dummy({ 14.f, ImGui::GetTextLineHeight() });
            ImGui::SameLine();
            ImGui::TextWrapped("%s", MouseBlock::Status());

            ImGui::Dummy({ 0.f, 2.f });
            ImGui::TextDisabled("Appels par seconde (bouge la souris pour tester) :");
            for (int c = 0; c < MouseBlock::CounterCount; ++c) {
                ImGui::TextUnformatted(MouseBlock::CounterName(c));
                ImGui::SameLine(g_cardX0 + g_cardW - S(60.f));
                const unsigned r = MouseBlock::PerSecond(c);
                ImGui::TextColored(r ? Accent() : kTextDim, "%u", r);
            }
        }
        EndCard();

        if (BeginCard("##liveopt", "Options du jeu en mémoire (Boost FPS en direct)",
                      "Localise les réglages de Minecraft en mémoire pour les changer sans relancer le jeu.")) {
            ImGui::TextWrapped("1. Dans un monde, clique sur Scanner.  2. Dans les paramètres de Minecraft, change "
                               "Nuages, Balancement de la vue, Ciel détaillé et Distance de rendu.  3. Clique encore sur "
                               "Scanner.  4. Envoie Nexus.log.");
            ImGui::Dummy({ 0.f, 4.f });
            if (LiveOptions::DiagRunning()) ImGui::TextDisabled("Scan en cours…");
            else if (ImGui::Button("Scanner les options")) LiveOptions::StartDiag();
        }
        EndCard();

        if (BeginCard("##mapcolor", "Couleurs de la mini-map",
                      "Trouve l'offset de la couleur des blocs pour ta version.")) {
            const Offsets& o = Config::GetOffsets();
            const bool ok = o.blockLegacyPtr >= 0 && o.blockLegacyName >= 0;
            ImGui::TextColored(ok ? ImVec4(0.35f, 0.88f, 0.50f, 1.f) : ImVec4(0.95f, 0.70f, 0.25f, 1.f),
                               ok ? "Offsets nom de bloc configurés (vraies couleurs actives)."
                                  : "Non configuré : la mini-map reste en relief.");
            ImGui::Dummy({ 0.f, 4.f });
            ImGui::TextWrapped("Mets-toi sur un bloc, puis clique : le scan cherche le NOM du bloc "
                               "(ex. \"grass\",\"sand\") et écrit les offsets candidats dans Nexus.log.");
            ImGui::Dummy({ 0.f, 4.f });
            if (ImGui::Button("Scanner le bloc sous mes pieds"))
                Game::DiagBlockMapColor();
        }
        EndCard();

        if (BeginCard("##diagyaw", "Diagnostic carte qui tremble",
                      "Journalise les sauts de cap (yaw) pour trouver pourquoi la carte bouge seule.")) {
            static bool on = false;
            ImGui::TextWrapped("Active, reste IMMOBILE (sans toucher la souris) pendant que la carte "
                               "tremble/tourne ~10 s, puis desactive et envoie-moi Nexus.log.");
            ImGui::Dummy({ 0.f, 4.f });
            if (ImGui::Checkbox("Enregistrer les sauts de yaw dans Nexus.log", &on))
                Game::SetDiagYaw(on);
            ImGui::TextColored(on ? ImVec4(0.35f, 0.88f, 0.50f, 1.f) : ImVec4(0.6f, 0.6f, 0.65f, 1.f),
                               on ? "Enregistrement ACTIF (lignes DIAGYAW)." : "Inactif.");
        }
        EndCard();

        BeginCard("##demo", "Mode démo", "Affiche de fausses valeurs pour tester le HUD sans offsets.", &s.demoMode, true, false);
        EndCard();

        ImGui::TextDisabled("Journal détaillé : Nexus.log, à côté de la DLL.");
    }


    // ---- Icones (traits simples, grille 24x24 comme les icones vectorielles) -----------
    enum Icon {
        IcGauge, IcCursor, IcShield, IcCompass, IcMap, IcHeart, IcTag, IcZoom, IcRun, IcCamera,
        IcBolt, IcBubble, IcClock, IcPin, IcKeyboard, IcSpeed,
        IcGrid, IcHud, IcGlobe, IcUser, IcHeadset, IcSliders, IcList, IcPulse,
        IcPopOut, IcDock, IcSearch, IcHive, IcNexus
    };

    void DrawIcon(ImDrawList* dl, ImVec2 c, float size, int icon, ImU32 col) {
        const float k = size / 24.f, th = std::max(1.3f, 1.7f * k);
        auto P = [&](float x, float y) { return ImVec2(c.x + (x - 12.f) * k, c.y + (y - 12.f) * k); };
        auto L = [&](float x0, float y0, float x1, float y1) { dl->AddLine(P(x0, y0), P(x1, y1), col, th); };
        auto Poly = [&](std::initializer_list<float> xy, bool closed) {
            ImVec2 pts[16]; int n = 0;
            for (auto it = xy.begin(); it != xy.end() && n < 16; it += 2) pts[n++] = P(*it, *(it + 1));
            dl->AddPolyline(pts, n, col, closed ? ImDrawFlags_Closed : ImDrawFlags_None, th);
        };
        auto Circ = [&](float x, float y, float r) { dl->AddCircle(P(x, y), r * k, col, 0, th); };
        auto Dot  = [&](float x, float y, float r) { dl->AddCircleFilled(P(x, y), r * k, col); };
        auto Rect = [&](float x0, float y0, float x1, float y1) { dl->AddRect(P(x0, y0), P(x1, y1), col, 2.f * k, 0, th); };
        auto Arc  = [&](float x, float y, float r, float a0, float a1) {
            dl->PathArcTo(P(x, y), r * k, a0, a1, 16); dl->PathStroke(col, ImDrawFlags_None, th); };
        const float PI = 3.14159265f;
        switch (icon) {
            case IcGauge:   Arc(12, 15, 8, PI, 2 * PI); L(12, 15, 16, 10); break;
            case IcSpeed:   Arc(12, 15, 8, PI, 2 * PI); L(12, 15, 17, 13); L(4, 19, 20, 19); break;
            case IcCursor:  Poly({ 6, 3, 19, 10, 13, 12, 11, 18 }, true); break;
            case IcShield:  Poly({ 12, 3, 19, 6, 19, 11, 12, 21, 5, 11, 5, 6 }, true); break;
            case IcCompass: Circ(12, 12, 9); Poly({ 15, 9, 13, 14, 9, 15, 11, 10 }, true); break;
            case IcMap:     Poly({ 3, 6, 9, 3, 15, 6, 21, 3, 21, 18, 15, 21, 9, 18, 3, 21 }, true); L(9, 3, 9, 18); L(15, 6, 15, 21); break;
            case IcHeart:   Poly({ 12, 20, 4, 12, 4, 8, 8, 4.5f, 12, 8, 16, 4.5f, 20, 8, 20, 12 }, true); break;
            case IcTag:     Poly({ 3, 12, 3, 4, 11, 4, 21, 14, 13, 22 }, true); Dot(7.5f, 7.5f, 1.4f); break;
            case IcZoom:    Circ(11, 11, 7); L(16, 16, 20, 20); L(11, 8, 11, 14); L(8, 11, 14, 11); break;
            case IcSearch:  Circ(11, 11, 6.5f); L(16, 16, 20, 20); break;
            case IcHive:    Poly({ 12, 3, 19.5f, 7.5f, 19.5f, 16.5f, 12, 21, 4.5f, 16.5f, 4.5f, 7.5f }, true); Poly({ 12, 8, 15.5f, 10, 15.5f, 14, 12, 16, 8.5f, 14, 8.5f, 10 }, true); break;
            case IcNexus:   Poly({ 12, 3, 19.5f, 7.5f, 19.5f, 16.5f, 12, 21, 4.5f, 16.5f, 4.5f, 7.5f }, true); Poly({ 9, 15.5f, 9, 8.5f, 15, 15.5f, 15, 8.5f }, false); break;
            case IcRun:     Circ(14, 4.5f, 1.8f); Poly({ 6, 21, 10, 15, 13, 17, 13, 21 }, false); Poly({ 7, 11, 11, 8, 14, 11, 17, 12 }, false); L(11, 8, 10, 15); break;
            case IcCamera:  Poly({ 4, 8, 8, 8, 10, 5, 14, 5, 16, 8, 20, 8, 20, 19, 4, 19 }, true); Circ(12, 13, 3); break;
            case IcBolt:    Poly({ 13, 3, 5, 14, 11, 14, 10, 21, 18, 10, 12, 10 }, true); break;
            case IcBubble:  Poly({ 4, 5, 20, 5, 20, 16, 9, 16, 4, 20 }, true); break;
            case IcClock:   Circ(12, 12, 9); Poly({ 12, 7, 12, 12, 15, 14 }, false); break;
            case IcPin:     Poly({ 12, 21, 6, 13, 6, 9, 9, 4, 15, 4, 18, 9, 18, 13 }, true); Circ(12, 10, 2.5f); break;
            case IcKeyboard: Rect(3, 6, 21, 18); L(6, 10, 8, 10); L(11, 10, 13, 10); L(16, 10, 18, 10); L(8, 14, 16, 14); break;
            case IcGrid:    Rect(4, 4, 11, 11); Rect(13, 4, 20, 11); Rect(4, 13, 11, 20); Rect(13, 13, 20, 20); break;
            case IcHud:     Rect(3, 5, 21, 19); L(7, 9, 11, 9); L(7, 13, 14, 13); break;
            case IcGlobe:   Circ(12, 12, 9); L(3, 12, 21, 12); Poly({ 12, 3, 15, 7, 16, 12, 15, 17, 12, 21 }, false); Poly({ 12, 3, 9, 7, 8, 12, 9, 17, 12, 21 }, false); break;
            case IcUser:    Circ(12, 8, 4); Poly({ 4, 21, 6, 17, 9, 15, 15, 15, 18, 17, 20, 21 }, false); break;
            case IcHeadset: Poly({ 4, 14, 4, 12, 6, 7, 12, 4, 18, 7, 20, 12, 20, 14 }, false); Rect(4, 14, 7, 19); Rect(17, 14, 20, 19); break;
            case IcSliders: L(4, 6, 20, 6); L(4, 12, 20, 12); L(4, 18, 20, 18); Dot(15, 6, 2.4f); Dot(9, 12, 2.4f); Dot(16, 18, 2.4f); break;
            case IcList:    Rect(6, 3, 18, 21); L(9, 8, 15, 8); L(9, 12, 15, 12); L(9, 16, 13, 16); break;
            case IcPulse:   Poly({ 3, 12, 7, 12, 10, 5, 14, 19, 17, 12, 21, 12 }, false); break;
            case IcPopOut:  Poly({ 11, 5, 5, 5, 5, 19, 19, 19, 19, 13 }, false); L(12, 12, 20, 4); Poly({ 14, 4, 20, 4, 20, 10 }, false); break;
            case IcDock:    Rect(4, 4, 20, 20); L(20, 4, 11, 13); Poly({ 11, 7, 11, 13, 17, 13 }, false); break;
        }
    }

    // ---- Registre des modules -------------------------------------------------------
    // cat : 0 = HUD, 1 = Monde, 2 = Joueur, 3 = Chat.  toggle nullptr = pas d'interrupteur.
    // available nullptr = toujours disponible.  perf : 1 = MOYEN, 2 = LOURD.  solo : badge SOLO
    // (fonction coupee sur serveur, voir Network::SoloFeaturesAllowed).  body nullptr = aucun reglage.
    struct ModuleEntry {
        const char* id; int cat; const char* name; const char* (*desc)();
        bool* (*toggle)(Settings&); bool (*available)(); int perf; bool solo; int icon;
        void (*body)(Settings&);
    };
    const ModuleEntry kModules[] = {
        // Nexus Network (le serveur du client, API publique, aucune lecture du jeu)
        { "nexus",     0, "Stats Nexus Network",     DescNexusStats, [](Settings& s) { return &s.nexusStatsEnabled; }, nullptr,                       0, false, IcNexus,    BodyNexusStats },
        { "nexusmatch",0, "Partie Battle Royale",    DescNexusMatch, [](Settings& s) { return &s.nexusMatchEnabled; }, nullptr,                       0, false, IcNexus,    BodyNexusMatch },
        { "nexusmap",  0, "Carte Battle Royale",     DescNexusMap,   [](Settings& s) { return &s.nexusMapEnabled; },   nullptr,                       0, false, IcNexus,    BodyNexusMap },
        { "nexustimer",0, "Chrono Battle Royale",    DescNexusTimer, [](Settings& s) { return &s.nexusTimerEnabled; }, nullptr,                       0, false, IcNexus,    BodyNexusTimer },
        { "nexusrecap",0, "Récap de fin de partie",  DescNexusRecap, [](Settings& s) { return &s.nexusRecapEnabled; }, nullptr,                       0, false, IcNexus,    BodyNexusRecap },
        { "nexusgames",0, "Parties Nexus",           DescNexusGames, [](Settings& s) { return &s.nexusGamesEnabled; }, nullptr,                       0, false, IcNexus,    BodyNexusGames },
        { "nexusfind", 2, "Recherche Nexus Network", DescNexusLookup,nullptr,                                          nullptr,                       0, false, IcNexus,    BodyNexusLookup },
        { "fps",      0, "Compteur FPS",            DescFps,        [](Settings& s) { return &s.fpsEnabled; },        nullptr,                       0, false, IcGauge,  BodyFps },
        { "cps",      0, "CPS, Combo & Reach",      DescCps,        [](Settings& s) { return &s.cpsComboEnabled; },   nullptr,                       0, false, IcCursor, BodyCps },
        { "armor",    0, "Durabilité de l'armure",  DescArmor,      [](Settings& s) { return &s.armorEnabled; },      nullptr,                       1, false, IcShield, BodyArmor },
        { "compass",  0, "Boussole",                DescCompass,    [](Settings& s) { return &s.compassEnabled; },    nullptr,                       0, false, IcCompass, BodyCompass },
        { "minimap",  0, "Mini-map",                DescMinimap,    [](Settings& s) { return &s.minimapEnabled; },    nullptr,                       2, true,  IcMap,    BodyMinimap },
        { "health",   1, "Barres de vie",           DescHealth,     [](Settings& s) { return &s.healthEnabled; },     HealthBars::IsConfigured,      2, true,  IcHeart,  BodyHealth },
        { "zoom",     1, "Zoom",                    DescZoom,       [](Settings& s) { return &s.zoomEnabled; },       Zoom::IsConfigured,            0, false, IcZoom,   BodyZoom },
        { "tpnametag",1, "Nametag en 3e personne",  DescNametag,    [](Settings& s) { return &s.thirdPersonNametag; }, ThirdPersonNametag::IsConfigured, 0, false, IcTag, nullptr },
        { "sprint",   2, "Auto-sprint",             DescSprint,     [](Settings& s) { return &s.autoSprint; },        AutoSprint::IsConfigured,      0, false, IcRun,    nullptr },
        { "shot",     2, "Capture d'écran",         DescScreenshot, [](Settings& s) { return &s.screenshotEnabled; }, nullptr,                       0, false, IcCamera, BodyScreenshot },
        { "quick",    3, "Commandes rapides",       DescQuick,      nullptr,                                          nullptr,                       0, false, IcBolt,   BodyQuick },
        { "overlay",  3, "Pré-commandes dans le chat", DescOverlay, [](Settings& s) { return &s.chatOverlay; },       nullptr,                       0, false, IcBubble, BodyOverlay },
        // Modules vanilla (infos du joueur local uniquement)
        { "coords",   0, "Coordonnées",             DescCoords,     [](Settings& s) { return &s.coordsEnabled; },     nullptr,                       0, false, IcPin,      BodyCoords },
        { "keys",     0, "Touches",                 DescKeys,       [](Settings& s) { return &s.keysEnabled; },       nullptr,                       0, false, IcKeyboard, BodyKeystrokes },
        { "clock",    0, "Horloge",                 DescClock,      [](Settings& s) { return &s.clockEnabled; },      nullptr,                       0, false, IcClock,    BodyClock },
        { "speed",    0, "Vitesse",                 DescSpeed,      [](Settings& s) { return &s.speedEnabled; },      nullptr,                       0, false, IcSpeed,    BodySpeed },
        { "cooldown", 0, "Temps de recharge",       DescCooldowns,  [](Settings& s) { return &s.cooldownEnabled; },   nullptr,                       0, false, IcPulse,    BodyCooldowns },
        { "server",   0, "Infos serveur",           DescServer,     [](Settings& s) { return &s.serverInfoEnabled; }, nullptr,                       0, false, IcGlobe,    BodyServerInfo },
        { "waypoints",1, "Points de repère",        DescWaypoints,  [](Settings& s) { return &s.waypointsEnabled; },  nullptr,                       0, false, IcCompass,  BodyWaypoints },
        { "dura",     2, "Alerte de durabilité",    DescDura,       [](Settings& s) { return &s.duraAlertEnabled; },  nullptr,                       0, false, IcShield,   BodyDurabilityAlert },
        // The Hive (API publique du serveur, aucune lecture du jeu)
        { "hive",     0, "Stats The Hive",          DescHiveStats,  [](Settings& s) { return &s.hiveStatsEnabled; },  nullptr,                       0, false, IcHive,     BodyHiveStats },
        { "hivesess", 0, "Session The Hive",        DescHiveSession,[](Settings& s) { return &s.hiveSessionEnabled; },nullptr,                       0, false, IcHive,     BodyHiveSession },
        { "hivefind", 2, "Recherche The Hive",      DescHiveLookup, nullptr,                                          nullptr,                       0, false, IcHive,     BodyHiveLookup },
        { "crosshair",0, "Réticule",                DescCrosshair,  [](Settings& s) { return &s.crosshairEnabled; },  nullptr,                       0, false, IcZoom,     BodyCrosshair },
        { "itemcount",0, "Compteur d'objets",       DescItemCount,  [](Settings& s) { return &s.itemCountEnabled; },  nullptr,                       0, false, IcList,     BodyItemCounter },
        { "stats",    0, "Statistiques de session", DescStats,      [](Settings& s) { return &s.statsEnabled; },      nullptr,                       0, false, IcPulse,    BodySessionStats },
        { "stopwatch",0, "Chronomètre",             DescStopwatch,  [](Settings& s) { return &s.stopwatchEnabled; },  nullptr,                       0, false, IcClock,    BodyStopwatch },
        { "modlist",  0, "Liste des modules",       DescModList,    [](Settings& s) { return &s.moduleListEnabled; }, nullptr,                       0, false, IcHud,      BodyModuleList },
        { "pause",    2, "Rappel de pause",         DescPause,      [](Settings& s) { return &s.pauseReminderEnabled; }, nullptr,                    0, false, IcClock,    BodyPauseReminder },
        { "fpsboost", 1, "Boost FPS",               DescFpsBoost,   [](Settings& s) { return &s.fpsBoost.enabled; },  nullptr,                       0, false, IcBolt,     BodyFpsBoost },
        { "deathshot",2, "Capture à la mort",       DescDeathShot,  [](Settings& s) { return &s.deathShotEnabled; },  nullptr,                       0, false, IcCamera,   nullptr },
        { "cleanshot",2, "Capture propre",          DescCleanShot,  [](Settings& s) { return &s.cleanShotEnabled; },  nullptr,                       0, false, IcCamera,   BodyCleanShot },
        { "lagalert", 2, "Alerte de lag",           DescLagAlert,   [](Settings& s) { return &s.lagAlertEnabled; },   nullptr,                       0, false, IcGlobe,    BodyLagAlert },
        { "hudprof",  0, "Sauvegardes de HUD",        DescHudProfiles,nullptr,                                          nullptr,                       0, false, IcHud,      BodyHudProfiles },
    };
    constexpr int kModuleCount = IM_ARRAYSIZE(kModules);

    // Categories de la barre laterale. module >= 0 : liste de modules (-1 = Tous) ; sinon page.
    struct Category { const char* name; const char* subtitle; int icon; int module; void (*page)(Settings&); bool devOnly; };
    const Category kCats[] = {
        { "Tous",       "Tous les modules",                   IcGrid,    -1, nullptr,        false },
        { "HUD",        "Éléments affichés à l'écran",        IcHud,      0, nullptr,        false },
        { "Monde",      "Ce que tu vois dans le jeu",         IcGlobe,    1, nullptr,        false },
        { "Joueur",     "Aides et outils",                    IcUser,     2, nullptr,        false },
        { "Chat",       "Messages et commandes rapides",      IcBubble,   3, nullptr,        false },
        { "Nexus Network", "Le serveur de Nexus",             IcNexus,   -2, PageNexus,      false },
        { "Discord",    "Statut Rich Presence",               IcHeadset, -2, PageDiscord,    false },
        { "Paramètres", "Apparence et session",               IcSliders, -2, PageSettings,   false },
        { "Journal",    "Messages du client en direct",       IcList,    -2, PageLogs,       false },
        { "Diagnostic", "État des signatures et des offsets", IcPulse,   -2, PageDiagnostic, true  },
    };
    constexpr int kFirstClientCat = 5;

    // Build de developpement : la version contient "-dev". Les categories "devOnly" n'apparaissent
    // que dans ces builds, pas dans les versions publiees.
    bool IsDevBuild() { return std::strstr(Credits::kVersion, "-dev") != nullptr; }
    bool CatVisible(int i) { return !kCats[i].devOnly || IsDevBuild(); }
    bool InCat(const ModuleEntry& m, int cat) { return kCats[cat].module == -1 || kCats[cat].module == m.cat; }
}

// ---- Panneau de pre-commandes a cote du chat du jeu ------------------------------------
namespace {
    bool StartsWithNoCase(const std::string& s, const std::string& prefix) {
        if (prefix.size() > s.size()) return false;
        for (size_t i = 0; i < prefix.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
                return false;
        return true;
    }

    void RenderChatOverlay() {
        const Settings& s = Config::GetSettings();
        ChatOverlay::SetVisible(false);
        if (!s.chatOverlay || !ChatOverlay::IsChatOpen()) return;

        bool known = true;
        const std::string typed = ChatOverlay::Typed(known);

        // Filtre : commandes dont le texte (ou le nom) commence par ce qui est tape
        std::vector<const QuickCommand*> list;
        for (const auto& c : Config::Commands()) {
            if (!known || typed.empty() || StartsWithNoCase(c.text, typed) || StartsWithNoCase(c.label, typed))
                list.push_back(&c);
            if (list.size() >= 8) break;
        }
        if (list.empty()) return;

        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const bool right = s.chatOverlaySide == 0;
        ImGui::SetNextWindowPos({ right ? display.x - 16.f : 16.f, display.y - s.chatOverlayBottom },
                                ImGuiCond_Always, { right ? 1.f : 0.f, 1.f });
        ImGui::SetNextWindowBgAlpha(0.92f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 10.f, 10.f });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, kSidebar);
        const bool shown = ImGui::Begin("##nexus_chat", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        if (!shown) { ImGui::End(); return; }
        ChatOverlay::SetVisible(true);
        ChatOverlay::SetHovered(ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem));
        {
            std::string texts[8];
            for (size_t i = 0; i < list.size() && i < 8; ++i) texts[i] = list[i]->text;
            ChatOverlay::SetShortcutTexts(texts, static_cast<int>(std::min<size_t>(list.size(), 8)));
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float w = 300.f;

        // En-tete
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddCircleFilled(p + ImVec2(5.f, ImGui::GetTextLineHeight() * 0.5f), 4.f, U32(Accent()));
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 14.f);
            ImGui::TextColored(Accent(), "Nexus");
            ImGui::SameLine(0.f, 6.f);
            ImGui::TextDisabled("pré-commandes");
            ImGui::Dummy({ w, 2.f });
        }

        for (size_t i = 0; i < list.size(); ++i) {
            const QuickCommand& c = *list[i];
            const bool complete = !c.text.empty() && c.text.back() == ' ';
            const float h = ImGui::GetTextLineHeight() * 2.f + 12.f;
            const ImVec2 p = ImGui::GetCursorScreenPos();

            ImGui::PushID(static_cast<int>(i));
            const bool clicked = ImGui::InvisibleButton("##cmd", { w, h });
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();

            if (hovered) dl->AddRectFilled(p, p + ImVec2(w, h), U32(Accent(0.18f)), 7.f);
            if (hovered) dl->AddRectFilled({ p.x, p.y + 8.f }, { p.x + 3.f, p.y + h - 8.f }, U32(Accent()), 2.f);
            // Badge du raccourci Alt+N
            char key[4];
            snprintf(key, sizeof(key), "%d", static_cast<int>(i) + 1);
            const float bs = ImGui::GetTextLineHeight() + 4.f;
            const ImVec2 bp(p.x + 10.f, p.y + (h - bs) * 0.5f);
            dl->AddRectFilled(bp, bp + ImVec2(bs, bs), U32(hovered ? Accent() : kFrame), 5.f);
            const ImVec2 ks = ImGui::CalcTextSize(key);
            dl->AddText(bp + ImVec2((bs - ks.x) * 0.5f, (bs - ks.y) * 0.5f), U32(hovered ? ImVec4(0.05f, 0.04f, 0.08f, 1.f) : kText), key);

            const float tx = bp.x + bs + 10.f;
            dl->AddText({ tx, p.y + 5.f }, U32(kText), c.label.c_str());
            dl->AddText({ tx, p.y + 7.f + ImGui::GetTextLineHeight() }, U32(kTextDim), c.text.c_str());

            const char* tag = complete ? "compléter" : "envoyer";
            const ImVec2 ts = ImGui::CalcTextSize(tag);
            const ImVec2 tp(p.x + w - ts.x - 18.f, p.y + (h - ts.y) * 0.5f);
            dl->AddRectFilled(tp - ImVec2(6.f, 2.f), tp + ts + ImVec2(6.f, 2.f),
                              U32(complete ? kFrame : Accent(0.30f)), 6.f);
            dl->AddText(tp, U32(complete ? kTextDim : kText), tag);

            if (clicked) ChatOverlay::Use(c.text);
        }

        ImGui::Dummy({ w, 2.f });
        ImGui::TextDisabled("Clic ou Alt+chiffre  ·  INSER : gérer la liste");
        ImGui::End();
    }
}

namespace {
    // Teleportation (/tp, warp, debut de partie, changement de serveur ou de dimension) :
    // on ferme le menu INSER et la grande carte pour laisser voir l'animation d'arrivee.
    // Detection : la position du joueur saute de plus de 16 blocs d'une image a l'autre
    // (ou entre deux lectures si la camera a ete indisponible moins de 60 s, ex. ecran de
    // chargement d'un transfert). Le saut doit etre confirme sur 2 images pour ignorer une
    // lecture aberrante. Le menu detache (2e ecran) ne cache rien : on n'y touche pas.
    void CloseMenuOnTeleport() {
        static bool s_have = false, s_pending = false;
        static float s_x = 0.f, s_y = 0.f, s_z = 0.f, s_nx = 0.f, s_ny = 0.f, s_nz = 0.f;
        static ULONGLONG s_at = 0;
        const ULONGLONG now = GetTickCount64();

        float x, y, z, pitch, yaw;
        if (!Game::LocalPlayer() || !Game::LocalPlayerCamera(x, y, z, pitch, yaw) ||
            !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return;

        auto dist2 = [](float ax, float ay, float az, float bx, float by, float bz) {
            const float dx = ax - bx, dy = ay - by, dz = az - bz;
            return dx * dx + dy * dy + dz * dz;
        };
        constexpr float kJump2 = 16.f * 16.f;
        bool teleported = false;
        if (s_have && now - s_at < 60000 && dist2(x, y, z, s_x, s_y, s_z) > kJump2) {
            if (s_pending && dist2(x, y, z, s_nx, s_ny, s_nz) < 4.f * 4.f) {
                teleported = true;                     // nouvelle position confirmee
            } else {
                s_pending = true; s_nx = x; s_ny = y; s_nz = z;
                return;                                // on attend l'image suivante
            }
        }
        s_pending = false;
        s_x = x; s_y = y; s_z = z; s_have = true; s_at = now;

        if (!teleported || !Config::GetSettings().menuCloseOnTeleport) return;
        Hud::CloseBigMap();
        if (g_menuOpen && !DetachedMenu::IsDetached()) {
            Ui::ToggleMenu();
            LOG_INFO("Teleportation detectee : menu ferme");
        }
    }
}

void Ui::ToggleMenu() {
    // Anti-rebond : evite qu'un seul appui n'ouvre puis referme (deux fenetres recoivent la touche).
    static ULONGLONG lastToggle = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - lastToggle < 180) return;
    lastToggle = now;

    g_menuOpen = !g_menuOpen;
    InputHook::NotifyMenuChanged(g_menuOpen);
    FocusGrab::OnMenuToggled(g_menuOpen);
}
bool Ui::IsMenuOpen() { return g_menuOpen; }

// Couleur d'accent courante, partagee par le menu et le HUD. Anime (arc-en-ciel) si Rainbow actif.
// La teinte rainbow est calculee une seule fois par frame (mise en cache) : AccentColor est
// appele des dizaines de fois par image, inutile de refaire la conversion HSV a chaque appel.
ImVec4 Ui::AccentColor(float a) {
    const auto& s = Config::GetSettings();
    if (s.accentRainbow && !FpsBoost::ReducedFx()) {   // Boost FPS : accent fixe
        static int   s_frame = -1;
        static float s_r = 1.f, s_g = 1.f, s_b = 1.f;
        const int fr = ImGui::GetFrameCount();
        if (fr != s_frame) {
            s_frame = fr;
            float hue = (float)(ImGui::GetTime() * s.accentRainbowSpeed);
            hue -= std::floor(hue);                  // partie fractionnaire -> teinte 0..1
            ImGui::ColorConvertHSVtoRGB(hue, 0.72f, 1.00f, s_r, s_g, s_b);
        }
        return { s_r, s_g, s_b, a };
    }
    const auto& c = s.accent;
    return { c[0], c[1], c[2], a };
}

namespace {
    // Touche "profil de HUD suivant" (en jeu, menu et chat fermes) : charge le prochain profil enregistre.
    void PollHudProfileKey(bool menuOpen) {
        Settings& s = Config::GetSettings();
        static bool was = false;
        const HWND game = InputHook::Window();
        const bool live = !menuOpen && game && GetForegroundWindow() == game && !ChatOverlay::IsChatOpen();
        const bool down = live && s.hudProfileKey > 0 && (GetAsyncKeyState(s.hudProfileKey) & 0x8000) != 0;
        const bool edge = down && !was;
        was = down;
        if (!edge) return;
        const std::vector<std::string> saves = Config::HudSaves();
        if (!saves.empty()) {
            size_t next = 0;
            for (size_t k = 0; k < saves.size(); ++k)
                if (saves[k] == s.hudProfileCurrent) { next = (k + 1) % saves.size(); break; }
            if (Config::LoadHud(saves[next])) {
                const std::string t = "HUD : " + saves[next];
                Hud::Toast(t.c_str(), false);
            }
            return;
        }
        Hud::Toast("Aucun HUD sauvegard\xC3\xA9 (menu > Sauvegardes de HUD)", true);
    }
}

void Ui::Render() {
    ApplyTheme();
    FpsBoost::Tick();   // Boost FPS : priorite du processus selon le reglage

    // INSER (ouvrir/fermer) et FIN (decharger) detectees ici, quelle que soit la fenetre active.
    {
        static bool insPrev = false, endPrev = false;
        const bool insNow = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
        const bool endNow = (GetAsyncKeyState(VK_END) & 0x8000) != 0;
        if (insNow && !insPrev) {
            if (DetachedMenu::IsDetached()) DetachedMenu::ToggleVisible();   // menu dans sa fenetre
            else Ui::ToggleMenu();
        }
        if (endNow && !endPrev) Client::RequestUnload();
        insPrev = insNow;
        endPrev = endNow;
    }

    CloseMenuOnTeleport();   // avant de lire l'etat : le menu peut se fermer ici

    const bool open = g_menuOpen;
    ImGui::GetIO().MouseDrawCursor = open;   // le jeu cache le curseur : ImGui dessine le sien
    if (open) ClipCursor(nullptr);

    // Changement de resolution (passage plein ecran, changement d'ecran) : on rescale les
    // elements de HUD en position libre proportionnellement, pour qu'ils gardent la meme
    // place relative a l'ecran. Les elements ancres (coins/bords) restent en place d'eux-memes.
    {
        static ImVec2 lastDisp = { 0.f, 0.f };
        const ImVec2 disp = ImGui::GetIO().DisplaySize;
        if (disp.x > 1.f && disp.y > 1.f) {
            if (lastDisp.x > 1.f && (disp.x != lastDisp.x || disp.y != lastDisp.y)) {
                const float sx = disp.x / lastDisp.x, sy = disp.y / lastDisp.y;
                Settings& st = Config::GetSettings();
                auto reflow = [&](int anchor, float& x, float& y) { if (anchor <= 0) { x *= sx; y *= sy; } };
                reflow(st.fpsAnchor,   st.fpsX,     st.fpsY);
                reflow(st.cpsAnchor,   st.cpsX,     st.cpsY);
                reflow(st.armorAnchor, st.armorX,   st.armorY);
                reflow(st.zoomAnchor,  st.zoomHudX, st.zoomHudY);
            }
            lastDisp = disp;
        }
    }

    Hud::ResetDrag();            // avant de dessiner le HUD
    ChatOverlay::Sample(InputHook::Window());
    HealthBars::Render();        // dessine en arriere-plan, sous le HUD et le menu
    ThirdPersonNametag::Update(); // patch nametag uniquement en 3e personne
    AutoSprint::Update();         // force le sprint si active
    Zoom::Update();
    Hud::RenderArmor(open);
    Hud::RenderFps(open);
    Hud::RenderCpsCombo(open);
    Hud::RenderZoom(open);
    Hud::RenderCompass(open);      // bande boussole (N/E/S/O)
    Hud::RenderMinimap(open);      // mini-map (terrain + chunks + entites)
    Session::Update();             // duree, distance, morts (avant les modules qui l'utilisent)
    Waypoints::Update(open);       // touche "enregistrer" + point de mort
    Hud::RenderCoords(open);
    Hud::RenderKeystrokes(open);
    Hud::RenderClock(open);
    Hud::RenderSpeed(open);
    Hud::RenderWaypoint(open);
    Hud::RenderCooldowns(open);
    Hud::RenderServerInfo(open);
    Hud::RenderHiveStats(open);
    Hud::RenderHiveSession(open);
    Hud::RenderNexusStats(open);
    Hud::RenderNexusMatch(open);
    Hud::RenderNexusMap(open);
    Hud::RenderNexusTimer(open);
    Hud::RenderNexusRecap(open);
    Hud::RenderNexusGames(open);
    PollHudProfileKey(open);       // touche "HUD sauvegarde suivant"
    Hud::RenderCrosshair(open);
    Hud::RenderItemCounter(open);
    Hud::RenderSessionStats(open);
    Hud::RenderStopwatch(open);
    Hud::RenderModuleList(open);
    Hud::RenderNotifications();    // repere enregistre, alerte de durabilite
    Hud::RenderWelcome();          // message d'accueil a l'arrivee dans un monde/serveur
    Hud::RenderScreenshotToast();  // confirmation (flash + toast) apres une capture d'ecran
    if (open) Menu::Render();    // s'efface si on deplace un element du HUD (voir Menu::Render)
    else RenderChatOverlay();

    // Sauvegarde : a la fermeture du menu, et des qu'un deplacement de HUD se termine
    static bool wasDragging = false;
    const bool dragging = Hud::IsDragging();
    if ((g_wasOpen && !open) || (wasDragging && !dragging)) Config::SaveSettings();
    wasDragging = dragging;
    g_wasOpen = open;
}

// ---- Menu : barre laterale + barre du haut + liste des modules + panneau de reglages -----
namespace {
    int  g_cat = 1;                 // categorie affichee (HUD au depart)
    int  g_sel = 0;                 // module selectionne (index dans kModules)
    char g_search[96] = "";
    bool g_focusSearch = false;
    bool g_recenter = false;        // replacer le menu au centre a la prochaine ouverture
    bool g_scrollToSel = false;     // faire defiler la liste jusqu'au module selectionne

    // Clic sur un element du HUD (apercu, menu ouvert) -> afficher les options de son module.
    // Fenetre de HUD (Hud*.cpp) -> id du module dans kModules.
    void OpenModuleClickedInHud() {
        const std::string win = Hud::TakeClicked();
        if (win.empty()) return;
        static const struct { const char* window; const char* module; } kHudToModule[] = {
            { "##armor", "armor" },         { "##fps", "fps" },               { "##cpscombo", "cps" },
            { "##zoomind", "zoom" },        { "##compass", "compass" },       { "##minimap", "minimap" },
            { "##coords", "coords" },       { "##keys", "keys" },             { "##clock", "clock" },
            { "##speed", "speed" },         { "##waypoint", "waypoints" },    { "##cooldowns", "cooldown" },
            { "##serverinfo", "server" },   { "##itemcount", "itemcount" },   { "##sessionstats", "stats" },
            { "##stopwatch", "stopwatch" }, { "##modulelist", "modlist" },    { "##hivestats", "hive" },
            { "##hivesession", "hivesess" },{ "##nexusstats", "nexus" },      { "##nexusmatch", "nexusmatch" },
            { "##nexusmap", "nexusmap" },   { "##nexustimer", "nexustimer" }, { "##nexusrecap", "nexusrecap" },
            { "##nexusgames", "nexusgames" },
        };
        const char* id = nullptr;
        for (const auto& e : kHudToModule) if (win == e.window) { id = e.module; break; }
        if (!id) return;
        for (int k = 0; k < kModuleCount; ++k) {
            if (std::strcmp(kModules[k].id, id) != 0) continue;
            g_sel = k;
            g_search[0] = '\0';
            // Reste sur "Tous" si on y est ; sinon ouvre la categorie du module (HUD, Monde...).
            if (kCats[g_cat].module != -1)
                for (int c = 0; c < IM_ARRAYSIZE(kCats); ++c)
                    if (kCats[c].module == kModules[k].cat) { g_cat = c; break; }
            g_scrollToSel = true;
            return;
        }
    }

    constexpr float kSidebarW = 210.f, kTopH = 64.f, kDetailW = 420.f;
    const ImVec4 kPanel(0.082f, 0.071f, 0.120f, 1.00f);   // fond du panneau de reglages

    ImFont* TitleFontCur() {
        // Chaque contexte ImGui (jeu / fenetre detachee) a son propre atlas : la police de
        // titre est la 2e chargee (Segoe UI Semibold), si elle existe.
        ImFontAtlas* a = ImGui::GetIO().Fonts;
        return a && a->Fonts.Size > 1 ? a->Fonts[1] : nullptr;
    }

    std::string Lower(const char* s) {
        std::string r(s ? s : "");
        for (auto& ch : r) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return r;
    }
    bool MatchesSearch(const ModuleEntry& m) {
        if (!g_search[0]) return true;
        const std::string q = Lower(g_search);
        return Lower(m.name).find(q) != std::string::npos || Lower(m.desc()).find(q) != std::string::npos ||
               Lower(kCats[m.cat + 1].name).find(q) != std::string::npos;
    }
    bool IsOn(const ModuleEntry& m, Settings& s) {
        if (!m.toggle) return false;
        const bool avail = !m.available || m.available();
        return avail && *m.toggle(s);
    }

    // ---- Tri et filtre de la liste des modules ----------------------------------------
    const char* const kSortNames[]   = { "Ordre du client", "Nom (A → Z)", "Nom (Z → A)", "Activés d'abord", "Catégorie" };
    const char* const kFilterNames[] = { "Tous", "Activés", "Désactivés", "Avec réglages" };
    // Module qui reste affiche malgre le filtre (on vient de cliquer son interrupteur) :
    // sinon il disparaitrait sous la souris avec "Activés" / "Désactivés".
    int g_keepVisible = -1;

    // Cle de tri : minuscules sans accents (é -> e, à -> a, ç -> c, œ -> oe).
    std::string SortKey(const char* s) {
        std::string r;
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s ? s : ""); *p; ++p) {
            if (*p == 0xC3 && p[1]) {
                const unsigned char c = static_cast<unsigned char>(p[1] | 0x20);   // majuscule -> minuscule
                char b = 0;
                if (c >= 0xA0 && c <= 0xA5) b = 'a';
                else if (c == 0xA7) b = 'c';
                else if (c >= 0xA8 && c <= 0xAB) b = 'e';
                else if (c >= 0xAC && c <= 0xAF) b = 'i';
                else if (c >= 0xB2 && c <= 0xB6) b = 'o';
                else if (c >= 0xB9 && c <= 0xBC) b = 'u';
                if (b) { r += b; ++p; continue; }
            } else if (*p == 0xC5 && (p[1] == 0x92 || p[1] == 0x93)) {
                r += "oe"; ++p; continue;
            }
            r += static_cast<char>(std::tolower(*p));
        }
        return r;
    }

    bool PassesFilter(const ModuleEntry& m, Settings& s, int filter) {
        switch (filter) {
            case 1: return IsOn(m, s);
            case 2: return m.toggle && !IsOn(m, s);
            case 3: return m.body != nullptr;
            default: return true;
        }
    }

    void SortModules(std::vector<int>& items, Settings& s, int sort) {
        auto byName = [](int a, int b) {
            const std::string ka = SortKey(kModules[a].name), kb = SortKey(kModules[b].name);
            return ka != kb ? ka < kb : a < b;
        };
        switch (sort) {
            case 1: std::stable_sort(items.begin(), items.end(), byName); break;
            case 2: std::stable_sort(items.begin(), items.end(), [&](int a, int b) { return byName(b, a); }); break;
            case 3: std::stable_sort(items.begin(), items.end(), [&](int a, int b) {
                        const bool oa = IsOn(kModules[a], s), ob = IsOn(kModules[b], s);
                        return oa != ob ? oa : byName(a, b);
                    }); break;
            case 4: std::stable_sort(items.begin(), items.end(), [&](int a, int b) {
                        return kModules[a].cat != kModules[b].cat ? kModules[a].cat < kModules[b].cat : byName(a, b);
                    }); break;
            default: break;   // ordre de kModules
        }
    }

    // Texte coupe avec "..." pour tenir dans maxW.
    std::string Ellipsize(const char* text, float maxW) {
        if (ImGui::CalcTextSize(text).x <= maxW) return text;
        std::string s(text);
        const char* dots = "\xE2\x80\xA6";
        while (!s.empty()) {
            // retire un caractere UTF-8 entier
            size_t n = s.size() - 1;
            while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
            s.resize(n);
            if (ImGui::CalcTextSize((s + dots).c_str()).x <= maxW) break;
        }
        return s + dots;
    }

    void Badge(ImDrawList* dl, ImVec2& at, const char* txt, ImU32 bg, ImU32 fg) {
        const float fs = ImGui::GetFontSize() * 0.62f;
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.f, txt);
        const ImVec2 p1(at.x + ts.x + S(10.f), at.y + ts.y + S(4.f));
        dl->AddRectFilled(at, p1, bg, S(4.f));
        dl->AddText(ImGui::GetFont(), fs, { at.x + S(5.f), at.y + S(2.f) }, fg, txt);
        at.x = p1.x + S(6.f);
    }
    // Modules de Nexus Network, le serveur partenaire du client : badge PARTNER
    bool IsPartner(const ModuleEntry& m) { return m.icon == IcNexus; }

    void ModuleBadges(ImDrawList* dl, ImVec2 at, const ModuleEntry& m) {
        if (IsPartner(m)) Badge(dl, at, "PARTNER", IM_COL32(255, 196, 60, 48), IM_COL32(255, 210, 110, 255));
        if (m.perf >= 2)      Badge(dl, at, "LOURD", IM_COL32(220, 70, 70, 55),  IM_COL32(255, 150, 150, 255));
        else if (m.perf == 1) Badge(dl, at, "MOYEN", IM_COL32(230, 170, 60, 50), IM_COL32(255, 212, 130, 255));
        if (m.solo) {
            const bool ok = Network::SoloFeaturesAllowed();
            Badge(dl, at, ok ? "SOLO" : "BLOQUÉ",
                  ok ? IM_COL32(255, 255, 255, 22) : IM_COL32(242, 102, 90, 50),
                  ok ? IM_COL32(205, 200, 222, 255) : IM_COL32(255, 150, 140, 255));
        }
    }

    // Petit bouton carre avec icone (barre du haut).
    bool IconButton(const char* id, int icon, const char* tip, float sz = S(38.f)) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(id, { sz, sz });
        const bool hov = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, p + ImVec2(sz, sz), U32(hov ? kFrameHov : kCard), S(10.f));
        DrawIcon(dl, p + ImVec2(sz * 0.5f, sz * 0.5f), S(16.f), icon, U32(hov ? kText : Mix(kTextDim, kText, 0.4f)));
        if (hov && tip) ImGui::SetTooltip("%s", tip);
        return pressed;
    }

    void DrawSidebar(Settings& s) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kSidebar);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { S(12.f), S(18.f) });
        ImGui::BeginChild("##sidebar", { S(kSidebarW), 0.f }, ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        {
            const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
            dl->AddRectFilledMultiColor(wp, { wp.x + ws.x, wp.y + S(140.f) },
                U32(Accent(0.12f)), U32(Accent(0.05f)), U32(Accent(0.f)), U32(Accent(0.f)));
        }

        // Logo + nom + version
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            DrawNexusMark(dl, p + ImVec2(S(16.f), S(16.f)), S(14.f));
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(40.f));
            ImGui::BeginGroup();
            if (ImFont* tf = TitleFontCur()) ImGui::PushFont(tf);
            ImGui::TextUnformatted("Nexus");
            if (TitleFontCur()) ImGui::PopFont();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - S(6.f));
            ImGui::TextDisabled("v%s", Credits::kVersion);
            ImGui::EndGroup();
            ImGui::Dummy({ 0.f, S(8.f) });
        }

        auto groupLabel = [&](const char* t) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(10.f));
            ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
            ImGui::TextUnformatted(t);
            ImGui::PopStyleColor();
        };
        auto entry = [&](int i) {
            const Category& c = kCats[i];
            const ImVec2 size(ImGui::GetContentRegionAvail().x, S(36.f));
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::PushID(i);
            const bool pressed = ImGui::InvisibleButton("##cat", size);
            ImGui::PopID();
            const bool hov = ImGui::IsItemHovered();
            const bool sel = !g_search[0] && g_cat == i;
            if (sel)      dl->AddRectFilled(p, p + size, U32(Accent(0.18f)), S(9.f));
            else if (hov) dl->AddRectFilled(p, p + size, IM_COL32(255, 255, 255, 10), S(9.f));
            if (sel)      dl->AddRectFilled({ p.x, p.y + S(9.f) }, { p.x + S(3.f), p.y + size.y - S(9.f) }, U32(Accent()), S(2.f));
            const ImU32 tc = U32(sel ? kText : (hov ? Mix(kTextDim, kText, 0.6f) : Mix(kTextDim, kText, 0.3f)));
            DrawIcon(dl, p + ImVec2(S(22.f), size.y * 0.5f), S(17.f), c.icon, tc);
            const float ty = p.y + (size.y - ImGui::GetTextLineHeight()) * 0.5f;
            dl->AddText({ p.x + S(40.f), ty }, tc, c.name);
            // Compteur "actifs / total" pour les categories de modules, badge DEV sinon.
            if (c.module >= -1) {
                int on = 0, total = 0;
                for (const auto& m : kModules) if (InCat(m, i) && m.toggle) { ++total; on += IsOn(m, s) ? 1 : 0; }
                char buf[16]; snprintf(buf, sizeof(buf), "%d/%d", on, total);
                const float fs = ImGui::GetFontSize() * 0.72f;
                const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.f, buf);
                dl->AddText(ImGui::GetFont(), fs, { p.x + size.x - ts.x - S(10.f), p.y + (size.y - ts.y) * 0.5f },
                            U32(sel ? kText : kTextDim), buf);
            } else if (c.devOnly) {
                const ImVec4 devc(0.55f, 0.75f, 1.0f, 1.f);
                const float fs = ImGui::GetFontSize() * 0.6f;
                const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.f, "DEV");
                const ImVec2 b1(p.x + size.x - S(10.f), p.y + size.y * 0.5f + ts.y * 0.5f + S(2.f));
                const ImVec2 b0(b1.x - ts.x - S(10.f), b1.y - ts.y - S(4.f));
                dl->AddRect(b0, b1, U32(ImVec4(devc.x, devc.y, devc.z, 0.55f)), S(8.f), 0, 1.f);
                dl->AddText(ImGui::GetFont(), fs, { b0.x + S(5.f), b0.y + S(2.f) }, U32(devc), "DEV");
            }
            if (pressed) {
                g_cat = i; g_search[0] = '\0';
                if (c.module >= -1)   // selectionne le 1er module de la categorie si besoin
                    if (!InCat(kModules[g_sel], i))
                        for (int k = 0; k < kModuleCount; ++k) if (InCat(kModules[k], i)) { g_sel = k; break; }
            }
        };

        groupLabel("Modules");
        for (int i = 0; i < kFirstClientCat; ++i) entry(i);
        ImGui::Dummy({ 0.f, S(6.f) });
        groupLabel("Client");
        for (int i = kFirstClientCat; i < IM_ARRAYSIZE(kCats); ++i) if (CatVisible(i)) entry(i);
        if (!CatVisible(g_cat)) g_cat = 1;

        // Raccourcis en bas
        {
            const float lh = ImGui::GetTextLineHeightWithSpacing();
            ImGui::SetCursorPosY(ImGui::GetWindowHeight() - S(18.f) - lh * 3.f);
            auto keyLine = [&](const char* key, const char* what) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(14.f));
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const ImVec2 ks = ImGui::CalcTextSize(key);
                dl->AddRectFilled(p - ImVec2(S(4.f), 1.f), p + ks + ImVec2(S(4.f), 1.f), U32(kFrame), S(4.f));
                ImGui::TextUnformatted(key);
                ImGui::SameLine(S(14.f) + S(12.f) + S(60.f));
                ImGui::TextDisabled("%s", what);
            };
            keyLine("INSER", "menu");
            keyLine("Ctrl F", "rechercher");
            keyLine("FIN", "décharger");
        }
        ImGui::EndChild();
    }

    // Barre du haut : recherche, statut solo/serveur, detacher/rattacher, fermer.
    // Renvoie true si l'utilisateur demande de detacher (fenetre du jeu uniquement).
    bool DrawTopBar(bool detached) {
        bool wantDetach = false;
        ImGui::SetCursorPos({ ImGui::GetCursorPosX() + S(20.f), ImGui::GetCursorPosY() + S(13.f) });
        const float x0 = ImGui::GetCursorPosX();
        const float right = ImGui::GetWindowContentRegionMax().x - S(16.f);

        const bool allowed = Network::SoloFeaturesAllowed();
        const char* status = allowed ? "Monde solo · tout actif" : "Serveur · fonctions solo bloquées";
        const float pillW = ImGui::CalcTextSize(status).x + S(36.f);
        const float btn = S(38.f), gap = S(10.f);
        const float searchW = right - x0 - pillW - btn * 2.f - gap * 3.f;

        // Recherche (Ctrl+F) avec loupe dessinee dans le champ
        if (FocusGrab::IsCtrlDown() && ImGui::IsKeyPressed(ImGuiKey_F, false)) g_focusSearch = true;
        if (g_focusSearch) { ImGui::SetKeyboardFocusHere(); g_focusSearch = false; }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { S(36.f), S(9.f) });
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, S(10.f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, kCard);
        ImGui::SetNextItemWidth(searchW);
        const ImVec2 sp = ImGui::GetCursorScreenPos();
        ImGui::InputTextWithHint("##search", "Rechercher un module…", g_search, sizeof(g_search));
        const float fh = ImGui::GetItemRectSize().y;
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        DrawIcon(ImGui::GetWindowDrawList(), sp + ImVec2(S(19.f), fh * 0.5f), S(16.f), IcSearch, U32(kTextDim));

        // Pastille d'etat (regles serveur) : toujours visible
        ImGui::SameLine(0.f, gap);
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float h = fh;
            ImGui::InvisibleButton("##status", { pillW, h });
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec4 c = allowed ? ImVec4(0.44f, 0.83f, 0.54f, 1.f) : ImVec4(0.95f, 0.40f, 0.35f, 1.f);
            dl->AddRectFilled(p, p + ImVec2(pillW, h), U32(ImVec4(c.x, c.y, c.z, 0.12f)), h * 0.5f);
            dl->AddCircleFilled(p + ImVec2(S(16.f), h * 0.5f), S(4.f), U32(c));
            dl->AddText(p + ImVec2(S(26.f), (h - ImGui::GetTextLineHeight()) * 0.5f), U32(Mix(c, kText, 0.45f)), status);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(allowed ? "Barres de vie, grottes et mobs de la mini-map : actifs (monde solo)."
                                          : "Bloqué : %s.\nBarres de vie, grottes et mobs de la mini-map sont coupés.",
                                  Network::SoloFeaturesReason());
        }

        // Detacher (jeu) / Rattacher (fenetre detachee)
        ImGui::SameLine(0.f, gap);
        if (!detached) {
            if (IconButton("##detach", IcPopOut, "Détacher le menu dans sa propre fenêtre\n(ou fais-le glisser hors du jeu)", btn))
                wantDetach = true;
        } else {
            if (IconButton("##attach", IcDock, "Remettre le menu dans le jeu", btn)) DetachedMenu::Attach();
        }

        // Fermer
        ImGui::SameLine(0.f, gap);
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##close", { btn, btn })) {
                if (detached) DetachedMenu::Hide(); else Ui::ToggleMenu();
            }
            const bool hov = ImGui::IsItemHovered();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, p + ImVec2(btn, btn), U32(hov ? kFrameHov : kCard), S(10.f));
            const ImVec2 c = p + ImVec2(btn * 0.5f, btn * 0.5f);
            const ImU32 xc = U32(hov ? kText : kTextDim);
            dl->AddLine(c - ImVec2(5, 5), c + ImVec2(5, 5), xc, S(2.f));
            dl->AddLine(c + ImVec2(-5, 5), c + ImVec2(5, -5), xc, S(2.f));
            if (hov) ImGui::SetTooltip(detached ? "Masquer (INSER pour la rouvrir)" : "Fermer (INSER ou Échap)");
        }

        // Trait de separation sous la barre
        const ImVec2 wp = ImGui::GetWindowPos();
        ImGui::GetWindowDrawList()->AddLine({ wp.x, wp.y + S(kTopH) }, { wp.x + ImGui::GetWindowWidth(), wp.y + S(kTopH) },
                                            IM_COL32(255, 255, 255, 12), 1.f);
        ImGui::SetCursorPos({ 0.f, S(kTopH) });
        return wantDetach;
    }

    void DrawModuleList(Settings& s) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { S(18.f), S(16.f) });
        ImGui::BeginChild("##list", { ImGui::GetContentRegionAvail().x - S(kDetailW), 0.f }, ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleVar();

        // Titre de la liste
        // base : categorie (ou recherche) ; items : base + filtre, triee.
        static int s_lastCat = -1, s_lastFilter = -1;
        static std::string s_lastSearch;
        if (s_lastCat != g_cat || s_lastFilter != s.menuFilter || s_lastSearch != g_search) {
            g_keepVisible = -1;
            s_lastCat = g_cat; s_lastFilter = s.menuFilter; s_lastSearch = g_search;
        }
        std::vector<int> base, items;
        for (int i = 0; i < kModuleCount; ++i)
            if (g_search[0] ? MatchesSearch(kModules[i]) : InCat(kModules[i], g_cat)) base.push_back(i);
        for (int i : base)
            if (i == g_keepVisible || PassesFilter(kModules[i], s, s.menuFilter)) items.push_back(i);
        SortModules(items, s, s.menuSort);
        {
            if (ImFont* tf = TitleFontCur()) ImGui::PushFont(tf);
            ImGui::TextUnformatted(g_search[0] ? "Résultats" : (g_cat == 0 ? "Tous les modules" : kCats[g_cat].name));
            if (TitleFontCur()) ImGui::PopFont();
            int on = 0, total = 0;
            for (int i : base) if (kModules[i].toggle) { ++total; on += IsOn(kModules[i], s) ? 1 : 0; }
            char sub[96];
            if (g_search[0]) snprintf(sub, sizeof(sub), "%d pour « %s »", (int)items.size(), g_search);
            else if (s.menuFilter) snprintf(sub, sizeof(sub), "%d affichés · %d actifs sur %d", (int)items.size(), on, total);
            else             snprintf(sub, sizeof(sub), "%d actifs sur %d", on, total);
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(sub).x);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + S(6.f));
            ImGui::TextDisabled("%s", sub);
            ImGui::Dummy({ 0.f, S(4.f) });
        }

        // Barre de filtres (pastilles) + menu de tri a droite
        {
            ImDrawList* bdl = ImGui::GetWindowDrawList();
            const float h = ImGui::GetFrameHeight();
            const float rowX0 = ImGui::GetCursorPosX();
            const float maxX = ImGui::GetWindowContentRegionMax().x;
            const float sortW = S(190.f);
            for (int f = 0; f < IM_ARRAYSIZE(kFilterNames); ++f) {
                const float tw = ImGui::CalcTextSize(kFilterNames[f]).x + S(24.f);
                if (f > 0) ImGui::SameLine(0.f, S(6.f));
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::PushID(f);
                if (ImGui::InvisibleButton("##filter", { tw, h })) { s.menuFilter = f; Config::SaveSettings(); }
                const bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                const bool act = s.menuFilter == f;
                bdl->AddRectFilled(p, p + ImVec2(tw, h), U32(act ? Accent(0.85f) : (hov ? kFrameHov : kFrame)), h * 0.5f);
                bdl->AddText(p + ImVec2(S(12.f), (h - ImGui::GetTextLineHeight()) * 0.5f),
                             act ? IM_COL32(13, 13, 15, 255) : U32(kText), kFilterNames[f]);
            }
            // Le tri passe a la ligne si la liste est trop etroite.
            ImGui::SameLine(0.f, S(10.f));
            if (ImGui::GetCursorPosX() + sortW > maxX) { ImGui::NewLine(); ImGui::SetCursorPosX(rowX0); }
            else ImGui::SetCursorPosX(maxX - sortW);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, h * 0.5f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, kFrame);
            ImGui::SetNextItemWidth(sortW);
            char preview[64];
            snprintf(preview, sizeof(preview), "Tri : %s", kSortNames[std::clamp(s.menuSort, 0, 4)]);
            if (ImGui::BeginCombo("##sort", preview)) {
                for (int k = 0; k < IM_ARRAYSIZE(kSortNames); ++k)
                    if (ImGui::Selectable(kSortNames[k], k == s.menuSort)) { s.menuSort = k; Config::SaveSettings(); }
                ImGui::EndCombo();
            }
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            ImGui::Dummy({ 0.f, S(6.f) });
        }

        if (items.empty()) {
            ImGui::Dummy({ 0.f, S(30.f) });
            ImGui::TextDisabled(base.empty() ? "Aucun module ne correspond." : "Aucun module ne correspond à ce filtre.");
            if (!base.empty() && s.menuFilter) {
                ImGui::Dummy({ 0.f, S(4.f) });
                if (ImGui::Button("Afficher tous les modules")) { s.menuFilter = 0; Config::SaveSettings(); }
            }
        } else if (std::find(items.begin(), items.end(), g_sel) == items.end()) {
            g_sel = items.front();
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float rowH = S(62.f);
        // Tri par categorie dans "Tous" / la recherche : petit titre avant chaque groupe.
        const bool groupHeaders = s.menuSort == 4 && (g_search[0] || kCats[g_cat].module == -1);
        int lastCat = -1;
        for (int i : items) {
            const ModuleEntry& m = kModules[i];
            if (groupHeaders && m.cat != lastCat) {
                lastCat = m.cat;
                ImGui::Dummy({ 0.f, S(lastCat == kModules[items.front()].cat ? 0.f : 6.f) });
                ImGui::TextDisabled("%s", kCats[m.cat + 1].name);
                ImGui::Dummy({ 0.f, S(2.f) });
            }
            const bool avail = !m.available || m.available();
            const bool on = IsOn(m, s);
            const bool sel = i == g_sel;
            const float w = ImGui::GetContentRegionAvail().x;
            const float swW = ImGui::GetFrameHeight() * 0.82f * 1.8f;
            const ImVec2 p = ImGui::GetCursorScreenPos();

            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##row", { w - swW - S(20.f), rowH })) g_sel = i;
            if (g_scrollToSel && i == g_sel) { ImGui::SetScrollHereY(0.5f); g_scrollToSel = false; }
            const bool hov = ImGui::IsItemHovered();
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

            if (sel) {
                dl->AddRectFilled(p, p + ImVec2(w, rowH), U32(Mix(kCard, Accent(), 0.10f)), S(11.f));
                dl->AddRect(p, p + ImVec2(w, rowH), U32(Accent(0.45f)), S(11.f), 0, 1.f);
            } else if (hov) {
                dl->AddRectFilled(p, p + ImVec2(w, rowH), IM_COL32(255, 255, 255, 8), S(11.f));
            }
            // Icone
            const ImVec2 ip = p + ImVec2(S(12.f), (rowH - S(38.f)) * 0.5f);
            dl->AddRectFilled(ip, ip + ImVec2(S(38.f), S(38.f)), U32(on ? Accent(0.22f) : kFrame), S(10.f));
            DrawIcon(dl, ip + ImVec2(S(19.f), S(19.f)), S(18.f), m.icon, U32(on ? Mix(Accent(), kText, 0.7f) : kTextDim));
            // Nom + badges + description
            const float tx = p.x + S(62.f), textMax = w - S(62.f) - swW - S(28.f);
            const float lh = ImGui::GetTextLineHeight();
            const float ty = p.y + (rowH - lh * 2.f - S(2.f)) * 0.5f;
            dl->AddText({ tx, ty }, U32(avail ? kText : kTextDim), m.name);
            ModuleBadges(dl, ImVec2(tx + ImGui::CalcTextSize(m.name).x + S(8.f), ty + S(3.f)), m);
            const float fs = ImGui::GetFontSize() * 0.86f;
            const std::string d = Ellipsize(m.desc(), textMax / 0.86f);
            dl->AddText(ImGui::GetFont(), fs, { tx, ty + lh + S(2.f) }, U32(kTextDim), d.c_str());

            // Interrupteur (ou fleche si le module n'en a pas)
            if (m.toggle) {
                ImGui::SetCursorScreenPos({ p.x + w - swW - S(12.f), p.y + (rowH - ImGui::GetFrameHeight() * 0.82f) * 0.5f });
                // Activer un module affiche aussitot ses options dans le panneau de droite.
                if (ToggleSwitch("##sw", m.toggle(s), avail)) {
                    g_keepVisible = i;   // reste dans la liste filtree tant qu'on ne change pas de vue
                    if (*m.toggle(s)) g_sel = i;
                }
            } else {
                const ImVec2 c(p.x + w - S(22.f), p.y + rowH * 0.5f);
                dl->AddLine(c + ImVec2(-3, -5), c + ImVec2(2, 0), U32(kTextDim), 1.8f);
                dl->AddLine(c + ImVec2(2, 0), c + ImVec2(-3, 5), U32(kTextDim), 1.8f);
            }
            ImGui::PopID();
            ImGui::SetCursorScreenPos({ p.x, p.y + rowH });
            ImGui::Dummy({ w, S(4.f) });
        }

        ImGui::Dummy({ 0.f, S(6.f) });
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled(DetachedMenu::InDetachedWindow()
            ? "Pour déplacer le HUD à la souris, rattache le menu au jeu (ou utilise les positions à droite)."
            : "Menu ouvert : fais glisser les éléments du HUD à l'écran pour les déplacer.");
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
    }

    void DrawModuleDetail(Settings& s) {
        ImGui::SameLine(0.f, 0.f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kPanel);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { S(20.f), S(18.f) });
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.f);
        ImGui::BeginChild("##detail", { 0.f, 0.f }, ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
        {
            const ImVec2 wp = ImGui::GetWindowPos();
            ImGui::GetWindowDrawList()->AddLine(wp, { wp.x, wp.y + ImGui::GetWindowHeight() }, IM_COL32(255, 255, 255, 12), 1.f);
        }
        if (g_sel < 0 || g_sel >= kModuleCount) g_sel = 0;
        // Nouveau module affiche : on repart du haut de ses options.
        static int s_shownSel = -1;
        if (s_shownSel != g_sel) { ImGui::SetScrollY(0.f); s_shownSel = g_sel; }
        const ModuleEntry& m = kModules[g_sel];
        const bool avail = !m.available || m.available();
        const bool on = IsOn(m, s);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        g_cardX0 = ImGui::GetCursorPosX();
        g_cardW = ImGui::GetContentRegionAvail().x;

        // En-tete : icone, nom, interrupteur, description, badges
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(p, p + ImVec2(S(44.f), S(44.f)), U32(on || !m.toggle ? Accent(0.22f) : kFrame), S(11.f));
        DrawIcon(dl, p + ImVec2(S(22.f), S(22.f)), S(22.f), m.icon, U32(on || !m.toggle ? Mix(Accent(), kText, 0.7f) : kTextDim));
        const float swW = ImGui::GetFrameHeight() * 0.82f * 1.8f;
        ImGui::SetCursorPosX(g_cardX0 + S(56.f));
        ImGui::BeginGroup();
        if (ImFont* tf = TitleFontCur()) ImGui::PushFont(tf);
        ImGui::PushTextWrapPos(g_cardX0 + g_cardW - (m.toggle ? swW + S(10.f) : 0.f));
        ImGui::TextUnformatted(m.name);
        ImGui::PopTextWrapPos();
        if (TitleFontCur()) ImGui::PopFont();
        const ImVec2 badgeAt(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + 1.f);
        if (m.perf || m.solo || IsPartner(m)) { ModuleBadges(dl, badgeAt, m); ImGui::Dummy({ 0.f, ImGui::GetFontSize() * 0.62f + S(6.f) }); }
        ImGui::EndGroup();
        if (m.toggle) {
            const ImVec2 back = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos({ p.x + g_cardW - swW, p.y + S(6.f) });
            ToggleSwitch("##detailsw", m.toggle(s), avail);
            ImGui::SetCursorScreenPos(back);
        }
        ImGui::SetCursorScreenPos({ p.x, std::max(ImGui::GetCursorScreenPos().y, p.y + S(50.f)) });
        ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextUnformatted(m.desc());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::Dummy({ 0.f, S(4.f) }); ImGui::Separator(); ImGui::Dummy({ 0.f, S(6.f) });

        // Reglages du module
        g_cardX0 = ImGui::GetCursorPosX();
        g_cardW = ImGui::GetContentRegionAvail().x;
        ImGui::PushID(m.id);
        if (m.body) {
            if (!avail) ImGui::BeginDisabled();
            m.body(s);
            if (!avail) ImGui::EndDisabled();
        } else {
            ImGui::TextDisabled("Aucun autre réglage : utilise l'interrupteur.");
        }
        ImGui::PopID();
        ImGui::Dummy({ 0.f, S(10.f) });
        ImGui::EndChild();
    }

    void DrawClientPage(Settings& s) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { S(22.f), S(18.f) });
        ImGui::BeginChild("##page", { 0.f, 0.f }, ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleVar();
        const Category& c = kCats[g_cat];
        if (ImFont* tf = TitleFontCur()) ImGui::PushFont(tf);
        ImGui::TextUnformatted(c.name);
        if (TitleFontCur()) ImGui::PopFont();
        ImGui::TextDisabled("%s", c.subtitle);
        ImGui::Dummy({ 0.f, S(6.f) });
        c.page(s);
        ImGui::EndChild();
    }
}

void Menu::Render() {
    Settings& s = Config::GetSettings();
    OpenModuleClickedInHud();   // clic sur un element du HUD -> ses options
    const bool detached = DetachedMenu::InDetachedWindow();
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 display = io.DisplaySize;

    // Le menu suit la taille de la fenetre du jeu : 100 % en 1920x1080, plus petit en
    // fenetre reduite, plus grand en 1440p / 4K (borne pour rester lisible et net).
    // Dans la fenetre detachee, il reste a 100 % (elle se redimensionne a la souris).
    g_ui = detached ? 1.f : std::clamp(std::min(display.x / 1920.f, display.y / 1080.f), 0.75f, 1.5f);
    const float prevFontScale = io.FontGlobalScale;
    const ImGuiStyle prevStyle = ImGui::GetStyle();
    io.FontGlobalScale = prevFontScale * g_ui;
    ImGui::PushFont(ImGui::GetFont());        // recalcule la taille de police avec la nouvelle echelle
    ImGui::GetStyle().ScaleAllSizes(g_ui);
    auto restore = [&]() {
        ImGui::GetStyle() = prevStyle;        // le HUD garde sa taille
        io.FontGlobalScale = prevFontScale;
        ImGui::PopFont();
    };

    // Taille : 1100 x 680 a 100 % (suit l'echelle), jamais plus grand que l'ecran. Dans la
    // fenetre detachee, le menu remplit toute la fenetre Windows.
    const ImVec2 want(std::min(S(1100.f), display.x - S(40.f)), std::min(S(680.f), display.y - S(40.f)));
    if (detached) {
        ImGui::SetNextWindowPos({ 0.f, 0.f }, ImGuiCond_Always);
        ImGui::SetNextWindowSize(display, ImGuiCond_Always);
    } else {
        // Fenetre du jeu redimensionnee : le menu change de taille, on le recentre.
        static ImVec2 s_lastDisplay{ 0.f, 0.f };
        if (display.x != s_lastDisplay.x || display.y != s_lastDisplay.y) { g_recenter = true; s_lastDisplay = display; }
        ImGui::SetNextWindowSize(want, ImGuiCond_Always);
        ImGui::SetNextWindowPos(display * 0.5f, g_recenter ? ImGuiCond_Always : ImGuiCond_FirstUseEver, { 0.5f, 0.5f });
        g_recenter = false;
    }
    // Pendant qu'on deplace un element du HUD, le menu s'efface presque entierement.
    const bool draggingHud = !detached && Hud::IsDragging();
    ImGui::SetNextWindowBgAlpha(draggingHud ? 0.05f : 1.f);
    if (draggingHud) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.15f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0.f, 0.f });
    if (detached) ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    const bool visible = ImGui::Begin("##NexusMenu", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
        (detached ? ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus : 0));
    ImGui::PopStyleVar(detached ? 2 : 1);
    if (!visible) { ImGui::End(); if (draggingHud) ImGui::PopStyleVar(); restore(); return; }

    DrawSidebar(s);
    ImGui::SameLine(0.f, 0.f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0.f, 0.f });
    ImGui::BeginChild("##main", { 0.f, 0.f }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    const bool wantDetach = DrawTopBar(detached);
    if (g_search[0] || kCats[g_cat].module >= -1) {
        DrawModuleList(s);
        DrawModuleDetail(s);
    } else {
        DrawClientPage(s);
    }
    ImGui::EndChild();

    // ---- Detacher : bouton, ou glisser le menu hors de la fenetre du jeu -------------------
    if (!detached) {
        const ImVec2 wpos = ImGui::GetWindowPos(), wsize = ImGui::GetWindowSize();
        HWND game = InputHook::Window();
        static bool  s_moving = false;
        static POINT s_grab{};                 // decalage curseur / coin du menu (pixels)
        bool doDetach = wantDetach;
        POINT at{};                            // coin haut-gauche de la future fenetre (ecran)
        if (wantDetach && game) {
            POINT o{ (LONG)wpos.x, (LONG)wpos.y };
            ClientToScreen(game, &o);
            at = o;
        }
        // Deplacement de la fenetre ImGui = clic maintenu sur une zone vide du menu.
        const bool winDrag = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
                             ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.f) && !ImGui::IsAnyItemActive() &&
                             !Hud::IsDragging();
        if (winDrag && !s_moving && game) {
            s_moving = true;
            POINT cur; GetCursorPos(&cur);
            POINT o{ (LONG)wpos.x, (LONG)wpos.y };
            ClientToScreen(game, &o);
            s_grab = { cur.x - o.x, cur.y - o.y };
        }
        if (s_moving && game) {
            // Le curseur peut sortir de la fenetre du jeu (2e ecran) : on lit sa position reelle.
            POINT cur; GetCursorPos(&cur);
            POINT rel = cur; ScreenToClient(game, &rel);
            RECT rc{}; GetClientRect(game, &rc);
            const bool outside = rel.x < 0 || rel.y < 0 || rel.x >= rc.right || rel.y >= rc.bottom;
            if (outside) {
                ImGui::SetTooltip("Relâche pour ouvrir le menu dans sa propre fenêtre");
            }
            const bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            if (!down) {
                s_moving = false;
                if (outside) {
                    doDetach = true;
                    at = { cur.x - s_grab.x, cur.y - s_grab.y };
                    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);   // relache hors du jeu
                }
            }
        }
        if (doDetach) {
            s_moving = false;
            g_recenter = true;
            DetachedMenu::Open(at.x, at.y, (int)wsize.x, (int)wsize.y);
            if (Ui::IsMenuOpen()) Ui::ToggleMenu();
        }
    }

    ImGui::End();
    if (draggingHud) ImGui::PopStyleVar();   // Alpha
    restore();
}

// ---- Fenetre detachee : meme menu, dans le contexte ImGui de la fenetre Windows ---------
void Ui::RenderDetached() {
    ApplyTheme();
    Menu::Render();
}

// Verrou des images ImGui : le jeu et la fenetre detachee dessinent chacun dans leur propre
// contexte, mais ImGui n'a qu'un contexte "courant" global. Chaque image (et chaque message
// transmis a ImGui) se fait donc sous ce verrou, apres avoir choisi son contexte.
namespace { std::recursive_mutex g_frameMutex; }
void Ui::LockFrame()   { g_frameMutex.lock(); }
void Ui::UnlockFrame() { g_frameMutex.unlock(); }

// ---- Widgets du menu, pour les reglages des modules definis ailleurs ---------------------
void MenuKit::RowLabel(const char* label) { ::RowLabel(label); }
void MenuKit::RowToggle(const char* label, bool* v) { ::RowToggle(label, v); }
bool MenuKit::Segmented(const char* id, int* v, const char* const* items, int n) { return ::Segmented(id, v, items, n); }
void MenuKit::PosControls(const char* tag, int& anchor, float& marginX, float& marginY,
                          float* scale, float minScale, float maxScale, float* bgAlpha) {
    ::PosControls(tag, anchor, marginX, marginY, scale, minScale, maxScale, bgAlpha);
}
bool MenuKit::KeyBindButton(const char* id, int* vk) { return ::KeyBindButton(id, vk); }
void MenuKit::SoloOnlyNote(const char* text) { ::SoloOnlyNote(text); }
