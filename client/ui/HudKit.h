#pragma once

// Outils du HUD partages (definis dans Hud.cpp) pour les modules dessines ailleurs (HudExtra.cpp).
namespace HudKit {
    // Place et ouvre une fenetre de HUD avec le systeme de position commun (ancres, hotbar,
    // position libre a glisser en edition). Toujours appeler End() ensuite, meme si false.
    bool BeginAnchored(const char* id, int& anchor, float marginX, float marginY, float& x, float& y,
                       float scale, bool background, bool edit, float bgAlpha);
    void End();
    float ResFactor();   // compensation de resolution (hauteur d'ecran / 1080)
    // Camera du joueur local (position des yeux + angles), mise en cache pour l'image.
    bool Camera(float& ex, float& ey, float& ez, float& pitch, float& yaw);
}
