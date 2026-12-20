#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <filesystem>
#include "GameOptions.h"

// Chaine de pointeurs : module Minecraft.Windows.exe + offsets successifs.
// offs[0]   = RVA de la case base (dans le module), dereferencee pour obtenir le 1er noeud
// offs[1..] = dereferencements successifs
// offs.back() = offset du champ final (ajoute, PAS dereference)
// Trouvee au pointer-scan Cheat Engine (voir docs/NOTES_REVERSE.md).
struct PtrChain {
    bool set = false;
    std::vector<ptrdiff_t> offs;
};

// Offsets et signatures du jeu : lus depuis offsets.ini (a mettre a jour a chaque
// version de Minecraft, voir docs/TROUVER_LES_OFFSETS.md). Rien n'est code en dur.
struct Offsets {
    // Fonction hookee qui recoit, dans l'un de ses 4 premiers arguments, un objet
    // a partir duquel on remonte au LocalPlayer (ex : GameMode::baseTick, arg 0, chaine 0x8).
    std::string playerHookSig;
    int playerHookArg = 0;
    std::vector<ptrdiff_t> playerChain;           // dereferencements successifs

    std::string getArmorSig;                      // const ItemStack& Actor::getArmor(ArmorSlot)
    std::string getSelectedItemSig;               // const ItemStack& Player::getSelectedItem() (optionnel)
    std::string getDamageValueSig;                // short ItemStackBase::getDamageValue()
    std::string getHoverNameSig;                  // std::string ItemStackBase::getHoverName() (nom affiche)

    // Lecture de l'objet en main / inventaire (offsets v26.63)
    ptrdiff_t itemCountOffset    = 0x22;          // uint8 count dans ItemStackBase
    ptrdiff_t itemIdStringOffset = 0xD8;          // Item -> std::string id (HashedString id +0x8)
    ptrdiff_t playerSupplies     = 0x5E0;         // Player -> PlayerInventory*
    ptrdiff_t invInventory       = 0xB8;          // PlayerInventory -> Inventory*
    ptrdiff_t invSelectedSlot    = 0x10;          // PlayerInventory -> selectedSlot (int)
    int       inventoryGetItemIndex = 7;          // index vtable de Inventory::getItem(int)

    ptrdiff_t itemStackItem = 0x8;                // WeakPtr<Item> dans ItemStackBase
    ptrdiff_t itemStackCount = -1;                // uint8 count (-1 = ne pas verifier)
    int itemGetMaxDamageIndex = -1;               // index vtable de Item::getMaxDamage()

    // --- Lecture par chaine de pointeurs (section [pointers] de offsets.ini) ----
    // Alternative au hook joueur, pour les builds sans RTTI (ECS) ou l'on ne peut
    // pas remonter a l'Actor : on lit chaque valeur via un chemin module+offsets.
    PtrChain healthChain;                         // float : vie du joueur local
    PtrChain maxHealthChain;                      // float : vie max (optionnel)
    PtrChain armorChain[4];                        // int (damage) : casque, plastron, jambieres, bottes
    int      armorMax[4] = { 363, 528, 495, 429 };// durabilite max par piece (diamant par defaut)
    bool anyArmorChain() const { return armorChain[0].set || armorChain[1].set || armorChain[2].set || armorChain[3].set; }
    bool anyChain() const { return healthChain.set || anyArmorChain(); }

    // --- Resolution du LocalPlayer via ClientInstance (methode stable, section [client]) ----
    // Marche : signature -> global winMain -> Platform_GameCore -> GameCore -> MinecraftGame
    //          -> ClientInstance (client primaire) -> getLocalPlayer() (vtable).
    std::string platformSig;                      // ex: ref:3:7:4C 89 3D ? ? ? ? 4D 85 FF
    int clientGetLocalPlayerIndex = 0x1E;         // index vtable de ClientInstance::getLocalPlayer()

    // --- Rendu d'items via le jeu (ItemRenderer) : section [render] ---
    std::string setupAndRenderSig;                // call: -> ScreenView::setupAndRender
    std::string renderGuiItemSig;                 // call: -> ItemRenderer::renderGuiItemNew
    std::string baseActorCtxSig;                  // -> BaseActorRenderContext::ctor
    ptrdiff_t uictxCinst       = 0x8;             // MinecraftUIRenderContext -> ClientInstance* (apres vtable)
    ptrdiff_t uictxScreenCtx   = 0x10;            // MinecraftUIRenderContext -> ScreenContext*
    ptrdiff_t ciMinecraftGame  = 0x1D0;           // ClientInstance -> MinecraftGame*
    ptrdiff_t barcItemRenderer = 0x58;            // BaseActorRenderContext -> ItemRenderer*
    ptrdiff_t ciGuiData        = 0x668;           // ClientInstance -> GuiData*
    ptrdiff_t gdGuiScale       = 0x5C;            // GuiData.guiScale (ex: 3.0)
    ptrdiff_t gdGuiScaleFrac   = 0x60;            // GuiData.guiScaleFrac (= 1/guiScale)
    ptrdiff_t gdScreenSize     = 0x40;            // GuiData.screenSize (Vec2, pixels)

