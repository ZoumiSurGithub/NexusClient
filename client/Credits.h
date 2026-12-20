#pragma once
#include "version.h"   // genere par CMake

// Credits affiches dans le menu (Parametres -> A propos) et le launcher (Parametres -> Credits).
namespace Credits {
    constexpr const char* kVersion = NEXUS_VERSION;

    struct Person {
        const char* name;   // nom affiche
        const char* role;   // role en quelques mots
        const char* what;   // ce qu'il a apporte
        const char* url;    // lien ouvert au clic (GitHub, site...)
        const char* avatar; // image de profil (PNG/JPG), telechargee par le launcher et le menu
    };
    constexpr const char* kRepoUrl = "https://github.com/ZoumiSurGithub/NexusClient";
    constexpr const char* kSiteUrl = "https://nexusmcbe.net";
    constexpr const char* kDiscordUrl = "https://discord.gg/9Z5tJ7vBaf";          // Discord de Nexus Client
    // Discord de Nexus Network. Vide tant que le lien n'est pas connu : le bouton de la
    // Rich Presence mene alors au site (kSiteUrl).
    constexpr const char* kNetworkDiscordUrl = "";
    // Dans l'ordre d'affichage.
    constexpr Person kPeople[] = {
        { "Zoumi",              "Créateur",   "Idée, direction, signatures du jeu et tests", "https://github.com/ZoumiSurGithub",
          "https://github.com/ZoumiSurGithub.png?size=128" },
        { "Claude (Anthropic)", "Code",       "Launcher, DLL, menu et modules",              "https://claude.ai",
          "https://github.com/anthropics.png?size=128" },
        { "OnixClient",         "Versions",   "Liste des versions et paquets de Minecraft",  "https://github.com/OnixClient/onix_compatible_appx",
          "https://github.com/OnixClient.png?size=128" },
    };
    constexpr int kPeopleCount = (int)(sizeof(kPeople) / sizeof(kPeople[0]));
}
