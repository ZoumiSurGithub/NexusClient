#include "Config.h"
#include "Logger.h"
#include "embedded_offsets.h"   // genere par CMake (signatures integrees)
#include <windows.h>
#include <sstream>
#include <cctype>
#include <cstring>
#include <string>
#include <fstream>
#include <cstdio>
#include <algorithm>
#include <iterator>

namespace {
    std::filesystem::path g_folder;        // dossier de la DLL (offsets.ini de developpement)
    std::filesystem::path g_dataFolder;    // %APPDATA%/Nexus (reglages du joueur)
    Offsets g_offsets;
    Settings g_settings;
    std::vector<QuickCommand> g_commands;

    std::wstring Widen(const std::string& v) {
        std::wstring w(v.size(), L'\0');
        w.resize(MultiByteToWideChar(CP_UTF8, 0, v.data(), (int)v.size(), w.data(), (int)w.size()));
        return w;
    }

    std::wstring IniPath(const wchar_t* name) { return (g_folder / name).wstring(); }        // a cote de la DLL
    std::wstring DataPath(const wchar_t* name) { return (g_dataFolder / name).wstring(); }    // dans AppData

    // Les signatures sont integrees dans la DLL sous forme obfusquee (XOR). On les dechiffre,
    // on les ecrit dans un fichier temporaire unique juste le temps de les lire, puis on
    // l'ecrase et on le supprime. Aucun offsets.ini en clair n'est livre aux joueurs.
    std::string DecodeEmbeddedOffsets() {
        std::string out(kEmbeddedOffsetsLen, '\0');
        for (unsigned i = 0; i < kEmbeddedOffsetsLen; ++i)
            out[i] = static_cast<char>(kEmbeddedOffsets[i] ^ kEmbeddedOffsetsKey[i % sizeof(kEmbeddedOffsetsKey)]);
        return out;
    }

    // Renvoie le chemin d'un fichier offsets a lire, et met cleanup=true si c'est un temporaire a effacer.
    std::wstring ResolveOffsetsFile(bool& cleanup) {
        cleanup = false;
        // 1) offsets.ini a cote de la DLL : prioritaire (confort de developpement, edition a chaud)
        const std::wstring external = IniPath(L"offsets.ini");
        if (GetFileAttributesW(external.c_str()) != INVALID_FILE_ATTRIBUTES) {
            LOG_INFO("offsets.ini externe detecte, utilise a la place des signatures integrees");
            return external;
        }
        // 2) sinon, les signatures integrees dans la DLL
        if (kEmbeddedOffsetsLen == 0) {
            LOG_WARN("Aucun offsets.ini et aucune signature integree : les modules resteront inactifs");
            return external;   // n'existe pas : les lectures renverront les valeurs par defaut
        }
        wchar_t dir[MAX_PATH], file[MAX_PATH];
        if (GetTempPathW(MAX_PATH, dir) == 0 || GetTempFileNameW(dir, L"nx", 0, file) == 0) {
            LOG_ERROR("Fichier temporaire impossible : signatures integrees illisibles");
            return external;
        }
        const std::string data = DecodeEmbeddedOffsets();
        HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
            CloseHandle(h);
        }
        cleanup = true;
        return file;
    }

    void ShredAndDelete(const std::wstring& file) {
        HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER size{};
            if (GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart < 1 << 20) {
                std::string zeros(static_cast<size_t>(size.QuadPart), '\0');
                DWORD w = 0;
                WriteFile(h, zeros.data(), static_cast<DWORD>(zeros.size()), &w, nullptr);
            }
            CloseHandle(h);
        }
        DeleteFileW(file.c_str());
    }

    std::string ReadStr(const wchar_t* file, const wchar_t* section, const wchar_t* key, const char* def = "") {
        char buf[2048];
        std::wstring wdef(def, def + strlen(def));
        wchar_t wbuf[2048];
        GetPrivateProfileStringW(section, key, wdef.c_str(), wbuf, 2048, file);
        WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, sizeof(buf), nullptr, nullptr);
        // retire les commentaires en fin de ligne
        std::string s = buf;
        if (auto p = s.find(';'); p != std::string::npos) s.erase(p);
        while (!s.empty() && isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        return s;
    }

    long long ReadInt(const wchar_t* file, const wchar_t* section, const wchar_t* key, long long def) {
        std::string s = ReadStr(file, section, key);
        if (s.empty()) return def;
        try { return std::stoll(s, nullptr, 0); } // accepte 0x...
        catch (...) { LOG_WARN("Valeur invalide pour %ls/%ls : '%s'", section, key, s.c_str()); return def; }
    }

    float ReadFloat(const wchar_t* file, const wchar_t* section, const wchar_t* key, float def) {
        std::string s = ReadStr(file, section, key);
        if (s.empty()) return def;
        try { return std::stof(s); } catch (...) { return def; }
    }

    void WriteVal(const wchar_t* file, const wchar_t* section, const wchar_t* key, const std::wstring& v) {
        WritePrivateProfileStringW(section, key, v.c_str(), file);
    }
}

void Config::Init(const std::filesystem::path& moduleFolder, const std::filesystem::path& dataFolder) {
    g_folder = moduleFolder;
    g_dataFolder = dataFolder;
    std::error_code ec;
    std::filesystem::create_directories(g_dataFolder, ec);

    // Migration : si un ancien client.ini / commands.txt est a cote de la DLL et qu'il n'y a
    // rien dans AppData, on le recopie (les joueurs ne perdent pas leurs reglages).
    for (const wchar_t* name : { L"client.ini", L"commands.txt" }) {
        const auto dst = g_dataFolder / name, src = g_folder / name;
        if (!std::filesystem::exists(dst, ec) && std::filesystem::exists(src, ec))
            std::filesystem::copy_file(src, dst, ec);
    }

    LoadOffsets();
    LoadSettings();
    LoadCommands();
}

void Config::LoadOffsets() {
    bool cleanup = false;
    const std::wstring f = ResolveOffsetsFile(cleanup);
    Offsets o;
    o.playerHookSig       = ReadStr(f.c_str(), L"player", L"hook_signature");
    o.playerHookArg       = static_cast<int>(ReadInt(f.c_str(), L"player", L"hook_argument", 0));
    std::stringstream chain(ReadStr(f.c_str(), L"player", L"pointer_chain"));
    for (std::string part; std::getline(chain, part, ',');) {
        try { if (!part.empty()) o.playerChain.push_back(static_cast<ptrdiff_t>(std::stoll(part, nullptr, 0))); }
        catch (...) { LOG_WARN("pointer_chain invalide : '%s'", part.c_str()); }
    }

    o.getArmorSig        = ReadStr(f.c_str(), L"functions", L"Actor_getArmor");
    o.getSelectedItemSig = ReadStr(f.c_str(), L"functions", L"Player_getSelectedItem");
    o.getDamageValueSig  = ReadStr(f.c_str(), L"functions", L"ItemStackBase_getDamageValue");
    o.getHoverNameSig    = ReadStr(f.c_str(), L"functions", L"ItemStackBase_getHoverName");

    o.itemCountOffset       = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"items", L"item_count_offset", 0x22));
    o.itemIdStringOffset    = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"items", L"item_id_string_offset", 0xD8));
    o.playerSupplies        = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"items", L"player_supplies", 0x5E0));
    o.invInventory          = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"items", L"inventory_ptr", 0xB8));
    o.invSelectedSlot       = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"items", L"selected_slot", 0x10));
    o.inventoryGetItemIndex = static_cast<int>(ReadInt(f.c_str(), L"items", L"getitem_vtable_index", 7));

    o.itemStackItem         = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"offsets", L"ItemStackBase_item", 0x8));
    o.itemStackCount        = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"offsets", L"ItemStackBase_count", -1));
    o.itemGetMaxDamageIndex = static_cast<int>(ReadInt(f.c_str(), L"vtable", L"Item_getMaxDamage", -1));

    auto readChain = [&](const wchar_t* key) {
        std::vector<ptrdiff_t> out;
        std::stringstream ss(ReadStr(f.c_str(), L"entities", key));
        for (std::string part; std::getline(ss, part, ',');) {
            try { if (!part.empty()) out.push_back(static_cast<ptrdiff_t>(std::stoll(part, nullptr, 0))); }
            catch (...) { LOG_WARN("entities.%ls invalide : '%s'", key, part.c_str()); }
        }
        return out;
    };
    o.entityHookSig        = ReadStr(f.c_str(), L"entities", L"hook_signature");
    o.entityHookArg        = static_cast<int>(ReadInt(f.c_str(), L"entities", L"hook_argument", 0));
    o.positionChain        = readChain(L"position_chain");
    o.rotationChain        = readChain(L"rotation_chain");
    o.aabbChain            = readChain(L"aabb_chain");
    o.getHealthSig         = ReadStr(f.c_str(), L"entities", L"Actor_getHealth");
    o.getMaxHealthSig      = ReadStr(f.c_str(), L"entities", L"Actor_getMaxHealth");
    o.getEntityTypeIdIndex = static_cast<int>(ReadInt(f.c_str(), L"entities", L"vtable_getEntityTypeId", -1));
    o.getNameTagIndex      = static_cast<int>(ReadInt(f.c_str(), L"entities", L"vtable_getNameTag", -1));
    o.canSeeSig            = ReadStr(f.c_str(), L"entities", L"Actor_canSee");
    o.isInvisibleIndex     = static_cast<int>(ReadInt(f.c_str(), L"entities", L"vtable_isInvisible", -1));
    o.ciMinecraft          = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"clientinstance_minecraft", 0x1D0));
    o.mcGameSession        = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"minecraft_gamesession", 0xD0));
    o.gsLevel              = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"gamesession_level", 0x40));
    o.levelActorListVtIdx  = static_cast<int>(ReadInt(f.c_str(), L"entities", L"vtable_getRuntimeActorList", 0x145));
    o.levelActorStorage    = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"level_actor_storage", 0x4B8));
    o.actorResolverRva     = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"actor_resolver_rva", 0x32B47A0));
    o.actorOwnerHash       = static_cast<unsigned int>(ReadInt(f.c_str(), L"entities", L"actor_owner_hash", 0x85B93800LL));
    o.actorStateVector     = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"actor_statevector", 0x248));
    o.actorRotation        = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"actor_rotation", 0x258));
    o.actorRenderPos       = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"actor_renderpos", 0x5B0));
    o.actorAABB            = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"actor_aabb", 0x250));
    o.actorNameTag         = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"actor_nametag", 0x19E8));
    o.clientRegionVtIdx    = ReadInt(f.c_str(), L"entities", L"client_region_vtidx", 0x1D);
    o.bsGetBlockVtIdx      = ReadInt(f.c_str(), L"entities", L"bs_getblock_vtidx", 0x2);
    o.actorRegion          = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"minimap", L"actor_region", 0x6D0));
    o.regionHolder         = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"minimap", L"region_holder", 0x1F8));
    o.holderRegion         = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"minimap", L"holder_region", 0x100));
    o.blockLegacyPtr       = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"minimap", L"block_legacy_ptr", 0x68));
    o.blockLegacyName      = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"minimap", L"blocklegacy_name", 0x98));
    o.vtIsPlayer           = ReadInt(f.c_str(), L"entities", L"vt_isplayer", 170);
    o.vtIsMob              = ReadInt(f.c_str(), L"entities", L"vt_ismob", 94);
    o.vtIsMonster          = ReadInt(f.c_str(), L"entities", L"vt_ismonster", 222);
    o.mcGameRenderer       = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"minecraftgame_gamerenderer", 0x1680));
    o.grViewMatrix         = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"gamerenderer_viewmatrix", 0x3C0));
    o.grProjMatrix         = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"entities", L"gamerenderer_projmatrix", 0x440));

    o.zoomRenderLevelSig = ReadStr(f.c_str(), L"zoom", L"renderlevel_signature",
        "call:E8 ? ? ? ? 31 FF 48 8B 86 ? ? ? ? 48 85 C0");
    o.lrpOffset  = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"zoom", L"lrp_offset", 0x480));
    o.fovXOffset = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"zoom", L"fovx_offset", 0xF50));
    o.fovYOffset = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"zoom", L"fovy_offset", 0xF64));

    o.attackSig = ReadStr(f.c_str(), L"combo", L"attack_signature",
        "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC ? ? ? ? 48 8D AC 24 ? ? ? ? 0F 29 B5 ? ? ? ? "
        "48 C7 85 ? ? ? ? ? ? ? ? 4D 89 CD 4D 89 C6 48 89 D6 48 89 CF");
    o.invulnTimeOffset = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"combo", L"invuln_offset", 0x1C4));
    o.nametagSig      = ReadStr(f.c_str(), L"nametag", L"hook_signature");
    o.tpNametagSig    = ReadStr(f.c_str(), L"nametag", L"thirdperson_signature",
        "74 ? 48 8B 03 48 8B 80 ? ? ? ? 48 89 D9 FF 15 ? ? ? ? 90 84 C0 75 ? 48 8B 4B");
    o.getPerspectiveSig = ReadStr(f.c_str(), L"nametag", L"getperspective_signature",
        "48 83 EC 38 48 8B 05 ? ? ? ? 48 31 E0 48 89 44 24 ? 48 8B 01 48 8B 40 08 48 8D 54 24 ? 41 B8 03 00 00 00");
    o.optionsOffset   = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"nametag", L"options_offset", 0xE00));
    o.nametagActorArg = static_cast<int>(ReadInt(f.c_str(), L"nametag", L"actor_argument", 0));

    o.sprintHookSig = ReadStr(f.c_str(), L"autosprint", L"hook_signature");
    o.sprintHookArg = static_cast<int>(ReadInt(f.c_str(), L"autosprint", L"hook_argument", 0));
    o.sprintOffset  = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"autosprint", L"sprint_offset", 0x11));
    o.sprintRawState = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"autosprint", L"raw_state_offset", 0x10));
    o.sprintBit      = static_cast<int>(ReadInt(f.c_str(), L"autosprint", L"sprint_bit", 8));
    o.sprintFwdMask  = static_cast<uint32_t>(ReadInt(f.c_str(), L"autosprint", L"forward_mask", 0x2600));
    o.sprintSneakBit = static_cast<int>(ReadInt(f.c_str(), L"autosprint", L"sneak_bit", 0));

    // --- [pointers] : chaines module+offsets (vie, durabilite d'armure) ---------
    auto readPtrChain = [&](const wchar_t* key, PtrChain& pc) {
        pc.offs.clear();
        std::stringstream ss(ReadStr(f.c_str(), L"pointers", key));
        for (std::string part; std::getline(ss, part, ',');) {
            while (!part.empty() && isspace(static_cast<unsigned char>(part.front()))) part.erase(part.begin());
            while (!part.empty() && isspace(static_cast<unsigned char>(part.back())))  part.pop_back();
            if (part.empty()) continue;
            try { pc.offs.push_back(static_cast<ptrdiff_t>(std::stoll(part, nullptr, 0))); }
            catch (...) { LOG_WARN("pointers.%ls invalide : '%s'", key, part.c_str()); }
        }
        pc.set = pc.offs.size() >= 2;   // au moins une base + un offset de champ
    };
    readPtrChain(L"health",     o.healthChain);
    readPtrChain(L"health_max", o.maxHealthChain);
    readPtrChain(L"helmet",     o.armorChain[0]);
    readPtrChain(L"chest",      o.armorChain[1]);
    readPtrChain(L"legs",       o.armorChain[2]);
    readPtrChain(L"boots",      o.armorChain[3]);
    o.armorMax[0] = static_cast<int>(ReadInt(f.c_str(), L"pointers", L"helmet_max", 363));
    o.armorMax[1] = static_cast<int>(ReadInt(f.c_str(), L"pointers", L"chest_max",  528));
    o.armorMax[2] = static_cast<int>(ReadInt(f.c_str(), L"pointers", L"legs_max",   495));
    o.armorMax[3] = static_cast<int>(ReadInt(f.c_str(), L"pointers", L"boots_max",  429));

    // --- [client] : resolution stable du LocalPlayer via ClientInstance ---
    o.platformSig               = ReadStr(f.c_str(), L"client", L"platform_gamecore_sig");
    o.clientGetLocalPlayerIndex = static_cast<int>(ReadInt(f.c_str(), L"client", L"getlocalplayer_index", 0x1E));

    // --- [render] : rendu d'items via le jeu ---
    o.setupAndRenderSig = ReadStr(f.c_str(), L"render", L"setupandrender_sig");
    o.renderGuiItemSig  = ReadStr(f.c_str(), L"render", L"renderguiitem_sig");
    o.baseActorCtxSig   = ReadStr(f.c_str(), L"render", L"baseactorctx_sig");
    o.uictxCinst        = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"render", L"uictx_cinst", 0x8));
    o.uictxScreenCtx    = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"render", L"uictx_screen_context", 0x10));
    o.ciMinecraftGame   = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"render", L"clientinstance_minecraftgame", 0x1D0));
    o.barcItemRenderer  = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"render", L"baseactorctx_itemrenderer", 0x58));
    o.ciGuiData         = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"render", L"clientinstance_guidata", 0x668));
    o.gdGuiScale        = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"render", L"guidata_guiscale", 0x5C));
    o.gdGuiScaleFrac    = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"render", L"guidata_guiscalefrac", 0x60));
    o.gdScreenSize      = static_cast<ptrdiff_t>(ReadInt(f.c_str(), L"render", L"guidata_screensize", 0x40));

    g_offsets = std::move(o);
    if (cleanup) ShredAndDelete(f);
    LOG_INFO("Signatures chargees (%zu niveaux dans la chaine joueur)", g_offsets.playerChain.size());
}

