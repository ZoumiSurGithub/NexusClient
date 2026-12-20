#pragma once
// Boost FPS : retire ce qui coute des images sans toucher au gameplay.
//  - Reglages graphiques de Minecraft (options.txt) : Minecraft ne les lit qu'au demarrage.
//    Nexus les ecrit tout de suite, et le launcher les reecrit juste avant de lancer le jeu
//    (au cas ou Minecraft aurait remis ses valeurs en se fermant).
//  - Cote Nexus, tout de suite : animations du menu et du HUD coupees, Minecraft en priorite
//    "au-dessus de la normale" et sans bridage d'economie d'energie de Windows.
namespace FpsBoost {
    void Init();       // memorise la priorite d'origine et l'etat d'options.txt
    void Shutdown();   // remet la priorite d'origine
    void Tick();       // chaque image : (de)applique la priorite quand le reglage change

    bool Active();        // boost active dans les reglages
    bool ReducedFx();     // animations de Nexus a couper (= boost actif)
    bool GameApplied();   // options.txt portait deja le boost au demarrage de Nexus
    int  OptionsFiles();
    bool PendingRestart();
    // Reticule Nexus : le reticule du jeu etait-il masque (pack "Nexus Reticule") au demarrage ?
    bool CrosshairHiddenAtLaunch();  // des reglages du jeu attendent un redemarrage de Minecraft  // nombre d'options.txt trouves (0 = dossier de Minecraft introuvable)
}
