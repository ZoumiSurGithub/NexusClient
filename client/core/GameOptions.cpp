#include "GameOptions.h"

#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace fs = std::filesystem;

namespace {
    // Fichier texte -> lignes (sans fin de ligne). crlf = le fichier utilisait \r\n.
    bool ReadLines(const fs::path& p, std::vector<std::string>& lines, bool& crlf) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return false;
        std::stringstream ss; ss << in.rdbuf();
        const std::string text = ss.str();
        crlf = text.find("\r\n") != std::string::npos;
        lines.clear();
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(start, end - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(std::move(line));
            start = end + 1;
        }
        return true;
    }

    // Ecrit via un fichier temporaire puis remplace : jamais d'options.txt a moitie ecrit.
    bool WriteLines(const fs::path& p, const std::vector<std::string>& lines, bool crlf) {
        const fs::path tmp = p.string() + ".nexus-tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            for (const auto& l : lines) { out << l << (crlf ? "\r\n" : "\n"); }
            if (!out) return false;
        }
        std::error_code ec;
        fs::rename(tmp, p, ec);
        if (ec) { fs::remove(tmp, ec); return false; }
        return true;
    }

    // "cle:valeur" -> cle / valeur. false si la ligne n'a pas de ':'.
    bool SplitKv(const std::string& line, std::string& k, std::string& v) {
        const size_t c = line.find(':');
        if (c == std::string::npos || c == 0) return false;
        k = line.substr(0, c); v = line.substr(c + 1);
        return true;
    }

    // Valeur a ecrire pour une cle : "<=N" = plafond applique a la valeur d'origine.
    std::string Target(const std::string& want, const std::string& original) {
        if (want.rfind("<=", 0) != 0) return want;
        const std::string cap = want.substr(2);
        try {
            if (std::stod(original) <= std::stod(cap)) return original;
        } catch (...) {}
        return cap;
    }

    fs::path BackupPath(const fs::path& optionsTxt) { return optionsTxt.string() + ".nexus-boost"; }

    std::map<std::string, std::string> ReadBackup(const fs::path& b) {
        std::map<std::string, std::string> m;
        std::vector<std::string> lines; bool crlf = false;
        if (!ReadLines(b, lines, crlf)) return m;
        for (const auto& l : lines) { std::string k, v; if (SplitKv(l, k, v)) m[k] = v; }
        return m;
    }
}

std::vector<std::pair<std::string, std::string>> GameOptions::DesiredValues(const BoostChoices& c) {
    std::vector<std::pair<std::string, std::string>> d;
    if (!c.enabled) return d;
    d.push_back({ "gfx_multithreaded_renderer", "1" });   // rendu multi-coeur (deja actif le plus souvent)
    if (c.simpleGraphics) {
        d.push_back({ "graphics_mode", "0" });            // 0 Simple, 1 Fancy, 2 Eclatants, 3 Ray tracing
        d.push_back({ "gfx_fancygraphics", "0" });        // anciennes versions (avant graphics_mode)
    }
    if (c.particles)      d.push_back({ "gfx_particleviewdistance", "0" });
    if (c.animations) {
        d.push_back({ "screen_animations", "0" });
        d.push_back({ "game_tips_animation_enabled", "0" });
        d.push_back({ "gfx_viewbobbing", "0" });
    }
    if (c.clouds)         d.push_back({ "gfx_toggleclouds", "0" });
    if (c.fancySky)       d.push_back({ "gfx_fancyskies", "0" });
    if (c.leaves)         d.push_back({ "gfx_transparentleaves", "0" });
    if (c.smoothLighting) d.push_back({ "gfx_smoothlighting", "0" });
    if (c.waterParticles) d.push_back({ "gfx_bubble_particles", "0" });
    if (c.antialiasing)   d.push_back({ "gfx_msaa", "1" });   // 1 echantillon = pas d'anticrenelage
    if (c.vsync) {
        d.push_back({ "gfx_vsync", "0" });
        d.push_back({ "gfx_max_framerate", "0" });        // 0 = pas de limite
    }
    if (c.vibrantLight) {
        // Reglages propres aux Graphismes eclatants (sans effet en Fancy). Plafonds : jamais plus
        // haut que le choix du joueur. 0 = le plus bas ; 1 = bas.
        d.push_back({ "shadow_quality", "<=1" });
        d.push_back({ "point_light_shadow_quality", "<=1" });
        d.push_back({ "volumetric_fog_quality", "<=1" });
        d.push_back({ "reflections_quality", "<=0" });   // reflets du soleil sur l'eau coupes
    }
    if (c.renderDistance > 0)                              // gfx_viewdistance est en blocs (16 par chunk)
        d.push_back({ "gfx_viewdistance", "<=" + std::to_string(c.renderDistance * 16) });
    return d;
}

