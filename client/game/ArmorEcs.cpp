// Lecture d'items via le registre d'entites (sdk/BedrockEcs.h) + fonctions du jeu. Pas de __try ici (objets C++).
#include "sdk/BedrockEcs.h"
#include "ArmorEcs.h"
#include "core/Logger.h"
#include <cstdint>
#include <string>
#include <cstring>
#include <windows.h>

// Bornes de l'image du jeu (l'exe dans lequel la DLL est injectee).
bool nx::ecs::InGameImage(const void* p) {
    static uintptr_t base = 0, end = 0;
    if (!base) {
        const uintptr_t b = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(b + dos->e_lfanew);
        end = b + nt->OptionalHeader.SizeOfImage;
        base = b;
    }
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    return a >= base && a < end;
}

namespace {
    // Appel virtuel d'un objet du jeu, seulement si sa vtable et la fonction visee sont dans
    // le code du jeu. Un objet libere (changement de serveur, joueur detruit) a une vtable
    // ecrasee : on renvoie alors R{} au lieu de sauter n'importe ou.
    template<typename R, typename... A>
    R callV(void* self, int index, A... args) {
        if (!self || index < 0) return R{};
        auto vt = *reinterpret_cast<void***>(self);
        if (!nx::ecs::InGameImage(vt) || !nx::ecs::InGameImage(vt[index])) return R{};
        return reinterpret_cast<R(__fastcall*)(void*, A...)>(vt[index])(self, args...);
    }

    // Lit une std::string MSVC (layout : [buf16|ptr] , size@+0x10 , cap@+0x18).
    void readStdString(void* strAddr, char* out, size_t cap) {
        if (cap == 0) return;
        out[0] = '\0';
        if (!strAddr) return;
        char* base = reinterpret_cast<char*>(strAddr);
        const size_t size = *reinterpret_cast<size_t*>(base + 0x10);
        const size_t res  = *reinterpret_cast<size_t*>(base + 0x18);
        const char* chars = (res < 16) ? base : *reinterpret_cast<const char**>(base);
        if (!chars || size == 0 || size > 512) return;
        size_t n = size < cap - 1 ? size : cap - 1;
        std::memcpy(out, chars, n);
        out[n] = '\0';
        for (size_t i = 0; i < n; ++i) if (out[i] == '_') out[i] = ' ';   // joli : diamond_helmet -> diamond helmet
    }
}

bool Nexus_ReadItemCore(void* stack, const NxItemCfg* cfg, NxItemOut* out) {
    out->present = false; out->damage = 0; out->maxDamage = 0; out->count = 0; out->name[0] = '\0';
    if (!stack) return false;

    // Item present ? (ItemStackBase -> Item** -> Item*)
    void** itemPtr = *reinterpret_cast<void***>(reinterpret_cast<char*>(stack) + cfg->itemPtrOff);
    if (!itemPtr) return false;
    void* item = *itemPtr;
    if (!item) return false;
    out->present = true;

    out->count = *reinterpret_cast<uint8_t*>(reinterpret_cast<char*>(stack) + cfg->itemCountOff);

    if (cfg->getDamageFn && cfg->maxDmgVtIndex >= 0) {
        const short dmg = reinterpret_cast<short(__fastcall*)(void*)>(cfg->getDamageFn)(stack);
        const int mx = callV<int>(item, cfg->maxDmgVtIndex);
        if (mx > 0) { out->maxDamage = mx; out->damage = dmg < 0 ? 0 : (dmg > mx ? mx : dmg); }
    }
    return true;
}

void Nexus_ReadItemName(void* stack, const NxItemCfg* cfg, char* out, int cap) {
    if (cap > 0) out[0] = '\0';
    if (!stack || cap <= 0) return;
    // Lecture robuste : Item.id (std::string) -> ex. "diamond helmet".
    void** itemPtr = *reinterpret_cast<void***>(reinterpret_cast<char*>(stack) + cfg->itemPtrOff);
    if (!itemPtr) return;
    void* item = *itemPtr;
    if (!item) return;
    readStdString(reinterpret_cast<char*>(item) + cfg->itemIdStrOff, out, static_cast<size_t>(cap));
}

void* Nexus_GetArmorStack(void* localPlayer, int slot, int getItemIndex) {
    const nx::ecs::ContextView* ctx = nx::ecs::ContextOf(localPlayer);
    if (!ctx) return nullptr;
    auto* equip = static_cast<nx::ecs::EquipmentView*>(nx::ecs::FindComponent(*ctx, nx::ecs::kEquipmentHash));
    if (!equip || !equip->armor) return nullptr;
    return callV<void*, int>(equip->armor, getItemIndex, slot);
}

