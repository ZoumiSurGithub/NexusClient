#include <winsock2.h>
#include <ws2tcpip.h>
#include "NexusNet.h"
#include "Network.h"
#include "core/Config.h"
#include "core/GameOptions.h"
#include "core/Logger.h"
#include "hooks/RenderHook.h"
#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>
#include <stb_image.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {
    using Fields = std::map<std::string, std::string>;

    std::string Lower(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    // ---- Format texte de l'API : une ligne "cle=valeur" par champ ---------------------
    // Les listes : "entries.count=2", "entries.1.name=...", "entries.2.name=..."
    Fields ParseText(const std::string& body) {
        Fields f;
        size_t i = 0;
        while (i < body.size()) {
            size_t e = body.find('\n', i);
            if (e == std::string::npos) e = body.size();
            std::string line = body.substr(i, e - i);
            i = e + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t eq = line.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            f[line.substr(0, eq)] = line.substr(eq + 1);
        }
        return f;
    }

    const std::string* Find(const Fields& f, std::initializer_list<const char*> keys) {
        for (const char* k : keys) {
            auto it = f.find(k);
            if (it != f.end() && !it->second.empty() && it->second != "null") return &it->second;
        }
        return nullptr;
    }
    std::string Str(const Fields& f, std::initializer_list<const char*> keys) {
        const std::string* v = Find(f, keys);
        return v ? *v : std::string();
    }
    double Dbl(const Fields& f, std::initializer_list<const char*> keys, double def) {
        const std::string* v = Find(f, keys);
        if (!v) return def;
        char* end = nullptr;
        const double d = std::strtod(v->c_str(), &end);
        return end == v->c_str() ? def : d;
    }
    long long Int(const Fields& f, std::initializer_list<const char*> keys, long long def = -1) {
        return static_cast<long long>(Dbl(f, keys, static_cast<double>(def)));
    }
    bool Bool(const Fields& f, std::initializer_list<const char*> keys, bool def = false) {
        const std::string* v = Find(f, keys);
        if (!v) return def;
        return *v == "true" || *v == "1";
    }
    // Sous-ensemble "prefix.xxx" -> "xxx"
    Fields Sub(const Fields& f, const std::string& prefix) {
        Fields out;
        const std::string p = prefix + ".";
        for (auto it = f.lower_bound(p); it != f.end() && it->first.compare(0, p.size(), p) == 0; ++it)
            out[it->first.substr(p.size())] = it->second;
        return out;
    }
    int Count(const Fields& f, const char* list) {
        const long long n = Int(f, { (std::string(list) + ".count").c_str() }, 0);
        return static_cast<int>(std::clamp<long long>(n, 0, 200));
    }

    // ---- HTTP ---------------------------------------------------------------------------
    struct Response {
        int code = 0;               // 0 = erreur reseau
        std::string body, etag;
        DWORD retryAfter = 0;
        double serverDate = 0.0;    // en-tete Date (secondes Unix), 0 si absent
    };

    double UnixFromSystemTime(const SYSTEMTIME& st) {
        FILETIME ft;
        if (!SystemTimeToFileTime(&st, &ft)) return 0.0;
        ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
        return (static_cast<double>(u.QuadPart) - 116444736000000000.0) / 1e7;
    }

    // GET https://<host><path>. maxBytes : taille maximale acceptee.
    Response HttpGet(const std::wstring& host, const std::wstring& path, const std::string& etag, size_t maxBytes,
                     const std::string& bearer = std::string()) {
        Response r;
        HINTERNET ses = WinHttpOpen(L"NexusClient/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!ses) return r;
        WinHttpSetTimeouts(ses, 5000, 5000, 8000, 8000);
        HINTERNET con = WinHttpConnect(ses, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                 WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        std::wstring headers;
        if (!etag.empty()) headers = L"If-None-Match: " + std::wstring(etag.begin(), etag.end()) + L"\r\n";
        if (!bearer.empty()) headers += L"Authorization: Bearer " + std::wstring(bearer.begin(), bearer.end()) + L"\r\n";
        if (req && WinHttpSendRequest(req, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                      headers.empty() ? 0 : (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, sz = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
            r.code = static_cast<int>(status);
            DWORD ra = 0; sz = sizeof(ra);
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_RETRY_AFTER | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &ra, &sz, WINHTTP_NO_HEADER_INDEX))
                r.retryAfter = ra;
            SYSTEMTIME st{}; sz = sizeof(st);
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_DATE | WINHTTP_QUERY_FLAG_SYSTEMTIME,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &st, &sz, WINHTTP_NO_HEADER_INDEX))
                r.serverDate = UnixFromSystemTime(st);
            wchar_t et[128]; sz = sizeof(et);
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX, et, &sz, WINHTTP_NO_HEADER_INDEX))
                for (const wchar_t* c = et; *c; ++c) r.etag += static_cast<char>(*c < 128 ? *c : '?');
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
                if (r.body.size() + avail > maxBytes) { r.code = 0; break; }   // reponse anormale
                const size_t old = r.body.size();
                r.body.resize(old + avail);
                DWORD got = 0;
                if (!WinHttpReadData(req, r.body.data() + old, avail, &got)) { r.code = 0; break; }
                r.body.resize(old + got);
            }
        }
        if (req) WinHttpCloseHandle(req);
        if (con) WinHttpCloseHandle(con);
        WinHttpCloseHandle(ses);
        return r;
    }

    std::string UrlEncode(const std::string& s) {
        std::string out;
        static const char* hex = "0123456789ABCDEF";
        for (unsigned char c : s) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.') out += static_cast<char>(c);
            else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
        }
        return out;
    }

    // "https://hote/chemin" -> hote + chemin. Seul https est accepte.
    bool SplitUrl(const std::string& url, std::wstring& host, std::wstring& path) {
        const std::string pre = "https://";
        if (url.compare(0, pre.size(), pre) != 0) return false;
        const size_t slash = url.find('/', pre.size());
        const std::string h = url.substr(pre.size(), slash == std::string::npos ? std::string::npos : slash - pre.size());
        const std::string p = slash == std::string::npos ? "/" : url.substr(slash);
        if (h.empty() || h.find_first_of(":@ ") != std::string::npos) return false;
        host.assign(h.begin(), h.end());
        path.assign(p.begin(), p.end());
        return true;
    }

    // ---- Etat partage (fil reseau <-> rendu) -----------------------------------------
    struct Slot {
        unsigned long long fetchedAt = 0;   // derniere reponse (ou erreur)
        bool loading = false;
        std::string etag;
    };

    std::mutex g_mutex;
    // Cle d'API perso (page Compte de nexusmcbe.net) : envoyee seulement pour ta propre fiche.
    // Copiee ici par le fil de rendu (GetPlayer) ; jamais ecrite dans le journal.
    std::string g_apiKey, g_apiKeyFor;
    NexusNet::Status g_status;
    Slot g_statusSlot;
    NexusNet::MatchList g_matches;
    Slot g_matchesSlot;
    std::map<std::string, NexusNet::Player> g_players;       // cle : pseudo en minuscules
    std::map<std::string, Slot> g_playerSlots;
    std::map<std::string, NexusNet::Leaderboard> g_boards;   // cle : "jeu/stat/limite"
    std::map<std::string, Slot> g_boardSlots;
    NexusNet::BrMap g_map;
    Slot g_mapSlot;
    // Pseudo detecte : XUID lu dans options.txt -> pseudo donne par l'API
    std::string g_xuid, g_autoName, g_autoStatus = "Recherche du compte Minecraft...";
    ULONGLONG g_xuidReadAt = 0, g_xuidAskedAt = 0;
    std::map<std::string, std::unique_ptr<NexusNet::Image>> g_images;   // URL -> pixels
    std::map<std::string, bool> g_imageTried;
    std::map<std::string, unsigned long long> g_textures;    // URL -> texture (fil de rendu)
    std::deque<std::string> g_queue;                         // "status", "player:x", "lb:..", "map", "img:url"
    std::atomic<bool> g_stop{ false };
    HANDLE g_thread = nullptr;
    HANDLE g_wake = nullptr;
    ULONGLONG g_blockedUntil = 0;     // 429 : on attend Retry-After
    std::atomic<double> g_clockSkew{ 0.0 };   // heure serveur - heure locale (s)
    std::vector<std::string> g_nexusIps;      // adresses de nexusmcbe.net (pour OnNexus)
    ULONGLONG g_ipsAt = 0;

    void Enqueue(const std::string& job) {   // g_mutex tenu
        for (const auto& q : g_queue) if (q == job) return;
        g_queue.push_back(job);
        if (g_wake) SetEvent(g_wake);
    }

    NexusNet::State StateFor(int code) {
        switch (code) {
            case 200: return NexusNet::State::Ok;
            case 404: return NexusNet::State::NotFound;
            case 429: return NexusNet::State::RateLimited;
            default:  return NexusNet::State::Error;
        }
    }

    // Requete vers l'API. Gere la limite (429), l'en-tete Date et le 304 (ETag).
    Response Api(const std::string& path, const std::string& etag, const std::string& bearer = std::string()) {
        std::string full = "/api/v1" + path;
        full += (full.find('?') == std::string::npos ? "?" : "&");
        full += "format=text";
        Response r = HttpGet(L"nexusmcbe.net", std::wstring(full.begin(), full.end()), etag, 1u << 20, bearer);
        if (r.serverDate > 0.0) g_clockSkew = r.serverDate - static_cast<double>(std::time(nullptr));
        if (r.code == 429) {
            const DWORD wait = std::clamp<DWORD>(r.retryAfter ? r.retryAfter : 30, 5, 300);
            std::lock_guard lock(g_mutex);
            g_blockedUntil = GetTickCount64() + 1000ULL * wait;
            LOG_WARN("Nexus Network : limite de requetes atteinte, pause de %lu s", wait);
        } else if (r.code != 200 && r.code != 304 && r.code != 404) {
            LOG_WARN("Nexus Network : %s -> HTTP %d", path.c_str(), r.code);
        }
        return r;
    }

    // ---- Lecture des reponses -----------------------------------------------------------
    NexusNet::Status ParseStatus(const Fields& f) {
        NexusNet::Status s;
        s.state = NexusNet::State::Ok;
        s.online = static_cast<int>(Int(f, { "online" }));
        const int n = Count(f, "games");
        for (int i = 1; i <= n; ++i) {
            const Fields g = Sub(f, "games." + std::to_string(i));
            NexusNet::GameStatus gs;
            gs.id = Str(g, { "id" });
            gs.name = Str(g, { "name" });
            if (gs.name.empty()) gs.name = gs.id;
            gs.state = Str(g, { "state" });
            gs.players = static_cast<int>(Int(g, { "players" }));
            gs.instances = static_cast<int>(Int(g, { "instances" }));
            gs.online = Bool(g, { "online" }, true);
            s.games.push_back(gs);
        }
        return s;
    }

    NexusNet::Circle ParseCircle(const Fields& f, const std::string& p) {
        NexusNet::Circle c;
        const Fields s = Sub(f, p);
        if (s.empty()) return c;
        const double r = Dbl(s, { "r", "radius" }, -1.0);
        if (r < 0.0) return c;
        c.valid = true;
        c.x = static_cast<float>(Dbl(s, { "x", "center.x", "centerX" }, 0.0));
        c.z = static_cast<float>(Dbl(s, { "z", "center.z", "centerZ" }, 0.0));
        c.r = static_cast<float>(r);
        return c;
    }

    NexusNet::Match ParseMatch(const Fields& f) {
        NexusNet::Match m;
        const Fields mf = Sub(f, "match");
        if (mf.empty()) return m;
        m.present = true;
        m.server = Str(mf, { "server" });
        m.game = Str(mf, { "game" });
        m.gameName = Str(mf, { "gameName" });
        m.state = Str(mf, { "state" });
        m.mode = Str(mf, { "mode" });
        m.alive = static_cast<int>(Int(mf, { "alive" }));
        m.total = static_cast<int>(Int(mf, { "total" }));
        m.max = static_cast<int>(Int(mf, { "max" }));
        m.waiting = static_cast<int>(Int(mf, { "waiting" }));
        m.started = Int(mf, { "started" }, 0);
        m.duration = Int(mf, { "duration" });
        m.updated = Int(mf, { "updated" }, 0);
        m.zoneState = Str(mf, { "zone.state" });
        m.zonePhase = static_cast<int>(Int(mf, { "zone.phase" }));
        m.zoneSeconds = static_cast<int>(Int(mf, { "zone.seconds" }));
        m.zoneCurrent = ParseCircle(mf, "zone.current");
        m.zoneFrom = ParseCircle(mf, "zone.from");
        m.zoneTo = ParseCircle(mf, "zone.to");
        m.closeStart = Int(mf, { "zone.closeStart" }, 0);
        m.closeEnd = Int(mf, { "zone.closeEnd" }, 0);
        m.priv = Bool(mf, { "private" }, false);
        m.positions = Str(mf, { "positions" });
        if (Find(mf, { "airship.from.x" }) && Find(mf, { "airship.to.x" })) {
            m.airship = true;
            m.airFromX = (float)Dbl(mf, { "airship.from.x" }, 0.0);
            m.airFromZ = (float)Dbl(mf, { "airship.from.z" }, 0.0);
            m.airToX = (float)Dbl(mf, { "airship.to.x" }, 0.0);
            m.airToZ = (float)Dbl(mf, { "airship.to.z" }, 0.0);
            m.airStart = Int(mf, { "airship.start" }, 0);
            m.airEnd = Int(mf, { "airship.end" }, 0);
        }
        m.meAlive = Bool(mf, { "player.alive" }, true);
        m.kills = static_cast<int>(Int(mf, { "player.kills" }));
        m.place = static_cast<int>(Int(mf, { "player.place" }));
        m.team = Str(mf, { "player.team" });
        const int nm = Count(mf, "teammates");
        for (int i = 1; i <= nm && i <= 8; ++i) {
            const Fields t = Sub(mf, "teammates." + std::to_string(i));
            NexusNet::Match::Mate mate;
            mate.name = Str(t, { "name" });
            mate.alive = Bool(t, { "alive" }, true);
            mate.down = Bool(t, { "down" });
            mate.bot = Bool(t, { "bot" });
            mate.kills = static_cast<int>(Int(t, { "kills" }));
            const std::string tx = Str(t, { "x" }), tz = Str(t, { "z" });
            if (!tx.empty() && !tz.empty() && tx != "null" && tz != "null") {   // mort : jamais de position
                mate.hasPos = true;
                mate.x = static_cast<float>(Dbl(t, { "x" }, 0.0));
                mate.z = static_cast<float>(Dbl(t, { "z" }, 0.0));
            }
            if (!mate.name.empty()) m.teammates.push_back(mate);
        }
        return m;
    }

    NexusNet::MatchList ParseMatches(const Fields& f) {
        NexusNet::MatchList l;
        l.state = NexusNet::State::Ok;
        const int n = Count(f, "matches");
        for (int i = 1; i <= n; ++i) {
            const Fields g = Sub(f, "matches." + std::to_string(i));
            NexusNet::LiveMatch m;
            m.server = Str(g, { "server" });
            m.game = Str(g, { "game" });
            m.gameName = Str(g, { "gameName" });
            if (m.gameName.empty()) m.gameName = m.game;
            m.state = Str(g, { "state" });
            m.mode = Str(g, { "mode" });
            m.waiting = static_cast<int>(Int(g, { "waiting" }));
            m.max = static_cast<int>(Int(g, { "max" }));
            m.alive = static_cast<int>(Int(g, { "alive" }));
            m.total = static_cast<int>(Int(g, { "total" }));
            m.duration = Int(g, { "duration" });
            m.updated = Int(g, { "updated" }, 0);
            if (!m.state.empty()) l.matches.push_back(m);
        }
        return l;
    }

    NexusNet::Player ParsePlayer(const Fields& f) {
        NexusNet::Player p;
        p.state = NexusNet::State::Ok;
        p.name = Str(f, { "name" });
        p.rank = Str(f, { "rank" });
        p.level = static_cast<int>(Int(f, { "level" }));
        p.votes = static_cast<int>(Int(f, { "votes" }));
        p.firstSeen = Int(f, { "firstSeen" }, 0);
        p.lastSeen = Int(f, { "lastSeen" }, 0);
        p.online = Bool(f, { "online" });
        p.game = Str(f, { "game" });
        p.gameName = Str(f, { "gameName" });
        p.server = Str(f, { "server" });
        p.headUrl = Str(f, { "head" });
        const Fields br = Sub(f, "stats.battle-royale");
        if (!br.empty()) {
            p.br.present = true;
            p.br.played = Int(br, { "played" });
            p.br.wins = Int(br, { "wins" });
            p.br.kills = Int(br, { "kills" });
            p.br.top10 = Int(br, { "top10" });
            p.br.winRate = static_cast<float>(Dbl(br, { "winRate" }, -1.0));
            p.br.killsPerGame = static_cast<float>(Dbl(br, { "killsPerGame" }, -1.0));
        }
        p.match = ParseMatch(f);
        return p;
    }

    NexusNet::Leaderboard ParseBoard(const Fields& f) {
        NexusNet::Leaderboard b;
        b.state = NexusNet::State::Ok;
        b.game = Str(f, { "game" });
        b.stat = Str(f, { "stat" });
        b.total = Int(f, { "total" });
        const int n = Count(f, "entries");
        for (int i = 1; i <= n; ++i) {
            const Fields e = Sub(f, "entries." + std::to_string(i));
            NexusNet::LbEntry le;
            le.position = static_cast<int>(Int(e, { "position" }, i));
            le.name = Str(e, { "name" });
            le.rank = Str(e, { "rank" });
            le.value = Int(e, { "value" }, 0);
            b.entries.push_back(le);
        }
        return b;
    }

    // /battle-royale/map (format texte) : image, bounds.minX/minZ/maxX/maxZ, places.N.id/name/x/z.
    NexusNet::BrMap ParseMap(const Fields& f) {
        NexusNet::BrMap m;
        m.state = NexusNet::State::Ok;
        m.imageUrl = Str(f, { "image" });
        const double minX = Dbl(f, { "bounds.minX" }, 0.0), minZ = Dbl(f, { "bounds.minZ" }, 0.0);
        const double maxX = Dbl(f, { "bounds.maxX" }, 0.0), maxZ = Dbl(f, { "bounds.maxZ" }, 0.0);
        if (maxX > minX && maxZ > minZ) {
            m.hasBounds = true;
            m.minX = (float)minX; m.minZ = (float)minZ; m.maxX = (float)maxX; m.maxZ = (float)maxZ;
        }
        const int n = Count(f, "places");
        for (int i = 1; i <= n; ++i) {
            const Fields p = Sub(f, "places." + std::to_string(i));
            NexusNet::Place pl;
            pl.name = Str(p, { "name", "id" });
            pl.x = static_cast<float>(Dbl(p, { "x" }, 0.0));
            pl.z = static_cast<float>(Dbl(p, { "z" }, 0.0));
            if (!pl.name.empty()) m.places.push_back(pl);
        }
        return m;
    }

    // ---- Travaux du fil reseau ----------------------------------------------------------
    template <class T>
    void Store(T& dst, Slot& slot, const Response& r, T (*parse)(const Fields&)) {   // g_mutex tenu
        slot.loading = false;
        slot.fetchedAt = GetTickCount64();
        if (r.code == 304) { dst.fetchedAt = slot.fetchedAt; return; }   // rien n'a change (mais confirme)
        if (r.code == 200) {
            dst = parse(ParseText(r.body));
            dst.fetchedAt = slot.fetchedAt;
            slot.etag = r.etag;
            return;
        }
        // Erreur : on garde les dernieres donnees valables
        if (dst.state != NexusNet::State::Ok || r.code == 404) dst.state = StateFor(r.code);
    }

    void DoImage(const std::string& url) {
        std::wstring host, path;
        std::unique_ptr<NexusNet::Image> img;
        if (SplitUrl(url, host, path)) {
            const Response r = HttpGet(host, path, "", 8u << 20);
            if (r.code == 200) {
                int w = 0, h = 0, ch = 0;
                unsigned char* px = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(r.body.data()),
                                                          static_cast<int>(r.body.size()), &w, &h, &ch, 4);
                if (px && w > 0 && h > 0 && w <= 4096 && h <= 4096) {
                    img = std::make_unique<NexusNet::Image>();
                    img->w = w; img->h = h;
                    img->rgba.resize(static_cast<size_t>(w) * h);
                    std::memcpy(img->rgba.data(), px, img->rgba.size() * 4);
                }
                if (px) stbi_image_free(px);
            }
            if (!img) LOG_WARN("Nexus Network : image illisible (%s, HTTP %d)", url.c_str(), r.code);
        }
        std::lock_guard lock(g_mutex);
        if (img) g_images[url] = std::move(img);
    }

    void ResolveIps() {
        addrinfo hints{}; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        std::vector<std::string> ips;
        if (getaddrinfo(NexusNet::kAddress, nullptr, &hints, &res) == 0) {
            for (addrinfo* a = res; a; a = a->ai_next) {
                char buf[64] = {};
                inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(a->ai_addr)->sin_addr, buf, sizeof(buf));
                if (buf[0]) ips.push_back(buf);
            }
            freeaddrinfo(res);
        }
        std::lock_guard lock(g_mutex);
        if (!ips.empty()) g_nexusIps = ips;
        g_ipsAt = GetTickCount64();
    }

    void Run(const std::string& job) {
        if (job == "status") {
            std::string etag; { std::lock_guard l(g_mutex); etag = g_statusSlot.etag; }
            const Response r = Api("/status", etag);
            std::lock_guard l(g_mutex);
            Store(g_status, g_statusSlot, r, &ParseStatus);
        } else if (job.rfind("player:", 0) == 0) {
            const std::string name = job.substr(7), key = Lower(name);
            std::string etag, bearer;
            {
                std::lock_guard l(g_mutex);
                etag = g_playerSlots[key].etag;
                if (!g_apiKey.empty() && key == g_apiKeyFor) bearer = g_apiKey;
            }
            const Response r = Api("/player/" + UrlEncode(name), etag, bearer);
            std::lock_guard l(g_mutex);
            NexusNet::Player& p = g_players[key];
            Store(p, g_playerSlots[key], r, &ParsePlayer);
            if (p.name.empty()) p.name = name;
        } else if (job.rfind("lb:", 0) == 0) {
            const std::string key = job.substr(3);   // jeu/stat/limite
            const size_t a = key.find('/'), b = key.rfind('/');
            std::string etag; { std::lock_guard l(g_mutex); etag = g_boardSlots[key].etag; }
            const Response r = Api("/leaderboard/" + key.substr(0, a) + "/" + key.substr(a + 1, b - a - 1) +
                                   "?limit=" + key.substr(b + 1), etag);
            std::lock_guard l(g_mutex);
            Store(g_boards[key], g_boardSlots[key], r, &ParseBoard);
        } else if (job == "matches") {
            std::string etag; { std::lock_guard l(g_mutex); etag = g_matchesSlot.etag; }
            const Response r = Api("/matches", etag);
            std::lock_guard l(g_mutex);
            Store(g_matches, g_matchesSlot, r, &ParseMatches);
        } else if (job == "map") {
            std::string etag;
            { std::lock_guard l(g_mutex); etag = g_mapSlot.etag; }
            const Response r = Api("/battle-royale/map", etag);
            std::lock_guard l(g_mutex);
            Store(g_map, g_mapSlot, r, &ParseMap);
        } else if (job.rfind("xuid:", 0) == 0) {
            const std::string xuid = job.substr(5);
            const Response r = Api("/player/xuid/" + xuid, "");
            std::string name;
            if (r.code == 200) name = Str(ParseText(r.body), { "name" });
            std::lock_guard l(g_mutex);
            if (!name.empty() && NexusNet::ValidName(name)) {
                g_autoName = name;
                g_autoStatus = "Détecté : " + name;
                LOG_INFO("Nexus Network : pseudo detecte (%s)", name.c_str());
            } else if (r.code == 404) {
                g_autoStatus = "Compte pas encore connu de Nexus Network : connecte-toi une fois au serveur.";
            } else {
                g_autoStatus = "Détection indisponible pour l'instant.";
            }
        } else if (job.rfind("img:", 0) == 0) {
            DoImage(job.substr(4));
        }
    }

    // XUID du dernier compte connecte dans Minecraft : "last_xuid:<nombre>" dans options.txt
    // (le plus recent si plusieurs comptes). Simple lecture de fichier, rien dans le jeu.
    std::string ReadLastXuid() {
        std::string best;
        std::filesystem::file_time_type bestTime{};
        std::error_code ec;
        for (const auto& path : GameOptions::FindOptionsFiles()) {
            std::ifstream in(path);
            std::string line, xuid;
            while (std::getline(in, line)) {
                if (line.rfind("last_xuid:", 0) != 0) continue;
                xuid = line.substr(10);
                while (!xuid.empty() && (xuid.back() == '\r' || xuid.back() == ' ')) xuid.pop_back();
                break;
            }
            if (xuid.empty() || xuid.size() > 20 ||
                !std::all_of(xuid.begin(), xuid.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) continue;
            const auto t = std::filesystem::last_write_time(path, ec);
            if (best.empty() || (!ec && t > bestTime)) { best = xuid; bestTime = t; }
        }
        return best;
    }

    // Toutes les minutes : relit le XUID, et redemande le pseudo s'il a change (ou toutes les
    // 10 min tant qu'il est inconnu : le serveur l'apprend a la 1re connexion du joueur).
    void UpdateAutoName() {
        const ULONGLONG now = GetTickCount64();
        if (g_xuidReadAt && now - g_xuidReadAt < 60000) return;
        g_xuidReadAt = now;
        const std::string xuid = ReadLastXuid();
        std::lock_guard lock(g_mutex);
        if (xuid.empty()) {
            g_autoStatus = "Compte Minecraft introuvable (options.txt).";
            return;
        }
        const bool changed = xuid != g_xuid;
        if (changed) { g_xuid = xuid; g_autoName.clear(); g_autoStatus = "Recherche du pseudo..."; }
        if (changed || (g_autoName.empty() && now - g_xuidAskedAt > 10 * 60 * 1000ULL)) {
            g_xuidAskedAt = now;
            Enqueue("xuid:" + xuid);
        }
    }

    DWORD WINAPI Worker(LPVOID) {
        ResolveIps();
        while (!g_stop.load()) {
            WaitForSingleObject(g_wake, 1000);
            if (GetTickCount64() - g_ipsAt > 10 * 60 * 1000ULL) ResolveIps();
            UpdateAutoName();
            for (;;) {
                if (g_stop.load()) return 0;
                std::string next;
                {
                    std::lock_guard lock(g_mutex);
                    if (g_queue.empty() || GetTickCount64() < g_blockedUntil) break;
                    next = g_queue.front();
                    g_queue.pop_front();
                }
                Run(next);
                Sleep(800);   // au plus ~75 requetes par minute, la limite est de 120
            }
        }
        return 0;
    }

    // Faut-il (re)demander ? g_mutex tenu.
    bool Due(Slot& slot, unsigned maxAgeMs) {
        if (slot.loading) return false;
        if (slot.fetchedAt == 0) return true;
        return maxAgeMs > 0 && GetTickCount64() - slot.fetchedAt > maxAgeMs;
    }
}