    // Auto-sprint : fonction appelee chaque tick qui met a jour l'etat des touches
    std::string sprintHookSig;
    int sprintHookArg = 0;
    ptrdiff_t sprintOffset = -1;                  // bool "sprint enfonce" dans l'objet capture (avant 1.26.70)
    // 1.26.70 : MoveInputComponent -> rawInputState = bitset uint32 (voir Game::SetMoveSprint)
    ptrdiff_t sprintRawState = 0x10;              // MoveInputComponent -> rawInputState
    int       sprintBit      = 8;                 // SprintDown
    uint32_t  sprintFwdMask  = 0x2600;            // Up(13) | UpLeft(9) | UpRight(10)
    int       sprintSneakBit = 0;                 // SneakDown

    // Barres de vie : hook appele pour chaque entite (Actor*) + acces a ses donnees
    std::string entityHookSig;
    int entityHookArg = 0;
    std::vector<ptrdiff_t> positionChain;         // Actor -> ... -> Vec3 position (dernier = offset du champ)
    std::vector<ptrdiff_t> rotationChain;         // Actor -> ... -> Vec2 (pitch, yaw) en degres
    std::vector<ptrdiff_t> aabbChain;             // Actor -> ... -> AABB (Vec3 min, Vec3 max), optionnel
    std::string getHealthSig;                     // int Actor::getHealth() const
    std::string getMaxHealthSig;                  // int Actor::getMaxHealth() const
    int getEntityTypeIdIndex = -1;                // index vtable de Actor::getEntityTypeId()
    int getNameTagIndex = -1;                     // index vtable de Actor::getNameTag() (optionnel)
    std::string canSeeSig;                        // bool Actor::canSee(const Actor&) const : ligne de vue (OBLIGATOIRE)
    int isInvisibleIndex = -1;                    // index vtable de bool Actor::isInvisible() const (optionnel)

    // --- Enumeration des entites via le niveau (ClientInstance -> ... -> Level) ---
    ptrdiff_t ciMinecraft      = 0x1D0;           // ClientInstance -> Minecraft*
    ptrdiff_t mcGameSession    = 0xD0;            // Minecraft -> GameSession*
    ptrdiff_t gsLevel          = 0x40;            // GameSession -> Level*
    int       levelActorListVtIdx = 0x145;        // index vtable de Level::getRuntimeActorList()
    ptrdiff_t levelActorStorage   = 0x4B8;        // Level -> objet stockage d'acteurs
    ptrdiff_t actorResolverRva    = 0x32B47A0;    // RVA de la fonction qui resout un Actor* depuis une cle de noeud
    ptrdiff_t actorStateVector    = 0x248;        // Actor -> StateVectorComponent* (pos = Vec3 a +0x0)
    ptrdiff_t actorRotation       = 0x258;        // Actor -> ActorRotationComponent* (pitch,yaw a +0x0,+0x4)
    ptrdiff_t actorRenderPos      = 0x5B0;        // Actor -> position de rendu interpolee (Vec3) ; 0 = desactive
    ptrdiff_t actorAABB           = 0x250;        // Actor -> AABBShapeComponent* (min Vec3 +0x0, max Vec3 +0xC) ; 0 = desactive
    ptrdiff_t actorNameTag        = 0x19E8;       // Actor -> std::string nametag distant (pseudo+codes) ; 0 = desactive
    // Occlusion (raycast de blocs, indices vtable) :
    int clientRegionVtIdx = 0x1D;                 // ClientInstance::getRegion() -> BlockSource* (avant 1.26.70)
    ptrdiff_t actorRegion = 0x6D0;                // LocalPlayer -> BlockSource* (shared_ptr) ; 0 = utiliser clientRegionVtIdx
    ptrdiff_t regionHolder = 0x1F8;               // LocalPlayer -> objet qui porte la BlockSource principale de la dimension
    ptrdiff_t holderRegion = 0x100;               // objet -> BlockSource* (celle du monde, pas la vue du joueur)
    int bsGetBlockVtIdx   = 0x2;                  // BlockSource::getBlock(BlockPos const&) -> Block*
    // Mini-map : vraies couleurs des blocs via le NOM du bloc. -1 = inactif -> relief.
    ptrdiff_t blockLegacyPtr  = 0x68;             // Block -> BlockLegacy* (confirme sur la version actuelle)
    ptrdiff_t blockLegacyName = 0x98;             // BlockLegacy -> std::string nom ("sand","grass"...)
    // Index vtable de flags booleens surs (detectes par probe) pour classer les entites.
    int vtIsPlayer  = 170;                        // joueur=1
    int vtIsMob     = 94;                         // creature=1
    int vtIsMonster = 222;                        // monstre hostile=1
    // Matrice vue-projection du jeu (projection exacte, stable) :
    ptrdiff_t mcGameRenderer      = 0x1680;       // MinecraftGame -> GameRenderer*
    ptrdiff_t grViewMatrix        = 0x3C0;        // GameRenderer.lastViewMatrix (glm::mat4)
    ptrdiff_t grProjMatrix        = 0x440;        // GameRenderer.lastProjectionMatrix (glm::mat4)