namespace {
// Lit les reglages d'un fichier .ini (client.ini, ou un profil de HUD) par-dessus les valeurs actuelles :
// une cle absente garde sa valeur.
void LoadSettingsFile(const std::wstring& f) {
    const wchar_t* f_ = f.c_str();
    Settings& s = g_settings;
    s.armorEnabled   = ReadInt(f_, L"armor", L"enabled", s.armorEnabled) != 0;
    s.armorX         = ReadFloat(f_, L"armor", L"x", s.armorX);
    s.armorY         = ReadFloat(f_, L"armor", L"y", s.armorY);
    s.armorAnchor    = (int)ReadInt(f_, L"armor", L"anchor", s.armorAnchor);
    s.armorMargin    = ReadFloat(f_, L"armor", L"margin", s.armorMargin);
    s.armorHotbarY   = ReadFloat(f_, L"armor", L"hotbar_y", s.armorHotbarY);
    s.scale          = ReadFloat(f_, L"armor", L"scale", s.scale);
    s.layout         = static_cast<int>(ReadInt(f_, L"armor", L"layout", s.layout));
    s.valueMode      = static_cast<int>(ReadInt(f_, L"armor", L"value_mode", s.valueMode));
    s.armorDisplayMode = static_cast<int>(ReadInt(f_, L"armor", L"display_mode", s.armorDisplayMode));
    s.showHeldItem   = ReadInt(f_, L"armor", L"show_held_item", s.showHeldItem) != 0;
    s.lowThreshold   = static_cast<int>(ReadInt(f_, L"armor", L"low_threshold", s.lowThreshold));
    s.bgAlpha        = ReadFloat(f_, L"armor", L"background_alpha", s.bgAlpha);
    s.armorBgAlpha   = ReadFloat(f_, L"armor", L"bg_transparency", s.armorBgAlpha);
    s.fpsEnabled     = ReadInt(f_, L"fps", L"enabled", s.fpsEnabled) != 0;
    s.fpsX           = ReadFloat(f_, L"fps", L"x", s.fpsX);
    s.fpsY           = ReadFloat(f_, L"fps", L"y", s.fpsY);
    s.fpsAnchor      = static_cast<int>(ReadInt(f_, L"fps", L"anchor", s.fpsAnchor));
    s.fpsMargin      = ReadFloat(f_, L"fps", L"margin", s.fpsMargin);
    s.fpsHotbarY     = ReadFloat(f_, L"fps", L"hotbar_y", s.fpsHotbarY);
    s.fpsScale       = ReadFloat(f_, L"fps", L"scale", s.fpsScale);
    s.fpsBgAlpha     = ReadFloat(f_, L"fps", L"bg_transparency", s.fpsBgAlpha);
    s.fpsColorMode   = static_cast<int>(ReadInt(f_, L"fps", L"color_mode", s.fpsColorMode));
    s.fpsBackground  = ReadInt(f_, L"fps", L"background", s.fpsBackground) != 0;
    s.fpsShowMs      = ReadInt(f_, L"fps", L"show_ms", s.fpsShowMs) != 0;
    s.fpsShowLabel   = ReadInt(f_, L"fps", L"show_label", s.fpsShowLabel) != 0;
    s.fpsInterval    = ReadFloat(f_, L"fps", L"interval", s.fpsInterval);
    s.fpsTarget      = static_cast<int>(ReadInt(f_, L"fps", L"target", s.fpsTarget));
    s.autoSprint     = ReadInt(f_, L"movement", L"auto_sprint", s.autoSprint) != 0;
    s.showOwnNametag = ReadInt(f_, L"nametag", L"show_own", s.showOwnNametag) != 0;
    s.zoomEnabled    = ReadInt(f_, L"zoom", L"enabled", s.zoomEnabled) != 0;
    s.zoomKey        = static_cast<int>(ReadInt(f_, L"zoom", L"key", s.zoomKey));
    s.zoomMode       = static_cast<int>(ReadInt(f_, L"zoom", L"mode", s.zoomMode));
    s.zoomFactor     = ReadFloat(f_, L"zoom", L"factor", s.zoomFactor);
    s.zoomSmooth     = ReadInt(f_, L"zoom", L"smooth", s.zoomSmooth) != 0;
    s.zoomIndicator  = ReadInt(f_, L"zoom", L"indicator", s.zoomIndicator) != 0;
    s.zoomHudX       = ReadFloat(f_, L"zoom", L"hud_x", s.zoomHudX);
    s.zoomHudY       = ReadFloat(f_, L"zoom", L"hud_y", s.zoomHudY);
    s.zoomAnchor     = static_cast<int>(ReadInt(f_, L"zoom", L"hud_anchor", s.zoomAnchor));
    s.zoomHudScale   = ReadFloat(f_, L"zoom", L"hud_scale", s.zoomHudScale);
    s.zoomBgAlpha    = ReadFloat(f_, L"zoom", L"bg_transparency", s.zoomBgAlpha);
    s.zoomHudMargin  = ReadFloat(f_, L"zoom", L"hud_margin", s.zoomHudMargin);
    s.zoomHotbarY    = ReadFloat(f_, L"zoom", L"hotbar_y", s.zoomHotbarY);
    s.healthEnabled  = ReadInt(f_, L"health", L"enabled", s.healthEnabled) != 0;
    s.hpPlayers      = ReadInt(f_, L"health", L"players", s.hpPlayers) != 0;
    s.hpAnimals      = ReadInt(f_, L"health", L"animals", s.hpAnimals) != 0;
    s.hpMonsters     = ReadInt(f_, L"health", L"monsters", s.hpMonsters) != 0;
    s.hpOthers       = ReadInt(f_, L"health", L"others", s.hpOthers) != 0;
    s.hpMaxDistance  = ReadFloat(f_, L"health", L"max_distance", s.hpMaxDistance);
    s.hpThroughWalls = ReadInt(f_, L"health", L"through_walls", s.hpThroughWalls) != 0;
    s.hpHideFull     = ReadInt(f_, L"health", L"hide_full", s.hpHideFull) != 0;
    s.hpShowValue    = ReadInt(f_, L"health", L"show_value", s.hpShowValue) != 0;
    s.hpShowName     = ReadInt(f_, L"health", L"show_name", s.hpShowName) != 0;
    s.thirdPersonNametag = ReadInt(f_, L"nametag", L"third_person", s.thirdPersonNametag) != 0;
    s.hpShowNames    = ReadInt(f_, L"health", L"show_names", s.hpShowNames) != 0;
    s.hpBarScale     = ReadFloat(f_, L"health", L"bar_scale", s.hpBarScale);
    s.cpsComboEnabled = ReadInt(f_, L"cps", L"module_enabled", s.cpsComboEnabled) != 0;
    s.reachEnabled   = ReadInt(f_, L"cps", L"reach", s.reachEnabled) != 0;
    s.reachTakenEnabled = ReadInt(f_, L"cps", L"reach_taken", s.reachTakenEnabled) != 0;
    s.cpsEnabled     = ReadInt(f_, L"cps", L"enabled", s.cpsEnabled) != 0;
    s.cpsX           = ReadFloat(f_, L"cps", L"x", s.cpsX);
    s.cpsY           = ReadFloat(f_, L"cps", L"y", s.cpsY);
    s.cpsScale       = ReadFloat(f_, L"cps", L"scale", s.cpsScale);
    s.cpsBgAlpha     = ReadFloat(f_, L"cps", L"bg_transparency", s.cpsBgAlpha);
    s.cpsShowRight   = ReadInt(f_, L"cps", L"show_right", s.cpsShowRight) != 0;
    s.cpsAnchor      = static_cast<int>(ReadInt(f_, L"cps", L"anchor", s.cpsAnchor));
    s.cpsMargin      = ReadFloat(f_, L"cps", L"margin", s.cpsMargin);
    s.cpsHotbarY     = ReadFloat(f_, L"cps", L"hotbar_y", s.cpsHotbarY);
    s.comboEnabled   = ReadInt(f_, L"combo", L"enabled", s.comboEnabled) != 0;
    s.comboX         = ReadFloat(f_, L"combo", L"x", s.comboX);
    s.comboY         = ReadFloat(f_, L"combo", L"y", s.comboY);
    s.comboScale     = ReadFloat(f_, L"combo", L"scale", s.comboScale);
    s.comboShowMax   = ReadInt(f_, L"combo", L"show_max", s.comboShowMax) != 0;
    s.comboResetMs   = static_cast<int>(ReadInt(f_, L"combo", L"reset_ms", s.comboResetMs));
    s.comboAnchor    = static_cast<int>(ReadInt(f_, L"combo", L"anchor", s.comboAnchor));
    s.comboMargin    = ReadFloat(f_, L"combo", L"margin", s.comboMargin);
    s.demoMode       = ReadInt(f_, L"general", L"demo_mode", s.demoMode) != 0;
    s.discordEnabled = ReadInt(f_, L"discord", L"enabled", s.discordEnabled) != 0;
    s.discordShowIp      = ReadInt(f_, L"discord", L"show_ip", s.discordShowIp) != 0;
    s.discordShowPlayers = ReadInt(f_, L"discord", L"show_players", s.discordShowPlayers) != 0;
    s.discordShowPing    = ReadInt(f_, L"discord", L"show_ping", s.discordShowPing) != 0;
    s.discordShowMotd    = ReadInt(f_, L"discord", L"show_motd", s.discordShowMotd) != 0;
    s.discordButtons     = ReadInt(f_, L"discord", L"buttons", s.discordButtons) != 0;
    s.chatKey        = static_cast<int>(ReadInt(f_, L"chat", L"open_key", s.chatKey));
    s.chatOverlay    = ReadInt(f_, L"chat", L"overlay", s.chatOverlay) != 0;
    s.chatOverlaySide = static_cast<int>(ReadInt(f_, L"chat", L"overlay_side", s.chatOverlaySide));
    s.chatOverlayBottom = ReadFloat(f_, L"chat", L"overlay_bottom", s.chatOverlayBottom);
    // Le jeu est TOUJOURS bloque quand le menu est ouvert (demande de Zoumi, dec. 2026) :
    // l'ancien choix "Desactive" (2) laissait passer clics et touches au jeu. On l'ignore.
    s.menuBlockMode  = 0;
    s.accent[0]      = ReadFloat(f_, L"ui", L"accent_r", s.accent[0]);
    s.accent[1]      = ReadFloat(f_, L"ui", L"accent_g", s.accent[1]);
    s.accent[2]      = ReadFloat(f_, L"ui", L"accent_b", s.accent[2]);
    s.accentRainbow      = ReadInt (f_, L"ui", L"accent_rainbow", s.accentRainbow) != 0;
    s.accentRainbowSpeed = ReadFloat(f_, L"ui", L"accent_rainbow_speed", s.accentRainbowSpeed);
    s.welcomeMessage     = ReadInt (f_, L"ui", L"welcome_message", s.welcomeMessage) != 0;
    s.menuCloseOnTeleport = ReadInt(f_, L"ui", L"menu_close_on_tp", s.menuCloseOnTeleport) != 0;
    s.devMenuOnBlur      = ReadInt (f_, L"ui", L"dev_menu_on_blur", s.devMenuOnBlur) != 0;
    s.menuSort           = std::clamp(static_cast<int>(ReadInt(f_, L"ui", L"menu_sort", s.menuSort)), 0, 4);
    s.menuFilter         = std::clamp(static_cast<int>(ReadInt(f_, L"ui", L"menu_filter", s.menuFilter)), 0, 3);
    s.screenshotEnabled  = ReadInt (f_, L"screenshot", L"enabled", s.screenshotEnabled) != 0;
    s.screenshotKey      = static_cast<int>(ReadInt(f_, L"screenshot", L"key", s.screenshotKey));
    if (s.screenshotKey == 1 || s.screenshotKey == 2) s.screenshotKey = 0x71;   // clic gauche/droit -> F2 (securite)

    // Boussole
    s.compassEnabled     = ReadInt (f_, L"compass", L"enabled", s.compassEnabled) != 0;
    s.compassX           = ReadFloat(f_, L"compass", L"x", s.compassX);
    s.compassY           = ReadFloat(f_, L"compass", L"y", s.compassY);
    s.compassAnchor      = static_cast<int>(ReadInt(f_, L"compass", L"anchor", s.compassAnchor));
    s.compassMargin      = ReadFloat(f_, L"compass", L"margin", s.compassMargin);
    s.compassHotbarY     = ReadFloat(f_, L"compass", L"hotbar_y", s.compassHotbarY);
    s.compassScale       = ReadFloat(f_, L"compass", L"scale", s.compassScale);
    s.compassBgAlpha     = ReadFloat(f_, L"compass", L"bg_transparency", s.compassBgAlpha);
    s.compassWidth       = ReadFloat(f_, L"compass", L"width", s.compassWidth);
    s.compassFov         = ReadFloat(f_, L"compass", L"fov", s.compassFov);
    s.compassShowDegrees = ReadInt (f_, L"compass", L"show_degrees", s.compassShowDegrees) != 0;
    s.compassShowInter   = ReadInt (f_, L"compass", L"show_inter", s.compassShowInter) != 0;

    // Mini-map
    s.minimapEnabled     = ReadInt (f_, L"minimap", L"enabled", s.minimapEnabled) != 0;
    s.minimapX           = ReadFloat(f_, L"minimap", L"x", s.minimapX);
    s.minimapY           = ReadFloat(f_, L"minimap", L"y", s.minimapY);
    s.minimapAnchor      = static_cast<int>(ReadInt(f_, L"minimap", L"anchor", s.minimapAnchor));
    s.minimapMargin      = ReadFloat(f_, L"minimap", L"margin", s.minimapMargin);
    s.minimapHotbarY     = ReadFloat(f_, L"minimap", L"hotbar_y", s.minimapHotbarY);
    s.minimapScale       = ReadFloat(f_, L"minimap", L"scale", s.minimapScale);
    s.minimapBgAlpha     = ReadFloat(f_, L"minimap", L"bg_transparency", s.minimapBgAlpha);
    s.minimapSize        = ReadFloat(f_, L"minimap", L"size", s.minimapSize);
    s.minimapRadius      = static_cast<int>(ReadInt(f_, L"minimap", L"radius", s.minimapRadius));
    s.minimapCircle      = ReadInt (f_, L"minimap", L"circle", s.minimapCircle) != 0;
    s.minimapCoords      = ReadInt (f_, L"minimap", L"coords", s.minimapCoords) != 0;
    s.minimapRotate      = ReadInt (f_, L"minimap", L"rotate", s.minimapRotate) != 0;
    s.minimapTerrain     = ReadInt (f_, L"minimap", L"terrain", s.minimapTerrain) != 0;
    s.minimapCaves       = ReadInt (f_, L"minimap", L"caves", s.minimapCaves) != 0;
    s.minimapGrid        = ReadInt (f_, L"minimap", L"grid", s.minimapGrid) != 0;
    s.minimapEntities    = ReadInt (f_, L"minimap", L"entities", s.minimapEntities) != 0;
    s.minimapHeads       = ReadInt (f_, L"minimap", L"heads", s.minimapHeads) != 0;
    s.minimapPlayers     = ReadInt (f_, L"minimap", L"players", s.minimapPlayers) != 0;
    s.minimapAnimals     = ReadInt (f_, L"minimap", L"animals", s.minimapAnimals) != 0;
    s.minimapMonsters    = ReadInt (f_, L"minimap", L"monsters", s.minimapMonsters) != 0;

    // Modules vanilla : coordonnees, touches, horloge, vitesse, points de repere, alerte durabilite
    s.coordsEnabled = ReadInt(f_, L"coords", L"enabled", s.coordsEnabled) != 0;
    s.coordsX = ReadFloat(f_, L"coords", L"x", s.coordsX);
    s.coordsY = ReadFloat(f_, L"coords", L"y", s.coordsY);
    s.coordsAnchor = static_cast<int>(ReadInt(f_, L"coords", L"anchor", s.coordsAnchor));
    s.coordsMargin = ReadFloat(f_, L"coords", L"margin", s.coordsMargin);
    s.coordsHotbarY = ReadFloat(f_, L"coords", L"hotbar_y", s.coordsHotbarY);
    s.coordsScale = ReadFloat(f_, L"coords", L"scale", s.coordsScale);
    s.coordsBgAlpha = ReadFloat(f_, L"coords", L"bg_transparency", s.coordsBgAlpha);
    s.coordsShowDir = ReadInt(f_, L"coords", L"show_dir", s.coordsShowDir) != 0;
    s.coordsShowChunk = ReadInt(f_, L"coords", L"show_chunk", s.coordsShowChunk) != 0;
    s.coordsShowNether = ReadInt(f_, L"coords", L"show_nether", s.coordsShowNether) != 0;
    s.keysEnabled = ReadInt(f_, L"keys", L"enabled", s.keysEnabled) != 0;
    s.keysX = ReadFloat(f_, L"keys", L"x", s.keysX);
    s.keysY = ReadFloat(f_, L"keys", L"y", s.keysY);
    s.keysAnchor = static_cast<int>(ReadInt(f_, L"keys", L"anchor", s.keysAnchor));
    s.keysMargin = ReadFloat(f_, L"keys", L"margin", s.keysMargin);
    s.keysHotbarY = ReadFloat(f_, L"keys", L"hotbar_y", s.keysHotbarY);
    s.keysScale = ReadFloat(f_, L"keys", L"scale", s.keysScale);
    s.keysBgAlpha = ReadFloat(f_, L"keys", L"bg_transparency", s.keysBgAlpha);
    s.keysShowMouse = ReadInt(f_, L"keys", L"show_mouse", s.keysShowMouse) != 0;
    s.keysShowSpace = ReadInt(f_, L"keys", L"show_space", s.keysShowSpace) != 0;
    s.keysShowCps = ReadInt(f_, L"keys", L"show_cps", s.keysShowCps) != 0;
    s.clockEnabled = ReadInt(f_, L"clock", L"enabled", s.clockEnabled) != 0;
    s.clockX = ReadFloat(f_, L"clock", L"x", s.clockX);
    s.clockY = ReadFloat(f_, L"clock", L"y", s.clockY);
    s.clockAnchor = static_cast<int>(ReadInt(f_, L"clock", L"anchor", s.clockAnchor));
    s.clockMargin = ReadFloat(f_, L"clock", L"margin", s.clockMargin);
    s.clockHotbarY = ReadFloat(f_, L"clock", L"hotbar_y", s.clockHotbarY);
    s.clockScale = ReadFloat(f_, L"clock", L"scale", s.clockScale);
    s.clockBgAlpha = ReadFloat(f_, L"clock", L"bg_transparency", s.clockBgAlpha);
    s.clock24h = ReadInt(f_, L"clock", L"24h", s.clock24h) != 0;
    s.clockSeconds = ReadInt(f_, L"clock", L"seconds", s.clockSeconds) != 0;
    s.clockSession = ReadInt(f_, L"clock", L"session", s.clockSession) != 0;
    s.speedEnabled = ReadInt(f_, L"speed", L"enabled", s.speedEnabled) != 0;
    s.speedX = ReadFloat(f_, L"speed", L"x", s.speedX);
    s.speedY = ReadFloat(f_, L"speed", L"y", s.speedY);
    s.speedAnchor = static_cast<int>(ReadInt(f_, L"speed", L"anchor", s.speedAnchor));
    s.speedMargin = ReadFloat(f_, L"speed", L"margin", s.speedMargin);
    s.speedHotbarY = ReadFloat(f_, L"speed", L"hotbar_y", s.speedHotbarY);
    s.speedScale = ReadFloat(f_, L"speed", L"scale", s.speedScale);
    s.speedBgAlpha = ReadFloat(f_, L"speed", L"bg_transparency", s.speedBgAlpha);
    s.speedVertical = ReadInt(f_, L"speed", L"vertical", s.speedVertical) != 0;
    s.waypointsEnabled = ReadInt(f_, L"waypoints", L"enabled", s.waypointsEnabled) != 0;
    s.waypointKey = static_cast<int>(ReadInt(f_, L"waypoints", L"key", s.waypointKey));
    s.waypointDeath = ReadInt(f_, L"waypoints", L"death", s.waypointDeath) != 0;
    s.waypointSelected = static_cast<int>(ReadInt(f_, L"waypoints", L"selected", s.waypointSelected));
    s.waypointX = ReadFloat(f_, L"waypoints", L"x", s.waypointX);
    s.waypointY = ReadFloat(f_, L"waypoints", L"y", s.waypointY);
    s.waypointAnchor = static_cast<int>(ReadInt(f_, L"waypoints", L"anchor", s.waypointAnchor));
    s.waypointMargin = ReadFloat(f_, L"waypoints", L"margin", s.waypointMargin);
    s.waypointHotbarY = ReadFloat(f_, L"waypoints", L"hotbar_y", s.waypointHotbarY);
    s.waypointScale = ReadFloat(f_, L"waypoints", L"scale", s.waypointScale);
    s.waypointBgAlpha = ReadFloat(f_, L"waypoints", L"bg_transparency", s.waypointBgAlpha);
    s.duraAlertEnabled = ReadInt(f_, L"durability_alert", L"enabled", s.duraAlertEnabled) != 0;
    s.duraAlertPct = static_cast<int>(ReadInt(f_, L"durability_alert", L"percent", s.duraAlertPct));
    s.duraAlertHeld = ReadInt(f_, L"durability_alert", L"held", s.duraAlertHeld) != 0;
    s.cooldownEnabled = ReadInt(f_, L"cooldown", L"enabled", s.cooldownEnabled) != 0;
    s.cooldownX = ReadFloat(f_, L"cooldown", L"x", s.cooldownX);
    s.cooldownY = ReadFloat(f_, L"cooldown", L"y", s.cooldownY);
    s.cooldownAnchor = static_cast<int>(ReadInt(f_, L"cooldown", L"anchor", s.cooldownAnchor));
    s.cooldownMargin = ReadFloat(f_, L"cooldown", L"margin", s.cooldownMargin);
    s.cooldownHotbarY = ReadFloat(f_, L"cooldown", L"hotbar_y", s.cooldownHotbarY);
    s.cooldownScale = ReadFloat(f_, L"cooldown", L"scale", s.cooldownScale);
    s.cooldownBgAlpha = ReadFloat(f_, L"cooldown", L"bg_transparency", s.cooldownBgAlpha);
    s.cooldownBar = ReadInt(f_, L"cooldown", L"bar", s.cooldownBar) != 0;
    s.cooldownCount = ReadInt(f_, L"cooldown", L"count", s.cooldownCount) != 0;
    s.cooldownReady = ReadInt(f_, L"cooldown", L"ready", s.cooldownReady) != 0;
    s.serverInfoEnabled = ReadInt(f_, L"server_info", L"enabled", s.serverInfoEnabled) != 0;
    s.serverInfoX = ReadFloat(f_, L"server_info", L"x", s.serverInfoX);
    s.serverInfoY = ReadFloat(f_, L"server_info", L"y", s.serverInfoY);
    s.serverInfoAnchor = static_cast<int>(ReadInt(f_, L"server_info", L"anchor", s.serverInfoAnchor));
    s.serverInfoMargin = ReadFloat(f_, L"server_info", L"margin", s.serverInfoMargin);
    s.serverInfoHotbarY = ReadFloat(f_, L"server_info", L"hotbar_y", s.serverInfoHotbarY);
    s.serverInfoScale = ReadFloat(f_, L"server_info", L"scale", s.serverInfoScale);
    s.serverInfoBgAlpha = ReadFloat(f_, L"server_info", L"bg_transparency", s.serverInfoBgAlpha);
    s.serverInfoAddress = ReadInt(f_, L"server_info", L"address", s.serverInfoAddress) != 0;
    s.serverInfoPing = ReadInt(f_, L"server_info", L"ping", s.serverInfoPing) != 0;
    s.serverInfoPlayers = ReadInt(f_, L"server_info", L"players", s.serverInfoPlayers) != 0;
    s.hiveName = ReadStr(f_, L"hive", L"name", s.hiveName.c_str());
    s.hiveGame = static_cast<int>(ReadInt(f_, L"hive", L"game", s.hiveGame));
    s.hiveOnlyOnHive = ReadInt(f_, L"hive", L"only_on_hive", s.hiveOnlyOnHive) != 0;
    s.hiveStatsEnabled = ReadInt(f_, L"hive", L"enabled", s.hiveStatsEnabled) != 0;
    s.hiveStatsX = ReadFloat(f_, L"hive", L"x", s.hiveStatsX);
    s.hiveStatsY = ReadFloat(f_, L"hive", L"y", s.hiveStatsY);
    s.hiveStatsAnchor = static_cast<int>(ReadInt(f_, L"hive", L"anchor", s.hiveStatsAnchor));
    s.hiveStatsMargin = ReadFloat(f_, L"hive", L"margin", s.hiveStatsMargin);
    s.hiveStatsHotbarY = ReadFloat(f_, L"hive", L"hotbar_y", s.hiveStatsHotbarY);
    s.hiveStatsScale = ReadFloat(f_, L"hive", L"scale", s.hiveStatsScale);
    s.hiveStatsBgAlpha = ReadFloat(f_, L"hive", L"bg_transparency", s.hiveStatsBgAlpha);
    s.hiveShowLevel = ReadInt(f_, L"hive", L"show_level", s.hiveShowLevel) != 0;
    s.hiveShowWins = ReadInt(f_, L"hive", L"show_wins", s.hiveShowWins) != 0;
    s.hiveShowKd = ReadInt(f_, L"hive", L"show_kd", s.hiveShowKd) != 0;
    s.hiveShowFkdr = ReadInt(f_, L"hive", L"show_fkdr", s.hiveShowFkdr) != 0;
    s.hiveShowPlayed = ReadInt(f_, L"hive", L"show_played", s.hiveShowPlayed) != 0;
    s.hiveShowExtra = ReadInt(f_, L"hive", L"show_extra", s.hiveShowExtra) != 0;
    s.hiveSessionEnabled = ReadInt(f_, L"hive_session", L"enabled", s.hiveSessionEnabled) != 0;
    s.hiveSessionX = ReadFloat(f_, L"hive_session", L"x", s.hiveSessionX);
    s.hiveSessionY = ReadFloat(f_, L"hive_session", L"y", s.hiveSessionY);
    s.hiveSessionAnchor = static_cast<int>(ReadInt(f_, L"hive_session", L"anchor", s.hiveSessionAnchor));
    s.hiveSessionMargin = ReadFloat(f_, L"hive_session", L"margin", s.hiveSessionMargin);
    s.hiveSessionHotbarY = ReadFloat(f_, L"hive_session", L"hotbar_y", s.hiveSessionHotbarY);
    s.hiveSessionScale = ReadFloat(f_, L"hive_session", L"scale", s.hiveSessionScale);
    s.hiveSessionBgAlpha = ReadFloat(f_, L"hive_session", L"bg_transparency", s.hiveSessionBgAlpha);
    s.hiveSessionXp = ReadInt(f_, L"hive_session", L"xp", s.hiveSessionXp) != 0;
    s.nexusName = ReadStr(f_, L"nexus", L"name", s.nexusName.c_str());
    s.nexusApiKey = ReadStr(f_, L"nexus", L"api_key", s.nexusApiKey.c_str());
    s.nexusOnlyOnNexus = ReadInt(f_, L"nexus", L"only_on_nexus", s.nexusOnlyOnNexus) != 0;
    s.nexusPromo = ReadInt(f_, L"nexus", L"promo", s.nexusPromo) != 0;
    s.nexusStatsEnabled = ReadInt(f_, L"nexus", L"enabled", s.nexusStatsEnabled) != 0;
    s.nexusStatsX = ReadFloat(f_, L"nexus", L"x", s.nexusStatsX);
    s.nexusStatsY = ReadFloat(f_, L"nexus", L"y", s.nexusStatsY);
    s.nexusStatsAnchor = static_cast<int>(ReadInt(f_, L"nexus", L"anchor", s.nexusStatsAnchor));
    s.nexusStatsMargin = ReadFloat(f_, L"nexus", L"margin", s.nexusStatsMargin);
    s.nexusStatsHotbarY = ReadFloat(f_, L"nexus", L"hotbar_y", s.nexusStatsHotbarY);
    s.nexusStatsScale = ReadFloat(f_, L"nexus", L"scale", s.nexusStatsScale);
    s.nexusStatsBgAlpha = ReadFloat(f_, L"nexus", L"bg_transparency", s.nexusStatsBgAlpha);
    s.nexusShowHead = ReadInt(f_, L"nexus", L"show_head", s.nexusShowHead) != 0;
    s.nexusShowLevel = ReadInt(f_, L"nexus", L"show_level", s.nexusShowLevel) != 0;
    s.nexusShowWins = ReadInt(f_, L"nexus", L"show_wins", s.nexusShowWins) != 0;
    s.nexusShowKills = ReadInt(f_, L"nexus", L"show_kills", s.nexusShowKills) != 0;
    s.nexusShowTop10 = ReadInt(f_, L"nexus", L"show_top10", s.nexusShowTop10) != 0;
    s.nexusShowPlayed = ReadInt(f_, L"nexus", L"show_played", s.nexusShowPlayed) != 0;
    s.nexusMatchEnabled = ReadInt(f_, L"nexus_match", L"enabled", s.nexusMatchEnabled) != 0;
    s.nexusMatchX = ReadFloat(f_, L"nexus_match", L"x", s.nexusMatchX);
    s.nexusMatchY = ReadFloat(f_, L"nexus_match", L"y", s.nexusMatchY);
    s.nexusMatchAnchor = static_cast<int>(ReadInt(f_, L"nexus_match", L"anchor", s.nexusMatchAnchor));
    s.nexusMatchMargin = ReadFloat(f_, L"nexus_match", L"margin", s.nexusMatchMargin);
    s.nexusMatchHotbarY = ReadFloat(f_, L"nexus_match", L"hotbar_y", s.nexusMatchHotbarY);
    s.nexusMatchScale = ReadFloat(f_, L"nexus_match", L"scale", s.nexusMatchScale);
    s.nexusMatchBgAlpha = ReadFloat(f_, L"nexus_match", L"bg_transparency", s.nexusMatchBgAlpha);
    s.nexusMatchZone = ReadInt(f_, L"nexus_match", L"zone", s.nexusMatchZone) != 0;
    s.nexusMatchKills = ReadInt(f_, L"nexus_match", L"kills", s.nexusMatchKills) != 0;
    s.nexusMatchTime = ReadInt(f_, L"nexus_match", L"time", s.nexusMatchTime) != 0;
    s.nexusMapEnabled = ReadInt(f_, L"nexus_map", L"enabled", s.nexusMapEnabled) != 0;
    s.nexusMapX = ReadFloat(f_, L"nexus_map", L"x", s.nexusMapX);
    s.nexusMapY = ReadFloat(f_, L"nexus_map", L"y", s.nexusMapY);
    s.nexusMapAnchor = static_cast<int>(ReadInt(f_, L"nexus_map", L"anchor", s.nexusMapAnchor));
    s.nexusMapMargin = ReadFloat(f_, L"nexus_map", L"margin", s.nexusMapMargin);
    s.nexusMapHotbarY = ReadFloat(f_, L"nexus_map", L"hotbar_y", s.nexusMapHotbarY);
    s.nexusMapScale = ReadFloat(f_, L"nexus_map", L"scale", s.nexusMapScale);
    s.nexusMapBgAlpha = ReadFloat(f_, L"nexus_map", L"bg_transparency", s.nexusMapBgAlpha);
    s.nexusMapSize = ReadFloat(f_, L"nexus_map", L"size", s.nexusMapSize);
    s.nexusMapPlaces = ReadInt(f_, L"nexus_map", L"places", s.nexusMapPlaces) != 0;
    s.nexusMapNextZone = ReadInt(f_, L"nexus_map", L"next_zone", s.nexusMapNextZone) != 0;
    s.nexusMapAirship = ReadInt(f_, L"nexus_map", L"airship", s.nexusMapAirship) != 0;
    s.nexusMapMe = ReadInt(f_, L"nexus_map", L"me", s.nexusMapMe) != 0;
    s.nexusMapZoom = ReadFloat(f_, L"nexus_map", L"zoom_v2", s.nexusMapZoom);
    s.nexusMapBigKey = static_cast<int>(ReadInt(f_, L"nexus_map", L"big_key", s.nexusMapBigKey));
    s.nexusMapBigMode = std::clamp(static_cast<int>(ReadInt(f_, L"nexus_map", L"big_mode", s.nexusMapBigMode)), 0, 1);
    s.nexusMapAllies = ReadInt(f_, L"nexus_map", L"allies", s.nexusMapAllies) != 0;
    s.nexusMapInfoPlayers = ReadInt(f_, L"nexus_map", L"info_players", s.nexusMapInfoPlayers) != 0;
    s.nexusMapInfoTeam = ReadInt(f_, L"nexus_map", L"info_team", s.nexusMapInfoTeam) != 0;
    s.nexusMapInfoKills = ReadInt(f_, L"nexus_map", L"info_kills", s.nexusMapInfoKills) != 0;
    s.nexusMapInfoTime = ReadInt(f_, L"nexus_map", L"info_time", s.nexusMapInfoTime) != 0;
    s.crosshairEnabled = ReadInt(f_, L"crosshair", L"enabled", s.crosshairEnabled) != 0;
    s.crosshairStyle = static_cast<int>(ReadInt(f_, L"crosshair", L"style", s.crosshairStyle));
    s.crosshairSize = ReadFloat(f_, L"crosshair", L"size", s.crosshairSize);
    s.crosshairThickness = ReadFloat(f_, L"crosshair", L"thickness", s.crosshairThickness);
    s.crosshairGap = ReadFloat(f_, L"crosshair", L"gap", s.crosshairGap);
    s.crosshairColor[0] = ReadFloat(f_, L"crosshair", L"color_r", s.crosshairColor[0]);
    s.crosshairColor[1] = ReadFloat(f_, L"crosshair", L"color_g", s.crosshairColor[1]);
    s.crosshairColor[2] = ReadFloat(f_, L"crosshair", L"color_b", s.crosshairColor[2]);
    s.crosshairColor[3] = ReadFloat(f_, L"crosshair", L"color_a", s.crosshairColor[3]);
    s.crosshairAccent = ReadInt(f_, L"crosshair", L"accent", s.crosshairAccent) != 0;
    s.crosshairOutline = ReadInt(f_, L"crosshair", L"outline", s.crosshairOutline) != 0;
    s.crosshairHideVanilla = ReadInt(f_, L"crosshair", L"hide_vanilla", s.crosshairHideVanilla) != 0;
    s.itemCountEnabled = ReadInt(f_, L"item_count", L"enabled", s.itemCountEnabled) != 0;
    s.itemCountX = ReadFloat(f_, L"item_count", L"x", s.itemCountX);
    s.itemCountY = ReadFloat(f_, L"item_count", L"y", s.itemCountY);
    s.itemCountAnchor = static_cast<int>(ReadInt(f_, L"item_count", L"anchor", s.itemCountAnchor));
    s.itemCountMargin = ReadFloat(f_, L"item_count", L"margin", s.itemCountMargin);
    s.itemCountHotbarY = ReadFloat(f_, L"item_count", L"hotbar_y", s.itemCountHotbarY);
    s.itemCountScale = ReadFloat(f_, L"item_count", L"scale", s.itemCountScale);
    s.itemCountBgAlpha = ReadFloat(f_, L"item_count", L"bg_transparency", s.itemCountBgAlpha);
    s.itemCountTotems = ReadInt(f_, L"item_count", L"totems", s.itemCountTotems) != 0;
    s.itemCountPearls = ReadInt(f_, L"item_count", L"pearls", s.itemCountPearls) != 0;
    s.itemCountArrows = ReadInt(f_, L"item_count", L"arrows", s.itemCountArrows) != 0;
    s.itemCountGapples = ReadInt(f_, L"item_count", L"gapples", s.itemCountGapples) != 0;
    s.itemCountHideZero = ReadInt(f_, L"item_count", L"hide_zero", s.itemCountHideZero) != 0;
    s.itemCountLow = static_cast<int>(ReadInt(f_, L"item_count", L"low", s.itemCountLow));
    s.itemCountCustom = ReadStr(f_, L"item_count", L"custom");
    s.statsEnabled = ReadInt(f_, L"session_stats", L"enabled", s.statsEnabled) != 0;
    s.statsX = ReadFloat(f_, L"session_stats", L"x", s.statsX);
    s.statsY = ReadFloat(f_, L"session_stats", L"y", s.statsY);
    s.statsAnchor = static_cast<int>(ReadInt(f_, L"session_stats", L"anchor", s.statsAnchor));
    s.statsMargin = ReadFloat(f_, L"session_stats", L"margin", s.statsMargin);
    s.statsHotbarY = ReadFloat(f_, L"session_stats", L"hotbar_y", s.statsHotbarY);
    s.statsScale = ReadFloat(f_, L"session_stats", L"scale", s.statsScale);
    s.statsBgAlpha = ReadFloat(f_, L"session_stats", L"bg_transparency", s.statsBgAlpha);
    s.statsDistance = ReadInt(f_, L"session_stats", L"distance", s.statsDistance) != 0;
    s.statsDeaths = ReadInt(f_, L"session_stats", L"deaths", s.statsDeaths) != 0;
    s.statsTime = ReadInt(f_, L"session_stats", L"time", s.statsTime) != 0;
    s.stopwatchEnabled = ReadInt(f_, L"stopwatch", L"enabled", s.stopwatchEnabled) != 0;
    s.stopwatchX = ReadFloat(f_, L"stopwatch", L"x", s.stopwatchX);
    s.stopwatchY = ReadFloat(f_, L"stopwatch", L"y", s.stopwatchY);
    s.stopwatchAnchor = static_cast<int>(ReadInt(f_, L"stopwatch", L"anchor", s.stopwatchAnchor));
    s.stopwatchMargin = ReadFloat(f_, L"stopwatch", L"margin", s.stopwatchMargin);
    s.stopwatchHotbarY = ReadFloat(f_, L"stopwatch", L"hotbar_y", s.stopwatchHotbarY);
    s.stopwatchScale = ReadFloat(f_, L"stopwatch", L"scale", s.stopwatchScale);
    s.stopwatchBgAlpha = ReadFloat(f_, L"stopwatch", L"bg_transparency", s.stopwatchBgAlpha);
    s.stopwatchKey = static_cast<int>(ReadInt(f_, L"stopwatch", L"key", s.stopwatchKey));
    s.stopwatchResetKey = static_cast<int>(ReadInt(f_, L"stopwatch", L"reset_key", s.stopwatchResetKey));
    s.moduleListEnabled = ReadInt(f_, L"module_list", L"enabled", s.moduleListEnabled) != 0;
    s.moduleListX = ReadFloat(f_, L"module_list", L"x", s.moduleListX);
    s.moduleListY = ReadFloat(f_, L"module_list", L"y", s.moduleListY);
    s.moduleListAnchor = static_cast<int>(ReadInt(f_, L"module_list", L"anchor", s.moduleListAnchor));
    s.moduleListMargin = ReadFloat(f_, L"module_list", L"margin", s.moduleListMargin);
    s.moduleListHotbarY = ReadFloat(f_, L"module_list", L"hotbar_y", s.moduleListHotbarY);
    s.moduleListScale = ReadFloat(f_, L"module_list", L"scale", s.moduleListScale);
    s.moduleListBgAlpha = ReadFloat(f_, L"module_list", L"bg_transparency", s.moduleListBgAlpha);
    s.pauseReminderEnabled = ReadInt(f_, L"pause_reminder", L"enabled", s.pauseReminderEnabled) != 0;
    s.pauseReminderMinutes = static_cast<int>(ReadInt(f_, L"pause_reminder", L"minutes", s.pauseReminderMinutes));
    s.deathShotEnabled = ReadInt(f_, L"death_screenshot", L"enabled", s.deathShotEnabled) != 0;
    s.cleanShotEnabled = ReadInt(f_, L"screenshot", L"clean_enabled", s.cleanShotEnabled) != 0;
    s.cleanShotKey = static_cast<int>(ReadInt(f_, L"screenshot", L"clean_key", s.cleanShotKey));
    s.nexusTimerEnabled = ReadInt(f_, L"nexus_timer", L"enabled", s.nexusTimerEnabled) != 0;
    s.nexusTimerX = ReadFloat(f_, L"nexus_timer", L"x", s.nexusTimerX);
    s.nexusTimerY = ReadFloat(f_, L"nexus_timer", L"y", s.nexusTimerY);
    s.nexusTimerAnchor = static_cast<int>(ReadInt(f_, L"nexus_timer", L"anchor", s.nexusTimerAnchor));
    s.nexusTimerMargin = ReadFloat(f_, L"nexus_timer", L"margin", s.nexusTimerMargin);
    s.nexusTimerHotbarY = ReadFloat(f_, L"nexus_timer", L"hotbar_y", s.nexusTimerHotbarY);
    s.nexusTimerScale = ReadFloat(f_, L"nexus_timer", L"scale", s.nexusTimerScale);
    s.nexusTimerBgAlpha = ReadFloat(f_, L"nexus_timer", L"bg_transparency", s.nexusTimerBgAlpha);
    s.nexusTimerShowBest = ReadInt(f_, L"nexus_timer", L"show_best", s.nexusTimerShowBest) != 0;
    s.nexusBestSurvival = static_cast<int>(ReadInt(f_, L"nexus_timer", L"best_survival", s.nexusBestSurvival));
    s.nexusBestWin = static_cast<int>(ReadInt(f_, L"nexus_timer", L"best_win", s.nexusBestWin));
    s.nexusRecapEnabled = ReadInt(f_, L"nexus_recap", L"enabled", s.nexusRecapEnabled) != 0;
    s.nexusRecapX = ReadFloat(f_, L"nexus_recap", L"x", s.nexusRecapX);
    s.nexusRecapY = ReadFloat(f_, L"nexus_recap", L"y", s.nexusRecapY);
    s.nexusRecapAnchor = static_cast<int>(ReadInt(f_, L"nexus_recap", L"anchor", s.nexusRecapAnchor));
    s.nexusRecapMargin = ReadFloat(f_, L"nexus_recap", L"margin", s.nexusRecapMargin);
    s.nexusRecapHotbarY = ReadFloat(f_, L"nexus_recap", L"hotbar_y", s.nexusRecapHotbarY);
    s.nexusRecapScale = ReadFloat(f_, L"nexus_recap", L"scale", s.nexusRecapScale);
    s.nexusRecapBgAlpha = ReadFloat(f_, L"nexus_recap", L"bg_transparency", s.nexusRecapBgAlpha);
    s.nexusRecapSeconds = static_cast<int>(ReadInt(f_, L"nexus_recap", L"seconds", s.nexusRecapSeconds));
    s.nexusGamesEnabled = ReadInt(f_, L"nexus_games", L"enabled", s.nexusGamesEnabled) != 0;
    s.nexusGamesX = ReadFloat(f_, L"nexus_games", L"x", s.nexusGamesX);
    s.nexusGamesY = ReadFloat(f_, L"nexus_games", L"y", s.nexusGamesY);
    s.nexusGamesAnchor = static_cast<int>(ReadInt(f_, L"nexus_games", L"anchor", s.nexusGamesAnchor));
    s.nexusGamesMargin = ReadFloat(f_, L"nexus_games", L"margin", s.nexusGamesMargin);
    s.nexusGamesHotbarY = ReadFloat(f_, L"nexus_games", L"hotbar_y", s.nexusGamesHotbarY);
    s.nexusGamesScale = ReadFloat(f_, L"nexus_games", L"scale", s.nexusGamesScale);
    s.nexusGamesBgAlpha = ReadFloat(f_, L"nexus_games", L"bg_transparency", s.nexusGamesBgAlpha);
    s.nexusGamesMax = static_cast<int>(ReadInt(f_, L"nexus_games", L"max", s.nexusGamesMax));
    s.nexusGamesHideInMatch = ReadInt(f_, L"nexus_games", L"hide_in_match", s.nexusGamesHideInMatch) != 0;
    s.nexusGamesAlert = ReadInt(f_, L"nexus_games", L"alert", s.nexusGamesAlert) != 0;
    s.lagAlertEnabled = ReadInt(f_, L"lag_alert", L"enabled", s.lagAlertEnabled) != 0;
    s.lagAlertMs = static_cast<int>(ReadInt(f_, L"lag_alert", L"ms", s.lagAlertMs));
    s.lagAlertRecovered = ReadInt(f_, L"lag_alert", L"recovered", s.lagAlertRecovered) != 0;
    s.hudProfileKey = static_cast<int>(ReadInt(f_, L"hud_profiles", L"key", s.hudProfileKey));
    s.hudProfileCurrent = ReadStr(f_, L"hud_profiles", L"current");
    s.fpsBoost.enabled = ReadInt(f_, L"fps_boost", L"enabled", s.fpsBoost.enabled) != 0;
    s.fpsBoost.simpleGraphics = ReadInt(f_, L"fps_boost", L"simple_graphics", s.fpsBoost.simpleGraphics) != 0;
    s.fpsBoost.particles = ReadInt(f_, L"fps_boost", L"particles", s.fpsBoost.particles) != 0;
    s.fpsBoost.animations = ReadInt(f_, L"fps_boost", L"animations", s.fpsBoost.animations) != 0;
    s.fpsBoost.clouds = ReadInt(f_, L"fps_boost", L"clouds", s.fpsBoost.clouds) != 0;
    s.fpsBoost.fancySky = ReadInt(f_, L"fps_boost", L"fancy_sky", s.fpsBoost.fancySky) != 0;
    s.fpsBoost.leaves = ReadInt(f_, L"fps_boost", L"leaves", s.fpsBoost.leaves) != 0;
    s.fpsBoost.smoothLighting = ReadInt(f_, L"fps_boost", L"smooth_lighting", s.fpsBoost.smoothLighting) != 0;
    s.fpsBoost.waterParticles = ReadInt(f_, L"fps_boost", L"water_particles", s.fpsBoost.waterParticles) != 0;
    s.fpsBoost.antialiasing = ReadInt(f_, L"fps_boost", L"antialiasing", s.fpsBoost.antialiasing) != 0;
    s.fpsBoost.vsync = ReadInt(f_, L"fps_boost", L"vsync", s.fpsBoost.vsync) != 0;
    s.fpsBoost.vibrantLight = ReadInt(f_, L"fps_boost", L"vibrant_light", s.fpsBoost.vibrantLight) != 0;
    s.fpsBoost.pack = ReadInt(f_, L"fps_boost", L"pack", s.fpsBoost.pack) != 0;
    s.fpsBoost.renderDistance = static_cast<int>(ReadInt(f_, L"fps_boost", L"render_distance", s.fpsBoost.renderDistance));
    s.fpsBoostPriority = ReadInt(f_, L"fps_boost", L"priority", s.fpsBoostPriority) != 0;
}

void SaveSettingsFile(const std::wstring& f) {
    const wchar_t* f_ = f.c_str();
    const Settings& s = g_settings;
    auto b = [](bool v) { return std::wstring(v ? L"1" : L"0"); };
    auto n = [](auto v) { return std::to_wstring(v); };
    WriteVal(f_, L"armor", L"enabled", b(s.armorEnabled));
    WriteVal(f_, L"armor", L"x", n(s.armorX));
    WriteVal(f_, L"armor", L"y", n(s.armorY));
    WriteVal(f_, L"armor", L"anchor", n(s.armorAnchor));
    WriteVal(f_, L"armor", L"margin", n(s.armorMargin));
    WriteVal(f_, L"armor", L"hotbar_y", n(s.armorHotbarY));
    WriteVal(f_, L"armor", L"scale", n(s.scale));
    WriteVal(f_, L"armor", L"layout", n(s.layout));
    WriteVal(f_, L"armor", L"value_mode", n(s.valueMode));
    WriteVal(f_, L"armor", L"display_mode", n(s.armorDisplayMode));
    WriteVal(f_, L"armor", L"show_held_item", b(s.showHeldItem));
    WriteVal(f_, L"armor", L"low_threshold", n(s.lowThreshold));
    WriteVal(f_, L"armor", L"background_alpha", n(s.bgAlpha));
    WriteVal(f_, L"armor", L"bg_transparency", n(s.armorBgAlpha));
    WriteVal(f_, L"fps", L"enabled", b(s.fpsEnabled));
    WriteVal(f_, L"fps", L"x", n(s.fpsX));
    WriteVal(f_, L"fps", L"y", n(s.fpsY));
    WriteVal(f_, L"fps", L"anchor", n(s.fpsAnchor));
    WriteVal(f_, L"fps", L"margin", n(s.fpsMargin));
    WriteVal(f_, L"fps", L"hotbar_y", n(s.fpsHotbarY));
    WriteVal(f_, L"fps", L"scale", n(s.fpsScale));
    WriteVal(f_, L"fps", L"bg_transparency", n(s.fpsBgAlpha));
    WriteVal(f_, L"fps", L"color_mode", n(s.fpsColorMode));
    WriteVal(f_, L"fps", L"background", b(s.fpsBackground));
    WriteVal(f_, L"fps", L"show_ms", b(s.fpsShowMs));
    WriteVal(f_, L"fps", L"show_label", b(s.fpsShowLabel));
    WriteVal(f_, L"fps", L"interval", n(s.fpsInterval));
    WriteVal(f_, L"fps", L"target", n(s.fpsTarget));
    WriteVal(f_, L"movement", L"auto_sprint", b(s.autoSprint));
    WriteVal(f_, L"nametag", L"show_own", b(s.showOwnNametag));
    WriteVal(f_, L"zoom", L"enabled", b(s.zoomEnabled));
    WriteVal(f_, L"zoom", L"key", n(s.zoomKey));
    WriteVal(f_, L"zoom", L"mode", n(s.zoomMode));
    WriteVal(f_, L"zoom", L"factor", n(s.zoomFactor));
    WriteVal(f_, L"zoom", L"smooth", b(s.zoomSmooth));
    WriteVal(f_, L"zoom", L"indicator", b(s.zoomIndicator));
    WriteVal(f_, L"zoom", L"hud_x", n(s.zoomHudX));
    WriteVal(f_, L"zoom", L"hud_y", n(s.zoomHudY));
    WriteVal(f_, L"zoom", L"hud_anchor", n(s.zoomAnchor));
    WriteVal(f_, L"zoom", L"hud_scale", n(s.zoomHudScale));
    WriteVal(f_, L"zoom", L"bg_transparency", n(s.zoomBgAlpha));
    WriteVal(f_, L"zoom", L"hud_margin", n(s.zoomHudMargin));
    WriteVal(f_, L"zoom", L"hotbar_y", n(s.zoomHotbarY));
    WriteVal(f_, L"health", L"enabled", b(s.healthEnabled));
    WriteVal(f_, L"health", L"players", b(s.hpPlayers));
    WriteVal(f_, L"health", L"animals", b(s.hpAnimals));
    WriteVal(f_, L"health", L"monsters", b(s.hpMonsters));
    WriteVal(f_, L"health", L"others", b(s.hpOthers));
    WriteVal(f_, L"health", L"max_distance", n(s.hpMaxDistance));
    WriteVal(f_, L"health", L"through_walls", b(s.hpThroughWalls));
    WriteVal(f_, L"health", L"hide_full", b(s.hpHideFull));
    WriteVal(f_, L"health", L"show_value", b(s.hpShowValue));
    WriteVal(f_, L"health", L"show_name", b(s.hpShowName));
    WriteVal(f_, L"nametag", L"third_person", b(s.thirdPersonNametag));
    WriteVal(f_, L"health", L"show_names", b(s.hpShowNames));
    WriteVal(f_, L"health", L"bar_scale", n(s.hpBarScale));
    WriteVal(f_, L"cps", L"module_enabled", b(s.cpsComboEnabled));
    WriteVal(f_, L"cps", L"reach", b(s.reachEnabled));
    WriteVal(f_, L"cps", L"reach_taken", b(s.reachTakenEnabled));
    WriteVal(f_, L"cps", L"enabled", b(s.cpsEnabled));
    WriteVal(f_, L"cps", L"x", n(s.cpsX));
    WriteVal(f_, L"cps", L"y", n(s.cpsY));
    WriteVal(f_, L"cps", L"scale", n(s.cpsScale));
    WriteVal(f_, L"cps", L"bg_transparency", n(s.cpsBgAlpha));
    WriteVal(f_, L"cps", L"show_right", b(s.cpsShowRight));
    WriteVal(f_, L"cps", L"anchor", n(s.cpsAnchor));
    WriteVal(f_, L"cps", L"margin", n(s.cpsMargin));
    WriteVal(f_, L"cps", L"hotbar_y", n(s.cpsHotbarY));
    WriteVal(f_, L"combo", L"enabled", b(s.comboEnabled));
    WriteVal(f_, L"combo", L"x", n(s.comboX));
    WriteVal(f_, L"combo", L"y", n(s.comboY));
    WriteVal(f_, L"combo", L"scale", n(s.comboScale));
    WriteVal(f_, L"combo", L"show_max", b(s.comboShowMax));
    WriteVal(f_, L"combo", L"reset_ms", n(s.comboResetMs));
    WriteVal(f_, L"combo", L"anchor", n(s.comboAnchor));
    WriteVal(f_, L"combo", L"margin", n(s.comboMargin));
    WriteVal(f_, L"general", L"demo_mode", b(s.demoMode));
    WriteVal(f_, L"chat", L"open_key", n(s.chatKey));
    WriteVal(f_, L"discord", L"enabled", b(s.discordEnabled));
    WriteVal(f_, L"discord", L"show_ip", b(s.discordShowIp));
    WriteVal(f_, L"discord", L"show_players", b(s.discordShowPlayers));
    WriteVal(f_, L"discord", L"show_ping", b(s.discordShowPing));
    WriteVal(f_, L"discord", L"show_motd", b(s.discordShowMotd));
    WriteVal(f_, L"discord", L"buttons", b(s.discordButtons));
    WriteVal(f_, L"chat", L"overlay", b(s.chatOverlay));
    WriteVal(f_, L"chat", L"overlay_side", n(s.chatOverlaySide));
    WriteVal(f_, L"chat", L"overlay_bottom", n(s.chatOverlayBottom));
    WriteVal(f_, L"ui", L"menu_block_mode", n(s.menuBlockMode));
    WriteVal(f_, L"ui", L"accent_r", n(s.accent[0]));
    WriteVal(f_, L"ui", L"accent_g", n(s.accent[1]));
    WriteVal(f_, L"ui", L"accent_b", n(s.accent[2]));
    WriteVal(f_, L"ui", L"accent_rainbow", b(s.accentRainbow));
    WriteVal(f_, L"ui", L"accent_rainbow_speed", n(s.accentRainbowSpeed));
    WriteVal(f_, L"ui", L"welcome_message", b(s.welcomeMessage));
    WriteVal(f_, L"ui", L"menu_close_on_tp", b(s.menuCloseOnTeleport));
    WriteVal(f_, L"ui", L"dev_menu_on_blur", b(s.devMenuOnBlur));
    WriteVal(f_, L"ui", L"menu_sort", n(s.menuSort));
    WriteVal(f_, L"ui", L"menu_filter", n(s.menuFilter));
    WriteVal(f_, L"screenshot", L"enabled", b(s.screenshotEnabled));
    WriteVal(f_, L"screenshot", L"key", n(s.screenshotKey));

    WriteVal(f_, L"compass", L"enabled", b(s.compassEnabled));
    WriteVal(f_, L"compass", L"x", n(s.compassX));
    WriteVal(f_, L"compass", L"y", n(s.compassY));
    WriteVal(f_, L"compass", L"anchor", n(s.compassAnchor));
    WriteVal(f_, L"compass", L"margin", n(s.compassMargin));
    WriteVal(f_, L"compass", L"hotbar_y", n(s.compassHotbarY));
    WriteVal(f_, L"compass", L"scale", n(s.compassScale));
    WriteVal(f_, L"compass", L"bg_transparency", n(s.compassBgAlpha));
    WriteVal(f_, L"compass", L"width", n(s.compassWidth));
    WriteVal(f_, L"compass", L"fov", n(s.compassFov));
    WriteVal(f_, L"compass", L"show_degrees", b(s.compassShowDegrees));
    WriteVal(f_, L"compass", L"show_inter", b(s.compassShowInter));

    WriteVal(f_, L"minimap", L"enabled", b(s.minimapEnabled));
    WriteVal(f_, L"minimap", L"x", n(s.minimapX));
    WriteVal(f_, L"minimap", L"y", n(s.minimapY));
    WriteVal(f_, L"minimap", L"anchor", n(s.minimapAnchor));
    WriteVal(f_, L"minimap", L"margin", n(s.minimapMargin));
    WriteVal(f_, L"minimap", L"hotbar_y", n(s.minimapHotbarY));
    WriteVal(f_, L"minimap", L"scale", n(s.minimapScale));
    WriteVal(f_, L"minimap", L"bg_transparency", n(s.minimapBgAlpha));
    WriteVal(f_, L"minimap", L"size", n(s.minimapSize));
    WriteVal(f_, L"minimap", L"radius", n(s.minimapRadius));
    WriteVal(f_, L"minimap", L"circle", b(s.minimapCircle));
    WriteVal(f_, L"minimap", L"coords", b(s.minimapCoords));
    WriteVal(f_, L"minimap", L"rotate", b(s.minimapRotate));
    WriteVal(f_, L"minimap", L"terrain", b(s.minimapTerrain));
    WriteVal(f_, L"minimap", L"caves", b(s.minimapCaves));
    WriteVal(f_, L"minimap", L"grid", b(s.minimapGrid));
    WriteVal(f_, L"minimap", L"entities", b(s.minimapEntities));
    WriteVal(f_, L"minimap", L"heads", b(s.minimapHeads));
    WriteVal(f_, L"minimap", L"players", b(s.minimapPlayers));
    WriteVal(f_, L"minimap", L"animals", b(s.minimapAnimals));
    WriteVal(f_, L"minimap", L"monsters", b(s.minimapMonsters));
    // Modules vanilla
    WriteVal(f_, L"coords", L"enabled", b(s.coordsEnabled));
    WriteVal(f_, L"coords", L"x", n(s.coordsX));
    WriteVal(f_, L"coords", L"y", n(s.coordsY));
    WriteVal(f_, L"coords", L"anchor", n(s.coordsAnchor));
    WriteVal(f_, L"coords", L"margin", n(s.coordsMargin));
    WriteVal(f_, L"coords", L"hotbar_y", n(s.coordsHotbarY));
    WriteVal(f_, L"coords", L"scale", n(s.coordsScale));
    WriteVal(f_, L"coords", L"bg_transparency", n(s.coordsBgAlpha));
    WriteVal(f_, L"coords", L"show_dir", b(s.coordsShowDir));
    WriteVal(f_, L"coords", L"show_chunk", b(s.coordsShowChunk));
    WriteVal(f_, L"coords", L"show_nether", b(s.coordsShowNether));
    WriteVal(f_, L"keys", L"enabled", b(s.keysEnabled));
    WriteVal(f_, L"keys", L"x", n(s.keysX));
    WriteVal(f_, L"keys", L"y", n(s.keysY));
    WriteVal(f_, L"keys", L"anchor", n(s.keysAnchor));
    WriteVal(f_, L"keys", L"margin", n(s.keysMargin));
    WriteVal(f_, L"keys", L"hotbar_y", n(s.keysHotbarY));
    WriteVal(f_, L"keys", L"scale", n(s.keysScale));
    WriteVal(f_, L"keys", L"bg_transparency", n(s.keysBgAlpha));
    WriteVal(f_, L"keys", L"show_mouse", b(s.keysShowMouse));
    WriteVal(f_, L"keys", L"show_space", b(s.keysShowSpace));
    WriteVal(f_, L"keys", L"show_cps", b(s.keysShowCps));
    WriteVal(f_, L"clock", L"enabled", b(s.clockEnabled));
    WriteVal(f_, L"clock", L"x", n(s.clockX));
    WriteVal(f_, L"clock", L"y", n(s.clockY));
    WriteVal(f_, L"clock", L"anchor", n(s.clockAnchor));
    WriteVal(f_, L"clock", L"margin", n(s.clockMargin));
    WriteVal(f_, L"clock", L"hotbar_y", n(s.clockHotbarY));
    WriteVal(f_, L"clock", L"scale", n(s.clockScale));
    WriteVal(f_, L"clock", L"bg_transparency", n(s.clockBgAlpha));
    WriteVal(f_, L"clock", L"24h", b(s.clock24h));
    WriteVal(f_, L"clock", L"seconds", b(s.clockSeconds));
    WriteVal(f_, L"clock", L"session", b(s.clockSession));
    WriteVal(f_, L"speed", L"enabled", b(s.speedEnabled));
    WriteVal(f_, L"speed", L"x", n(s.speedX));
    WriteVal(f_, L"speed", L"y", n(s.speedY));
    WriteVal(f_, L"speed", L"anchor", n(s.speedAnchor));
    WriteVal(f_, L"speed", L"margin", n(s.speedMargin));
    WriteVal(f_, L"speed", L"hotbar_y", n(s.speedHotbarY));
    WriteVal(f_, L"speed", L"scale", n(s.speedScale));
    WriteVal(f_, L"speed", L"bg_transparency", n(s.speedBgAlpha));
    WriteVal(f_, L"speed", L"vertical", b(s.speedVertical));
    WriteVal(f_, L"waypoints", L"enabled", b(s.waypointsEnabled));
    WriteVal(f_, L"waypoints", L"key", n(s.waypointKey));
    WriteVal(f_, L"waypoints", L"death", b(s.waypointDeath));
    WriteVal(f_, L"waypoints", L"selected", n(s.waypointSelected));
    WriteVal(f_, L"waypoints", L"x", n(s.waypointX));
    WriteVal(f_, L"waypoints", L"y", n(s.waypointY));
    WriteVal(f_, L"waypoints", L"anchor", n(s.waypointAnchor));
    WriteVal(f_, L"waypoints", L"margin", n(s.waypointMargin));
    WriteVal(f_, L"waypoints", L"hotbar_y", n(s.waypointHotbarY));
    WriteVal(f_, L"waypoints", L"scale", n(s.waypointScale));
    WriteVal(f_, L"waypoints", L"bg_transparency", n(s.waypointBgAlpha));
    WriteVal(f_, L"durability_alert", L"enabled", b(s.duraAlertEnabled));
    WriteVal(f_, L"durability_alert", L"percent", n(s.duraAlertPct));
    WriteVal(f_, L"durability_alert", L"held", b(s.duraAlertHeld));
    WriteVal(f_, L"cooldown", L"enabled", b(s.cooldownEnabled));
    WriteVal(f_, L"cooldown", L"x", n(s.cooldownX));
    WriteVal(f_, L"cooldown", L"y", n(s.cooldownY));
    WriteVal(f_, L"cooldown", L"anchor", n(s.cooldownAnchor));
    WriteVal(f_, L"cooldown", L"margin", n(s.cooldownMargin));
    WriteVal(f_, L"cooldown", L"hotbar_y", n(s.cooldownHotbarY));
    WriteVal(f_, L"cooldown", L"scale", n(s.cooldownScale));
    WriteVal(f_, L"cooldown", L"bg_transparency", n(s.cooldownBgAlpha));
    WriteVal(f_, L"cooldown", L"bar", b(s.cooldownBar));
    WriteVal(f_, L"cooldown", L"count", b(s.cooldownCount));
    WriteVal(f_, L"cooldown", L"ready", b(s.cooldownReady));
    WriteVal(f_, L"server_info", L"enabled", b(s.serverInfoEnabled));
    WriteVal(f_, L"server_info", L"x", n(s.serverInfoX));
    WriteVal(f_, L"server_info", L"y", n(s.serverInfoY));
    WriteVal(f_, L"server_info", L"anchor", n(s.serverInfoAnchor));
    WriteVal(f_, L"server_info", L"margin", n(s.serverInfoMargin));
    WriteVal(f_, L"server_info", L"hotbar_y", n(s.serverInfoHotbarY));
    WriteVal(f_, L"server_info", L"scale", n(s.serverInfoScale));
    WriteVal(f_, L"server_info", L"bg_transparency", n(s.serverInfoBgAlpha));
    WriteVal(f_, L"server_info", L"address", b(s.serverInfoAddress));
    WriteVal(f_, L"server_info", L"ping", b(s.serverInfoPing));
    WriteVal(f_, L"server_info", L"players", b(s.serverInfoPlayers));
    WriteVal(f_, L"hive", L"name", std::wstring(s.hiveName.begin(), s.hiveName.end()));   // pseudo ASCII
    WriteVal(f_, L"hive", L"game", n(s.hiveGame));
    WriteVal(f_, L"hive", L"only_on_hive", b(s.hiveOnlyOnHive));
    WriteVal(f_, L"hive", L"enabled", b(s.hiveStatsEnabled));
    WriteVal(f_, L"hive", L"x", n(s.hiveStatsX));
    WriteVal(f_, L"hive", L"y", n(s.hiveStatsY));
    WriteVal(f_, L"hive", L"anchor", n(s.hiveStatsAnchor));
    WriteVal(f_, L"hive", L"margin", n(s.hiveStatsMargin));
    WriteVal(f_, L"hive", L"hotbar_y", n(s.hiveStatsHotbarY));
    WriteVal(f_, L"hive", L"scale", n(s.hiveStatsScale));
    WriteVal(f_, L"hive", L"bg_transparency", n(s.hiveStatsBgAlpha));
    WriteVal(f_, L"hive", L"show_level", b(s.hiveShowLevel));
    WriteVal(f_, L"hive", L"show_wins", b(s.hiveShowWins));
    WriteVal(f_, L"hive", L"show_kd", b(s.hiveShowKd));
    WriteVal(f_, L"hive", L"show_fkdr", b(s.hiveShowFkdr));
    WriteVal(f_, L"hive", L"show_played", b(s.hiveShowPlayed));
    WriteVal(f_, L"hive", L"show_extra", b(s.hiveShowExtra));
    WriteVal(f_, L"hive_session", L"enabled", b(s.hiveSessionEnabled));
    WriteVal(f_, L"hive_session", L"x", n(s.hiveSessionX));
    WriteVal(f_, L"hive_session", L"y", n(s.hiveSessionY));
    WriteVal(f_, L"hive_session", L"anchor", n(s.hiveSessionAnchor));
    WriteVal(f_, L"hive_session", L"margin", n(s.hiveSessionMargin));
    WriteVal(f_, L"hive_session", L"hotbar_y", n(s.hiveSessionHotbarY));
    WriteVal(f_, L"hive_session", L"scale", n(s.hiveSessionScale));
    WriteVal(f_, L"hive_session", L"bg_transparency", n(s.hiveSessionBgAlpha));
    WriteVal(f_, L"hive_session", L"xp", b(s.hiveSessionXp));
    WriteVal(f_, L"nexus", L"name", std::wstring(s.nexusName.begin(), s.nexusName.end()));   // pseudo ASCII
    WriteVal(f_, L"nexus", L"api_key", std::wstring(s.nexusApiKey.begin(), s.nexusApiKey.end()));   // cle ASCII
    WriteVal(f_, L"nexus", L"only_on_nexus", b(s.nexusOnlyOnNexus));
    WriteVal(f_, L"nexus", L"promo", b(s.nexusPromo));
    WriteVal(f_, L"nexus", L"enabled", b(s.nexusStatsEnabled));
    WriteVal(f_, L"nexus", L"x", n(s.nexusStatsX));
    WriteVal(f_, L"nexus", L"y", n(s.nexusStatsY));
    WriteVal(f_, L"nexus", L"anchor", n(s.nexusStatsAnchor));
    WriteVal(f_, L"nexus", L"margin", n(s.nexusStatsMargin));
    WriteVal(f_, L"nexus", L"hotbar_y", n(s.nexusStatsHotbarY));
    WriteVal(f_, L"nexus", L"scale", n(s.nexusStatsScale));
    WriteVal(f_, L"nexus", L"bg_transparency", n(s.nexusStatsBgAlpha));
    WriteVal(f_, L"nexus", L"show_head", b(s.nexusShowHead));
    WriteVal(f_, L"nexus", L"show_level", b(s.nexusShowLevel));
    WriteVal(f_, L"nexus", L"show_wins", b(s.nexusShowWins));
    WriteVal(f_, L"nexus", L"show_kills", b(s.nexusShowKills));
    WriteVal(f_, L"nexus", L"show_top10", b(s.nexusShowTop10));
    WriteVal(f_, L"nexus", L"show_played", b(s.nexusShowPlayed));
    WriteVal(f_, L"nexus_match", L"enabled", b(s.nexusMatchEnabled));
    WriteVal(f_, L"nexus_match", L"x", n(s.nexusMatchX));
    WriteVal(f_, L"nexus_match", L"y", n(s.nexusMatchY));
    WriteVal(f_, L"nexus_match", L"anchor", n(s.nexusMatchAnchor));
    WriteVal(f_, L"nexus_match", L"margin", n(s.nexusMatchMargin));
    WriteVal(f_, L"nexus_match", L"hotbar_y", n(s.nexusMatchHotbarY));
    WriteVal(f_, L"nexus_match", L"scale", n(s.nexusMatchScale));
    WriteVal(f_, L"nexus_match", L"bg_transparency", n(s.nexusMatchBgAlpha));
    WriteVal(f_, L"nexus_match", L"zone", b(s.nexusMatchZone));
    WriteVal(f_, L"nexus_match", L"kills", b(s.nexusMatchKills));
    WriteVal(f_, L"nexus_match", L"time", b(s.nexusMatchTime));
    WriteVal(f_, L"nexus_map", L"enabled", b(s.nexusMapEnabled));
    WriteVal(f_, L"nexus_map", L"x", n(s.nexusMapX));
    WriteVal(f_, L"nexus_map", L"y", n(s.nexusMapY));
    WriteVal(f_, L"nexus_map", L"anchor", n(s.nexusMapAnchor));
    WriteVal(f_, L"nexus_map", L"margin", n(s.nexusMapMargin));
    WriteVal(f_, L"nexus_map", L"hotbar_y", n(s.nexusMapHotbarY));
    WriteVal(f_, L"nexus_map", L"scale", n(s.nexusMapScale));
    WriteVal(f_, L"nexus_map", L"bg_transparency", n(s.nexusMapBgAlpha));
    WriteVal(f_, L"nexus_map", L"size", n(s.nexusMapSize));
    WriteVal(f_, L"nexus_map", L"places", b(s.nexusMapPlaces));
    WriteVal(f_, L"nexus_map", L"next_zone", b(s.nexusMapNextZone));
    WriteVal(f_, L"nexus_map", L"airship", b(s.nexusMapAirship));
    WriteVal(f_, L"nexus_map", L"me", b(s.nexusMapMe));
    WriteVal(f_, L"nexus_map", L"zoom_v2", n(s.nexusMapZoom));
    WriteVal(f_, L"nexus_map", L"big_key", n(s.nexusMapBigKey));
    WriteVal(f_, L"nexus_map", L"big_mode", n(s.nexusMapBigMode));
    WriteVal(f_, L"nexus_map", L"allies", b(s.nexusMapAllies));
    WriteVal(f_, L"nexus_map", L"info_players", b(s.nexusMapInfoPlayers));
    WriteVal(f_, L"nexus_map", L"info_team", b(s.nexusMapInfoTeam));
    WriteVal(f_, L"nexus_map", L"info_kills", b(s.nexusMapInfoKills));
    WriteVal(f_, L"nexus_map", L"info_time", b(s.nexusMapInfoTime));
    WriteVal(f_, L"crosshair", L"enabled", b(s.crosshairEnabled));
    WriteVal(f_, L"crosshair", L"style", n(s.crosshairStyle));
    WriteVal(f_, L"crosshair", L"size", n(s.crosshairSize));
    WriteVal(f_, L"crosshair", L"thickness", n(s.crosshairThickness));
    WriteVal(f_, L"crosshair", L"gap", n(s.crosshairGap));
    WriteVal(f_, L"crosshair", L"color_r", n(s.crosshairColor[0]));
    WriteVal(f_, L"crosshair", L"color_g", n(s.crosshairColor[1]));
    WriteVal(f_, L"crosshair", L"color_b", n(s.crosshairColor[2]));
    WriteVal(f_, L"crosshair", L"color_a", n(s.crosshairColor[3]));
    WriteVal(f_, L"crosshair", L"accent", b(s.crosshairAccent));
    WriteVal(f_, L"crosshair", L"outline", b(s.crosshairOutline));
    WriteVal(f_, L"crosshair", L"hide_vanilla", b(s.crosshairHideVanilla));
    WriteVal(f_, L"item_count", L"enabled", b(s.itemCountEnabled));
    WriteVal(f_, L"item_count", L"x", n(s.itemCountX));
    WriteVal(f_, L"item_count", L"y", n(s.itemCountY));
    WriteVal(f_, L"item_count", L"anchor", n(s.itemCountAnchor));
    WriteVal(f_, L"item_count", L"margin", n(s.itemCountMargin));
    WriteVal(f_, L"item_count", L"hotbar_y", n(s.itemCountHotbarY));
    WriteVal(f_, L"item_count", L"scale", n(s.itemCountScale));
    WriteVal(f_, L"item_count", L"bg_transparency", n(s.itemCountBgAlpha));
    WriteVal(f_, L"item_count", L"totems", b(s.itemCountTotems));
    WriteVal(f_, L"item_count", L"pearls", b(s.itemCountPearls));
    WriteVal(f_, L"item_count", L"arrows", b(s.itemCountArrows));
    WriteVal(f_, L"item_count", L"gapples", b(s.itemCountGapples));
    WriteVal(f_, L"item_count", L"hide_zero", b(s.itemCountHideZero));
    WriteVal(f_, L"item_count", L"low", n(s.itemCountLow));
    { const std::string& v = s.itemCountCustom; std::wstring w(v.size(), L'\0'); w.resize(MultiByteToWideChar(CP_UTF8, 0, v.data(), (int)v.size(), w.data(), (int)w.size())); WriteVal(f_, L"item_count", L"custom", w); }
    WriteVal(f_, L"session_stats", L"enabled", b(s.statsEnabled));
    WriteVal(f_, L"session_stats", L"x", n(s.statsX));
    WriteVal(f_, L"session_stats", L"y", n(s.statsY));
    WriteVal(f_, L"session_stats", L"anchor", n(s.statsAnchor));
    WriteVal(f_, L"session_stats", L"margin", n(s.statsMargin));
    WriteVal(f_, L"session_stats", L"hotbar_y", n(s.statsHotbarY));
    WriteVal(f_, L"session_stats", L"scale", n(s.statsScale));
    WriteVal(f_, L"session_stats", L"bg_transparency", n(s.statsBgAlpha));
    WriteVal(f_, L"session_stats", L"distance", b(s.statsDistance));
    WriteVal(f_, L"session_stats", L"deaths", b(s.statsDeaths));
    WriteVal(f_, L"session_stats", L"time", b(s.statsTime));
    WriteVal(f_, L"stopwatch", L"enabled", b(s.stopwatchEnabled));
    WriteVal(f_, L"stopwatch", L"x", n(s.stopwatchX));
    WriteVal(f_, L"stopwatch", L"y", n(s.stopwatchY));
    WriteVal(f_, L"stopwatch", L"anchor", n(s.stopwatchAnchor));
    WriteVal(f_, L"stopwatch", L"margin", n(s.stopwatchMargin));
    WriteVal(f_, L"stopwatch", L"hotbar_y", n(s.stopwatchHotbarY));
    WriteVal(f_, L"stopwatch", L"scale", n(s.stopwatchScale));
    WriteVal(f_, L"stopwatch", L"bg_transparency", n(s.stopwatchBgAlpha));
    WriteVal(f_, L"stopwatch", L"key", n(s.stopwatchKey));
    WriteVal(f_, L"stopwatch", L"reset_key", n(s.stopwatchResetKey));
    WriteVal(f_, L"module_list", L"enabled", b(s.moduleListEnabled));
    WriteVal(f_, L"module_list", L"x", n(s.moduleListX));
    WriteVal(f_, L"module_list", L"y", n(s.moduleListY));
    WriteVal(f_, L"module_list", L"anchor", n(s.moduleListAnchor));
    WriteVal(f_, L"module_list", L"margin", n(s.moduleListMargin));
    WriteVal(f_, L"module_list", L"hotbar_y", n(s.moduleListHotbarY));
    WriteVal(f_, L"module_list", L"scale", n(s.moduleListScale));
    WriteVal(f_, L"module_list", L"bg_transparency", n(s.moduleListBgAlpha));
    WriteVal(f_, L"pause_reminder", L"enabled", b(s.pauseReminderEnabled));
    WriteVal(f_, L"pause_reminder", L"minutes", n(s.pauseReminderMinutes));
    WriteVal(f_, L"death_screenshot", L"enabled", b(s.deathShotEnabled));
    WriteVal(f_, L"screenshot", L"clean_enabled", b(s.cleanShotEnabled));
    WriteVal(f_, L"screenshot", L"clean_key", n(s.cleanShotKey));
    WriteVal(f_, L"nexus_timer", L"enabled", b(s.nexusTimerEnabled));
    WriteVal(f_, L"nexus_timer", L"x", n(s.nexusTimerX));
    WriteVal(f_, L"nexus_timer", L"y", n(s.nexusTimerY));
    WriteVal(f_, L"nexus_timer", L"anchor", n(s.nexusTimerAnchor));
    WriteVal(f_, L"nexus_timer", L"margin", n(s.nexusTimerMargin));
    WriteVal(f_, L"nexus_timer", L"hotbar_y", n(s.nexusTimerHotbarY));
    WriteVal(f_, L"nexus_timer", L"scale", n(s.nexusTimerScale));
    WriteVal(f_, L"nexus_timer", L"bg_transparency", n(s.nexusTimerBgAlpha));
    WriteVal(f_, L"nexus_timer", L"show_best", b(s.nexusTimerShowBest));
    WriteVal(f_, L"nexus_timer", L"best_survival", n(s.nexusBestSurvival));
    WriteVal(f_, L"nexus_timer", L"best_win", n(s.nexusBestWin));
    WriteVal(f_, L"nexus_recap", L"enabled", b(s.nexusRecapEnabled));
    WriteVal(f_, L"nexus_recap", L"x", n(s.nexusRecapX));
    WriteVal(f_, L"nexus_recap", L"y", n(s.nexusRecapY));
    WriteVal(f_, L"nexus_recap", L"anchor", n(s.nexusRecapAnchor));
    WriteVal(f_, L"nexus_recap", L"margin", n(s.nexusRecapMargin));
    WriteVal(f_, L"nexus_recap", L"hotbar_y", n(s.nexusRecapHotbarY));
    WriteVal(f_, L"nexus_recap", L"scale", n(s.nexusRecapScale));
    WriteVal(f_, L"nexus_recap", L"bg_transparency", n(s.nexusRecapBgAlpha));
    WriteVal(f_, L"nexus_recap", L"seconds", n(s.nexusRecapSeconds));
    WriteVal(f_, L"nexus_games", L"enabled", b(s.nexusGamesEnabled));
    WriteVal(f_, L"nexus_games", L"x", n(s.nexusGamesX));
    WriteVal(f_, L"nexus_games", L"y", n(s.nexusGamesY));
    WriteVal(f_, L"nexus_games", L"anchor", n(s.nexusGamesAnchor));
    WriteVal(f_, L"nexus_games", L"margin", n(s.nexusGamesMargin));
    WriteVal(f_, L"nexus_games", L"hotbar_y", n(s.nexusGamesHotbarY));
    WriteVal(f_, L"nexus_games", L"scale", n(s.nexusGamesScale));
    WriteVal(f_, L"nexus_games", L"bg_transparency", n(s.nexusGamesBgAlpha));
    WriteVal(f_, L"nexus_games", L"max", n(s.nexusGamesMax));
    WriteVal(f_, L"nexus_games", L"hide_in_match", b(s.nexusGamesHideInMatch));
    WriteVal(f_, L"nexus_games", L"alert", b(s.nexusGamesAlert));
    WriteVal(f_, L"lag_alert", L"enabled", b(s.lagAlertEnabled));
    WriteVal(f_, L"lag_alert", L"ms", n(s.lagAlertMs));
    WriteVal(f_, L"lag_alert", L"recovered", b(s.lagAlertRecovered));
    WriteVal(f_, L"hud_profiles", L"key", n(s.hudProfileKey));
    WriteVal(f_, L"hud_profiles", L"current", Widen(s.hudProfileCurrent));
    WriteVal(f_, L"fps_boost", L"enabled", b(s.fpsBoost.enabled));
    WriteVal(f_, L"fps_boost", L"simple_graphics", b(s.fpsBoost.simpleGraphics));
    WriteVal(f_, L"fps_boost", L"particles", b(s.fpsBoost.particles));
    WriteVal(f_, L"fps_boost", L"animations", b(s.fpsBoost.animations));
    WriteVal(f_, L"fps_boost", L"clouds", b(s.fpsBoost.clouds));
    WriteVal(f_, L"fps_boost", L"fancy_sky", b(s.fpsBoost.fancySky));
    WriteVal(f_, L"fps_boost", L"leaves", b(s.fpsBoost.leaves));
    WriteVal(f_, L"fps_boost", L"smooth_lighting", b(s.fpsBoost.smoothLighting));
    WriteVal(f_, L"fps_boost", L"water_particles", b(s.fpsBoost.waterParticles));
    WriteVal(f_, L"fps_boost", L"antialiasing", b(s.fpsBoost.antialiasing));
    WriteVal(f_, L"fps_boost", L"vsync", b(s.fpsBoost.vsync));
    WriteVal(f_, L"fps_boost", L"vibrant_light", b(s.fpsBoost.vibrantLight));
    WriteVal(f_, L"fps_boost", L"pack", b(s.fpsBoost.pack));
    WriteVal(f_, L"fps_boost", L"render_distance", n(s.fpsBoost.renderDistance));
    WriteVal(f_, L"fps_boost", L"priority", b(s.fpsBoostPriority));
}
} // namespace

