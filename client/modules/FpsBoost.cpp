#include "FpsBoost.h"
#include "core/Config.h"
#include "core/GameOptions.h"
#include "core/Logger.h"

#include <windows.h>

namespace {
    DWORD g_origPriority = 0;
    bool  g_applied = false;       // priorite / economie d'energie actuellement modifiees
    bool  g_gameApplied = false;
    int   g_optionsFiles = 0;

    // Windows 10 1709+ : empeche Windows de brider le processus (EcoQoS / "power throttling"),
    // surtout sur portable. Sans effet (et sans erreur) sur les versions qui ne le gerent pas.
    void SetPowerThrottling(bool allowThrottling) {
        PROCESS_POWER_THROTTLING_STATE st{};
        st.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        st.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
        st.StateMask = 0;   // 0 = bridage desactive pour ce processus
        if (allowThrottling) st.ControlMask = 0;   // rend la main a Windows
        SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &st, sizeof(st));
    }

    void Apply(bool on) {
        if (on == g_applied) return;
        g_applied = on;
        if (on) {
            SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
            SetPowerThrottling(false);
            LOG_INFO("Boost FPS : priorite au-dessus de la normale, economie d'energie desactivee");
        } else {
            if (g_origPriority) SetPriorityClass(GetCurrentProcess(), g_origPriority);
            SetPowerThrottling(true);
            LOG_INFO("Boost FPS : priorite d'origine remise");
        }
    }
}

void FpsBoost::Init() {
    g_origPriority = GetPriorityClass(GetCurrentProcess());
    if (g_origPriority == 0) g_origPriority = NORMAL_PRIORITY_CLASS;
    const auto files = GameOptions::FindOptionsFiles();
    g_optionsFiles = static_cast<int>(files.size());
    for (const auto& f : files) if (GameOptions::IsApplied(f)) { g_gameApplied = true; break; }
    LOG_INFO("Boost FPS : %d options.txt trouve(s), boost %s dans le jeu",
             g_optionsFiles, g_gameApplied ? "deja applique" : "non applique");
}

void FpsBoost::Shutdown() { Apply(false); }

void FpsBoost::Tick() {
    const auto& s = Config::GetSettings();
    // Si le joueur a deja mis Minecraft plus haut (Haute, Temps reel), on n'y touche pas.
    const bool higherAlready = g_origPriority == HIGH_PRIORITY_CLASS || g_origPriority == REALTIME_PRIORITY_CLASS;
    Apply(s.fpsBoost.enabled && s.fpsBoostPriority && !higherAlready);
}

bool FpsBoost::Active()      { return Config::GetSettings().fpsBoost.enabled; }
bool FpsBoost::ReducedFx()   { return Active(); }
bool FpsBoost::GameApplied() { return g_gameApplied; }
int  FpsBoost::OptionsFiles(){ return g_optionsFiles; }
