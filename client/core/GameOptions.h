#pragma once
// Boost FPS : reglages graphiques de Minecraft (options.txt) partages par le client et le launcher.
//
// Minecraft lit options.txt au demarrage et le reecrit avec ses valeurs en memoire : changer le
// fichier pendant que le jeu tourne ne sert a rien (et serait ecrase). Le client se contente donc
// d'enregistrer le choix du joueur dans client.ini ; c'est le launcher qui applique (ou annule)
// le boost dans options.txt juste avant de lancer Minecraft.
//
// Seules les cles deja presentes dans options.txt sont modifiees. La valeur d'origine de chaque
// cle changee est gardee dans "options.txt.nexus-boost" (a cote du fichier) pour pouvoir la
// remettre quand le boost est coupe.
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace GameOptions {
    // Ce que le joueur veut couper. Correspond a la section [fps_boost] de client.ini.
    // Mode Simple, feuilles opaques et eclairage plat : coupes par defaut au depart, mais le test
    // de Zoumi (4K, 15/12/2026) donne MOINS de FPS avec eux (114 contre 137). Desactives par
    // defaut, laisses au choix du joueur.
    struct BoostChoices {
        bool enabled        = false;
        bool simpleGraphics = false;   // mode graphique "Simple" (coupe aussi Graphismes eclatants)
        bool particles      = true;   // particules lointaines (les proches restent)
        bool animations     = true;   // animations des menus, des astuces, balancement de la vue
        bool clouds         = true;   // nuages
        bool fancySky       = true;   // ciel detaille
        bool leaves         = false;   // feuilles transparentes -> opaques
        bool smoothLighting = false;   // eclairage lisse
        bool waterParticles = true;   // bulles sous l'eau
        bool antialiasing   = true;   // anticrenelage (MSAA) -> desactive
        bool vsync          = false;  // synchro verticale -> desactivee (debloque les FPS, peut dechirer l'image)
        int  renderDistance = 0;      // distance de rendu max en chunks (0 = ne pas toucher) ; ne fait que baisser
        bool vibrantLight   = true;   // Graphismes eclatants alleges : ombres, reflets, brouillard volumetrique plafonnes
        bool pack           = true;   // pack de ressources "Nexus Boost FPS" (particules decoratives retirees)

        bool operator==(const BoostChoices& o) const {
            return enabled == o.enabled && simpleGraphics == o.simpleGraphics && particles == o.particles &&
                   animations == o.animations && clouds == o.clouds && fancySky == o.fancySky &&
                   leaves == o.leaves && smoothLighting == o.smoothLighting && waterParticles == o.waterParticles &&
                   antialiasing == o.antialiasing && vsync == o.vsync && renderDistance == o.renderDistance &&
                   vibrantLight == o.vibrantLight && pack == o.pack;
        }
        bool operator!=(const BoostChoices& o) const { return !(*this == o); }
    };

    // Liste (cle options.txt, valeur "boost") voulue pour ces choix. Vide si le boost est coupe.
    // Une valeur "<=N" est un plafond : la valeur du joueur est gardee si elle est deja plus basse.
    std::vector<std::pair<std::string, std::string>> DesiredValues(const BoostChoices& c);

    struct SyncResult {
        int files   = 0;   // fichiers options.txt trouves
        int changed = 0;   // cles modifiees (boost applique ou valeur d'origine remise)
        int failed  = 0;   // fichiers illisibles ou non enregistrables
    };

    // Met un options.txt dans l'etat voulu (desired vide = tout remettre comme avant).
    // keepBackup : remet les valeurs d'origine sans effacer la sauvegarde (utile quand Minecraft
    // tourne et risque de reecrire ses valeurs boostees a la fermeture).
    // Renvoie le nombre de cles modifiees, ou -1 en cas d'erreur.
    int SyncFile(const std::filesystem::path& optionsTxt,
                 const std::vector<std::pair<std::string, std::string>>& desired, bool keepBackup = false);

    // true si toutes les valeurs voulues sont deja dans ce fichier (desired non vide).
    bool Matches(const std::filesystem::path& optionsTxt,
                 const std::vector<std::pair<std::string, std::string>>& desired);

    // Pack de ressources "Nexus Boost FPS" : installe (fichiers + entree dans global_resource_packs.json)
    // ou retire, pour le com.mojang qui contient cet options.txt. Renvoie false en cas d'erreur.
    bool SyncPack(const std::filesystem::path& optionsTxt, bool wanted);
    // Ajoute / retire l'entree du pack dans le texte d'un global_resource_packs.json. Renvoie le
    // nouveau texte (identique si rien a changer). Expose pour les tests.
    std::string EditGlobalPacks(const std::string& json, bool wanted);

    // Pack "Nexus Reticule" : masque le reticule du jeu (sous celui de Nexus). Pris en compte par
    // Minecraft au demarrage seulement.
    bool SyncCrosshairPack(const std::filesystem::path& optionsTxt, bool wanted);
    // true si global_resource_packs.json (a cote de cet options.txt) active ce pack.
    bool CrosshairPackListed(const std::filesystem::path& optionsTxt);

    // true si le boost est actuellement en place dans ce fichier (sauvegarde presente).
    bool IsApplied(const std::filesystem::path& optionsTxt);

#ifdef _WIN32
    // Tous les options.txt de Minecraft Bedrock sur ce PC (version GDK et ancienne version UWP).
    std::vector<std::filesystem::path> FindOptionsFiles();
    // Lit la section [fps_boost] de %APPDATA%\Nexus\client.ini.
    BoostChoices LoadChoices();
    // Applique les choix a tous les options.txt trouves. A appeler quand Minecraft est ferme.
    SyncResult SyncAll(const BoostChoices& c, bool keepBackup = false);
    // [crosshair] de client.ini : reticule Nexus actif ET "masquer le reticule du jeu".
    bool LoadHideCrosshair();
    // Installe / retire le pack "Nexus Reticule" partout. Renvoie le nombre d'echecs.
    int  SyncCrosshairAll(bool hide);
    bool AnyCrosshairPackListed();
    // true si au moins un options.txt porte deja le boost.
    bool AnyApplied();
#endif
}