void NexusNet::Init() {
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
}

void NexusNet::Shutdown() {
    g_stop = true;
    if (g_wake) SetEvent(g_wake);
    if (g_thread) { WaitForSingleObject(g_thread, 3000); CloseHandle(g_thread); g_thread = nullptr; }
    if (g_wake) { CloseHandle(g_wake); g_wake = nullptr; }
}

NexusNet::Status NexusNet::GetStatus(unsigned maxAgeMs) {
    std::lock_guard lock(g_mutex);
    if (Due(g_statusSlot, maxAgeMs)) {
        g_statusSlot.loading = true;
        if (g_status.state == State::None) g_status.state = State::Loading;
        Enqueue("status");
    }
    return g_status;
}

NexusNet::Player NexusNet::GetPlayer(const std::string& name, unsigned maxAgeMs) {
    Player out;
    if (!ValidName(name)) { out.state = State::NotFound; out.name = name; return out; }
    const std::string key = Lower(name);
    const std::string me = Lower(MyName());
    std::string apiKey = Config::GetSettings().nexusApiKey;
    for (char c : apiKey)                                   // rien d'autre ne va dans l'en-tete
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_' && c != '.') { apiKey.clear(); break; }
    std::lock_guard lock(g_mutex);
    if (apiKey != g_apiKey || me != g_apiKeyFor) {
        if (apiKey != g_apiKey) g_playerSlots[me].etag.clear();   // nouvelle cle : reponse complete
        g_apiKey = apiKey; g_apiKeyFor = me;
    }
    Player& p = g_players[key];
    Slot& slot = g_playerSlots[key];
    if (Due(slot, maxAgeMs)) {
        slot.loading = true;
        if (p.state == State::None) { p.state = State::Loading; p.name = name; }
        Enqueue("player:" + name);
    }
    return p;
}

