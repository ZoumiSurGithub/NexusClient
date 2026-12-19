#pragma once

#include <string>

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
    // Modules vanilla (HudExtra.cpp)
    void RenderCoords(bool editMode);     // X Y Z + direction
    void RenderKeystrokes(bool editMode); // touches de deplacement, saut et clics
    void RenderClock(bool editMode);      // heure reelle + duree de session
    void RenderSpeed(bool editMode);      // vitesse en blocs/s
    void RenderWaypoint(bool editMode);   // distance + fleche vers le point de repere
    void RenderNotifications();           // repere enregistre, alerte de durabilite, alerte de lag
    void Toast(const char* text, bool warn); // notification courte au centre de l'ecran (texte UTF-8)
    // Nexus Network : chrono de partie, recap de fin de partie, parties ouvertes du serveur
    void RenderNexusTimer(bool editMode);
    void RenderNexusRecap(bool editMode);
    void RenderNexusGames(bool editMode);
    void RenderCooldowns(bool editMode);  // secondes restantes des objets en recharge
    void RenderServerInfo(bool editMode); // adresse, ping, joueurs du serveur
    void RenderHiveStats(bool editMode);  // The Hive : niveau, victoires, K/D du jeu choisi
    void RenderHiveSession(bool editMode);// The Hive : gains depuis le lancement du jeu
    // Nexus Network (HudNexus.cpp) : API publique de nexusmcbe.net
    void RenderNexusStats(bool editMode); // grade, niveau, stats Battle Royale
    void RenderNexusMatch(bool editMode); // partie de Battle Royale en direct (en vie, zone, kills)
    void RenderNexusMap(bool editMode);   // carte du Battle Royale : zone, dirigeable, ma position
    void CloseBigMap();                   // referme la grande carte (mode bascule), ex. apres une teleportation
    void RenderCrosshair(bool editMode);  // reticule personnalise
    void RenderItemCounter(bool editMode);// totems, perles, fleches... dans l'inventaire
    void RenderSessionStats(bool editMode); // duree, distance, morts de la session
    void RenderStopwatch(bool editMode);  // chronometre (F7 / F8)
    void RenderModuleList(bool editMode); // liste des modules actifs
    bool IsDragging();        // un element du HUD est en train d'etre deplace (menu ouvert)
    void ResetDrag();
    // Element du HUD clique (sans glisser) depuis la derniere lecture, ex. "##fps" ; vide sinon.
    // Le menu s'en sert pour afficher les options du module correspondant.
    std::string TakeClicked();
}

namespace Menu {
    void Render();
}
