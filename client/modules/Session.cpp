#include "Session.h"
#include "game/Game.h"
#include <windows.h>
#include <cmath>

namespace {
    unsigned long long g_start = 0;
    double g_distance = 0.0;
    int g_deaths = 0;
    unsigned long long g_deathTick = 0;
    int g_deathX = 0, g_deathY = 0, g_deathZ = 0;
    bool g_havePos = false;
    float g_px = 0.f, g_pz = 0.f;
    bool g_alive = false;
    int g_aliveX = 0, g_aliveY = 0, g_aliveZ = 0;
}

void Session::Update() {
    void* lp = Game::LocalPlayer();
    if (!lp) {
        g_start = 0; g_distance = 0.0; g_deaths = 0; g_havePos = false; g_alive = false;
        return;
    }
    if (!g_start) g_start = GetTickCount64();

    float ex, ey, ez, pitch, yaw;
    const bool havePos = Game::LocalPlayerCamera(ex, ey, ez, pitch, yaw);
    if (havePos) {
        if (g_havePos) {
            const float dx = ex - g_px, dz = ez - g_pz;
            const float d = std::sqrt(dx * dx + dz * dz);
            if (d < 10.f) g_distance += d;   // au-dela : teleportation / reapparition, ignoree
        }
        g_px = ex; g_pz = ez; g_havePos = true;
    }

    // Mort : la vie passe de > 0 a 0 (on garde la derniere position connue vivante).
    // 4 fois par seconde suffit (lire la vie parcourt tout le registre ECS du joueur).
    static unsigned long long s_hpAt = 0;
    const unsigned long long now = GetTickCount64();
    if (now - s_hpAt < 250) return;
    s_hpAt = now;
    float hp = 0.f, maxHp = 0.f;
    if (!Game::ReadHealth(lp, hp, maxHp)) return;
    if (hp > 0.f) {
        if (havePos) {
            g_aliveX = (int)std::floor(ex);
            g_aliveY = (int)std::floor(ey - 1.62f + 1e-3f);
            g_aliveZ = (int)std::floor(ez);
        }
        g_alive = true;
    } else if (g_alive) {
        g_alive = false;
        ++g_deaths;
        g_deathTick = GetTickCount64();
        g_deathX = g_aliveX; g_deathY = g_aliveY; g_deathZ = g_aliveZ;
    }
}

bool Session::Active() { return g_start != 0; }
double Session::Seconds() { return g_start ? (GetTickCount64() - g_start) / 1000.0 : 0.0; }
double Session::Distance() { return g_distance; }
int Session::Deaths() { return g_deaths; }
unsigned long long Session::LastDeathTick() { return g_deathTick; }
void Session::LastDeathPos(int& x, int& y, int& z) { x = g_deathX; y = g_deathY; z = g_deathZ; }
