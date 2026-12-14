#include "Hive.h"
#include "Network.h"
#include "core/Config.h"
#include "core/Logger.h"
#include "game/Game.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {
    // Niveaux : increment = XP du palier (API The Hive), cap = niveau ou l'XP par niveau se
    // stabilise, max = niveau maximum. Treasure Wars est archive (remplace par BedWars en 2024)
    // mais ses stats restent consultables.
    struct GameInfo { Hive::GameDef def; int increment; };
    const GameInfo kGames[] = {
        { { "bed",    "BedWars",          52, 100 }, 150 },
        { { "sky",    "SkyWars",          52, 100 }, 150 },
        { { "murder", "Murder Mystery",   82, 100 }, 100 },
        { { "hide",   "Hide and Seek",     0, 100 }, 100 },
        { { "dr",     "DeathRun",         42,  75 }, 200 },
        { { "sg",     "Survival Games",    0,  50 }, 150 },
        { { "ctf",    "Capture the Flag",  0,  50 }, 150 },
        { { "build",  "Build Battle",      0,  30 }, 100 },
        { { "ground", "Ground Wars",       0,  20 }, 150 },
        { { "drop",   "Block Drop",       22,  25 }, 150 },
        { { "party",  "Block Party",       0,  25 }, 150 },
        { { "bridge", "The Bridge",        0,  20 },   0 },
        { { "grav",   "Gravity",           0,  25 }, 150 },
        { { "wars",   "Treasure Wars",    52, 100 }, 150 },
    };
    constexpr int kGameCount = static_cast<int>(sizeof(kGames) / sizeof(kGames[0]));
    static_assert(kGameCount <= 16, "Hive::Player::games est trop petit");

    // Meme calcul que les outils The Hive : XP du niveau n = increment/2 * (n-1) * n jusqu'au
    // palier "cap", puis lineaire. The Bridge a sa propre courbe (+8 % par niveau).
    int LevelFromXp(int game, long long xp) {
        const GameInfo& g = kGames[game];
        if (xp <= 0) return 1;
        double level;
        if (g.increment == 0) {   // The Bridge
            long long last = 0, cur = 300, inc = 300, add = 300;
            int i = 2;
            while (xp >= cur && i < 1000) {
                add = static_cast<long long>(std::floor(add * 1.08));
                inc += add; last = cur; cur += inc; ++i;
            }
            (void)last;
            level = i - 1;
        } else {
            const double inc = g.increment / 2.0;
            level = (-inc + std::sqrt(inc * inc + 4.0 * inc * static_cast<double>(xp))) / (2.0 * inc) + 1.0;
            const int cap = g.def.levelCap;
            if (cap && level > cap)
                level = cap + (xp - (inc * (cap - 1.0) * (cap - 1.0) + (cap - 1.0) * inc)) / ((cap - 1.0) * inc * 2.0);
        }
        return std::clamp(static_cast<int>(std::floor(level + 1e-9)), 1, g.def.maxLevel);
    }

    // ---- Lecteur JSON minimal : l'API renvoie un objet { "main": {...}, "bed": {...}, ... }
    // dont les valeurs sont des nombres, des chaines ou des tableaux. On ne garde que les
    // nombres et les chaines des objets de 1er et 2e niveau.
    struct Flat {
        std::map<std::string, std::map<std::string, std::string>> obj;   // jeu -> cle -> valeur brute
    };
    struct Parser {
        const char* p; const char* e;
        void Ws() { while (p < e && std::isspace(static_cast<unsigned char>(*p))) ++p; }
        bool Str(std::string& out) {
            Ws(); if (p >= e || *p != '"') return false; ++p;
            out.clear();
            while (p < e && *p != '"') {
                if (*p == '\\' && p + 1 < e) {
                    ++p;
                    switch (*p) {
                        case 'n': out += '\n'; break; case 't': out += '\t'; break;
                        case 'u': out += '?'; p += (e - p > 4) ? 4 : 0; break;
                        default: out += *p; break;
                    }
                    ++p;
                } else out += *p++;
            }
            if (p >= e) return false; ++p; return true;
        }
        // Saute une valeur quelconque ; si c'est un scalaire, le renvoie dans 'raw'.
        bool Value(std::string* raw, int depth) {
            Ws(); if (p >= e || depth > 32) return false;
            if (*p == '"') { std::string s; if (!Str(s)) return false; if (raw) *raw = s; return true; }
            if (*p == '{' || *p == '[') {
                const char close = *p == '{' ? '}' : ']';
                const bool isObj = *p == '{';
                ++p; Ws();
                if (p < e && *p == close) { ++p; return true; }
                while (p < e) {
                    if (isObj) { std::string k; if (!Str(k)) return false; Ws(); if (p >= e || *p != ':') return false; ++p; }
                    if (!Value(nullptr, depth + 1)) return false;
                    Ws(); if (p >= e) return false;
                    if (*p == ',') { ++p; continue; }
                    if (*p == close) { ++p; return true; }
                    return false;
                }
                return false;
            }
            const char* s = p;
            while (p < e && *p != ',' && *p != '}' && *p != ']' && !std::isspace(static_cast<unsigned char>(*p))) ++p;
            if (raw) raw->assign(s, p);
            return p > s;
        }
        bool Object(std::map<std::string, std::string>& out) {
            Ws(); if (p >= e || *p != '{') return false; ++p; Ws();
            if (p < e && *p == '}') { ++p; return true; }
            while (p < e) {
                std::string k, v; if (!Str(k)) return false; Ws();
                if (p >= e || *p != ':') return false; ++p;
                Ws();
                const bool nested = p < e && (*p == '{' || *p == '[');
                if (!Value(nested ? nullptr : &v, 1)) return false;
                if (!nested) out[k] = v;
                Ws(); if (p >= e) return false;
                if (*p == ',') { ++p; continue; }
                if (*p == '}') { ++p; return true; }
                return false;
            }
            return false;
        }
        bool Root(Flat& f) {
            Ws(); if (p >= e || *p != '{') return false; ++p; Ws();
            if (p < e && *p == '}') return true;
            while (p < e) {
                std::string k; if (!Str(k)) return false; Ws();
                if (p >= e || *p != ':') return false; ++p; Ws();
                if (p < e && *p == '{') { if (!Object(f.obj[k])) return false; }
                else if (!Value(nullptr, 1)) return false;   // [] pour un jeu jamais joue, null...
                Ws(); if (p >= e) return false;
                if (*p == ',') { ++p; continue; }
                if (*p == '}') return true;
                return false;
            }
            return false;
        }
    };

    long long Num(const std::map<std::string, std::string>& m, const char* key) {
        auto it = m.find(key);
        if (it == m.end() || it->second.empty()) return -1;
        char* end = nullptr;
        const double v = std::strtod(it->second.c_str(), &end);
        return end == it->second.c_str() ? -1 : static_cast<long long>(v);
    }

    void FillGame(int gi, const std::map<std::string, std::string>& m, Hive::GameStats& g) {
        g.present    = true;
        g.xp         = Num(m, "xp");
        g.played     = Num(m, "played");
        g.victories  = Num(m, "victories");
        g.kills      = Num(m, "kills");
        g.deaths     = Num(m, "deaths");
        g.finalKills = Num(m, "final_kills");
        g.prestige   = Num(m, "prestige");
        const std::string id = kGames[gi].def.id;
        auto extra = [&](const char* label, const char* key) { g.extraLabel = label; g.extra = Num(m, key); };
        if (id == "bed")         extra("Lits détruits", "beds_destroyed");
        else if (id == "wars")   extra("Trésors détruits", "treasure_destroyed");
        else if (id == "sky")    extra("Coffres mystère", "mystery_chests_destroyed");
        else if (id == "dr")     extra("Checkpoints", "checkpoints");
        else if (id == "sg")     extra("Coffres ouverts", "crates");
        else if (id == "ctf")    extra("Drapeaux capturés", "flags_captured");
        else if (id == "drop")   extra("Blocs détruits", "blocks_destroyed");
        else if (id == "murder") {
            // Murder Mystery : "kills" = meurtriers elimines, "murders" = victimes en meurtrier
            g.kills = Num(m, "murderer_eliminations");
            extra("Meurtres", "murders");
        } else if (id == "hide") {
            const long long h = Num(m, "hider_kills"), s = Num(m, "seeker_kills");
            if (h >= 0 || s >= 0) g.kills = std::max(0LL, h) + std::max(0LL, s);
        }
        if (g.extra < 0) g.extraLabel = "";
        g.level = LevelFromXp(gi, std::max(0LL, g.xp));
    }

    std::string Lower(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    // ---- Etat partage (fil reseau <-> rendu) -------------------------------------------
    std::mutex g_mutex;
    std::map<std::string, Hive::Player> g_cache;      // cle : pseudo en minuscules
    std::map<std::string, Hive::Player> g_baseline;   // 1re reponse de la session
    std::deque<std::string> g_queue;
    std::atomic<bool> g_stop{ false };
    HANDLE g_thread = nullptr;
    HANDLE g_wake = nullptr;
    ULONGLONG g_blockedUntil = 0;   // limite de requetes atteinte (429) : on attend
    std::string g_localName;

    // GET https://api.playhive.com/<path>. Renvoie le code HTTP (0 = erreur reseau).
    int HttpGet(const std::wstring& path, std::string& body, DWORD& retryAfterSec) {
        body.clear(); retryAfterSec = 0;
        int code = 0;
        HINTERNET ses = WinHttpOpen(L"NexusClient/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!ses) return 0;
        WinHttpSetTimeouts(ses, 5000, 5000, 8000, 8000);
        HINTERNET con = WinHttpConnect(ses, L"api.playhive.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
        HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                 WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        if (req && WinHttpSendRequest(req, L"Accept: application/json\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, sz = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
            code = static_cast<int>(status);
            DWORD ra = 0; sz = sizeof(ra);
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_RETRY_AFTER | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &ra, &sz, WINHTTP_NO_HEADER_INDEX))
                retryAfterSec = ra;
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
                if (body.size() + avail > (4u << 20)) { code = 0; break; }   // 4 Mo : reponse anormale
                const size_t old = body.size();
                body.resize(old + avail);
                DWORD got = 0;
                if (!WinHttpReadData(req, body.data() + old, avail, &got)) { code = 0; break; }
                body.resize(old + got);
            }
        }
        if (req) WinHttpCloseHandle(req);
        if (con) WinHttpCloseHandle(con);
        WinHttpCloseHandle(ses);
        return code;
    }

    std::wstring UrlEncode(const std::string& s) {
        std::wstring out;
        static const char* hex = "0123456789ABCDEF";
        for (unsigned char c : s) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.') out += static_cast<wchar_t>(c);
            else { out += L'%'; out += static_cast<wchar_t>(hex[c >> 4]); out += static_cast<wchar_t>(hex[c & 15]); }
        }
        return out;
    }

    void Fetch(const std::string& name) {
        std::string body; DWORD retry = 0;
        const int code = HttpGet(L"/v0/game/all/all/" + UrlEncode(name), body, retry);

        Hive::Player p;
        p.name = name;
        p.fetchedAt = GetTickCount64();
        if (code == 200) {
            Flat f;
            Parser ps{ body.data(), body.data() + body.size() };
            if (ps.Root(f)) {
                p.state = Hive::State::Ok;
                if (auto it = f.obj.find("main"); it != f.obj.end()) {
                    if (auto r = it->second.find("rank"); r != it->second.end()) p.rank = r->second;
                    if (auto u = it->second.find("username"); u != it->second.end() && !u->second.empty()) p.name = u->second;
                }
                for (int i = 0; i < kGameCount; ++i)
                    if (auto it = f.obj.find(kGames[i].def.id); it != f.obj.end() && !it->second.empty())
                        FillGame(i, it->second, p.games[i]);
            } else {
                p.state = Hive::State::Error;
                LOG_WARN("The Hive : reponse illisible pour %s (%zu octets)", name.c_str(), body.size());
            }
        } else if (code == 404) {
            p.state = Hive::State::NotFound;
        } else if (code == 429) {
            p.state = Hive::State::RateLimited;
            std::lock_guard lock(g_mutex);
            g_blockedUntil = GetTickCount64() + 1000ULL * std::clamp<DWORD>(retry ? retry : 60, 10, 600);
            LOG_WARN("The Hive : limite de requetes atteinte, pause de %lu s", retry ? retry : 60);
        } else {
            p.state = Hive::State::Error;
            LOG_WARN("The Hive : requete %s -> HTTP %d", name.c_str(), code);
        }

        std::lock_guard lock(g_mutex);
        const std::string key = Lower(name);
        Hive::Player& slot = g_cache[key];
        if (p.state == Hive::State::Ok || slot.state != Hive::State::Ok) {
            slot = p;
        } else {
            slot.fetchedAt = p.fetchedAt;   // erreur passagere : on garde les derniers chiffres
        }
        if (p.state == Hive::State::Ok) {
            if (!g_baseline.count(key)) g_baseline[key] = p;
        }
    }

    DWORD WINAPI Worker(LPVOID) {
        while (!g_stop.load()) {
            WaitForSingleObject(g_wake, 1000);
            for (;;) {
                if (g_stop.load()) return 0;
                std::string next;
                {
                    std::lock_guard lock(g_mutex);
                    if (g_queue.empty() || GetTickCount64() < g_blockedUntil) break;
                    next = g_queue.front();
                    g_queue.pop_front();
                }
                Fetch(next);
                Sleep(1500);   // jamais plus d'une requete toutes les 1,5 s
            }
        }
        return 0;
    }

    void Enqueue(const std::string& name) {   // g_mutex tenu
        const std::string key = Lower(name);
        for (const auto& q : g_queue) if (Lower(q) == key) return;
        g_queue.push_back(name);
        g_cache[key].state = g_cache[key].state == Hive::State::Ok ? Hive::State::Ok : Hive::State::Loading;
        g_cache[key].name = g_cache[key].name.empty() ? name : g_cache[key].name;
        if (g_wake) SetEvent(g_wake);
    }

    bool ValidName(const std::string& n) {
        if (n.size() < 3 || n.size() > 16) return false;
        for (unsigned char c : n) if (!std::isalnum(c) && c != ' ' && c != '_') return false;
        return true;
    }
}

