#include "Waypoints.h"
#include "ChatOverlay.h"
#include "Network.h"
#include "core/Config.h"
#include "core/Logger.h"
#include "game/Game.h"
#include "hooks/InputHook.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace {
    std::vector<Waypoints::Point> g_points;
    bool g_loaded = false;
    unsigned long long g_lastTick = 0;
    std::string g_lastName;

    std::filesystem::path FilePath() { return Config::DataFolder() / L"waypoints.txt"; }

    // Le separateur '|' est interdit dans les noms (remplace par '/').
    std::string Clean(std::string s) {
        for (char& c : s) if (c == '|' || c == '\n' || c == '\r') c = '/';
        return s;
    }

    bool FeetPos(int& x, int& y, int& z) {
        float ex, ey, ez, pitch, yaw;
        if (!Game::LocalPlayerCamera(ex, ey, ez, pitch, yaw)) return false;
        x = (int)std::floor(ex);
        y = (int)std::floor(ey - 1.62f + 1e-3f);   // la position lue est celle des yeux
        z = (int)std::floor(ez);
        return true;
    }
}

std::vector<Waypoints::Point>& Waypoints::All() {
    if (!g_loaded) Load();
    return g_points;
}

void Waypoints::Load() {
    g_loaded = true;
    g_points.clear();
    std::ifstream f(FilePath());
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> parts;
        std::stringstream ss(line);
        std::string p;
        while (std::getline(ss, p, '|')) parts.push_back(p);
        if (parts.size() < 5) continue;
        Point pt;
        pt.world = parts[0];
        pt.name = parts[1];
        try {
            pt.x = std::stoi(parts[2]); pt.y = std::stoi(parts[3]); pt.z = std::stoi(parts[4]);
        } catch (...) { continue; }
        pt.death = parts.size() > 5 && parts[5] == "1";
        g_points.push_back(pt);
    }
}

void Waypoints::Save() {
    std::ofstream f(FilePath(), std::ios::trunc);
    if (!f) { LOG_WARN("Points de repere : impossible d'ecrire waypoints.txt"); return; }
    f << "# Points de repere Nexus : monde|nom|x|y|z|mort\n";
    for (const Point& p : g_points)
        f << Clean(p.world) << '|' << Clean(p.name) << '|' << p.x << '|' << p.y << '|' << p.z << '|' << (p.death ? 1 : 0) << '\n';
}

std::string Waypoints::CurrentWorld() {
    const Network::ServerInfo srv = Network::GetServer();
    if (!srv.active || srv.host.empty()) return "solo";
    return srv.host + ":" + std::to_string(srv.port);
}

std::vector<int> Waypoints::CurrentIndices() {
    std::vector<int> out;
    const std::string w = CurrentWorld();
    auto& all = All();
    for (int i = 0; i < (int)all.size(); ++i) if (all[i].world == w) out.push_back(i);
    return out;
}

int Waypoints::AddCurrent(const char* name, bool death) {
    int x, y, z;
    if (!FeetPos(x, y, z)) return -1;
    auto& all = All();
    Point p;
    p.world = CurrentWorld();
    p.x = x; p.y = y; p.z = z; p.death = death;
    if (death) {
        // Un seul point de mort par monde : on remplace l'ancien.
        for (int i = (int)all.size() - 1; i >= 0; --i)
            if (all[i].death && all[i].world == p.world) all.erase(all.begin() + i);
        p.name = "Point de mort";
    } else if (name && name[0]) {
        p.name = Clean(name);
    } else {
        int n = 1;
        for (const Point& q : all) if (q.world == p.world && !q.death) ++n;
        char buf[32]; snprintf(buf, sizeof(buf), "Rep\xC3\xA8re %d", n);
        p.name = buf;
    }
    all.push_back(p);
    Save();
    g_lastTick = GetTickCount64();
    g_lastName = p.name;
    LOG_INFO("Point de repere '%s' enregistre : %d %d %d (%s)", p.name.c_str(), x, y, z, p.world.c_str());
    return (int)all.size() - 1;
}

void Waypoints::Remove(int index) {
    auto& all = All();
    if (index < 0 || index >= (int)all.size()) return;
    all.erase(all.begin() + index);
    Settings& s = Config::GetSettings();
    s.waypointSelected = -1;   // les index ont bouge : on revient au plus proche
    Save();
}

void Waypoints::Update(bool menuOpen) {
    Settings& s = Config::GetSettings();
    static bool keyWas = false;
    static bool wasAlive = false;
    static int lastX = 0, lastY = 0, lastZ = 0;
    static bool haveLast = false;
    if (!s.waypointsEnabled) { keyWas = false; wasAlive = false; haveLast = false; return; }

    void* lp = Game::LocalPlayer();
    if (!lp) { keyWas = false; wasAlive = false; haveLast = false; return; }

    // Touche "enregistrer" : seulement en jeu, menu Nexus et chat fermes, fenetre du jeu active.
    const HWND game = InputHook::Window();
    const bool focused = game && GetForegroundWindow() == game;
    const bool down = s.waypointKey > 0 && (GetAsyncKeyState(s.waypointKey) & 0x8000) != 0;
    if (down && !keyWas && focused && !menuOpen && !ChatOverlay::IsChatOpen())
        AddCurrent(nullptr, false);
    keyWas = down;

    // Point de mort : la vie passe de > 0 a 0. On garde la derniere position connue vivante
    // (a la mort, la position peut deja etre celle de l'ecran de reapparition).
    float hp = 0.f, maxHp = 0.f;
    if (!Game::ReadHealth(lp, hp, maxHp)) return;
    if (hp > 0.f) {
        int x, y, z;
        if (FeetPos(x, y, z)) { lastX = x; lastY = y; lastZ = z; haveLast = true; }
        wasAlive = true;
    } else if (wasAlive) {
        wasAlive = false;
        if (s.waypointDeath && haveLast) {
            auto& all = All();
            const std::string w = CurrentWorld();
            for (int i = (int)all.size() - 1; i >= 0; --i)
                if (all[i].death && all[i].world == w) all.erase(all.begin() + i);
            Point p; p.world = w; p.name = "Point de mort"; p.death = true;
            p.x = lastX; p.y = lastY; p.z = lastZ;
            all.push_back(p);
            Save();
            g_lastTick = GetTickCount64();
            g_lastName = p.name;
            LOG_INFO("Point de mort enregistre : %d %d %d", lastX, lastY, lastZ);
        }
    }
}

unsigned long long Waypoints::LastAddedTick() { return g_lastTick; }
const std::string& Waypoints::LastAddedName() { return g_lastName; }
