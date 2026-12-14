#pragma once
#include <windows.h>

// Menu Nexus dans sa propre fenetre Windows (ex. sur un 2e ecran), a cote du jeu.
// La fenetre tourne sur son propre fil, avec son propre peripherique DirectX 11 et son
// propre contexte ImGui : elle ne touche jamais au rendu du jeu. Les deux rendus se
// partagent le meme verrou d'image (Ui::LockFrame) et les memes reglages.
namespace DetachedMenu {
    void Open(int x, int y, int w, int h);  // ouvre (ou montre) la fenetre a cette position ecran
    void Attach();                          // la masque et rouvre le menu dans le jeu
    void Hide();                            // la masque (INSER la remontre)
    void ToggleVisible();                   // INSER quand le menu est detache
    bool IsDetached();                      // le menu vit dans sa fenetre (visible ou non)
    bool IsForeground();                    // notre fenetre est au premier plan (pour le clavier)
    bool InDetachedWindow();                // vrai pendant qu'on dessine dans la fenetre detachee
    bool IsOwnThread();                     // appel depuis le fil de la fenetre detachee
    void QueueInput(UINT msg, WPARAM wp, LPARAM lp);   // clavier relaye par le hook bas-niveau
    void Shutdown();                        // ferme la fenetre et attend le fil (dechargement)
}
