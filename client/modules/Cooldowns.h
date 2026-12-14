#pragma once

// Temps de recharge des objets (Bedrock) : perle de l'Ender, charge de vent, fruit de chorus,
// corne de chevre, boule de neige, oeufs, bombe de glace et lances. Le jeu ne fait qu'assombrir
// l'objet ; ce module affiche les secondes restantes.
//
// Detection sans offset supplementaire, a partir de l'objet en main (id de l'item) :
//  - objets consommes (perle, charge de vent, chorus, boule de neige, oeuf, bombe de glace) :
//    le nombre total dans l'inventaire baisse alors que le clic droit est enfonce -> exact,
//    et rien ne se declenche si le lancer a echoue ;
//  - corne de chevre : appui sur le clic droit quand elle n'est pas deja en recharge ;
//  - lances : coup (clic gauche) quand elles ne sont pas deja en recharge.
// Ne lit que l'etat du joueur local.
namespace Cooldowns {
    struct Active {
        const char* name;     // nom affiche (francais)
        float remaining;      // secondes
        float total;          // duree complete
        int   count;          // exemplaires dans l'inventaire (-1 = inconnu / sans objet)
    };

    // Chaque image : id de l'objet en main (Game::ItemInfo::name, ex. "ender pearl"), nombre
    // total, et si les clics doivent etre ignores (menu Nexus ouvert...).
    void Update(const char* heldId, bool heldPresent, int heldCount, bool inputBlocked);
    // Recharges en cours (au plus 'maxN'). Renvoie le nombre ecrit.
    int List(Active* out, int maxN);
    // Objet en main reconnu (meme s'il est pret) : nom affiche, ou nullptr.
    const char* HeldName();
    int HeldCount();
    void Reset();
}
