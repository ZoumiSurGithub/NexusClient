#pragma once
#include <string>

// Client minimal de l'IPC local de Discord (tube nomme \\.\pipe\discord-ipc-N), sans SDK.
// Partage par la DLL (modules/DiscordRPC) et le launcher (launcher/Presence).
// Une connexion par processus : a n'utiliser que depuis un seul thread.

constexpr const char* kDiscordClientId = "1570931183657685075";   // application Discord "Nexus"
constexpr const char* kDiscordImage = "discord_nexus";             // Art Asset du logo Nexus

namespace DiscordIpc {
    enum class ConnectResult { Ok, NotRunning, Refused };

    ConnectResult Connect(const char* clientId);   // ne fait rien si deja connecte
    bool Connected();
    void Disconnect();
    bool Drain();                                  // lit les reponses en attente ; false = connexion perdue
    bool SetActivity(const std::string& activityJson);   // "null" efface la presence
    std::string Escape(const std::string& s);      // chaine -> contenu de chaine JSON

    // Boutons sous la presence (2 au plus, limite Discord) : Discord de Nexus Client et de Nexus Network.
    struct Button { const char* label; const char* url; };
    constexpr int kButtonCount = 2;
    const Button* Buttons();
    std::string ButtonsJson();                     // ,"buttons":[...]  (a ajouter dans l'activite)
}