int GameOptions::SyncFile(const fs::path& optionsTxt,
                          const std::vector<std::pair<std::string, std::string>>& desired, bool keepBackup) {
    std::vector<std::string> lines; bool crlf = true;
    if (!ReadLines(optionsTxt, lines, crlf)) return -1;

    const fs::path bpath = BackupPath(optionsTxt);
    std::map<std::string, std::string> backup = ReadBackup(bpath);
    std::map<std::string, std::string> want(desired.begin(), desired.end());

    int changed = 0;
    for (auto& line : lines) {
        std::string k, v;
        if (!SplitKv(line, k, v)) continue;
        auto w = want.find(k);
        if (w != want.end()) {
            // Cle a booster : on garde la valeur d'origine une seule fois (pas la valeur boostee).
            if (!backup.count(k)) backup[k] = v;
            const std::string t = Target(w->second, backup[k]);
            if (v != t) { line = k + ":" + t; ++changed; }
        } else {
            // Cle boostee auparavant mais plus voulue : remettre la valeur d'origine.
            auto b = backup.find(k);
            if (b != backup.end()) {
                if (v != b->second) { line = k + ":" + b->second; ++changed; }
                if (!keepBackup) backup.erase(b);
            }
        }
    }
    // Les cles sauvegardees qui ne sont plus dans le fichier n'ont plus rien a restaurer.
    for (auto it = backup.begin(); it != backup.end();) {
        bool present = false;
        for (const auto& line : lines) {
            std::string k, v;
            if (SplitKv(line, k, v) && k == it->first) { present = true; break; }
        }
        it = present ? std::next(it) : backup.erase(it);
    }

    // Sauvegarde d'abord : si l'ecriture d'options.txt echoue ensuite, on sait toujours restaurer.
    std::error_code ec;
    if (backup.empty()) {
        if (changed && !WriteLines(optionsTxt, lines, crlf)) return -1;
        fs::remove(bpath, ec);
    } else {
        std::vector<std::string> bl;
        for (const auto& [k, v] : backup) bl.push_back(k + ":" + v);
        if (!WriteLines(bpath, bl, crlf)) return -1;
        if (changed && !WriteLines(optionsTxt, lines, crlf)) return -1;
    }
    return changed;
}

// ---- Pack de ressources "Nexus Boost FPS" ----------------------------------------------
// - Particules vanilla decoratives redefinies sans aucune particule (feuilles qui tombent, fumees,
//   gouttes, lucioles, pluie, flammes de torche, portails...). Les particules utiles au jeu (coups
//   critiques, totem, potions, colonnes de bulles, perles de l'Ender) sont gardees.
// - Textures animees figees sur leur 1re image (eau, lave, feu, magma, algues, portail, lanternes...)
//   via flipbook_textures.json. Les colonnes de bulles gardent leur animation (info utile).
// - Graphismes eclatants : eau sans caustiques (reflets lumineux animes) ni vagues (water/water.json).
// Aucun fichier Mojang n'est copie : tout est genere ici.
namespace {
    constexpr const char* kPackUuid   = "6e3f2a51-9b7c-4d0e-8a1f-3c5b7d9e2f40";
    constexpr const char* kModuleUuid = "b2d4f6a8-1c3e-4f5a-9b7d-0e2c4a6f8d13";
    constexpr const char* kPackDir    = "NexusFpsBoost";
    const char* const kQuietParticles[] = {
        "minecraft:campfire_smoke_particle", "minecraft:campfire_tall_smoke_particle",
        "minecraft:biome_tinted_leaves_particle", "minecraft:cherry_leaves_particle",
        "minecraft:pale_oak_leaves_particle", "minecraft:orange_poplar_leaves_particle",
        "minecraft:red_poplar_leaves_particle", "minecraft:yellow_poplar_leaves_particle",
        "minecraft:rain_splash_particle", "minecraft:firefly_particle",
        "minecraft:spore_blossom_ambient_particle", "minecraft:spore_blossom_shower_particle",
        "minecraft:mycelium_dust_particle", "minecraft:falling_border_dust_particle",
        "minecraft:rising_border_dust_particle", "minecraft:stalactite_lava_drip_particle",
        "minecraft:stalactite_water_drip_particle", "minecraft:water_drip_particle",
        "minecraft:lava_drip_particle", "minecraft:honey_drip_particle", "minecraft:nectar_drip_particle",
        "minecraft:underwater_torch_particle", "minecraft:basic_smoke_particle",
        "minecraft:obsidian_tear_particle", "minecraft:redstone_wire_dust_particle",
        "minecraft:redstone_torch_dust_particle", "minecraft:redstone_ore_dust_particle",
        "minecraft:redstone_repeater_dust_particle", "minecraft:lava_particle",
        "minecraft:water_wake_particle", "minecraft:water_splash_particle",
        "minecraft:basic_bubble_particle", "minecraft:portal_east_west", "minecraft:portal_north_south",
        "minecraft:enchanting_table_particle", "minecraft:conduit_particle", "minecraft:endrod",
        "minecraft:end_chest", "minecraft:glow_particle", "minecraft:wax_particle",
        "minecraft:electric_spark_particle", "minecraft:sculk_charge_particle",
        "minecraft:sculk_charge_pop_particle", "minecraft:small_flame_particle",
        "minecraft:candle_flame_particle", "minecraft:water_evaporation_actor_emitter",
    };