int Hive::GameCount() { return kGameCount; }
const Hive::GameDef& Hive::GameAt(int i) { return kGames[std::clamp(i, 0, kGameCount - 1)].def; }

float Hive::GameStats::Kd() const {
    if (kills < 0 || deaths < 0) return -1.f;
    return deaths > 0 ? static_cast<float>(kills) / deaths : static_cast<float>(kills);
}
float Hive::GameStats::Fkdr() const {
    const long long l = Losses();
    if (finalKills < 0 || l < 0) return -1.f;
    return l > 0 ? static_cast<float>(finalKills) / l : static_cast<float>(finalKills);
}

void Hive::Init() {
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
}

void Hive::Shutdown() {
    g_stop = true;
    if (g_wake) SetEvent(g_wake);
    if (g_thread) { WaitForSingleObject(g_thread, 3000); CloseHandle(g_thread); g_thread = nullptr; }
    if (g_wake) { CloseHandle(g_wake); g_wake = nullptr; }
}

Hive::Player Hive::Get(const std::string& name, unsigned maxAgeMs) {
    Player out;
    if (!ValidName(name)) { out.state = State::NotFound; out.name = name; return out; }
    std::lock_guard lock(g_mutex);
    auto it = g_cache.find(Lower(name));
    const ULONGLONG now = GetTickCount64();
    const bool never = it == g_cache.end() || (it->second.state == State::None);
    const bool stale = !never && it->second.state != State::Loading && maxAgeMs > 0 &&
                       now - it->second.fetchedAt > maxAgeMs;
    if (never || stale) Enqueue(name);
    return g_cache[Lower(name)];
}