    // Zoom : on hooke LevelRenderer::renderLevel et on multiplie les
    // champs fovX/fovY du LevelRendererPlayer. Plus fiable que de hooker getFov.
    std::string zoomRenderLevelSig;               // site d'appel de LevelRenderer::renderLevel
    ptrdiff_t   lrpOffset  = 0x480;               // LevelRenderer -> LevelRendererPlayer*
    ptrdiff_t   fovXOffset = 0xF50;               // LevelRendererPlayer.fovX (facteur)
    ptrdiff_t   fovYOffset = 0xF64;               // LevelRendererPlayer.fovY (facteur)

    // Combo : Actor::attack (appelee quand un acteur en frappe un autre). On ne compte
    // le combo que lorsque le joueur local touche une entite (jamais un clic dans le vide).
    std::string attackSig;
    // Timer d'invincibilite de la cible (Mob::hurtEffects) : remis au max uniquement
    // quand un coup inflige reellement des degats -> permet d'ignorer les coups absorbes.
    ptrdiff_t   invulnTimeOffset = 0x1C4;
    // Nametag en F5 : fonction "afficher le nametag ?" (retour bool) et argument contenant l'Actor*
    std::string nametagSig;
    int nametagActorArg = 0;
    // Nametag 3e personne : instruction (saut 74 ??) a NOP pour afficher son propre nametag.
    std::string tpNametagSig;
    std::string getPerspectiveSig;                // Options::getPerspective (0=1ere pers.)
    ptrdiff_t   optionsOffset = 0xE00;            // ClientInstance -> Options*
    // Liste des entites (1.26.70+) : hash du pool EnTT "ActorOwner" (payload = Actor*).
    unsigned int actorOwnerHash = 0x85B93800u;
};

constexpr const char* kDiscordClientId = "1570931183657685075";   // application Discord "Nexus"
constexpr const char* kDiscordImage = "discord_nexus";   // Art Asset du logo Nexus

struct Settings {
    // HUD d'armure
    bool  armorEnabled = false;
    float armorX = 10.f, armorY = 200.f;
    int   armorAnchor = 0;       // 0 libre, 1..6 coins/bords, 7/8 gauche/droite de la hotbar
    float armorMargin = 0.f;     // decalage horizontal signe
    float armorHotbarY = 10.f;   // marge verticale
    float scale = 1.0f;
    int   layout = 0;            // 0 = vertical, 1 = horizontal
    int   valueMode = 2;         // 0 = valeur, 1 = pourcentage, 2 = les deux
    int   armorDisplayMode = 0;  // 0 = nom (texte), 1 = icone (texture)
    bool  showHeldItem = true;
    int   lowThreshold = 15;     // % sous lequel la piece clignote
    float bgAlpha = 0.35f;
    // Opacite GLOBALE du HUD (0..1) : attenue tout le panneau (texte, icones, bordure, fond),
    // pas seulement le fond. Chaque HUD a la sienne (reglable independamment), toutes avec la
    // meme base par defaut (1.0 = pleinement visible).
    float armorBgAlpha = 1.0f;
    float fpsBgAlpha   = 1.0f;
    float cpsBgAlpha   = 1.0f;
    float zoomBgAlpha  = 1.0f;

    // FPS
    bool  fpsEnabled = true;
    float fpsX = 10.f, fpsY = 10.f;   // position libre (fpsAnchor = 0)
    int   fpsAnchor = 1;     // 0 libre, 1 haut-gauche, 2 haut-centre, 3 haut-droite, 4 bas-gauche, 5 bas-centre, 6 bas-droite
    float fpsMargin = 0.f;
    float fpsHotbarY = 10.f;
    float fpsScale = 1.0f;
    int   fpsColorMode = 0;  // 0 accent, 1 selon les performances, 2 blanc
    bool  fpsBackground = true;
    bool  fpsShowMs = false;
    bool  fpsShowLabel = true;
    float fpsInterval = 0.25f; // secondes entre deux mises a jour de la valeur
    int   fpsTarget = 60;      // seuil "bon" pour la couleur selon les performances

    // Mouvement
    bool  autoSprint = false;

    // Nametag en F5
    bool  showOwnNametag = true;