std::vector<QuickCommand>& Config::Commands() { return g_commands; }

void Config::LoadSettings() { LoadSettingsFile(DataPath(L"client.ini")); }
void Config::SaveSettings() { SaveSettingsFile(DataPath(L"client.ini")); }

// ---- HUD sauvegardes ---------------------------------------------------------------------
// Un HUD sauvegarde est un instantane complet des reglages (meme format que client.ini) dans
// %APPDATA%\Nexus\huds\<nom>.ini. Au chargement, on garde ce qui n'est pas de la disposition :
// comptes et cle d'API, records, apparence du menu, Boost FPS. Les fichiers se partagent tels quels.
std::filesystem::path Config::HudFolder() {
    std::filesystem::path d = g_dataFolder / L"huds";
    std::error_code ec; std::filesystem::create_directories(d, ec);
    return d;
}

std::string Config::CleanHudName(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (c < 32 || std::strchr("<>:\"/\\|?*", c)) continue;   // interdits dans un nom de fichier Windows
        out += static_cast<char>(c);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    if (out.size() > 40) out.resize(40);
    while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) out.pop_back();   // UTF-8 coupe
    if (!out.empty() && (static_cast<unsigned char>(out.back()) & 0x80)) out.pop_back();
    return out;
}

namespace {
    std::filesystem::path HudPath(const std::string& name) {
        return Config::HudFolder() / (Widen(name) + L".ini");
    }
    std::string Narrow(const std::wstring& w) {
        std::string s(w.size() * 4, '\0');
        s.resize(WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr));
        return s;
    }
}

