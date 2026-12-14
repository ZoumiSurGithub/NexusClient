#pragma once

struct ImFont;
struct ImVec4;

namespace Ui {
    void Render();          // appele chaque image entre ImGui::NewFrame et ImGui::Render
    void ToggleMenu();
    bool IsMenuOpen();
    inline ImFont* TitleFont = nullptr;   // Segoe UI Semibold, charge par RenderHook
    ImVec4 AccentColor(float a = 1.f);    // couleur d'accent courante (anime si Rainbow actif)
    void RenderDetached();                // une image du menu dans la fenetre detachee (son contexte ImGui)
    // Verrou partage par le rendu du jeu et la fenetre detachee : ImGui n'a qu'un contexte
    // courant global, chaque image se fait donc sous ce verrou (recursif).
    void LockFrame();
    void UnlockFrame();
}

// Widgets du menu, pour dessiner les reglages d'un module depuis un autre fichier
// (meme rendu que les modules de Menu.cpp, dans le panneau de droite).
namespace MenuKit {
    void RowLabel(const char* label);                       // "libelle ....... [widget suivant]"
    void RowToggle(const char* label, bool* v);             // libelle + interrupteur
    bool Segmented(const char* id, int* v, const char* const* items, int n);
    void PosControls(const char* tag, int& anchor, float& marginX, float& marginY,
                     float* scale = nullptr, float minScale = 0.6f, float maxScale = 3.0f,
                     float* bgAlpha = nullptr);
    bool KeyBindButton(const char* id, int* vk);
    void SoloOnlyNote(const char* text);                    // note "solo uniquement" + etat Actif / Bloque
}

namespace Hud {
    void RenderArmor(bool editMode);
    void RenderFps(bool editMode);
    void RenderCpsCombo(bool editMode);   // CPS + Combo dans un seul panneau
    void RenderZoom(bool editMode);       // indicateur de zoom (visible en zoom, placable en edition)
    void RenderCompass(bool editMode);    // bande boussole (N/E/S/O) en haut de l'ecran
    void RenderMinimap(bool editMode);    // mini-map : terrain en relief + chunks + entites
    void RenderWelcome();                 // message d'accueil (toast) a l'arrivee dans un monde/serveur
    void RenderScreenshotToast();         // flash + confirmation apres une capture d'ecran
    bool IsDragging();        // un element du HUD est en train d'etre deplace (menu ouvert)
    void ResetDrag();
}

namespace Menu {
    void Render();
}
