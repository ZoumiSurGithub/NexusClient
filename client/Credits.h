#pragma once
#include "version.h"   // genere par CMake

// Credits affiches dans le menu (Parametres -> A propos) et le launcher (Parametres -> Credits).
namespace Credits {
    constexpr const char* kVersion = NEXUS_VERSION;

    struct Person {
        const char* name;   // nom affiche
        const char* role;   // role en quelques mots
        const char* what;   // ce qu'il a apporte
    };
    // Dans l'ordre d'affichage.
    constexpr Person kPeople[] = {
        { "Zoumi",              "Créateur",   "Idée, direction, signatures du jeu et tests" },
        { "Claude (Anthropic)", "Code",       "Launcher, DLL, menu et modules" },
        { "OnixClient",         "Versions",   "Liste des versions et paquets de Minecraft" },
    };
    constexpr int kPeopleCount = (int)(sizeof(kPeople) / sizeof(kPeople[0]));
}