std::vector<std::string> Config::HudSaves() {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(HudFolder(), ec)) {
        if (!e.is_regular_file(ec) || e.path().extension() != L".ini") continue;
        out.push_back(Narrow(e.path().stem().wstring()));
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return _stricmp(a.c_str(), b.c_str()) < 0;
    });
    return out;
}

bool Config::SaveHud(const std::string& raw) {
    const std::string name = CleanHudName(raw);
    if (name.empty()) return false;
    const std::filesystem::path p = HudPath(name);
    std::error_code ec; std::filesystem::remove(p, ec);   // repart d'un fichier propre
    Settings copy = g_settings;
    copy.nexusApiKey.clear();                              // la cle reste privee si le fichier est partage
    std::swap(copy, g_settings);
    SaveSettingsFile(p.wstring());
    std::swap(copy, g_settings);
    g_settings.hudProfileCurrent = name;
    SaveSettings();
    LOG_INFO("HUD sauvegarde : %s", name.c_str());
    return true;
}

bool Config::LoadHud(const std::string& name) {
    std::error_code ec;
    const std::filesystem::path p = HudPath(name);
    if (name.empty() || !std::filesystem::exists(p, ec)) return false;
    const Settings keep = g_settings;
    LoadSettingsFile(p.wstring());
    Settings& s = g_settings;
    // Ce qui ne fait pas partie d'une disposition de HUD
    s.nexusApiKey = keep.nexusApiKey; s.nexusName = keep.nexusName; s.hiveName = keep.hiveName;
    s.nexusBestSurvival = keep.nexusBestSurvival; s.nexusBestWin = keep.nexusBestWin;
    s.hudProfileKey = keep.hudProfileKey;
    s.menuBlockMode = keep.menuBlockMode; s.menuSort = keep.menuSort; s.menuFilter = keep.menuFilter;
    for (int k = 0; k < 3; ++k) s.accent[k] = keep.accent[k];
    s.accentRainbow = keep.accentRainbow; s.accentRainbowSpeed = keep.accentRainbowSpeed;
    s.devMenuOnBlur = keep.devMenuOnBlur; s.chatKey = keep.chatKey;
    s.menuCloseOnTeleport = keep.menuCloseOnTeleport;
    s.fpsBoost = keep.fpsBoost; s.fpsBoostPriority = keep.fpsBoostPriority;
    s.discordEnabled = keep.discordEnabled;
    s.hudProfileCurrent = name;
    SaveSettings();
    LOG_INFO("HUD charge : %s", name.c_str());
    return true;
}