    // Textures animees a figer : { flipbook_texture, atlas_tile, replicate (0 = absent) }.
    struct Flipbook { const char* texture; const char* tile; int replicate; };
    const Flipbook kFrozenTextures[] = {
        { "textures/blocks/water_still_grey", "still_water_grey", 0 },
        { "textures/blocks/water_flow_grey", "flowing_water_grey", 2 },
        { "textures/blocks/cauldron_water", "cauldron_water", 0 },
        { "textures/blocks/lava_still", "still_lava", 0 },
        { "textures/blocks/lava_flow", "flowing_lava", 2 },
        { "textures/blocks/magma", "magma", 0 },
        { "textures/blocks/fire_0", "fire_0", 0 },
        { "textures/blocks/fire_1", "fire_1", 0 },
        { "textures/blocks/soul_fire_0", "soul_fire_0", 0 },
        { "textures/blocks/soul_fire_1", "soul_fire_1", 0 },
        { "textures/blocks/campfire", "campfire_fire", 0 },
        { "textures/blocks/campfire_log_lit", "campfire_log_lit", 0 },
        { "textures/blocks/soul_campfire", "soul_campfire_fire", 0 },
        { "textures/blocks/soul_campfire_log_lit", "soul_campfire_log_lit", 0 },
        { "textures/blocks/portal", "portal", 0 },
        { "textures/blocks/sea_lantern", "sea_lantern", 0 },
        { "textures/blocks/prismarine_rough", "prismarine", 0 },
        { "textures/blocks/kelp_a", "kelp_a", 0 },
        { "textures/blocks/kelp_b", "kelp_b", 0 },
        { "textures/blocks/kelp_c", "kelp_c", 0 },
        { "textures/blocks/kelp_d", "kelp_d", 0 },
        { "textures/blocks/kelp_top", "kelp_top", 0 },
        { "textures/blocks/kelp_top_bulb", "kelp_top_bulb", 0 },
        { "textures/blocks/seagrass", "seagrass_short", 0 },
        { "textures/blocks/seagrass_doubletall_bottom_a", "seagrass_tall_bot_a", 0 },
        { "textures/blocks/seagrass_doubletall_bottom_b", "seagrass_tall_bot_b", 0 },
        { "textures/blocks/seagrass_doubletall_top_a", "seagrass_tall_top_a", 0 },
        { "textures/blocks/seagrass_doubletall_top_b", "seagrass_tall_top_b", 0 },
        { "textures/blocks/lantern", "lantern", 0 },
        { "textures/blocks/soul_lantern", "soul_lantern", 0 },
        { "textures/blocks/copper_lantern", "copper_lantern", 0 },
        { "textures/blocks/exposed_copper_lantern", "exposed_copper_lantern", 0 },
        { "textures/blocks/weathered_copper_lantern", "weathered_copper_lantern", 0 },
        { "textures/blocks/oxidized_copper_lantern", "oxidized_copper_lantern", 0 },
        { "textures/blocks/blast_furnace_front_on", "blast_furnace_front_on", 0 },
        { "textures/blocks/smoker_front_on", "smoker_front_on", 0 },
        { "textures/blocks/stonecutter2_saw", "stonecutter2_saw", 0 },
        { "textures/blocks/huge_fungus/crimson_log_side", "crimson_log_side", 0 },
        { "textures/blocks/huge_fungus/warped_stem_side", "warped_stem_side", 0 },
        { "textures/blocks/sculk", "sculk", 0 },
        { "textures/blocks/sculk_vein", "sculk_vein", 0 },
    };

