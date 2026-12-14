#include "Cooldowns.h"
#include "ChatOverlay.h"
#include "hooks/InputHook.h"
#include <windows.h>
#include <cstring>
#include <cctype>
#include <string>

namespace {
    enum class Trigger { Consumed, UsePress, AttackPress };

    // Durees de Bedrock (minecraft.wiki, « Use cooldown ») : 20 ticks = 1 s.
    struct ItemDef { const char* id; const char* name; float seconds; Trigger trig; };
    const ItemDef kItems[] = {
        { "ender pearl",    "Perle de l'Ender",      1.00f, Trigger::Consumed },
        { "wind charge",    "Charge de vent",        0.50f, Trigger::Consumed },
        { "chorus fruit",   "Fruit de chorus",       1.00f, Trigger::Consumed },
        { "goat horn",      "Corne de ch\xC3\xA8vre", 7.00f, Trigger::UsePress },
        { "snowball",       "Boule de neige",        0.20f, Trigger::Consumed },
        { "ice bomb",       "Bombe de glace",        1.00f, Trigger::Consumed },
        { "wooden spear",   "Lance en bois",         0.65f, Trigger::AttackPress },
        { "stone spear",    "Lance en pierre",       0.75f, Trigger::AttackPress },
        { "copper spear",   "Lance en cuivre",       0.85f, Trigger::AttackPress },
        { "golden spear",   "Lance en or",           0.95f, Trigger::AttackPress },
        { "iron spear",     "Lance en fer",          0.95f, Trigger::AttackPress },
        { "diamond spear",  "Lance en diamant",      1.05f, Trigger::AttackPress },
        { "netherite spear","Lance en netherite",    1.15f, Trigger::AttackPress },
    };
    constexpr int kCount = sizeof(kItems) / sizeof(kItems[0]);
    // Oeufs (normal, bleu, marron) : traites a part (suffixe "egg", sauf oeufs d'apparition).
    const ItemDef kEgg = { "egg", "\xC5\x92uf", 0.20f, Trigger::Consumed };

    // Fin de recharge par objet (GetTickCount64, 0 = pret). Index kCount = oeufs (groupe commun).
    unsigned long long g_until[kCount + 1] = {};
    int g_heldIdx = -1, g_heldCount = -1;
    int g_lastCount = -1;
    unsigned long long g_lastUseDown = 0;   // dernier instant ou le clic droit etait enfonce

    const ItemDef& Def(int i) { return i == kCount ? kEgg : kItems[i]; }

    // L'id peut etre "ender pearl", "minecraft:ender_pearl"... -> on normalise.
    std::string Normalize(const char* id) {
        std::string s = id ? id : "";
        if (auto p = s.find(':'); p != std::string::npos) s.erase(0, p + 1);
        for (char& c : s) c = c == '_' ? ' ' : (char)std::tolower((unsigned char)c);
        return s;
    }

    int Find(const char* id) {
        const std::string s = Normalize(id);
        if (s.empty()) return -1;
        for (int i = 0; i < kCount; ++i) if (s == kItems[i].id) return i;
        const size_t n = s.size();
        if (n >= 3 && s.compare(n - 3, 3, "egg") == 0 && s.find("spawn") == std::string::npos) return kCount;
        return -1;
    }

    void Start(int i, unsigned long long now) {
        g_until[i] = now + (unsigned long long)(Def(i).seconds * 1000.f + 0.5f);
    }
}

void Cooldowns::Reset() {
    for (auto& u : g_until) u = 0;
    g_heldIdx = -1; g_heldCount = -1; g_lastCount = -1; g_lastUseDown = 0;
}

void Cooldowns::Update(const char* heldId, bool heldPresent, int heldCount, bool inputBlocked) {
    const unsigned long long now = GetTickCount64();
    const int idx = heldPresent ? Find(heldId) : -1;

    // Clics : seulement quand le jeu a la souris (pas d'inventaire, de chat, de menu).
    const HWND game = InputHook::Window();
    const bool live = !inputBlocked && game && GetForegroundWindow() == game && ChatOverlay::GameHasMouse();
    const bool swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    const bool useDown = live && (GetAsyncKeyState(swap ? VK_LBUTTON : VK_RBUTTON) & 0x8000) != 0;
    const bool atkDown = live && (GetAsyncKeyState(swap ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
    static bool useWas = false, atkWas = false;
    const bool usePress = useDown && !useWas, atkPress = atkDown && !atkWas;
    useWas = useDown; atkWas = atkDown;
    if (useDown) g_lastUseDown = now;

    if (idx != g_heldIdx) {
        // Autre objet en main : on repart du nombre actuel (pas de faux declenchement).
        g_heldIdx = idx;
        g_lastCount = heldCount;
    } else if (idx >= 0) {
        const ItemDef& d = Def(idx);
        const bool ready = now >= g_until[idx];
        switch (d.trig) {
        case Trigger::Consumed:
            // Un exemplaire en moins pendant (ou juste apres) un clic droit = objet utilise.
            if (g_lastCount > 0 && heldCount == g_lastCount - 1 && now - g_lastUseDown < 600) Start(idx, now);
            break;
        case Trigger::UsePress:
            if (usePress && ready) Start(idx, now);
            break;
        case Trigger::AttackPress:
            if (atkPress && ready) Start(idx, now);
            break;
        }
        g_lastCount = heldCount;
    }
    g_heldCount = heldCount;
}

int Cooldowns::List(Active* out, int maxN) {
    const unsigned long long now = GetTickCount64();
    int n = 0;
    for (int i = 0; i <= kCount && n < maxN; ++i) {
        if (now >= g_until[i]) continue;
        const ItemDef& d = Def(i);
        out[n++] = { d.name, (float)(g_until[i] - now) / 1000.f, d.seconds, i == g_heldIdx ? g_heldCount : -1 };
    }
    return n;
}

const char* Cooldowns::HeldName() { return g_heldIdx >= 0 ? Def(g_heldIdx).name : nullptr; }
int Cooldowns::HeldCount() { return g_heldIdx >= 0 ? g_heldCount : -1; }
