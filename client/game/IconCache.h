#pragma once
#include <imgui.h>
#include <vector>
// Renvoie la texture ImGui de l'objet (id interne, ex. "diamond_helmet" ou
// "diamond helmet"), chargee depuis %APPDATA%\Nexus\icons\<id>.png a la demande.
// 0 si le fichier n'existe pas. A appeler sur le thread de rendu.
ImTextureID IconFor(const char* itemId);

// Pixels de la VRAIE texture de l'objet, lue dans les fichiers du jeu installe
// (data\resource_packs\vanilla\textures\items\<id>.png). Sert a l'apercu du HUD
// (hors partie, pas d'ItemStack a faire dessiner par le jeu) : on redessine le
// sprite pixel par pixel avec ImDrawList, donc net et sans texture GPU.
// nullptr si introuvable (l'appelant garde alors sa silhouette).
struct IconPixels {
    int w = 0, h = 0;
    std::vector<unsigned int> rgba;   // w*h pixels, octets R,G,B,A (comme IM_COL32)
};
const IconPixels* IconPixelsFor(const char* itemId);
