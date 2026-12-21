#include "DiscordIpc.h"
#include "Credits.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdint>

namespace {
    HANDLE g_pipe = INVALID_HANDLE_VALUE;

    // Protocole : [opcode u32][longueur u32][JSON UTF-8]
    enum Op : uint32_t { Handshake = 0, Frame = 1, Close = 2 };

    bool WriteFrame(uint32_t op, const std::string& json) {
        if (g_pipe == INVALID_HANDLE_VALUE) return false;
        std::string buf(8 + json.size(), '\0');
        const uint32_t len = static_cast<uint32_t>(json.size());
        memcpy(buf.data(), &op, 4);
        memcpy(buf.data() + 4, &len, 4);
        memcpy(buf.data() + 8, json.data(), json.size());
        DWORD written = 0;
        return WriteFile(g_pipe, buf.data(), static_cast<DWORD>(buf.size()), &written, nullptr) && written == buf.size();
    }

    bool ReadFrame(uint32_t& op, std::string& json) {
        uint32_t header[2];
        DWORD read = 0;
        if (!ReadFile(g_pipe, header, 8, &read, nullptr) || read != 8) return false;
        op = header[0];
        json.assign(header[1], '\0');
        return header[1] == 0 || (ReadFile(g_pipe, json.data(), header[1], &read, nullptr) && read == header[1]);
    }
}

DiscordIpc::ConnectResult DiscordIpc::Connect(const char* clientId) {
    if (g_pipe != INVALID_HANDLE_VALUE) return ConnectResult::Ok;
    for (int i = 0; i < 10 && g_pipe == INVALID_HANDLE_VALUE; ++i) {
        wchar_t name[64];
        swprintf_s(name, L"\\\\.\\pipe\\discord-ipc-%d", i);
        g_pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    if (g_pipe == INVALID_HANDLE_VALUE) return ConnectResult::NotRunning;

    char hs[96];
    snprintf(hs, sizeof(hs), "{\"v\":1,\"client_id\":\"%s\"}", clientId);
    uint32_t op = 0; std::string reply;
    if (!WriteFrame(Handshake, hs) || !ReadFrame(op, reply) || op != Frame ||
        reply.find("\"READY\"") == std::string::npos) {
        Disconnect();
        return ConnectResult::Refused;
    }
    return ConnectResult::Ok;
}

bool DiscordIpc::Connected() { return g_pipe != INVALID_HANDLE_VALUE; }

void DiscordIpc::Disconnect() {
    if (g_pipe != INVALID_HANDLE_VALUE) { CloseHandle(g_pipe); g_pipe = INVALID_HANDLE_VALUE; }
}

bool DiscordIpc::Drain() {
    if (g_pipe == INVALID_HANDLE_VALUE) return false;
    DWORD avail = 0;
    while (PeekNamedPipe(g_pipe, nullptr, 0, nullptr, &avail, nullptr) && avail >= 8) {
        uint32_t op; std::string json;
        if (!ReadFrame(op, json)) return false;
        if (op == Close) return false;
        if (json.find("\"evt\":\"ERROR\"") != std::string::npos) OutputDebugStringA(("Discord : " + json + "\n").c_str());
    }
    return true;
}

bool DiscordIpc::SetActivity(const std::string& activityJson) {
    static unsigned nonce = 0;
    char head[160];
    snprintf(head, sizeof(head), "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"nexus-%u\",\"args\":{\"pid\":%lu,\"activity\":",
             ++nonce, GetCurrentProcessId());
    return WriteFrame(Frame, std::string(head) + activityJson + "}}") && Drain();
}

std::string DiscordIpc::Escape(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
        else out += static_cast<char>(c);
    }
    return out;
}

const DiscordIpc::Button* DiscordIpc::Buttons() {
    static const bool hasNetworkDiscord = Credits::kNetworkDiscordUrl[0] != '\0';
    static const Button buttons[kButtonCount] = {
        { "Discord Nexus Client", Credits::kDiscordUrl },
        { hasNetworkDiscord ? "Discord Nexus Network" : "Nexus Network",
          hasNetworkDiscord ? Credits::kNetworkDiscordUrl : Credits::kSiteUrl },
    };
    return buttons;
}

// Libelle de 32 caracteres max. Discord ne montre les boutons qu'aux autres, pas sur son propre profil.
std::string DiscordIpc::ButtonsJson() {
    const Button* b = Buttons();
    std::string j = ",\"buttons\":[";
    for (int i = 0; i < kButtonCount; ++i) {
        if (i) j += ",";
        j += "{\"label\":\"" + Escape(b[i].label) + "\",\"url\":\"" + Escape(b[i].url) + "\"}";
    }
    return j + "]";
}