void Hive::Refresh(const std::string& name) {
    if (!ValidName(name)) return;
    std::lock_guard lock(g_mutex);
    Enqueue(name);
}

bool Hive::SessionBaseline(const std::string& name, Player& out) {
    std::lock_guard lock(g_mutex);
    const std::string key = Lower(name);
    auto it = g_baseline.find(key);
    if (it == g_baseline.end()) return false;
    out = it->second;
    return true;
}

void Hive::ResetSession() {
    std::lock_guard lock(g_mutex);
    g_baseline.clear();
    for (auto& [k, p] : g_cache) if (p.state == State::Ok) g_baseline[k] = p;
}

bool Hive::OnHive() {
    const Network::ServerInfo srv = Network::GetServer();
    if (!srv.active) return false;
    const std::string h = Lower(srv.host);
    return h.find("hivebedrock") != std::string::npos || h.find("playhive") != std::string::npos;
}

std::string Hive::MyName() {
    const Settings& s = Config::GetSettings();
    std::string n = s.hiveName;
    while (!n.empty() && n.back() == ' ') n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(n.begin());
    if (!n.empty()) return n;
    std::lock_guard lock(g_mutex);
    return g_localName;
}

void Hive::UpdateLocalName() {
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - last < 1000) return;
    last = now;
    void* lp = Game::LocalPlayer();
    if (!lp) return;
    char buf[96] = "";
    if (!Game::ReadEntityName(lp, buf, sizeof(buf)) || !buf[0]) return;
    // Nametag : retire les codes couleur (§x) et garde le dernier mot de la 1re ligne
    // (sur The Hive le nametag peut commencer par un rang ou un emoji).
    std::string clean;
    for (size_t i = 0; buf[i] && buf[i] != '\n'; ++i) {
        const unsigned char c = static_cast<unsigned char>(buf[i]);
        if (c == 0xC2 && static_cast<unsigned char>(buf[i + 1]) == 0xA7) { i += buf[i + 2] ? 2 : 1; continue; }   // § en UTF-8
        if (c < 0x80) clean += static_cast<char>(c);
    }
    while (!clean.empty() && clean.back() == ' ') clean.pop_back();
    std::string word = clean;
    if (!ValidName(word)) {
        const size_t sp = clean.find_last_of(' ');
        word = sp == std::string::npos ? clean : clean.substr(sp + 1);
    }
    if (!ValidName(word)) return;
    std::lock_guard lock(g_mutex);
    g_localName = word;
}