int Nexus_ListComponents(void* actor, unsigned int* hashes, void** ptrs, int maxN) {
    const nx::ecs::ContextView* ctx = nx::ecs::ContextOf(actor);
    if (!ctx || maxN <= 0) return 0;
    int n = 0;
    nx::ecs::ForEachComponent(*ctx, [&](std::uint32_t hash, void* data) {
        hashes[n] = hash;
        ptrs[n]   = data;
        return ++n < maxN;
    });
    return n;
}

// Tous les Actor* du registre client : pool "ActorOwner" (hash 0x85B93800 en 1.26.70),
// dont chaque element est un Actor* (8 octets). Lecture seule, aucun appel du jeu.
int Nexus_ListActors(void* localPlayer, unsigned int ownerHash, void** out, int maxN) {
    const nx::ecs::ContextView* ctx = nx::ecs::ContextOf(localPlayer);
    if (!ctx || !out || maxN <= 0) return 0;
    const nx::ecs::Pool* pool = nx::ecs::FindPool(*ctx, ownerHash);
    if (!pool) return 0;
    int n = 0;
    nx::ecs::ForEachInPool(*pool, [&](void* data) {
        if (void* actor = *static_cast<void* const*>(data)) out[n++] = actor;
        return n < maxN;
    });
    return n;
}

void* Nexus_GetHeldStack(void* localPlayer, const NxItemCfg* cfg) {
    if (!localPlayer) return nullptr;
    void* supplies = *reinterpret_cast<void**>(reinterpret_cast<char*>(localPlayer) + cfg->suppliesOff);
    if (!supplies) return nullptr;
    void* inv = *reinterpret_cast<void**>(reinterpret_cast<char*>(supplies) + cfg->invOff);
    if (!inv) return nullptr;
    const int sel = *reinterpret_cast<int*>(reinterpret_cast<char*>(supplies) + cfg->selSlotOff);
    if (sel < 0 || sel > 8) return nullptr;   // hotbar 0..8
    return callV<void*, int>(inv, cfg->getItemIndex, sel);
}

int Nexus_CountMatching(void* localPlayer, const NxItemCfg* cfg, void* refStack) {
    if (!localPlayer || !refStack) return 0;
    // Type de reference (Item*) de l'objet en main.
    void** rItemPtr = *reinterpret_cast<void***>(reinterpret_cast<char*>(refStack) + cfg->itemPtrOff);
    if (!rItemPtr) return 0;
    void* refItem = *rItemPtr;
    if (!refItem) return 0;

    void* supplies = *reinterpret_cast<void**>(reinterpret_cast<char*>(localPlayer) + cfg->suppliesOff);
    if (!supplies) return 0;
    void* inv = *reinterpret_cast<void**>(reinterpret_cast<char*>(supplies) + cfg->invOff);
    if (!inv) return 0;

    int total = 0;
    for (int slot = 0; slot < 36; ++slot) {       // inventaire joueur = 36 cases
        void* st = callV<void*, int>(inv, cfg->getItemIndex, slot);
        if (!st) continue;
        void** ip = *reinterpret_cast<void***>(reinterpret_cast<char*>(st) + cfg->itemPtrOff);
        if (!ip) continue;
        if (*ip != refItem) continue;             // meme type d'item
        total += *reinterpret_cast<uint8_t*>(reinterpret_cast<char*>(st) + cfg->itemCountOff);
    }
    return total;
}

int Nexus_CountByIds(void* localPlayer, const NxItemCfg* cfg, const char* const* ids, int n, int* counts) {
    for (int i = 0; i < n; ++i) counts[i] = 0;
    if (!localPlayer) return 0;
    void* supplies = *reinterpret_cast<void**>(reinterpret_cast<char*>(localPlayer) + cfg->suppliesOff);
    if (!supplies) return 0;
    void* inv = *reinterpret_cast<void**>(reinterpret_cast<char*>(supplies) + cfg->invOff);
    if (!inv) return 0;
    int found = 0;
    char id[64];
    for (int slot = 0; slot < 36; ++slot) {
        void* st = callV<void*, int>(inv, cfg->getItemIndex, slot);
        if (!st) continue;
        void** ip = *reinterpret_cast<void***>(reinterpret_cast<char*>(st) + cfg->itemPtrOff);
        if (!ip || !*ip) continue;
        const int cnt = *reinterpret_cast<uint8_t*>(reinterpret_cast<char*>(st) + cfg->itemCountOff);
        if (cnt <= 0) continue;
        readStdString(reinterpret_cast<char*>(*ip) + cfg->itemIdStrOff, id, sizeof(id));
        // "minecraft:ender pearl" -> "ender pearl"
        const char* bare = id;
        if (const char* c = std::strchr(id, ':')) bare = c + 1;
        for (int i = 0; i < n; ++i) {
            if (ids[i] && std::strcmp(bare, ids[i]) == 0) { counts[i] += cnt; ++found; }
        }
    }
    return found;
}
