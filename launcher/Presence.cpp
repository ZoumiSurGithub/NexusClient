#include "Presence.h"
#include "Launcher.h"
#include "Credits.h"
#include "core/DiscordIpc.h"
#include <windows.h>
#include <ctime>
#include <string>

namespace {
    HANDLE g_thread = nullptr;
    HANDLE g_stopEvent = nullptr;

    // Memes reglages que le client (page Discord du menu INSER).
    struct Prefs { bool enabled = true, buttons = true; };
    Prefs ReadPrefs() {
        Prefs p;
        wchar_t appdata[MAX_PATH];
        const DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
        if (!n || n >= MAX_PATH) return p;
        const std::wstring ini = std::wstring(appdata) + L"\\Nexus\\client.ini";
        p.enabled = GetPrivateProfileIntW(L"discord", L"enabled", 1, ini.c_str()) != 0;
        p.buttons = GetPrivateProfileIntW(L"discord", L"buttons", 1, ini.c_str()) != 0;
        return p;
    }

    enum class Mode { None, Launcher, Vanilla };

    std::string ActivityJson(Mode mode, long long start, bool buttons) {
        using DiscordIpc::Escape;
        const std::string ver = std::string("Nexus v") + Credits::kVersion;
        const char* details = mode == Mode::Vanilla ? "Joue à Minecraft Bedrock" : "Dans le launcher";
        const std::string state = mode == Mode::Vanilla ? std::string("Lancé avec le launcher Nexus") : ver;
        std::string j = "{";
        j += "\"details\":\"" + Escape(details) + "\"";
        j += ",\"state\":\"" + Escape(state) + "\"";
        j += ",\"timestamps\":{\"start\":" + std::to_string(start) + "}";
        j += ",\"assets\":{\"large_image\":\"" + Escape(kDiscordImage) + "\",\"large_text\":\"" +
             Escape(ver + " · Minecraft Bedrock") + "\"}";
        if (buttons) j += DiscordIpc::ButtonsJson();
        j += ",\"instance\":false}";
        return j;
    }

    void Clear() {
        if (DiscordIpc::Connected()) { DiscordIpc::SetActivity("null"); DiscordIpc::Disconnect(); }
    }

    DWORD WINAPI Worker(LPVOID) {
        std::string last;
        Mode lastMode = Mode::None;
        long long modeStart = 0;
        ULONGLONG lastSend = 0, lastConnectTry = 0;

        // Premier passage tout de suite, puis toutes les 2 s.
        for (DWORD wait = 0; WaitForSingleObject(g_stopEvent, wait) == WAIT_TIMEOUT; wait = 2000) {
            const Prefs prefs = ReadPrefs();
            Mode mode = Mode::Launcher;
            if (const DWORD pid = Launcher::FindProcess(L"Minecraft.Windows.exe"))
                mode = Launcher::HasModule(pid, L"Nexus.dll") ? Mode::None : Mode::Vanilla;

            // Desactive, ou la DLL Nexus a pris le relais dans le jeu : le launcher s'efface.
            if (!prefs.enabled || mode == Mode::None) {
                Clear();
                last.clear();
                lastMode = Mode::None;
                continue;
            }

            const ULONGLONG now = GetTickCount64();
            if (!DiscordIpc::Connected()) {
                if (lastConnectTry && now - lastConnectTry < 15000) continue;
                lastConnectTry = now;
                if (DiscordIpc::Connect(kDiscordClientId) != DiscordIpc::ConnectResult::Ok) continue;
                last.clear();
            }

            if (mode != lastMode) { lastMode = mode; modeStart = static_cast<long long>(_time64(nullptr)); }
            const std::string json = ActivityJson(mode, modeStart, prefs.buttons);
            // Discord limite a ~5 mises a jour / 20 s : seulement si ca change (et 1 fois / 5 s max)
            if (json != last && now - lastSend >= 5000) {
                if (!DiscordIpc::SetActivity(json)) { DiscordIpc::Disconnect(); continue; }
                last = json;
                lastSend = now;
            } else if (!DiscordIpc::Drain()) {
                DiscordIpc::Disconnect();
            }
        }
        Clear();
        return 0;
    }
}

void Presence::Start() {
    if (g_thread) return;
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
}

void Presence::Stop() {
    if (!g_thread) return;
    SetEvent(g_stopEvent);
    WaitForSingleObject(g_thread, 5000);
    CloseHandle(g_thread);
    CloseHandle(g_stopEvent);
    g_thread = nullptr;
    g_stopEvent = nullptr;
}
