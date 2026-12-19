#pragma once
#include <string>
#include <vector>

// Nexus Network (nexusmcbe.net), le serveur du client : lecture de son API publique
// (https://nexusmcbe.net/api/v1, documentation sur nexusmcbe.net/api).
//
// - Pas de cle, 120 requetes par minute et par IP : on reste tres en dessous (une requete au
//   plus toutes les ~0,8 s, et chaque donnee a sa propre duree de cache).
// - Les reponses sont demandees en "?format=text" (lignes "a.b=valeur") : pas besoin d'un
//   lecteur JSON, et ce sont les memes cles que pour les scripts Lua de Flarial.
// - Comme pour The Hive, rien n'est lu dans le jeu ni dans son reseau. L'API ne donne jamais la
//   position ni l'equipement des autres joueurs : ces modules ne peuvent pas servir de radar.
//
// Les requetes partent d'un fil a part (WinHTTP), jamais du rendu : les fonctions Get*
// renvoient tout de suite la derniere copie en cache et redemandent si elle est trop vieille.
namespace NexusNet {
    constexpr const char* kName    = "Nexus Network";
    constexpr const char* kAddress = "nexusmcbe.net";
    constexpr int         kPort    = 19132;
    constexpr const char* kSite    = "https://nexusmcbe.net";

    enum class State { None, Loading, Ok, NotFound, RateLimited, Error };

    // ---- /status ------------------------------------------------------------------------
    struct GameStatus {
        std::string id, name, state;   // state : open, whitelist, development, maintenance
        int  players = -1, instances = -1;
        bool online = false;
    };
    struct Status {
        State state = State::None;
        int online = -1;
        std::vector<GameStatus> games;
        unsigned long long fetchedAt = 0;
    };

    struct Circle { bool valid = false; float x = 0.f, z = 0.f, r = 0.f; };

    // ---- partie en cours (objet "match" de /player/{pseudo}) -----------------------------
    struct Match {
        bool present = false;
        std::string server, game, gameName, mode;
        std::string state;             // waiting, starting, flight, playing, ended
        int alive = -1, total = -1, max = -1, waiting = -1;
        long long started = 0, duration = -1, updated = 0;   // secondes Unix (heure du serveur)
        std::string zoneState;         // pending, waiting, closing, final
        int zonePhase = -1, zoneSeconds = -1;                 // secondes restantes a "updated"
        // Zone pour la carte : cercle actuel, et pendant la tempete le cercle de depart ("from")
        // et d'arrivee ("to") entre closeStart et closeEnd (secondes Unix).
        Circle zoneCurrent, zoneFrom, zoneTo;
        long long closeStart = 0, closeEnd = 0;
        // Dirigeable (seulement pendant le vol) : ligne droite a vitesse constante
        bool  airship = false;
        float airFromX = 0.f, airFromZ = 0.f, airToX = 0.f, airToZ = 0.f;
        long long airStart = 0, airEnd = 0;
        bool meAlive = true;
        int kills = -1, place = -1;
        std::string team;
        // Coequipiers (duo, escouade) : jamais les adversaires. Position seulement si le serveur
        // la donne (champs x/z optionnels, reserves a l'equipe).
        struct Mate { std::string name; bool alive = true, down = false, bot = false; int kills = -1;
                      bool hasPos = false; float x = 0.f, z = 0.f; };
        std::vector<Mate> teammates;
        std::string positions;         // "positions" : ok, no_key, invalid_key, not_your_key
        bool priv = false;             // "private" : la cle d'API a ete acceptee (ta position en plus)
        bool Live() const { return present && (state == "starting" || state == "flight" || state == "playing"); }
    };

    struct BrStats {
        bool present = false;
        long long played = -1, wins = -1, kills = -1, top10 = -1;
        float winRate = -1.f, killsPerGame = -1.f;
    };

    // ---- /player/{pseudo} ---------------------------------------------------------------
    struct Player {
        State state = State::None;
        std::string name, rank, game, gameName, server, headUrl;
        int level = -1, votes = -1;
        bool online = false;
        long long firstSeen = 0, lastSeen = 0;
        BrStats br;
        Match match;
        unsigned long long fetchedAt = 0;
        // Vraiment dans cette partie ? L'API peut garder "match" un moment apres ton depart
        // (retour au lobby) : on compare alors le serveur ou le jeu ou tu es maintenant.
        bool InMatch() const {
            if (state != State::Ok || !match.present) return false;
            if (!online) return false;
            const bool sameServer = !server.empty() && !match.server.empty() && server == match.server;
            const bool sameGame = !game.empty() && !match.game.empty() && game == match.game;
            const bool unknown = server.empty() && game.empty();
            return sameServer || sameGame || unknown;
        }
    };

