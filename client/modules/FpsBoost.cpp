#include "FpsBoost.h"
#include "core/Config.h"
#include "core/GameOptions.h"
#include "core/Logger.h"

#include <windows.h>
#include <atomic>
#include <thread>

namespace {
    DWORD g_origPriority = 0;
    bool  g_applied = false;       // priorite / economie d'energie actuellement modifiees
    bool  g_gameApplied = false;
    int   g_optionsFiles = 0;

    // Ecriture d'options.txt depuis le jeu : en arriere-plan (fichier), une a la fois, et
    // seulement une fois le reglage stable 1 s (pas a chaque cran d'un slider).
    std::atomic<bool> g_writing{ false };
    GameOptions::BoostChoices g_synced;      // derniers choix ecrits dans options.txt
    GameOptions::BoostChoices g_pending;
    ULONGLONG g_pendingSince = 0;
    bool g_syncedValid = false;
    bool g_initialWrite = false;             // ecriture "prochain lancement" a faire apres le chargement
    ULONGLONG g_injectedAt = 0;
    // Pack "Nexus Reticule" (reticule du jeu masque) : etat au demarrage et dernier etat ecrit.
    bool g_crossAtLaunch = false;
    bool g_crossSynced = false;
    std::atomic<bool> g_crossWriting{ false };
    // Minecraft charge le profil du joueur (et options.txt) pendant ses premieres dizaines de
    // secondes. Remplacer options.txt a ce moment-la lui fait parfois remettre les touches et le
    // mode graphique par defaut (bug MCPE-235907) : on n'y touche pas avant ce delai.
    constexpr ULONGLONG kLoadGraceMs = 90000;

    void WriteAsync(const GameOptions::BoostChoices& c) {
        if (g_writing.exchange(true)) return;
        g_synced = c; g_syncedValid = true;
        std::thread([c] {
            // Boost coupe en jeu : on remet les valeurs d'origine mais on garde la sauvegarde,
            // au cas ou Minecraft reecrirait ses valeurs boostees en se fermant (le launcher
            // refera la restauration au prochain lancement).
            const auto r = GameOptions::SyncAll(c, /*keepBackup=*/!c.enabled);
            if (r.failed) LOG_WARN("Boost FPS : %d options.txt non modifiable(s)", r.failed);
            else if (r.changed) LOG_INFO("Boost FPS : %d reglage(s) du jeu ecrit(s) dans options.txt", r.changed);
            g_writing.store(false);
        }).detach();
    }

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
    // Le jeu a-t-il demarre avec le boost ? On regarde options.txt AVANT d'y ecrire quoi que
    // ce soit : s'il contient deja les valeurs voulues, c'est ce que Minecraft a charge.
    const auto& c = Config::GetSettings().fpsBoost;
    const auto desired = GameOptions::DesiredValues(c);
    const auto files = GameOptions::FindOptionsFiles();
    g_optionsFiles = static_cast<int>(files.size());
    for (const auto& f : files) if (GameOptions::Matches(f, desired)) { g_gameApplied = true; break; }
    LOG_INFO("Boost FPS : %d options.txt trouve(s), boost %s au lancement du jeu",
             g_optionsFiles, g_gameApplied ? "actif" : "inactif");
    // Prepare options.txt pour le prochain lancement de Minecraft (avec ou sans le launcher),
    // mais seulement une fois le jeu charge (voir kLoadGraceMs) : fait par Tick().
    g_injectedAt = GetTickCount64();
    g_crossAtLaunch = g_crossSynced = GameOptions::AnyCrosshairPackListed();
    g_initialWrite = c.enabled && g_optionsFiles > 0 && !g_gameApplied;
    g_synced = c; g_syncedValid = true;
}

void FpsBoost::Shutdown() {
    Apply(false);
    for (int i = 0; i < 40 && (g_writing.load() || g_crossWriting.load()); ++i) Sleep(50);   // laisse finir une ecriture en cours
}

void FpsBoost::Tick() {
    const auto& s = Config::GetSettings();
    // Si le joueur a deja mis Minecraft plus haut (Haute, Temps reel), on n'y touche pas.
    const bool higherAlready = g_origPriority == HIGH_PRIORITY_CLASS || g_origPriority == REALTIME_PRIORITY_CLASS;
    Apply(s.fpsBoost.enabled && s.fpsBoostPriority && !higherAlready);

    // Reglages du jeu changes dans le menu -> options.txt mis a jour (apres 1 s de stabilite).
    if (g_optionsFiles == 0 || !g_syncedValid) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_injectedAt < kLoadGraceMs) return;          // jeu encore en chargement

    // Reticule Nexus active/coupe : pack qui masque le reticule du jeu pret pour le prochain lancement.
    const bool crossWanted = s.crosshairEnabled && s.crosshairHideVanilla;
    if (crossWanted != g_crossSynced && !g_crossWriting.exchange(true)) {
        g_crossSynced = crossWanted;
        std::thread([crossWanted] {
            if (GameOptions::SyncCrosshairAll(crossWanted)) LOG_WARN("Reticule : pack Nexus Reticule non modifiable");
            else LOG_INFO("Reticule : reticule du jeu %s au prochain lancement", crossWanted ? "masque" : "remis");
            g_crossWriting.store(false);
        }).detach();
    }
    if (g_initialWrite) {
        g_initialWrite = false;
        if (s.fpsBoost.enabled) { WriteAsync(s.fpsBoost); return; }
    }
    if (s.fpsBoost != g_pending) { g_pending = s.fpsBoost; g_pendingSince = now; }
    if (g_pending != g_synced && now - g_pendingSince >= 1000) WriteAsync(g_pending);
}

bool FpsBoost::Active()      { return Config::GetSettings().fpsBoost.enabled; }
bool FpsBoost::ReducedFx()   { return Active(); }
bool FpsBoost::GameApplied() { return g_gameApplied; }
bool FpsBoost::PendingRestart() {
    const auto& c = Config::GetSettings().fpsBoost;
    return g_optionsFiles > 0 && (c.enabled != g_gameApplied || (c.enabled && c != g_synced));
}
int  FpsBoost::OptionsFiles(){ return g_optionsFiles; }
bool FpsBoost::CrosshairHiddenAtLaunch() { return g_crossAtLaunch; }