    // Reglages de l'eau des Graphismes eclatants : caustiques et vagues coupees, couleurs par defaut.
    std::string WaterJson() {
        return "{\n  \"format_version\": \"1.21.120\",\n  \"minecraft:water_settings\": {\n"
               "    \"description\": { \"identifier\": \"minecraft:default_water\" },\n"
               "    \"particle_concentrations\": { \"chlorophyll\": 0.0, \"suspended_sediment\": 0.0, \"cdom\": 0.0 },\n"
               "    \"caustics\": { \"enabled\": false, \"frame_length\": 0.09, \"scale\": 0.5, \"power\": 1 },\n"
               "    \"waves\": { \"enabled\": false }\n"
               "  }\n}\n";
    }

    std::string FlipbookJson() {
        std::string s = "[\n";
        bool first = true;
        for (const auto& f : kFrozenTextures) {
            if (!first) s += ",\n";
            first = false;
            s += std::string("  { \"flipbook_texture\": \"") + f.texture + "\", \"atlas_tile\": \"" + f.tile +
                 "\", \"ticks_per_frame\": 1000000, \"frames\": [0], \"blend_frames\": false";
            if (f.replicate > 0) s += ", \"replicate\": " + std::to_string(f.replicate);
            s += " }";
        }
        return s + "\n]\n";
    }

    std::string Manifest() {
        return std::string("{\n  \"format_version\": 2,\n  \"header\": {\n"
            "    \"name\": \"Nexus Boost FPS\",\n"
            "    \"description\": \"Particules decoratives et animations de textures retirees (installe par Nexus)\",\n"
            "    \"uuid\": \"") + kPackUuid + "\",\n    \"version\": [1, 2, 0],\n"
            "    \"min_engine_version\": [1, 21, 0]\n  },\n  \"modules\": [\n    {\n"
            "      \"type\": \"resources\",\n      \"uuid\": \"" + kModuleUuid + "\",\n"
            "      \"version\": [1, 2, 0]\n    }\n  ]\n}\n";
    }

    // Effet de particules valide qui n'emet jamais rien.
    std::string EmptyParticle(const std::string& id) {
        return "{\n  \"format_version\": \"1.10.0\",\n  \"particle_effect\": {\n"
               "    \"description\": {\n      \"identifier\": \"" + id + "\",\n"
               "      \"basic_render_parameters\": { \"material\": \"particles_alpha\", \"texture\": \"textures/particle/particles\" }\n"
               "    },\n    \"components\": {\n"
               "      \"minecraft:emitter_rate_manual\": { \"max_particles\": 0 },\n"
               "      \"minecraft:emitter_lifetime_expression\": { \"activation_expression\": 1, \"expiration_expression\": 1 },\n"
               "      \"minecraft:emitter_shape_point\": {},\n"
               "      \"minecraft:particle_lifetime_expression\": { \"max_lifetime\": 0 },\n"
               "      \"minecraft:particle_appearance_billboard\": { \"size\": [0, 0], \"facing_camera_mode\": \"rotate_xyz\" }\n"
               "    }\n  }\n}\n";
    }

    bool WriteText(const fs::path& p, const std::string& text) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << text;
        return static_cast<bool>(out);
    }

    bool InstallPackFiles(const fs::path& dir) {
        std::error_code ec;
        fs::create_directories(dir / "particles", ec);
        if (ec) return false;
        fs::create_directories(dir / "textures", ec);
        if (ec) return false;
        bool ok = WriteText(dir / "manifest.json", Manifest());
        ok = WriteText(dir / "textures" / "flipbook_textures.json", FlipbookJson()) && ok;
        fs::create_directories(dir / "water", ec);
        ok = !ec && WriteText(dir / "water" / "water.json", WaterJson()) && ok;
        for (const char* id : kQuietParticles) {
            std::string file = id;
            file = file.substr(file.find(':') + 1) + ".json";
            ok = WriteText(dir / "particles" / file, EmptyParticle(id)) && ok;
        }
        return ok;
    }
}

