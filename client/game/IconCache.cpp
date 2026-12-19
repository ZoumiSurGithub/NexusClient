#include "IconCache.h"
#include "core/Logger.h"
#include "hooks/RenderHook.h"
#include "core/GameOptions.h"
#include <stb_image.h>
#include <windows.h>
#include <unordered_map>
#include <string>
#include <vector>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <cstring>
#include <cstdint>

namespace {
    struct Entry { ImTextureID tex = 0; bool tried = false; };
    std::unordered_map<std::string, Entry> g_cache;

    // Index : "diamond_helmet.png" -> chemin complet. Construit une fois.
    std::unordered_map<std::string, std::filesystem::path> g_index;
    bool g_indexReady = false;

    std::string lower(std::string s) {
        for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return s;
    }
    // "Diamond Helmet" / "diamond helmet" -> "diamond_helmet"
    std::string toKey(const char* id) {
        std::string s;
        for (const char* p = id; *p; ++p) s.push_back(*p == ' ' ? '_' : *p);
        return lower(s);
    }

    // Dossier d'installation du jeu (celui de Minecraft.Windows.exe), vide si inconnu.
    std::filesystem::path installDir() {
        wchar_t exe[MAX_PATH] = {};
        if (!GetModuleFileNameW(GetModuleHandleW(nullptr), exe, MAX_PATH)) return {};
        return std::filesystem::path(exe).parent_path();
    }

    void buildIndex() {
        g_indexReady = true;
        std::error_code ec;
        const std::filesystem::path install = installDir();
        if (install.empty()) return;
        const std::filesystem::path root = std::filesystem::exists(install / L"data", ec) ? (install / L"data") : install;

        namespace fs = std::filesystem;
        std::vector<fs::path> stack{ root };
        size_t files = 0, samples = 0;
        while (!stack.empty() && files < 60000) {
            const fs::path dir = stack.back(); stack.pop_back();
            std::error_code e;
            for (fs::directory_iterator di(dir, fs::directory_options::skip_permission_denied, e), end; di != end; di.increment(e)) {
                if (e) break;
                std::error_code e2;
                if (di->is_directory(e2)) { stack.push_back(di->path()); continue; }
                if (!di->is_regular_file(e2)) continue;
                const fs::path& p = di->path();
                if (lower(p.extension().string()) != ".png") continue;
                const std::string fn = lower(p.filename().string());
                g_index.emplace(fn, p);
                ++files;
                // 20 premiers noms + tout ce qui contient "diamond" (pour comprendre le nommage)
                if (samples < 20) { LOG_INFO("  png[%zu] : %s", files, p.string().c_str()); ++samples; }
                else if (fn.find("diamond") != std::string::npos || fn.find("helmet") != std::string::npos)
                    LOG_INFO("  diamond/helmet : %s", p.string().c_str());
            }
        }
        LOG_INFO("Icones : index de %zu PNG construit (racine : %s)", g_index.size(), root.string().c_str());
    }

    ImTextureID loadFrom(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        if (!in) return 0;
        std::vector<unsigned char> buf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (buf.empty()) return 0;
        int w = 0, h = 0, ch = 0;
        unsigned char* px = stbi_load_from_memory(buf.data(), static_cast<int>(buf.size()), &w, &h, &ch, 4);
        if (!px) { LOG_WARN("Icone illisible : %s", file.string().c_str()); return 0; }
        const unsigned long long id = RenderHook::LoadTexture(px, w, h);
        stbi_image_free(px);
        LOG_INFO("Icone chargee : %s (%dx%d)", file.filename().string().c_str(), w, h);
        return static_cast<ImTextureID>(id);
    }
}

namespace {
    namespace fs = std::filesystem;