    // Zoom
    bool  zoomEnabled = false;
    int   zoomKey = 'C';          // code de touche virtuel (souris : 4 = molette, 5/6 = boutons lateraux)
    int   zoomMode = 0;           // 0 = maintenir, 1 = basculer
    float zoomFactor = 4.f;       // x2 a x10
    bool  zoomSmooth = true;
    // Indicateur de zoom a l'ecran (element HUD deplacable, comme le FPS)
    bool  zoomIndicator = true;
    float zoomHudX = 10.f, zoomHudY = 120.f;   // position libre (zoomAnchor = 0)
    int   zoomAnchor = 5;         // 0 libre, 1..6 coins/bords ; 5 = bas-centre par defaut
    float zoomHudMargin = 0.f;
    float zoomHotbarY = 60.f;
    float zoomHudScale = 1.f;

    // Barres de vie
    bool  healthEnabled = false;
    bool  hpPlayers = false, hpAnimals = true, hpMonsters = true, hpOthers = false;  // joueurs: vie non fiable (serveur)
    float hpMaxDistance = 24.f;
    bool  hpThroughWalls = false;   // false = occlusion active (pas de barre a travers les murs)
    bool  hpHideFull = false;
    bool  hpShowValue = true;
    bool  hpShowName = false;
    bool  hpShowNames = true;
    float hpBarScale = 1.f;

    // Nametag en 3e personne (afficher son propre pseudo au-dessus de soi en F5).
    bool  thirdPersonNametag = false;

    // CPS & Combo (interrupteur maitre du panneau)
    bool  cpsComboEnabled = false;
    bool  reachEnabled = false;      // affiche ta portee sur ta cible (blocs)
    bool  reachTakenEnabled = false; // affiche la portee des coups que tu recois (blocs)
    // CPS
    bool  cpsEnabled = false;
    float cpsX = 10.f, cpsY = 120.f;
    int   cpsAnchor = 0;         // 0 libre, 1..6 coins/bords (comme le FPS)
    float cpsMargin = 0.f;
    float cpsHotbarY = 10.f;
    float cpsScale = 1.f;
    bool  cpsShowRight = true;

    // Combo
    bool  comboEnabled = false;
    float comboX = 10.f, comboY = 160.f;
    int   comboAnchor = 0;
    float comboMargin = 10.f;
    float comboScale = 1.f;
    bool  comboShowMax = true;
    int   comboResetMs = 1000;   // au-dela de ce delai sans clic, la serie repart

    // Interface
    // Blocage souris/clavier du jeu quand le menu est ouvert :
    // 0 = discret (le jeu croit juste ne plus etre la fenetre active, sans pause)
    // 1 = Alt+Tab complet (messages de perte de focus : le jeu peut se mettre en pause)
    // 2 = desactive (seulement GameInput / Raw Input)
    int   menuBlockMode = 0;
    float accent[3] = { 0.62f, 0.46f, 1.00f };   // violet Nexus
    bool  accentRainbow = false;                  // accent anime arc-en-ciel
    float accentRainbowSpeed = 0.25f;             // tours par seconde (vitesse du defile)
    bool  welcomeMessage = true;                  // message d'accueil a l'arrivee dans un monde/serveur
    bool  menuCloseOnTeleport = true;             // fermer le menu (et la grande carte) quand le joueur est teleporte
    bool  devMenuOnBlur = false;                   // dev : garder le menu dessine meme si une autre appli est au premier plan
    int   menuSort = 1;                            // tri de la liste des modules : 0 = ordre du client, 1 = A-Z, 2 = Z-A, 3 = actives d'abord, 4 = categorie
    int   menuFilter = 0;                          // filtre de la liste : 0 = tous, 1 = actives, 2 = desactives, 3 = avec reglages

    // Boussole (bande horizontale N/E/S/W en haut de l'ecran par defaut)
    bool  compassEnabled = false;
    float compassX = 10.f, compassY = 10.f;        // position libre (compassAnchor = 0)
    int   compassAnchor = 2;                        // 2 = haut-centre par defaut
    float compassMargin = 0.f;
    float compassHotbarY = 12.f;
    float compassScale = 1.f;
    float compassBgAlpha = 1.0f;
    float compassWidth = 320.f;                     // largeur de la bande (px, avant scale)
    float compassFov = 120.f;                       // degres visibles de part et d'autre
    bool  compassShowDegrees = true;                // affiche le cap en degres au centre
    bool  compassShowInter = true;                  // affiche NE/SE/SO/NO