void NexusNet::RefreshPlayer(const std::string& name) {
    if (!ValidName(name)) return;
    const std::string key = Lower(name);
    std::lock_guard lock(g_mutex);
    Slot& slot = g_playerSlots[key];
    if (slot.loading) return;
    slot.loading = true;
    if (g_players[key].state != State::Ok) { g_players[key].state = State::Loading; g_players[key].name = name; }
    Enqueue("player:" + name);
}

NexusNet::Leaderboard NexusNet::GetLeaderboard(const std::string& game, const std::string& stat, int limit, unsigned maxAgeMs) {
    for (const std::string* s : { &game, &stat })
        for (unsigned char c : *s) if (!std::isalnum(c) && c != '-' && c != '_') return {};
    const std::string key = game + "/" + stat + "/" + std::to_string(std::clamp(limit, 1, 100));
    std::lock_guard lock(g_mutex);
    Leaderboard& b = g_boards[key];
    Slot& slot = g_boardSlots[key];
    if (Due(slot, maxAgeMs)) {
        slot.loading = true;
        if (b.state == State::None) b.state = State::Loading;
        Enqueue("lb:" + key);
    }
    return b;
}

NexusNet::BrMap NexusNet::GetMap(unsigned maxAgeMs) {
    std::lock_guard lock(g_mutex);
    if (g_map.state != State::Ok && g_mapSlot.fetchedAt && !g_mapSlot.loading &&
        GetTickCount64() - g_mapSlot.fetchedAt > 60000)
        g_mapSlot.fetchedAt = 0;            // pas encore recue : nouvel essai chaque minute
    if (Due(g_mapSlot, maxAgeMs)) {
        g_mapSlot.loading = true;
        if (g_map.state == State::None) g_map.state = State::Loading;
        Enqueue("map");
    }
    return g_map;
}

