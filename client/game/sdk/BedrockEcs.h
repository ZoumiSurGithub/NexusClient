#pragma once
// =============================================================================
//  BedrockEcs : acces en LECTURE SEULE au registre d'entites de Minecraft Bedrock.
//  Ecrit pour Nexus.
//
//  Bedrock range les composants de ses entites dans un registre EnTT (bibliotheque
//  MIT, vendorisee dans third_party/entt). Pour relire ce registre depuis la DLL, il
//  suffit que NOTRE instanciation d'EnTT ait la meme forme en memoire que celle du jeu :
//    - identifiant d'entite sur 32 bits : 18 bits d'index + 14 bits de version ;
//    - pages du tableau "sparse" de 2048 entrees.
//  On ne declare AUCUN type de composant : chaque pool est retrouve par son hash
//  (l'identifiant de type que Bedrock lui donne) et lu de facon generique, via
//  l'interface commune des pools. Les tailles de page des composants n'ont donc
//  pas besoin d'etre connues.
// =============================================================================
#include <cstddef>
#include <cstdint>
#ifdef _MSC_VER
#pragma warning(push, 0)        // EnTT est bruyant sous /W4
#endif
#include <entt/entt.hpp>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace nx::ecs {

// Identifiant d'entite tel que Bedrock le stocke (32 bits opaques).
enum class Handle : std::uint32_t {};

// Decoupage des 32 bits : sert uniquement a specialiser entt_traits.
struct HandleBits {
    using value_type   = Handle;
    using entity_type  = std::uint32_t;
    using version_type = std::uint16_t;
    static constexpr entity_type entity_mask  = (1u << 18) - 1u;   // index
    static constexpr entity_type version_mask = (1u << 14) - 1u;   // version
};

} // namespace nx::ecs

template<>
struct entt::entt_traits<nx::ecs::Handle> : entt::basic_entt_traits<nx::ecs::HandleBits> {
    static constexpr std::size_t page_size = 2048;    // pages "sparse" de Bedrock
};

namespace nx::ecs {

using Registry = entt::basic_registry<Handle>;
using Pool     = entt::basic_sparse_set<Handle>;

// En-tete "contexte d'entite" place dans chaque Actor (a Actor + kContextOffset).
// Seuls les champs lus sont decrits ; les references du jeu sont des pointeurs.
struct ContextView {
    void*     ownerRegistry;   // +0x00 : objet registre de Bedrock (non utilise)
    Registry* registry;        // +0x08 : registre EnTT des composants
    Handle    entity;          // +0x10 : identifiant de l'entite
};
static_assert(offsetof(ContextView, registry) == 0x08, "layout ContextView");
static_assert(offsetof(ContextView, entity)   == 0x10, "layout ContextView");

constexpr std::ptrdiff_t kContextOffset = 0x8;

// true si 'p' pointe dans l'image de Minecraft.Windows.exe (defini dans ArmorEcs.cpp).
bool InGameImage(const void* p);

// Un pool du jeu est-il encore vivant ? pool.value() appelle la virtuelle get_at du JEU
// (1re entree de la vtable). Pendant un changement de serveur (debut de partie BR, retour au
// lobby) le jeu detruit les pools sur son fil pendant que l'on lit sur le fil de rendu : la
// vtable d'un pool libere est ecrasee par le tas, et l'appel sautait n'importe ou dans le jeu
// (crash Minecraft.Windows.exe +0xA3C1A0, impossible a rattraper). On verifie donc que la
// vtable ET la fonction appelee sont bien dans le code du jeu avant d'appeler.
inline bool PoolLooksAlive(const Pool& pool) {
    void* const* vt = *reinterpret_cast<void* const* const*>(&pool);
    return InGameImage(vt) && InGameImage(vt[0]);
}

inline const ContextView* ContextOf(void* actor) {
    if (!actor) return nullptr;
    auto* ctx = reinterpret_cast<const ContextView*>(static_cast<char*>(actor) + kContextOffset);
    return ctx->registry ? ctx : nullptr;
}

// Pool dont le hash de type vaut 'typeHash', ou nullptr.
inline const Pool* FindPool(const ContextView& ctx, std::uint32_t typeHash) {
    const Registry& reg = *ctx.registry;
    const Pool* pool = reg.storage(static_cast<entt::id_type>(typeHash));
    return pool && PoolLooksAlive(*pool) ? pool : nullptr;
}

// Donnees du composant 'typeHash' de l'entite du contexte, ou nullptr si absent.
inline void* FindComponent(const ContextView& ctx, std::uint32_t typeHash) {
    const Pool* pool = FindPool(ctx, typeHash);
    if (!pool || !pool->contains(ctx.entity)) return nullptr;
    return const_cast<void*>(pool->value(ctx.entity));
}

// Appelle fn(hash, donnees) pour chaque composant present sur l'entite.
// fn renvoie false pour arreter le parcours.
template<typename Fn>
void ForEachComponent(const ContextView& ctx, Fn&& fn) {
    const Registry& reg = *ctx.registry;
    for (auto&& [id, pool] : reg.storage()) {
        if (!PoolLooksAlive(pool)) continue;
        if (!pool.contains(ctx.entity)) continue;
        const void* data = pool.value(ctx.entity);
        if (!data) continue;
        if (!fn(static_cast<std::uint32_t>(id), const_cast<void*>(data))) return;
    }
}

// Appelle fn(donnees) pour chaque entite vivante du pool (les trous laisses par
// les suppressions "sur place" sont ignores). fn renvoie false pour arreter.
template<typename Fn>
void ForEachInPool(const Pool& pool, Fn&& fn) {
    if (!PoolLooksAlive(pool)) return;
    for (auto it = pool.begin(); it != pool.end(); ++it) {
        const Handle h = *it;
        if (!pool.contains(h)) continue;
        const void* data = pool.value(h);
        if (data && !fn(const_cast<void*>(data))) return;
    }
}

// Hash de type du composant d'equipement (mains + armure) sur 1.26.x.
constexpr std::uint32_t kEquipmentHash = 0xB06141A9u;

// Contenu utile du composant d'equipement : deux pointeurs de conteneurs.
struct EquipmentView {
    void* hands;    // +0x00 : conteneur des mains
    void* armor;    // +0x08 : conteneur des 4 pieces d'armure
};

} // namespace nx::ecs
