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
    };
    constexpr const char* kRepoUrl = "https://github.com/ZoumiSurGithub/NexusClient";
    constexpr const char* kSiteUrl = "https://nexusmcbe.net";
    constexpr const char* kDiscordUrl = "https://discord.gg/9Z5tJ7vBaf";
    // Dans l'ordre d'affichage.
    constexpr Person kPeople[] = {
        { "Zoumi",              "Créateur",   "Idée, direction, signatures du jeu et tests", "https://github.com/ZoumiSurGithub" },
        { "Claude (Anthropic)", "Code",       "Launcher, DLL, menu et modules",              "https://claude.ai" },
        { "OnixClient",         "Versions",   "Liste des versions et paquets de Minecraft",  "https://github.com/OnixClient/onix_compatible_appx" },
    };
    constexpr int kPeopleCount = (int)(sizeof(kPeople) / sizeof(kPeople[0]));
}