    // Mini-map (vrai terrain en relief + grille de chunks + entites autour du joueur)
    bool  minimapEnabled = false;
    float minimapX = 10.f, minimapY = 10.f;        // position libre (minimapAnchor = 0)
    int   minimapAnchor = 3;                        // 3 = haut-droite par defaut
    float minimapMargin = 0.f;
    float minimapHotbarY = 12.f;
    float minimapScale = 1.f;
    float minimapBgAlpha = 1.0f;
    float minimapSize = 150.f;                      // cote de la carte (px, avant scale)
    int   minimapRadius = 18;                       // rayon en blocs couvert autour du joueur (plus petit = plus lisible)
    bool  minimapCircle = true;                     // carte ronde (style Xaero) sinon carree
    bool  minimapCoords = true;                     // affiche X/Y/Z sous la carte
    bool  minimapRotate = true;                     // true = selon la vue (tourne), false = nord en haut
    bool  minimapTerrain = true;                    // rendu du terrain (vraies couleurs des blocs)
    bool  minimapCaves = true;                      // vue en coupe quand on est sous terre (grottes)
    bool  minimapGrid = false;                      // grille alignee sur les chunks (desactivee par defaut)
    bool  minimapEntities = true;                   // marqueurs des mobs/joueurs
    bool  minimapHeads = true;                      // tetes stylisees (sinon points)
    bool  minimapPlayers = true;                    // inclure les joueurs
    bool  minimapAnimals = true;                    // inclure les animaux (passifs)
    bool  minimapMonsters = true;                   // inclure les monstres (hostiles)

    // Capture d'ecran (enregistree dans %APPDATA%\Nexus\screenshots)
    bool  screenshotEnabled = false;
    int   screenshotKey = 0x71;                    // VK_F2 par defaut
    // Capture propre : meme dossier, mais prise AVANT le dessin du HUD Nexus (image du jeu seule)
    bool  cleanShotEnabled = false;
    int   cleanShotKey = 0x78;                     // VK_F9 par defaut

    // Chat
    int   chatKey = 'T';      // touche "Ouvrir le chat" du jeu (code virtuel)
    bool  chatOverlay = false; // panneau de pre-commandes quand le chat du jeu est ouvert
    int   chatOverlaySide = 0;      // 0 = droite, 1 = gauche
    float chatOverlayBottom = 90.f; // distance au bas de l'ecran (au-dessus de la barre de saisie)

    // Discord Rich Presence
    bool  discordEnabled = true;
    bool  discordShowIp = true;       // afficher l'adresse du serveur
    bool  discordShowPlayers = true;  // afficher "x/y connectes"
    bool  discordShowPing = true;     // afficher la latence (ms)
    bool  discordShowMotd = true;     // MOTD du serveur au survol de l'image
    bool  discordButtons = true;      // boutons "Discord Nexus Client" / "Discord Nexus Network"

    // Coordonnees (X/Y/Z + direction regardee ; affichage de TA position, comme l'option du jeu)
    bool  coordsEnabled = false;
    float coordsX = 10.f, coordsY = 60.f;
    int   coordsAnchor = 1;          // 1 = haut-gauche (sous le FPS)
    float coordsMargin = 0.f;
    float coordsHotbarY = 40.f;
    float coordsScale = 1.f;
    float coordsBgAlpha = 1.0f;
    bool  coordsShowDir = true;      // N / NE / E ... + cap en degres
    bool  coordsShowChunk = false;   // chunk (x>>4, z>>4) et position dans le chunk
    bool  coordsShowNether = false;  // coordonnees equivalentes de l'autre dimension (/8 ou x8)

    // Touches (keystrokes) : touches de deplacement, saut et clics enfonces
    bool  keysEnabled = false;
    float keysX = 10.f, keysY = 300.f;
    int   keysAnchor = 4;            // 4 = bas-gauche
    float keysMargin = 10.f;
    float keysHotbarY = 10.f;
    float keysScale = 1.f;
    float keysBgAlpha = 1.0f;
    bool  keysShowMouse = true;      // clics gauche / droit
    bool  keysShowSpace = true;      // barre d'espace
    bool  keysShowCps = true;        // CPS dans les touches de souris

    // Horloge (heure reelle + duree de la session en jeu)
    bool  clockEnabled = false;
    float clockX = 10.f, clockY = 10.f;
    int   clockAnchor = 3;           // 3 = haut-droite
    float clockMargin = 0.f;
    float clockHotbarY = 40.f;
    float clockScale = 1.f;
    float clockBgAlpha = 1.0f;
    bool  clock24h = true;
    bool  clockSeconds = false;
    bool  clockSession = true;       // duree depuis l'arrivee dans le monde

    // Vitesse (blocs par seconde, calculee a partir de ta position)
    bool  speedEnabled = false;
    float speedX = 10.f, speedY = 200.f;
    int   speedAnchor = 7;           // 7 = a gauche de la hotbar
    float speedMargin = -8.f;
    float speedHotbarY = 10.f;
    float speedScale = 1.f;
    float speedBgAlpha = 1.0f;
    bool  speedVertical = false;     // compter aussi les deplacements verticaux (chute, elytres)

    // Points de repere (positions enregistrees par le joueur, fichier waypoints.txt)
    bool  waypointsEnabled = false;
    int   waypointKey = 0x75;        // VK_F6 : enregistrer la position actuelle
    bool  waypointDeath = true;      // enregistre automatiquement le point de mort
    int   waypointSelected = -1;     // -1 = le plus proche, sinon index dans la liste du monde
    float waypointX = 10.f, waypointY = 10.f;
    int   waypointAnchor = 2;        // 2 = haut-centre (sous la boussole)
    float waypointMargin = 0.f;
    float waypointHotbarY = 64.f;
    float waypointScale = 1.f;
    float waypointBgAlpha = 1.0f;

