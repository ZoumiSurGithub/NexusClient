#include <winsock2.h>
#include "DiscordRPC.h"
#include "Network.h"
#include "NexusNet.h"
#include "core/Config.h"
#include "core/DiscordIpc.h"
#include "Credits.h"   // version du client
#include "core/Logger.h"
#include "game/Game.h"
#include <windows.h>
#include <atomic>
#include <mutex>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <string>

namespace {
    HANDLE g_thread = nullptr;
    HANDLE g_stopEvent = nullptr;

    std::mutex  g_mutex;
    std::string g_status = "Désactivé";
    std::string g_details, g_state, g_hover;

    void SetStatus(const std::string& s) { std::lock_guard lock(g_mutex); g_status = s; }

    using DiscordIpc::Escape;

    bool Connect(const char* clientId) {
        switch (DiscordIpc::Connect(clientId)) {
        case DiscordIpc::ConnectResult::NotRunning:
            SetStatus("Discord n'est pas ouvert");
            return false;
        case DiscordIpc::ConnectResult::Refused:
            SetStatus("Connexion refusée par Discord, nouvel essai dans 15 s");
            LOG_WARN("Discord : handshake refuse");
            return false;
        default:
            SetStatus("Connecté à Discord");
            LOG_INFO("Discord : connecte");
            return true;
        }
    }
    void Disconnect() { DiscordIpc::Disconnect(); }
    bool Drain() { return DiscordIpc::Drain(); }
    bool SendActivity(const std::string& json) { return DiscordIpc::SetActivity(json); }

    // ---- Construction de la presence ---------------------------------------------
    struct Activity {
        std::string details, state, largeText, partyId, image;
        long long start = 0;
        int partySize = -1, partyMax = -1;
        bool buttons = false;   // boutons Discord Nexus Client / Nexus Network
        bool operator==(const Activity& o) const {
            return details == o.details && state == o.state && largeText == o.largeText && image == o.image &&
                   start == o.start && partySize == o.partySize && partyMax == o.partyMax && buttons == o.buttons;
        }
    };

    // Coupe une chaine UTF-8 sans casser un caractere accentue (Discord refuse l'UTF-8 invalide)
    void Truncate(std::string& s, size_t max) {
        if (s.size() <= max) return;
        size_t n = max;
        while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
        s.resize(n);
    }

    std::string g_lastMode;
    long long   g_modeStart = 0;

    Activity BuildActivity() {
        const Settings& s = Config::GetSettings();
        const Network::ServerInfo srv = Network::GetServer();
        Activity a;
        const std::string ver = std::string("Nexus v") + Credits::kVersion;
        a.largeText = ver + " · Minecraft Bedrock";
        a.image = kDiscordImage;   // logo du client (Art Asset "discord_nexus")

        std::string mode;
        if (srv.active) {
            mode = "server:" + srv.ip + ":" + std::to_string(srv.port);
            // Ligne 1 : "Sur un serveur" ; ligne 2 : adresse (ou "Multijoueur" si masquee)
            a.details = "Sur un serveur";
            a.state = s.discordShowIp ? srv.host + ":" + std::to_string(srv.port) : std::string("Multijoueur");
            // Nexus Network : nom du serveur et partie en cours (API publique du serveur)
            if (NexusNet::OnNexus() && (s.discordShowIp || s.nexusPromo)) {
                a.details = "Sur Nexus Network";
                a.state = "nexusmcbe.net";
                const std::string me = NexusNet::MyName();
                if (!me.empty()) {
                    const NexusNet::Player p = NexusNet::GetPlayer(me, 30000);
                    const NexusNet::Match& m = p.match;
                    if (p.InMatch()) {
                        a.state = m.gameName.empty() ? m.game : m.gameName;
                        if (m.state == "waiting")                       a.state += " · en attente";
                        else if (m.alive >= 0 && m.total > 0 && m.meAlive) a.state += " · " + std::to_string(m.alive) + "/" + std::to_string(m.total) + " en vie";
                        else if (m.place > 0)                           a.state += " · top " + std::to_string(m.place);
                    } else if (p.state == NexusNet::State::Ok && !p.gameName.empty()) {
                        a.state = p.gameName;
                    }
                }
            }
            Truncate(a.state, 120);

            // Survol de l'image : joueurs connectes et ping, ex. "12/100 connectés · 45 ms"
            std::string info;
            if (s.discordShowPlayers && srv.online >= 0) {
                info = std::to_string(srv.online);
                if (srv.maxPlayers > 0) info += "/" + std::to_string(srv.maxPlayers);
                info += srv.online > 1 ? " connectés" : " connecté";
            }
            if (s.discordShowPing && srv.pingMs >= 0) {
                if (!info.empty()) info += " · ";
                info += std::to_string(srv.pingMs) + " ms";
            }
            if (s.discordShowMotd && !srv.motd.empty())
                info = info.empty() ? srv.motd : info + " — " + srv.motd;   // les infos d'abord, le MOTD ensuite
            a.largeText = info.empty() ? ver : ver + " · " + info;
            Truncate(a.largeText, 120);
        } else if (Network::IsHostingWorld() || Game::LocalPlayer()) {
            mode = "solo";
            a.details = "En solo";
            a.state = std::string("Dans un monde · ") + ver;
        } else {
            mode = "menu";
            a.details = "Dans les menus";
            a.state = ver;
        }

        // Le chrono repart a chaque changement (menu -> solo -> serveur...)
        if (mode != g_lastMode) { g_lastMode = mode; g_modeStart = static_cast<long long>(_time64(nullptr)); }
        a.start = g_modeStart;
        a.buttons = s.discordButtons;
        return a;
    }