namespace {
    // Ajoute / retire l'entree {pack_id, version} d'un pack dans le texte d'un
    // global_resource_packs.json. ver = "1, 2, 0" (format ecrit par Minecraft).
    std::string EditPackEntry(const std::string& json, const char* uuid, const char* ver, bool wanted) {
        std::string s = json;
        size_t lb = s.find('[');
        if (lb == std::string::npos) { s = "[]"; lb = 0; }
        const size_t at = s.find(uuid);
        if (wanted) {
            if (at != std::string::npos) {
                // Deja present : on remet l'entree a jour si sa version a change (nouvelle version du pack).
                const size_t cb = s.find('}', at);
                if (cb != std::string::npos && s.find(ver, at) < cb) return json;
                return EditPackEntry(EditPackEntry(json, uuid, ver, false), uuid, ver, true);
            }
            // En tete de liste = priorite la plus haute.
            size_t next = s.find_first_not_of(" \t\r\n", lb + 1);
            const bool empty = next == std::string::npos || s[next] == ']';
            const std::string entry = std::string("\n  {\n    \"pack_id\" : \"") + uuid +
                                      "\",\n    \"version\" : [ " + ver + " ]\n  }" + (empty ? "\n" : ",");
            s.insert(lb + 1, entry);
            return s;
        }
        if (at == std::string::npos) return json;         // deja absent
        size_t ob = s.rfind('{', at), cb = s.find('}', at);
        if (ob == std::string::npos || cb == std::string::npos) return json;
        size_t end = cb + 1;
        // Retire la virgule qui suit l'objet, sinon celle qui le precede.
        size_t k = s.find_first_not_of(" \t\r\n", end);
        if (k != std::string::npos && s[k] == ',') end = k + 1;
        else {
            size_t p = ob;
            while (p > 0 && (s[p - 1] == ' ' || s[p - 1] == '\t' || s[p - 1] == '\r' || s[p - 1] == '\n')) --p;
            if (p > 0 && s[p - 1] == ',') ob = p - 1;
        }
        s.erase(ob, end - ob);
        return s;
    }

    // Installe (fichiers + entree globale) ou retire un pack, pour le com.mojang de cet options.txt.
    bool SyncOnePack(const fs::path& optionsTxt, bool wanted, const char* packDir, const char* uuid,
                     const char* ver, bool (*install)(const fs::path&)) {
        std::error_code ec;
        const fs::path mcpe = optionsTxt.parent_path();             // ...\com.mojang\minecraftpe
        const fs::path comMojang = mcpe.parent_path();
        // Dossiers ou Minecraft cherche les packs : celui du compte, et "Shared" (version GDK).
        std::vector<fs::path> packRoots{ comMojang / "resource_packs" };
        const fs::path shared = comMojang.parent_path().parent_path().parent_path() / "Shared" / "games" / "com.mojang";
        if (fs::is_directory(shared, ec) && !fs::equivalent(shared, comMojang, ec))
            packRoots.push_back(shared / "resource_packs");

        bool ok = true;
        for (const auto& root : packRoots) {
            const fs::path dir = root / packDir;
            if (wanted) ok = install(dir) && ok;
            else if (fs::exists(dir, ec)) { fs::remove_all(dir, ec); if (ec) ok = false; }
        }

        const fs::path g = mcpe / "global_resource_packs.json";
        std::string text = "[]";
        if (fs::exists(g, ec)) {
            std::ifstream in(g, std::ios::binary);
            std::stringstream ss; ss << in.rdbuf(); text = ss.str();
        } else if (!wanted) {
            return ok;
        }
        const std::string edited = EditPackEntry(text, uuid, ver, wanted);
        if (edited != text) ok = WriteText(g, edited) && ok;
        return ok;
    }
}

std::string GameOptions::EditGlobalPacks(const std::string& json, bool wanted) {
    return EditPackEntry(json, kPackUuid, "1, 2, 0", wanted);
}

bool GameOptions::SyncPack(const fs::path& optionsTxt, bool wanted) {
    return SyncOnePack(optionsTxt, wanted, kPackDir, kPackUuid, "1, 2, 0", &InstallPackFiles);
}

