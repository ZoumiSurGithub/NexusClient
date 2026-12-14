#pragma once

// Suivi de la session de jeu du joueur local : duree, distance parcourue, morts.
// Une session commence quand le joueur local apparait (entree dans un monde/serveur) et
// se termine quand il disparait. Ne lit que le joueur local.
namespace Session {
    void Update();                    // chaque image (thread de rendu)
    bool Active();
    double Seconds();                 // duree de la session en cours (0 hors jeu)
    double Distance();                // blocs parcourus a l'horizontale
    int  Deaths();
    // Instant (GetTickCount64) de la derniere mort detectee, 0 si aucune, et position.
    unsigned long long LastDeathTick();
    void LastDeathPos(int& x, int& y, int& z);
}