    // ---- /leaderboard/{jeu}/{stat} ------------------------------------------------------
    struct LbEntry { int position = 0; std::string name, rank; long long value = 0; };
    struct Leaderboard {
        State state = State::None;
        std::string game, stat;
        long long total = -1;
        std::vector<LbEntry> entries;
        unsigned long long fetchedAt = 0;
    };

    // ---- /matches : parties ouvertes sur le serveur (en attente ou en cours) ------------
    // Sert au module "Parties Nexus" : la prochaine partie qui va commencer, et celles en cours.
    struct LiveMatch {
        std::string server, game, gameName, state, mode;   // state : waiting, starting, flight, playing, ended
        int waiting = -1, max = -1, alive = -1, total = -1;
        long long duration = -1, updated = 0;
        bool Open() const { return state == "waiting" || state == "starting"; }
    };
    struct MatchList {
        State state = State::None;
        std::vector<LiveMatch> matches;
        unsigned long long fetchedAt = 0;
    };

    // ---- /battle-royale/map -------------------------------------------------------------
    // Ile (la meme a chaque partie) : image vue de dessus, limites en blocs, lieux nommes.
    // La zone et le dirigeable viennent de la partie (Match) et sont recopies ici pour dessiner.
    struct Place  { std::string name; float x = 0.f, z = 0.f; };
    struct BrMap {
        State state = State::None;
        std::string imageUrl;
        bool  hasBounds = false;
        float minX = 0.f, minZ = 0.f, maxX = 0.f, maxZ = 0.f;
        std::vector<Place> places;
        std::string zoneState;
        int zonePhase = -1;
        Circle current, next;
        long long stormStart = 0, stormEnd = 0;   // la zone passe de "current" a "next" entre ces 2 instants
        bool  airship = false;
        float airFromX = 0.f, airFromZ = 0.f, airToX = 0.f, airToZ = 0.f;
        long long airStart = 0, airEnd = 0;
        unsigned long long fetchedAt = 0;
    };

    // Pixels d'une image telechargee (tete de skin, carte de l'ile).
    struct Image { int w = 0, h = 0; std::vector<unsigned int> rgba; };

    void Init();
    void Shutdown();

    // Toutes ces fonctions renvoient la copie en cache immediatement (jamais d'attente reseau)
    // et redemandent les donnees si elles ont plus de maxAgeMs (0 = ne jamais redemander).
    Status      GetStatus(unsigned maxAgeMs);
    Player      GetPlayer(const std::string& name, unsigned maxAgeMs);
    Leaderboard GetLeaderboard(const std::string& game, const std::string& stat, int limit, unsigned maxAgeMs);
    BrMap       GetMap(unsigned maxAgeMs);
    MatchList   GetMatches(unsigned maxAgeMs);
    void        RefreshPlayer(const std::string& name);

    // Image d'une URL https (PNG). nullptr tant qu'elle n'est pas arrivee (la demande part
    // au 1er appel). Le pointeur reste valide jusqu'a Shutdown.
    const Image* GetImage(const std::string& url);
    // Texture GPU de l'image (fil de rendu du JEU uniquement, jamais la fenetre detachee). 0 sinon.
    unsigned long long GetTexture(const std::string& url);

    // Heure du serveur (secondes Unix), corrigee avec l'en-tete Date des reponses.
    double ServerNow();

    bool OnNexus();             // connecte a Nexus Network (adresse nexusmcbe.net ou son IP)
    // Pseudo a utiliser : celui des reglages (Nexus, sinon The Hive), sinon le pseudo detecte.
    std::string MyName();
    // Pseudo detecte SANS lire la memoire du jeu : l'identifiant Xbox (XUID) du dernier compte
    // connecte est lu dans options.txt de Minecraft (cle last_xuid), puis l'API de Nexus Network
    // donne le pseudo correspondant. "" tant qu'il n'est pas connu.
    std::string AutoName();
    std::string AutoNameStatus();   // explication courte pour le menu
    bool ValidName(const std::string& n);
    void OpenJoin();            // propose d'ajouter le serveur dans Minecraft (lien minecraft://)
    void OpenSite(const char* path = "");
}
