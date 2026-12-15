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
    }
    return r;
}

bool GameOptions::AnyApplied() {
    for (const auto& f : FindOptionsFiles()) if (IsApplied(f)) return true;
    return false;
}
#endif