NexusNet::MatchList NexusNet::GetMatches(unsigned maxAgeMs) {
    std::lock_guard lock(g_mutex);
    if (Due(g_matchesSlot, maxAgeMs)) {
        g_matchesSlot.loading = true;
        if (g_matches.state == State::None) g_matches.state = State::Loading;
        Enqueue("matches");
    }
    return g_matches;
}

const NexusNet::Image* NexusNet::GetImage(const std::string& url) {
    if (url.empty()) return nullptr;
    std::lock_guard lock(g_mutex);
    auto it = g_images.find(url);
    if (it != g_images.end()) return it->second.get();
    if (!g_imageTried[url]) {
        g_imageTried[url] = true;
        Enqueue("img:" + url);
    }
    return nullptr;
}

unsigned long long NexusNet::GetTexture(const std::string& url) {
    {
        std::lock_guard lock(g_mutex);
        auto t = g_textures.find(url);
        if (t != g_textures.end()) return t->second;
    }
    const Image* img = GetImage(url);
    if (!img) return 0;
    const unsigned long long id = RenderHook::LoadTexture(reinterpret_cast<const unsigned char*>(img->rgba.data()), img->w, img->h);
    std::lock_guard lock(g_mutex);
    g_textures[url] = id;   // 0 en cas d'echec : on ne reessaie pas a chaque image
    return id;
}

