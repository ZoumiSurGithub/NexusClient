#pragma once
#include <string>
#include <vector>

// Points de repere : positions enregistrees par le joueur (touche dediee, ou automatiquement a
// la mort). Classes par monde (adresse du serveur, ou "solo"), gardes dans
// %APPDATA%\Nexus\waypoints.txt (une ligne par point : monde|nom|x|y|z|mort).
// Ne lit que la position du joueur local : aucune information cachee.
namespace Waypoints {
    struct Point {
        std::string world;   // "solo" ou "hote:port"
        std::string name;    // UTF-8
        int  x = 0, y = 0, z = 0;
        bool death = false;  // point de mort enregistre automatiquement
    };

    void Load();
    void Save();
    // Chaque image (thread de rendu) : touche "enregistrer" et detection de la mort.
    void Update(bool menuOpen);

    std::string CurrentWorld();
    // Index (dans All()) des points du monde courant, dans l'ordre d'enregistrement.
    std::vector<int> CurrentIndices();
    std::vector<Point>& All();

    // Enregistre la position actuelle (pieds). Renvoie l'index, -1 si la position est inconnue.
    int AddCurrent(const char* name, bool death);
    void Remove(int index);

    // Dernier ajout (pour la notification) : instant GetTickCount64 et nom.
    unsigned long long LastAddedTick();
    const std::string& LastAddedName();
}
