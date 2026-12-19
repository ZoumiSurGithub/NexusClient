#pragma once
#include <cstdint>
#include <string>

// Capture d'ecran du jeu : lit le back buffer dans le hook de rendu (RenderHook)
// et enregistre un PNG dans %APPDATA%\Nexus\screenshots.
namespace Screenshot {
    // A appeler chaque image (thread de rendu) : vrai au moment ou la touche assignee est pressee
    // (menu ferme : detecte via GetAsyncKeyState ; menu ouvert : via RequestCapture() du hook clavier).
    bool PollRequest();

    // Capture propre : vrai au moment ou la touche "capture propre" est pressee. A appeler
    // AVANT le dessin de l'overlay : l'image ne contient alors que le jeu, sans le HUD Nexus.
    bool PollCleanRequest();

    // Demande une capture (appelee par le hook clavier quand le menu est ouvert, car la touche
    // y est bloquee pour le jeu et GetAsyncKeyState peut ne pas la voir).
    void RequestCapture();

    // Capture demandee par un module (capture a la mort...), meme si le module Capture est
    // desactive. 'suffix' est ajoute au nom du fichier (ex. L"_mort_12_64_-30").
    void RequestCaptureNamed(const wchar_t* suffix);

    // Enregistre une image (pixels BGRA ou RGBA selon dxgiFormat). Les pixels sont copies
    // immediatement ; l'encodage PNG se fait sur un thread dedie (ne bloque pas le rendu).
    void Save(unsigned width, unsigned height, uint32_t dxgiFormat, const void* pixels, unsigned rowPitch);

    // Dossier des captures (%APPDATA%\Nexus\screenshots), cree au besoin.
    std::wstring Folder();

    // Instant (GetTickCount64) de la derniere capture, pour afficher une confirmation (flash + toast).
    unsigned long long LastShotTick();
}
