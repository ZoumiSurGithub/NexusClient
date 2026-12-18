#pragma once
// Options du jeu en memoire (etape 1 : diagnostic).
// Minecraft ne relit options.txt qu'au demarrage. Pour appliquer le Boost FPS en direct, il faut
// modifier ses objets Option en memoire. Chaque Option garde sa cle d'options.txt dans un
// std::string ("gfx_toggleclouds"...) : on retrouve donc les options SANS offset de version, en
// cherchant ces chaines dans la memoire du processus.
// Ce diagnostic localise quelques options et journalise la memoire autour de chacune, pour
// trouver ou est rangee la valeur (comparaison avant / apres un changement dans les reglages).
namespace LiveOptions {
    void StartDiag();     // lance le scan en arriere-plan (quelques secondes), resultat dans Nexus.log
    bool DiagRunning();
}