    std::string readFile(const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

    // Valeurs de toutes les cles "key" : "valeur" d'un JSON, dans l'ordre (lecture simple,
    // suffisante pour global_resource_packs.json et manifest.json).
    std::vector<std::string> jsonStrings(const std::string& j, const char* key) {
        std::vector<std::string> out;
        const std::string k = std::string("\"") + key + "\"";
        for (size_t at = j.find(k); at != std::string::npos; at = j.find(k, at + k.size())) {
            size_t q1 = j.find('"', j.find(':', at + k.size()));
            if (q1 == std::string::npos) break;
            const size_t q2 = j.find('"', q1 + 1);
            if (q2 == std::string::npos) break;
            out.push_back(lower(j.substr(q1 + 1, q2 - q1 - 1)));
        }
        return out;
    }

    // Packs de ressources ACTIFS du joueur (Parametres > Stockage > Packs de ressources,
    // global_resource_packs.json), du plus prioritaire au moins prioritaire. Ce sont eux qui
    // donnent leur allure aux objets en jeu : l'apercu doit les suivre, sinon il montre les
    // objets vanilla alors que le joueur voit ceux de son pack.
    const std::vector<fs::path>& activePacks() {
        static std::vector<fs::path> packs;
        static bool done = false;
        if (done) return packs;
        done = true;
        std::error_code ec;
        for (const fs::path& options : GameOptions::FindOptionsFiles()) {
            const fs::path mcpe = options.parent_path();
            const fs::path comMojang = mcpe.parent_path();
            const std::vector<std::string> ids = jsonStrings(readFile(mcpe / "global_resource_packs.json"), "pack_id");
            if (ids.empty()) continue;
            // Dossiers ou le jeu range les packs : celui du compte, et "Shared" (version GDK).
            std::vector<fs::path> roots{ comMojang / "resource_packs" };
            const fs::path shared = comMojang.parent_path().parent_path().parent_path() / "Shared" / "games" / "com.mojang" / "resource_packs";
            if (fs::is_directory(shared, ec)) roots.push_back(shared);
            // uuid (en-tete du manifest) -> dossier du pack
            std::unordered_map<std::string, fs::path> byUuid;
            for (const fs::path& root : roots) {
                std::error_code e;
                for (fs::directory_iterator di(root, fs::directory_options::skip_permission_denied, e), end; di != end; di.increment(e)) {
                    if (e) break;
                    const std::vector<std::string> u = jsonStrings(readFile(di->path() / "manifest.json"), "uuid");
                    if (!u.empty()) byUuid.emplace(u[0], di->path());   // 1er uuid = celui du pack (header)
                }
            }
            for (const std::string& id : ids) {
                auto it = byUuid.find(id);
                if (it == byUuid.end()) continue;
                if (std::find(packs.begin(), packs.end(), it->second) == packs.end()) {
                    packs.push_back(it->second);
                    LOG_INFO("Apercu : pack actif %s", it->second.filename().string().c_str());
                }
            }
        }
        return packs;
    }

    // Fichier de l'objet : d'abord les packs de ressources actifs du joueur (comme le jeu),
    // puis l'emplacement vanilla connu (rapide), sinon l'index complet du dossier du jeu.
    fs::path findItemPng(const std::string& key) {
        std::error_code ec;
        for (const fs::path& pack : activePacks()) {
            for (const char* ext : { ".png", ".tga" }) {   // les packs utilisent aussi le TGA
                const fs::path f = pack / "textures" / "items" / (key + ext);
                if (fs::is_regular_file(f, ec)) return f;
            }
        }
        const std::filesystem::path install = installDir();
        if (!install.empty()) {
            const std::filesystem::path direct = install / L"data" / L"resource_packs" / L"vanilla"
                                                / L"textures" / L"items" / (key + ".png");
            if (std::filesystem::exists(direct, ec)) return direct;
        }
        return {};
    }

    // Version GDK (C:\XboxGames\Minecraft for Windows) : les textures vanilla ne sont plus des
    // fichiers a part mais rangees dans des archives "__brarchive". Format (lu sur 1.26.70) :
    //   8 octets magiques, u32 nombre d'entrees, u32 version (1), puis par entree 256 octets :
    //   u8 longueur du nom, nom (247 octets), u32 decalage, u32 taille ; ensuite les donnees,
    //   decalages comptes depuis la fin de la table.
    std::vector<unsigned char> fromBrarchive(const fs::path& archive, const std::string& file) {
        std::vector<unsigned char> out;
        std::ifstream in(archive, std::ios::binary);
        if (!in) return out;
        unsigned char head[16] = {};
        if (!in.read(reinterpret_cast<char*>(head), 16)) return out;
        uint32_t n = 0; std::memcpy(&n, head + 8, 4);
        if (n == 0 || n > 100000) return out;
        const uint64_t dataStart = 16ull + uint64_t(n) * 256ull;
        unsigned char ent[256];
        for (uint32_t i = 0; i < n; ++i) {
            if (!in.read(reinterpret_cast<char*>(ent), 256)) return out;
            const size_t len = (std::min)(size_t(ent[0]), size_t(247));
            if (len != file.size() || lower(std::string(reinterpret_cast<char*>(ent + 1), len)) != file) continue;
            uint32_t off = 0, size = 0;
            std::memcpy(&off, ent + 248, 4); std::memcpy(&size, ent + 252, 4);
            if (size == 0 || size > (16u << 20)) return out;
            in.seekg(static_cast<std::streamoff>(dataStart + off));
            out.resize(size);
            if (!in.read(reinterpret_cast<char*>(out.data()), size)) out.clear();
            return out;
        }
        return out;
    }

    // Octets de l'image de l'objet, dans l'ordre ou le jeu les choisit : packs actifs du joueur,
    // fichier vanilla a part (anciennes versions), archive vanilla (version GDK), index complet.
    std::vector<unsigned char> loadItemImage(const std::string& key, std::string& from) {
        std::vector<unsigned char> buf;
        fs::path file = findItemPng(key);
        if (file.empty()) {
            const fs::path install = installDir();
            if (!install.empty()) {
                const fs::path arch = install / L"data" / L"resource_packs" / L"vanilla" / L"__brarchive"
                                    / L"textures" / L"items.brarchive";
                buf = fromBrarchive(arch, key + ".png");
                if (!buf.empty()) { from = arch.string() + " : " + key + ".png"; return buf; }
            }
            if (!g_indexReady) buildIndex();
            auto it = g_index.find(key + ".png");
            if (it != g_index.end()) file = it->second;
        }
        if (file.empty()) return buf;
        from = file.string();
        std::ifstream in(file, std::ios::binary);
        buf.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return buf;
    }

    struct PixEntry { IconPixels pix; bool tried = false, ok = false; };
    std::unordered_map<std::string, PixEntry> g_pixCache;
}

const IconPixels* IconPixelsFor(const char* itemId) {
    if (!itemId || !itemId[0]) return nullptr;
    const std::string key = toKey(itemId);
    PixEntry& e = g_pixCache[key];
    if (e.tried) return e.ok ? &e.pix : nullptr;
    e.tried = true;

    std::string from;
    const std::vector<unsigned char> buf = loadItemImage(key, from);
    if (buf.empty()) { LOG_INFO("Apercu : texture introuvable pour '%s'", key.c_str()); return nullptr; }
    int w = 0, h = 0, ch = 0;
    unsigned char* px = stbi_load_from_memory(buf.data(), static_cast<int>(buf.size()), &w, &h, &ch, 4);
    if (!px) { LOG_WARN("Apercu : texture illisible : %s", from.c_str()); return nullptr; }
    // Sprites vanilla : 16x16. Packs HD : 32 a 512 px -> reduits a 32x32 au plus (moyenne
    // des pixels), assez pour une icone de ~42 px et peu couteux a dessiner pixel par pixel.
    if (w > 0 && h > 0 && w <= 2048 && h <= 2048) {
        const int f = (std::max)(1, ((std::max)(w, h) + 31) / 32);   // facteur de reduction
        const int ow = (std::max)(1, w / f), oh = (std::max)(1, h / f);
        e.pix.w = ow; e.pix.h = oh;
        e.pix.rgba.resize(size_t(ow) * oh);
        for (int y = 0; y < oh; ++y)
            for (int x = 0; x < ow; ++x) {
                unsigned r = 0, g = 0, b = 0, a = 0, n = 0;
                for (int sy = y * f; sy < (std::min)(h, (y + 1) * f); ++sy)
                    for (int sx = x * f; sx < (std::min)(w, (x + 1) * f); ++sx) {
                        const unsigned char* q = px + (size_t(sy) * w + sx) * 4;
                        r += q[0] * q[3]; g += q[1] * q[3]; b += q[2] * q[3]; a += q[3]; ++n;   // pondere par l'alpha
                    }
                unsigned out = 0;
                if (a > 0) out = (r / a) | ((g / a) << 8) | ((b / a) << 16) | ((a / n) << 24);
                e.pix.rgba[size_t(y) * ow + x] = out;
            }
        e.ok = true;
        LOG_INFO("Apercu : texture %s chargee (%dx%d -> %dx%d)", from.c_str(), w, h, ow, oh);
    }
    stbi_image_free(px);
    return e.ok ? &e.pix : nullptr;
}

ImTextureID IconFor(const char* itemId) {
    if (!itemId || !itemId[0]) return 0;
    if (!g_indexReady) buildIndex();

    const std::string key = toKey(itemId);
    Entry& e = g_cache[key];
    if (e.tried) return e.tex;
    e.tried = true;

    auto it = g_index.find(key + ".png");
    if (it == g_index.end()) {
        LOG_INFO("Icone introuvable dans l'index pour '%s' (%s.png)", itemId, key.c_str());
        return 0;
    }
    e.tex = loadFrom(it->second);
    return e.tex;
}