double NexusNet::ServerNow() {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    return (static_cast<double>(u.QuadPart) - 116444736000000000.0) / 1e7 + g_clockSkew.load();
}

bool NexusNet::OnNexus() {
    const Network::ServerInfo srv = Network::GetServer();
    if (!srv.active) return false;
    if (Lower(srv.host).find("nexusmcbe") != std::string::npos) return true;
    std::lock_guard lock(g_mutex);
    return std::find(g_nexusIps.begin(), g_nexusIps.end(), srv.ip) != g_nexusIps.end();
}

bool NexusNet::ValidName(const std::string& n) {
    if (n.size() < 3 || n.size() > 16) return false;
    for (unsigned char c : n) if (!std::isalnum(c) && c != ' ' && c != '_') return false;
    return true;
}

std::string NexusNet::MyName() {
    const Settings& s = Config::GetSettings();
    std::string n = s.nexusName.empty() ? s.hiveName : s.nexusName;
    while (!n.empty() && n.back() == ' ') n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(n.begin());
    return n.empty() ? AutoName() : n;
}

std::string NexusNet::AutoName() {
    std::lock_guard lock(g_mutex);
    return g_autoName;
}

std::string NexusNet::AutoNameStatus() {
    std::lock_guard lock(g_mutex);
    return g_autoStatus;
}

void NexusNet::OpenJoin() {
    // Minecraft Bedrock : ouvre le jeu et propose d'ajouter le serveur a la liste.
    ShellExecuteW(nullptr, L"open", L"minecraft://?addExternalServer=Nexus%20Network|nexusmcbe.net:19132",
                  nullptr, nullptr, SW_SHOWNORMAL);
}

void NexusNet::OpenSite(const char* path) {
    std::string url = std::string(kSite) + (path ? path : "");
    ShellExecuteW(nullptr, L"open", std::wstring(url.begin(), url.end()).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