    // Temps de recharge des objets (perle, charge de vent, corne, chorus, lances...)
    bool  cooldownEnabled = false;
    float cooldownX = 10.f, cooldownY = 300.f;
    int   cooldownAnchor = 8;        // 8 = a droite de la hotbar
    float cooldownMargin = 8.f;
    float cooldownHotbarY = 10.f;
    float cooldownScale = 1.f;
    float cooldownBgAlpha = 1.0f;
    bool  cooldownBar = true;        // barre de progression
    bool  cooldownCount = true;      // nombre restant dans l'inventaire (perles...)
    bool  cooldownReady = false;     // afficher « Pret » quand l'objet en main est disponible

    // Infos serveur (adresse, ping, joueurs connectes)
    bool  serverInfoEnabled = false;
    float serverInfoX = 10.f, serverInfoY = 100.f;
    int   serverInfoAnchor = 1;
    float serverInfoMargin = 0.f;
    float serverInfoHotbarY = 80.f;
    float serverInfoScale = 1.f;
    float serverInfoBgAlpha = 1.0f;
    bool  serverInfoAddress = true;
    bool  serverInfoPing = true;
    bool  serverInfoPlayers = true;

    // The Hive : stats du joueur (API publique de The Hive)
    std::string hiveName;            // pseudo Xbox tape dans le menu (vide = pseudo detecte)
    int   hiveGame = 0;              // index dans Hive::GameAt() (0 = BedWars)
    bool  hiveOnlyOnHive = true;     // n'afficher les panneaux que connecte a The Hive
    bool  hiveStatsEnabled = false;
    float hiveStatsX = 10.f, hiveStatsY = 140.f;
    int   hiveStatsAnchor = 1;
    float hiveStatsMargin = 0.f;
    float hiveStatsHotbarY = 120.f;
    float hiveStatsScale = 1.f;
    float hiveStatsBgAlpha = 1.0f;
    bool  hiveShowLevel = true;      // niveau (+ prestige)
    bool  hiveShowWins = true;       // victoires + taux de victoire
    bool  hiveShowKd = true;         // kills / morts
    bool  hiveShowFkdr = true;       // kills finaux / defaites (BedWars, Treasure Wars)
    bool  hiveShowPlayed = false;    // parties jouees
    bool  hiveShowExtra = false;     // stat propre au jeu (lits, tresors, drapeaux...)
    bool  hiveSessionEnabled = false;
    float hiveSessionX = 10.f, hiveSessionY = 260.f;
    int   hiveSessionAnchor = 1;
    float hiveSessionMargin = 0.f;
    float hiveSessionHotbarY = 160.f;
    float hiveSessionScale = 1.f;
    float hiveSessionBgAlpha = 1.0f;
    bool  hiveSessionXp = true;      // XP gagnee (+ niveaux)