// ---- Pack de ressources "Nexus Reticule" --------------------------------------------------
// Le reticule du jeu (textures/ui/cross_hair.png) remplace par une image transparente : sinon
// il reste visible sous le reticule personnalise de Nexus (deux reticules decales l'un de l'autre).
// Comme tout pack, Minecraft ne le lit qu'au demarrage.
namespace {
    constexpr const char* kCrossUuid       = "4a9c1e72-5d3b-4f86-b0e1-7c2d9a3f6b15";
    constexpr const char* kCrossModuleUuid = "d81f3b6e-2a4c-4e97-8f05-6b9e1c7a2d34";
    constexpr const char* kCrossDir        = "NexusReticule";
    constexpr const char* kCrossVer        = "1, 0, 0";
    // PNG 16x16 entierement transparent.
    const unsigned char kTransparentPng[] = {
        0x89,0x50,0x4E,0x47,0x0D,0x0A,0x1A,0x0A,0x00,0x00,0x00,0x0D,0x49,0x48,0x44,0x52,0x00,0x00,0x00,0x10,
        0x00,0x00,0x00,0x10,0x08,0x06,0x00,0x00,0x00,0x1F,0xF3,0xFF,0x61,0x00,0x00,0x00,0x12,0x49,0x44,0x41,
        0x54,0x78,0xDA,0x63,0x60,0x18,0x05,0xA3,0x60,0x14,0x8C,0x02,0x08,0x00,0x00,0x04,0x10,0x00,0x01,0xAF,
        0x45,0x88,0x2C,0x00,0x00,0x00,0x00,0x49,0x45,0x4E,0x44,0xAE,0x42,0x60,0x82,
    };

    bool InstallCrosshairPack(const fs::path& dir) {
        std::error_code ec;
        fs::create_directories(dir / "textures" / "ui", ec);
        if (ec) return false;
        const std::string manifest = std::string("{\n  \"format_version\": 2,\n  \"header\": {\n"
            "    \"name\": \"Nexus Reticule\",\n"
            "    \"description\": \"Masque le reticule du jeu quand celui de Nexus est actif (installe par Nexus)\",\n"
            "    \"uuid\": \"") + kCrossUuid + "\",\n    \"version\": [" + kCrossVer + "],\n"
            "    \"min_engine_version\": [1, 21, 0]\n  },\n  \"modules\": [\n    {\n"
            "      \"type\": \"resources\",\n      \"uuid\": \"" + kCrossModuleUuid + "\",\n"
            "      \"version\": [" + kCrossVer + "]\n    }\n  ]\n}\n";
        bool ok = WriteText(dir / "manifest.json", manifest);
        ok = WriteText(dir / "textures" / "ui" / "cross_hair.png",
                       std::string(reinterpret_cast<const char*>(kTransparentPng), sizeof(kTransparentPng))) && ok;
        return ok;
    }
}

bool GameOptions::SyncCrosshairPack(const fs::path& optionsTxt, bool wanted) {
    return SyncOnePack(optionsTxt, wanted, kCrossDir, kCrossUuid, kCrossVer, &InstallCrosshairPack);
}

bool GameOptions::CrosshairPackListed(const fs::path& optionsTxt) {
    std::ifstream in(optionsTxt.parent_path() / "global_resource_packs.json", std::ios::binary);
    if (!in) return false;
    std::stringstream ss; ss << in.rdbuf();
    return ss.str().find(kCrossUuid) != std::string::npos;
}

bool GameOptions::Matches(const fs::path& optionsTxt,
                          const std::vector<std::pair<std::string, std::string>>& desired) {
    if (desired.empty()) return false;
    std::vector<std::string> lines; bool crlf = false;
    if (!ReadLines(optionsTxt, lines, crlf)) return false;
    const std::map<std::string, std::string> backup = ReadBackup(BackupPath(optionsTxt));
    std::map<std::string, std::string> cur;
    for (const auto& l : lines) { std::string k, v; if (SplitKv(l, k, v)) cur[k] = v; }
    for (const auto& [k, want] : desired) {
        auto c = cur.find(k);
        if (c == cur.end()) continue;                  // cle absente de cette version : ignoree
        auto b = backup.find(k);
        if (c->second != Target(want, b != backup.end() ? b->second : c->second)) return false;
    }
    return true;
}