bool Config::DeleteHud(const std::string& name) {
    std::error_code ec;
    const bool ok = !name.empty() && std::filesystem::remove(HudPath(name), ec);
    if (ok && g_settings.hudProfileCurrent == name) { g_settings.hudProfileCurrent.clear(); SaveSettings(); }
    return ok;
}

// ---- Partage : code a copier-coller ---------------------------------------------------
// "NEXUSHUD1." + base64 du fichier .ini du HUD (sans cle d'API). A l'import, le code redevient
// un fichier dans le dossier des HUD ; seules les cles connues du client sont lues au chargement.
namespace {
    constexpr const char* kHudCodePrefix = "NEXUSHUD1.";
    const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::string B64Encode(const std::string& in) {
        std::string out;
        size_t i = 0;
        for (; i + 2 < in.size(); i += 3) {
            const unsigned v = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8) | (unsigned char)in[i + 2];
            out += kB64[v >> 18]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += kB64[v & 63];
        }
        if (i + 1 == in.size()) {
            const unsigned v = (unsigned char)in[i] << 16;
            out += kB64[v >> 18]; out += kB64[(v >> 12) & 63]; out += "==";
        } else if (i + 2 == in.size()) {
            const unsigned v = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8);
            out += kB64[v >> 18]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += '=';
        }
        return out;
    }

    bool B64Decode(const std::string& in, std::string& out) {
        unsigned v = 0; int bits = 0;
        for (char c : in) {
            if (c == '=' ) break;
            if (c == ' ' || c == '\r' || c == '\n' || c == '\t') continue;
            const char* p = std::strchr(kB64, c);
            if (!p || !c) return false;
            v = (v << 6) | (unsigned)(p - kB64); bits += 6;
            if (bits >= 8) { bits -= 8; out += static_cast<char>((v >> bits) & 0xFF); }
        }
        return true;
    }
}

