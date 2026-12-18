#include "LiveOptions.h"
#include "core/Logger.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {
    std::atomic<bool> g_running{ false };

    // Cles a localiser : plusieurs types (bool, int, float) pour voir comment la valeur est rangee.
    const char* const kTags[] = {
        "gfx_toggleclouds", "gfx_viewbobbing", "gfx_fancyskies", "gfx_viewdistance",
        "gfx_particleviewdistance", "gfx_smoothlighting", "graphics_mode",
    };

    bool Readable(DWORD protect) {
        if (protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
        return (protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_WRITECOPY |
                           PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE_WRITECOPY)) != 0;
    }

    // Parcourt les zones privees lisibles et ecrivables (le tas du jeu).
    template <class F> void ForEachHeapRegion(F&& f) {
        SYSTEM_INFO si; GetSystemInfo(&si);
        uintptr_t a = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
        const uintptr_t end = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
        MEMORY_BASIC_INFORMATION mbi;
        while (a < end && VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof(mbi))) {
            const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && Readable(mbi.Protect) &&
                (mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)))
                f(base, mbi.RegionSize);
            a = base + mbi.RegionSize;
        }
    }

    // Copie protegee (une zone peut etre liberee pendant le scan).
    bool SafeCopy(void* dst, uintptr_t src, size_t n) {
        __try { std::memcpy(dst, reinterpret_cast<const void*>(src), n); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    void HexDump(const char* tag, uintptr_t center) {
        unsigned char buf[0xC0];
        const uintptr_t from = center - 0x60;
        if (!SafeCopy(buf, from, sizeof(buf))) { LOG_INFO("LiveOpt %s : memoire illisible", tag); return; }
        for (int row = 0; row < 0xC0; row += 16) {
            char line[128]; int n = std::snprintf(line, sizeof(line), "LiveOpt %s %+04X :", tag, row - 0x60);
            for (int i = 0; i < 16; ++i) n += std::snprintf(line + n, sizeof(line) - n, " %02X", buf[row + i]);
            LOG_INFO("%s", line);
        }
    }

    void Run() {
        const ULONGLONG t0 = GetTickCount64();
        LOG_INFO("LiveOpt : debut du scan des options en memoire");
        // 1) Buffers texte de chaque cle (MSVC : > 15 caracteres = sur le tas ; sinon dans le std::string).
        struct Hit { const char* tag; std::vector<uintptr_t> text; };
        std::vector<Hit> hits;
        for (const char* t : kTags) hits.push_back({ t, {} });
        std::vector<char> chunk;
        ForEachHeapRegion([&](uintptr_t base, size_t size) {
            const size_t step = 1 << 20;
            for (size_t off = 0; off < size; off += step) {
                const size_t n = std::min(step + 64, size - off);
                chunk.resize(n);
                if (!SafeCopy(chunk.data(), base + off, n)) continue;
                for (auto& h : hits) {
                    const size_t len = std::strlen(h.tag);
                    const char* p = chunk.data(); const char* e = p + n;
                    while ((p = static_cast<const char*>(std::memchr(p, h.tag[0], e - p))) != nullptr) {
                        if (static_cast<size_t>(e - p) > len && std::memcmp(p, h.tag, len) == 0 && p[len] == 0 &&
                            static_cast<size_t>(p - chunk.data()) < step && h.text.size() < 64)
                            h.text.push_back(base + off + (p - chunk.data()));
                        ++p;
                    }
                }
            }
        });
        // 2) Objets std::string qui contiennent ces textes.
        //    Cle courte (<= 15 caracteres, SSO MSVC) : le texte EST l'objet std::string (taille a +0x10).
        //    Cle longue : l'objet pointe vers le texte (ptr a +0, taille a +0x10, capacite a +0x18).
        std::vector<int> shown(hits.size(), 0);
        std::vector<std::pair<uintptr_t, int>> targets;   // texte -> index de la cle (cles longues)
        for (size_t k = 0; k < hits.size(); ++k) {
            const size_t len = std::strlen(hits[k].tag);
            LOG_INFO("LiveOpt %s : %d copie(s) du texte", hits[k].tag, (int)hits[k].text.size());
            for (uintptr_t a : hits[k].text) {
                if (len <= 15) {
                    uint64_t sz = 0, cap = 0;
                    if (shown[k] < 4 && SafeCopy(&sz, a + 0x10, 8) && SafeCopy(&cap, a + 0x18, 8) && sz == len && cap == 15) {
                        LOG_INFO("LiveOpt %s : std::string (SSO) @ 0x%llX", hits[k].tag, (unsigned long long)a);
                        HexDump(hits[k].tag, a); ++shown[k];
                    }
                } else {
                    targets.push_back({ a, (int)k });
                }
            }
        }
        std::sort(targets.begin(), targets.end());
        if (!targets.empty()) {
            const uintptr_t lo = targets.front().first, hi = targets.back().first;
            std::vector<uint64_t> q;
            ForEachHeapRegion([&](uintptr_t base, size_t size) {
                const size_t step = 1 << 20;
                for (size_t off = 0; off + 0x20 <= size; off += step) {
                    const size_t n = std::min(step + 0x20, size - off) & ~size_t(7);
                    q.resize(n / 8);
                    if (!SafeCopy(q.data(), base + off, n)) continue;
                    const size_t count = std::min(step, n) / 8;
                    for (size_t i = 0; i + 3 < q.size() && i < count; ++i) {
                        const uint64_t v = q[i];
                        if (v < lo || v > hi) continue;           // rejet rapide : quasi tous les mots
                        auto it = std::lower_bound(targets.begin(), targets.end(), std::make_pair((uintptr_t)v, -1));
                        if (it == targets.end() || it->first != v) continue;
                        const int k = it->second;
                        const size_t len = std::strlen(hits[k].tag);
                        if (q[i + 2] != len || q[i + 3] < len || q[i + 3] >= 64 || shown[k] >= 4) continue;
                        const uintptr_t sAddr = base + off + i * 8;
                        LOG_INFO("LiveOpt %s : std::string @ 0x%llX (texte 0x%llX)", hits[k].tag,
                                 (unsigned long long)sAddr, (unsigned long long)v);
                        HexDump(hits[k].tag, sAddr); ++shown[k];
                    }
                }
            });
        }
        for (size_t k = 0; k < hits.size(); ++k)
            if (!shown[k]) LOG_INFO("LiveOpt %s : aucun std::string trouve", hits[k].tag);
        LOG_INFO("LiveOpt : scan termine en %llu ms", (unsigned long long)(GetTickCount64() - t0));
    }
}

void LiveOptions::StartDiag() {
    if (g_running.exchange(true)) return;
    std::thread([] { Run(); g_running.store(false); }).detach();
}

bool LiveOptions::DiagRunning() { return g_running.load(); }