bool GameOptions::IsApplied(const fs::path& optionsTxt) {
    std::error_code ec;
    return fs::exists(BackupPath(optionsTxt), ec);
}

#ifdef _WIN32
namespace {
    fs::path KnownFolder(REFKNOWNFOLDERID id) {
        PWSTR p = nullptr; fs::path r;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) r = p;
        if (p) CoTaskMemFree(p);
        return r;
    }
}

std::vector<fs::path> GameOptions::FindOptionsFiles() {
    std::vector<fs::path> out;
    std::error_code ec;
    const fs::path tail = fs::path(L"games") / L"com.mojang" / L"minecraftpe" / L"options.txt";

    // Version GDK (1.21.120+) : %APPDATA%\Minecraft Bedrock\Users\<compte ou Shared>\games\...
    const fs::path users = KnownFolder(FOLDERID_RoamingAppData) / L"Minecraft Bedrock" / L"Users";
    if (fs::is_directory(users, ec)) {
        for (const auto& e : fs::directory_iterator(users, ec)) {
            const fs::path p = e.path() / tail;
            if (fs::is_regular_file(p, ec)) out.push_back(p);
        }
    }
    // Ancienne version UWP.
    const fs::path uwp = KnownFolder(FOLDERID_LocalAppData) / L"Packages" /
                         L"Microsoft.MinecraftUWP_8wekyb3d8bbwe" / L"LocalState" / tail;
    if (fs::is_regular_file(uwp, ec)) out.push_back(uwp);
    return out;
}

GameOptions::BoostChoices GameOptions::LoadChoices() {
    BoostChoices c;
    const std::wstring ini = (KnownFolder(FOLDERID_RoamingAppData) / L"Nexus" / L"client.ini").wstring();
    auto rd = [&](const wchar_t* key, bool def) {
        return GetPrivateProfileIntW(L"fps_boost", key, def ? 1 : 0, ini.c_str()) != 0;
    };
    c.enabled        = rd(L"enabled", c.enabled);
    c.simpleGraphics = rd(L"simple_graphics", c.simpleGraphics);
    c.particles      = rd(L"particles", c.particles);
    c.animations     = rd(L"animations", c.animations);
    c.clouds         = rd(L"clouds", c.clouds);
    c.fancySky       = rd(L"fancy_sky", c.fancySky);
    c.leaves         = rd(L"leaves", c.leaves);
    c.smoothLighting = rd(L"smooth_lighting", c.smoothLighting);
    c.waterParticles = rd(L"water_particles", c.waterParticles);
    c.antialiasing   = rd(L"antialiasing", c.antialiasing);
    c.vsync          = rd(L"vsync", c.vsync);
    c.vibrantLight   = rd(L"vibrant_light", c.vibrantLight);
    c.pack           = rd(L"pack", c.pack);
    c.renderDistance = static_cast<int>(GetPrivateProfileIntW(L"fps_boost", L"render_distance", 0, ini.c_str()));
    return c;
}

GameOptions::SyncResult GameOptions::SyncAll(const BoostChoices& c, bool keepBackup) {
    SyncResult r;
    const auto desired = DesiredValues(c);
    for (const auto& f : FindOptionsFiles()) {
        ++r.files;
        const int n = SyncFile(f, desired, keepBackup);
        if (n < 0) ++r.failed; else r.changed += n;
        if (!SyncPack(f, c.enabled && c.pack)) ++r.failed;
    }
    return r;
}

bool GameOptions::LoadHideCrosshair() {
    const std::wstring ini = (KnownFolder(FOLDERID_RoamingAppData) / L"Nexus" / L"client.ini").wstring();
    return GetPrivateProfileIntW(L"crosshair", L"enabled", 0, ini.c_str()) != 0 &&
           GetPrivateProfileIntW(L"crosshair", L"hide_vanilla", 1, ini.c_str()) != 0;
}

int GameOptions::SyncCrosshairAll(bool hide) {
    int failed = 0;
    for (const auto& f : FindOptionsFiles()) if (!SyncCrosshairPack(f, hide)) ++failed;
    return failed;
}

bool GameOptions::AnyCrosshairPackListed() {
    for (const auto& f : FindOptionsFiles()) if (CrosshairPackListed(f)) return true;
    return false;
}

bool GameOptions::AnyApplied() {
    for (const auto& f : FindOptionsFiles()) if (IsApplied(f)) return true;
    return false;
}
#endif