std::string Config::HudShareCode(const std::string& name) {
    std::ifstream in(HudPath(name), std::ios::binary);
    if (!in) return {};
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (data.empty()) return {};
    return std::string(kHudCodePrefix) + B64Encode(data);
}

bool Config::ImportHudCode(const std::string& code, const std::string& raw) {
    const std::string name = CleanHudName(raw);
    if (name.empty()) return false;
    std::string c = code;
    while (!c.empty() && std::isspace((unsigned char)c.front())) c.erase(c.begin());
    while (!c.empty() && std::isspace((unsigned char)c.back())) c.pop_back();
    if (c.rfind(kHudCodePrefix, 0) != 0 || c.size() > 400000) return false;
    std::string data;
    if (!B64Decode(c.substr(std::strlen(kHudCodePrefix)), data)) return false;
    // Doit ressembler a un .ini de Nexus (sections [..] et lignes cle=valeur), sans octet nul
    if (data.find('[') == std::string::npos || data.find('=') == std::string::npos ||
        data.find('\0') != std::string::npos) return false;
    std::ofstream out(HudPath(name), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << data;
    LOG_INFO("HUD importe : %s", name.c_str());
    return true;
}

bool Config::RenameHud(const std::string& from, const std::string& raw) {
    const std::string to = CleanHudName(raw);
    if (from.empty() || to.empty() || to == from) return false;
    std::error_code ec;
    if (std::filesystem::exists(HudPath(to), ec)) return false;   // n'ecrase pas un autre HUD
    std::filesystem::rename(HudPath(from), HudPath(to), ec);
    if (ec) return false;
    if (g_settings.hudProfileCurrent == from) { g_settings.hudProfileCurrent = to; SaveSettings(); }
    return true;
}

void Config::LoadCommands() {
    g_commands.clear();
    std::ifstream in(g_dataFolder / L"commands.txt", std::ios::binary);
    if (!in) {
        g_commands = {
            { "Jour",          "/time set day" },
            { "Nuit",          "/time set night" },
            { "Beau temps",    "/weather clear" },
            { "Créatif",       "/gamemode creative" },
            { "Survie",        "/gamemode survival" },
            { "Coucou",        "Salut tout le monde !" },
        };
        SaveCommands();
        return;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() >= 3 && (unsigned char)line[0] == 0xEF) line.erase(0, 3);   // BOM UTF-8
        if (line.empty() || line[0] == '#') continue;
        const size_t bar = line.find('|');
        if (bar == std::string::npos) g_commands.push_back({ line, line });
        else g_commands.push_back({ line.substr(0, bar), line.substr(bar + 1) });
    }
    LOG_INFO("%zu commandes rapides chargees", g_commands.size());
}

void Config::SaveCommands() {
    std::ofstream out(g_dataFolder / L"commands.txt", std::ios::binary | std::ios::trunc);
    out << "# Commandes rapides Nexus : une par ligne, \"Nom du bouton|texte envoye\"\n";
    for (const auto& c : g_commands) out << c.label << '|' << c.text << '\n';
}

void Config::ResetSettings() {
    g_settings = Settings{};
    SaveSettings();
}

Offsets& Config::GetOffsets() { return g_offsets; }
Settings& Config::GetSettings() { return g_settings; }
const std::filesystem::path& Config::Folder() { return g_folder; }
const std::filesystem::path& Config::DataFolder() { return g_dataFolder; }