    // Nexus Network (nexusmcbe.net, le serveur du client) : API publique, aucune lecture du jeu
    std::string nexusApiKey;         // cle d'API perso (page Compte de nexusmcbe.net), vide = aucune
    std::string nexusName;           // pseudo Xbox (vide = celui de The Hive, sinon pseudo detecte)
    bool  nexusOnlyOnNexus = true;   // n'afficher les panneaux que connecte a Nexus Network
    bool  nexusPromo = true;         // rappel "Nexus Network" dans le message d'accueil et sur Discord
    bool  nexusStatsEnabled = false;
    float nexusStatsX = 10.f, nexusStatsY = 140.f;
    int   nexusStatsAnchor = 1;
    float nexusStatsMargin = 0.f;
    float nexusStatsHotbarY = 120.f;
    float nexusStatsScale = 1.f;
    float nexusStatsBgAlpha = 1.0f;
    bool  nexusShowHead = true;      // tete du skin
    bool  nexusShowLevel = true;     // grade + niveau
    bool  nexusShowWins = true;      // victoires + taux
    bool  nexusShowKills = true;     // kills + kills par partie
    bool  nexusShowTop10 = true;
    bool  nexusShowPlayed = false;
    bool  nexusMatchEnabled = false; // partie Battle Royale en direct
    float nexusMatchX = 10.f, nexusMatchY = 260.f;
    int   nexusMatchAnchor = 1;
    float nexusMatchMargin = 0.f;
    float nexusMatchHotbarY = 160.f;
    float nexusMatchScale = 1.f;
    float nexusMatchBgAlpha = 1.0f;
    bool  nexusMatchZone = true;     // phase et chrono de la zone
    bool  nexusMatchKills = true;    // mes kills
    bool  nexusMatchTime = true;     // duree de la partie
    bool  nexusMapEnabled = false;   // carte du Battle Royale (zone + dirigeable)
    float nexusMapX = 10.f, nexusMapY = 10.f;
    int   nexusMapAnchor = 3;          // haut-droite (la mini-map, solo uniquement, y est coupee sur serveur)
    float nexusMapMargin = 0.f;
    float nexusMapHotbarY = 200.f;
    float nexusMapScale = 1.f;
    float nexusMapBgAlpha = 1.0f;
    float nexusMapSize = 200.f;      // cote de la carte (px a 1080p)
    bool  nexusMapPlaces = true;     // noms des lieux
    bool  nexusMapNextZone = true;   // prochain cercle
    bool  nexusMapAirship = true;    // trajet du dirigeable
    bool  nexusMapMe = true;         // ma position (lue comme le module Coordonnees)
    float nexusMapZoom = 2.5f;       // 1 = ile entiere ; plus = zoom centre sur ma position (defaut : zoome sur moi)
    int   nexusMapBigKey = 'M';      // grande carte (code de touche virtuel, 0 = aucune)
    int   nexusMapBigMode = 1;       // 0 = maintenir, 1 = bascule (un appui ouvre, un autre ferme)
    bool  nexusMapAllies = true;     // points des coequipiers (si le serveur donne leur position)
    bool  nexusMapInfoPlayers = true;// infos sous la carte : joueurs restants
    bool  nexusMapInfoTeam = true;   //   mon equipe (coequipiers en vie)
    bool  nexusMapInfoKills = true;  //   mes kills
    bool  nexusMapInfoTime = false;  //   duree de la partie
    // Chronometre de partie BR : temps depuis le debut (match.started de l'API) + meilleurs temps
    bool  nexusTimerEnabled = false;
    float nexusTimerX = 10.f, nexusTimerY = 10.f;
    int   nexusTimerAnchor = 2;          // haut-centre
    float nexusTimerMargin = 0.f;
    float nexusTimerHotbarY = 140.f;
    float nexusTimerScale = 1.f;
    float nexusTimerBgAlpha = 1.0f;
    bool  nexusTimerShowBest = true;     // afficher le record a cote
    int   nexusBestSurvival = 0;         // record : plus longue survie (s), 0 = aucun
    int   nexusBestWin = 0;              // record : victoire la plus rapide (s), 0 = aucune
    // Recap de fin de partie BR (place, kills, temps de survie)
    bool  nexusRecapEnabled = false;
    float nexusRecapX = 10.f, nexusRecapY = 10.f;
    int   nexusRecapAnchor = 5;          // bas-centre
    float nexusRecapMargin = 0.f;
    float nexusRecapHotbarY = 120.f;
    float nexusRecapScale = 1.f;
    float nexusRecapBgAlpha = 1.0f;
    int   nexusRecapSeconds = 12;        // duree d'affichage
    // Parties Nexus : prochaines parties qui se remplissent et parties en cours (/matches)
    bool  nexusGamesEnabled = false;
    float nexusGamesX = 10.f, nexusGamesY = 10.f;
    int   nexusGamesAnchor = 1;
    float nexusGamesMargin = 0.f;
    float nexusGamesHotbarY = 200.f;
    float nexusGamesScale = 1.f;
    float nexusGamesBgAlpha = 1.0f;
    int   nexusGamesMax = 4;             // lignes affichees au plus
    bool  nexusGamesHideInMatch = true;  // cache pendant tes propres parties
    bool  nexusGamesAlert = true;        // notification quand une partie commence a se remplir

    // Alerte de durabilite : notification quand une piece passe sous le seuil
    bool  duraAlertEnabled = false;
    int   duraAlertPct = 10;         // %
    bool  duraAlertHeld = true;      // surveiller aussi l'objet en main

    // Reticule personnalise (dessine au centre de l'ecran, en jeu uniquement)
    bool  crosshairEnabled = false;
    int   crosshairStyle = 0;            // 0 croix, 1 point, 2 cercle, 3 croix + point, 4 T, 5 cercle + point, 6 carre
    float crosshairSize = 8.f;           // demi-longueur des branches / rayon (px a 1080p)
    float crosshairThickness = 2.f;
    float crosshairGap = 3.f;            // ecart au centre (croix)
    float crosshairColor[4] = { 1.f, 1.f, 1.f, 1.f };
    bool  crosshairAccent = false;       // utiliser la couleur d'accent
    bool  crosshairOutline = true;       // contour noir (lisible sur la neige)
    bool  crosshairHideVanilla = true;   // masquer le reticule du jeu (pack "Nexus Reticule", au prochain lancement)

