#pragma once
#include <string>

// Statistiques du serveur The Hive, lues dans l'API publique de The Hive
// (https://api.playhive.com/v0/game/all/all/<pseudo>) : une seule requete renvoie toutes
// les stats "tous temps" d'un joueur, jeu par jeu. Rien n'est lu dans le jeu ni dans le
// reseau du jeu : ce sont les memes chiffres que sur le site de The Hive.
//
// Les requetes partent d'un fil a part (WinHTTP), jamais du rendu. Les resultats sont mis en
// cache et redemandes au plus toutes les ~90 s (l'API limite le nombre de requetes et ne se
// met a jour qu'en fin de partie).
namespace Hive {
    struct GameDef {
        const char* id;      // identifiant dans l'API (wars, bed, sky...)
        const char* name;    // nom affiche
        int levelCap;        // niveau a partir duquel l'XP par niveau n'augmente plus
        int maxLevel;
    };
    int GameCount();
    const GameDef& GameAt(int i);

    // Stats d'un joueur dans un jeu. -1 = champ absent pour ce jeu.
    struct GameStats {
        bool      present = false;   // le joueur a deja joue a ce jeu
        long long xp = -1, played = -1, victories = -1, kills = -1, deaths = -1;
        long long finalKills = -1, prestige = -1;
        int       level = 0;
        // Une stat propre au jeu (tresors detruits, lits, drapeaux...), "" si aucune
        const char* extraLabel = "";
        long long extra = -1;
        long long Losses() const { return played >= 0 && victories >= 0 ? played - victories : -1; }
        float WinRate() const { return played > 0 && victories >= 0 ? 100.f * victories / played : -1.f; }
        float Kd() const;            // kills / morts (kills si 0 mort), -1 si indispo
        float Fkdr() const;          // kills finaux / parties perdues (Treasure Wars, BedWars)
    };

    enum class State { None, Loading, Ok, NotFound, RateLimited, Error };

    struct Player {
        State       state = State::None;
        std::string name;            // pseudo tel que demande
        std::string rank;            // rang The Hive (REGULAR, PLUS...), "" si inconnu
        GameStats   games[16];       // index = GameAt(i)
        unsigned long long fetchedAt = 0;   // GetTickCount64 de la derniere reponse
    };

    void Init();
    void Shutdown();

    // Renvoie la copie en cache et redemande les donnees si elles ont plus de maxAgeMs
    // (0 = ne jamais redemander une reponse deja recue). N'attend jamais le reseau.
    Player Get(const std::string& name, unsigned maxAgeMs);
    void   Refresh(const std::string& name);    // force une nouvelle requete (bouton du menu)

    // Session : stats de la 1re reponse recue depuis l'injection, pour calculer les gains.
    // false tant qu'aucune reponse n'a ete recue pour ce joueur.
    bool SessionBaseline(const std::string& name, Player& out);
    void ResetSession();

    bool OnHive();               // connecte a The Hive (adresse *.hivebedrock.network)
    // Pseudo a utiliser : celui tape dans les reglages (espaces de bord retires), sinon celui
    // detecte par NexusNet::AutoName() (fichier options.txt + API, jamais la memoire du jeu).
    std::string MyName();
}