    std::string ActivityJson(const Activity& a) {
        std::string j = "{";
        j += "\"details\":\"" + Escape(a.details) + "\"";
        if (!a.state.empty()) j += ",\"state\":\"" + Escape(a.state) + "\"";
        j += ",\"timestamps\":{\"start\":" + std::to_string(a.start) + "}";
        j += ",\"assets\":{\"large_image\":\"" + Escape(a.image) + "\",\"large_text\":\"" + Escape(a.largeText) + "\"}";
        if (a.partySize > 0)
            j += ",\"party\":{\"id\":\"" + Escape(a.partyId) + "\",\"size\":[" + std::to_string(a.partySize) + "," +
                 std::to_string(a.partyMax) + "]}";
        if (a.buttons) j += DiscordIpc::ButtonsJson();
        j += ",\"instance\":false}";
        return j;
    }

    DWORD WINAPI Worker(LPVOID) {
        Activity last;
        bool sentOnce = false;
        ULONGLONG lastSend = 0, lastConnectTry = 0;

        while (WaitForSingleObject(g_stopEvent, 1000) == WAIT_TIMEOUT) {
            Network::Tick();
            const Settings& s = Config::GetSettings();
            const Activity a = BuildActivity();
            {
                std::lock_guard lock(g_mutex);
                g_details = a.details;
                g_state = a.state;
                g_hover = a.largeText;
            }

            if (!s.discordEnabled) {
                if (DiscordIpc::Connected()) { SendActivity("null"); Disconnect(); }
                SetStatus("Désactivé");
                sentOnce = false;
                continue;
            }

            const ULONGLONG now = GetTickCount64();
            if (!DiscordIpc::Connected()) {
                if (now - lastConnectTry < 15000 && lastConnectTry) continue;
                lastConnectTry = now;
                if (!Connect(kDiscordClientId)) continue;
                sentOnce = false;
            }

            // Discord limite a ~5 mises a jour / 20 s : on n'envoie que si ca change (et 1 fois / 5 s max)
            if ((!sentOnce || !(a == last)) && now - lastSend >= 5000) {
                if (!SendActivity(ActivityJson(a))) {
                    Disconnect();
                    SetStatus("Connexion à Discord perdue, nouvel essai...");
                    continue;
                }
                last = a;
                sentOnce = true;
                lastSend = now;
            } else if (!Drain()) {
                Disconnect();
            }
        }

        if (DiscordIpc::Connected()) { SendActivity("null"); Disconnect(); }
        return 0;
    }
}

void DiscordRPC::Start() {
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
}

void DiscordRPC::Stop() {
    if (!g_thread) return;
    SetEvent(g_stopEvent);
    WaitForSingleObject(g_thread, 5000);
    CloseHandle(g_thread);
    CloseHandle(g_stopEvent);
    g_thread = nullptr;
}

std::string DiscordRPC::Status() {
    std::lock_guard lock(g_mutex);
    return g_status;
}

void DiscordRPC::Preview(std::string& details, std::string& state, std::string& hover) {
    std::lock_guard lock(g_mutex);
    details = g_details;
    state = g_state;
    hover = g_hover;
}