    // Compteur d'objets (inventaire)
    bool  itemCountEnabled = false;
    float itemCountX = 10.f, itemCountY = 400.f;
    int   itemCountAnchor = 6;           // 6 = bas-droite
    float itemCountMargin = 10.f;
    float itemCountHotbarY = 10.f;
    float itemCountScale = 1.f;
    float itemCountBgAlpha = 1.0f;
    bool  itemCountTotems = true;
    bool  itemCountPearls = true;
    bool  itemCountArrows = true;
    bool  itemCountGapples = true;
    bool  itemCountHideZero = false;
    int   itemCountLow = 2;              // alerte (rouge + notification) a ce nombre ou moins ; 0 = jamais
    std::string itemCountCustom;         // id d'un objet en plus (ex. "cobblestone"), vide = aucun

    // Statistiques de session
    bool  statsEnabled = false;
    float statsX = 10.f, statsY = 240.f;
    int   statsAnchor = 0;
    float statsMargin = 0.f;
    float statsHotbarY = 40.f;
    float statsScale = 1.f;
    float statsBgAlpha = 1.0f;
    bool  statsDistance = true;
    bool  statsDeaths = true;
    bool  statsTime = true;

    // Chronometre
    bool  stopwatchEnabled = false;
    float stopwatchX = 10.f, stopwatchY = 10.f;
    int   stopwatchAnchor = 2;
    float stopwatchMargin = 0.f;
    float stopwatchHotbarY = 110.f;
    float stopwatchScale = 1.f;
    float stopwatchBgAlpha = 1.0f;
    int   stopwatchKey = 0x76;           // VK_F7 : demarrer / arreter
    int   stopwatchResetKey = 0x77;      // VK_F8 : remettre a zero

    // Liste des modules actifs
    bool  moduleListEnabled = false;
    float moduleListX = 10.f, moduleListY = 10.f;
    int   moduleListAnchor = 3;          // haut-droite
    float moduleListMargin = 0.f;
    float moduleListHotbarY = 40.f;
    float moduleListScale = 1.f;
    float moduleListBgAlpha = 0.0f;      // sans fond par defaut

    // Rappel de pause
    bool  pauseReminderEnabled = false;
    int   pauseReminderMinutes = 60;

    // Alerte de lag : notification quand le ping du serveur depasse le seuil
    bool  lagAlertEnabled = false;
    int   lagAlertMs = 150;
    bool  lagAlertRecovered = true;      // prevenir aussi quand la connexion redevient normale

    // HUD sauvegardes : instantanes des reglages des modules (%APPDATA%\Nexus\huds\<nom>.ini)
    int   hudProfileKey = 0;             // touche pour passer au HUD sauvegarde suivant (0 = aucune)
    std::string hudProfileCurrent;       // nom du dernier HUD charge ou enregistre ("" = aucun)

    // Capture d'ecran automatique a la mort
    bool  deathShotEnabled = false;

    // Boost FPS : reglages graphiques du jeu (appliques par le launcher, voir GameOptions.h)
    // + allegements cote Nexus (animations du menu/HUD coupees, priorite du processus).
    GameOptions::BoostChoices fpsBoost;
    bool  fpsBoostPriority = false;     // Minecraft en priorite "au-dessus de la normale" + pas d'economie d'energie (gain non prouve : desactive par defaut)

    // Mode demo : affiche de fausses valeurs (utile tant que les offsets ne sont pas configures)
    bool  demoMode = false;
};

struct QuickCommand {
    std::string label;   // texte du bouton
    std::string text;    // message ou commande envoye (UTF-8)
};

namespace Config {
    void Init(const std::filesystem::path& moduleFolder, const std::filesystem::path& dataFolder);
    const std::filesystem::path& DataFolder();   // %APPDATA%\\Nexus : reglages, commandes, journal
    void LoadOffsets();
    void LoadSettings();
    void SaveSettings();
    void ResetSettings();   // remet tous les reglages par defaut

    // HUD sauvegardes, autant qu'on veut, par nom (%APPDATA%\\Nexus\\huds\\<nom>.ini). Noms en UTF-8.
    std::vector<std::string> HudSaves();                 // noms, ordre alphabetique
    bool SaveHud(const std::string& name);               // instantane des reglages actuels (ecrase)
    bool LoadHud(const std::string& name);               // applique (garde comptes, records, apparence du menu)
    bool DeleteHud(const std::string& name);
    bool RenameHud(const std::string& from, const std::string& to);
    std::string CleanHudName(const std::string& name);   // nom utilisable comme fichier ("" si invalide)
    std::filesystem::path HudFolder();
    // Partage : un code "NEXUSHUD1...." a copier-coller (sans la cle d'API), ou le fichier .ini du dossier
    std::string HudShareCode(const std::string& name);                      // "" si introuvable
    bool ImportHudCode(const std::string& code, const std::string& name);  // enregistre le HUD recu sous ce nom

    Offsets& GetOffsets();
    Settings& GetSettings();

    // Commandes rapides : commands.txt a cote de la DLL, une par ligne "Nom|texte"
    std::vector<QuickCommand>& Commands();
    void LoadCommands();
    void SaveCommands();
    const std::filesystem::path& Folder();
}
