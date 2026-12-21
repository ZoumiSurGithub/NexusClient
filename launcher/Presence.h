#pragma once

// Rich Presence Discord du launcher : "Dans le launcher" avec les boutons Discord Nexus Client
// et Nexus Network. Quand Minecraft tourne avec Nexus, le launcher s'efface : c'est la DLL qui
// affiche la partie. Suit les reglages Discord du client (%APPDATA%\Nexus\client.ini, [discord]).
namespace Presence {
    void Start();   // thread de fond
    void Stop();    // efface la presence et ferme la connexion
}
