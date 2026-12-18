# Changelog

Chaque version publiée doit avoir sa section ici **avant** de pousser le tag : c'est ce texte que les joueurs voient dans le launcher au moment de la mise à jour (une ligne par point).

## [0.3.0] - 2026-12-18

- La grande carte Battle Royale (touche M) passe en plein écran : quadrillage, zone et chrono, joueurs en vie, ton équipe et le trajet jusqu'à la zone
- Correction du crash au début d'une partie Battle Royale et au retour au lobby sur Nexus Network
- Boost FPS : eau, lave, feu, portails et autres textures animées figées, plus d'effet lumineux sur l'eau (caustiques, reflets), et 17 particules décoratives en moins (flammes de torche et de bougie, bulles, éclaboussures…)
- Launcher : la page des versions affiche le dossier où Minecraft est installé
- Launcher : infobulles au style Nexus
- Launcher : carte Nexus Network avec le lien du site sous REJOINDRE
- Crédits : vraies photos de profil dans le launcher et le menu

## [0.2.0] - 2026-12-16

- Nexus Network, le serveur de Nexus, a sa page dans le menu (INSER) : joueurs connectés, jeux ouverts, classements, ta fiche et un bouton pour l'ajouter à Minecraft
- Nouveau module Stats Nexus Network : ta tête de skin, ton grade, ton niveau et tes stats Battle Royale (victoires, kills, top 10)
- Nouveau module Partie Battle Royale : joueurs en vie, zone et chrono, tes kills et ta place, en direct ; caché automatiquement une fois revenu au lobby
- Nouveau module Carte Battle Royale : l'île, ses lieux, la zone qui se referme, le trajet du dirigeable, ta position, un zoom qui te suit, tes coéquipiers, et sous la carte les joueurs restants, ton équipe et tes kills. La touche M affiche la carte en grand
- Nouvelle recherche Nexus Network : la fiche de n'importe quel joueur du serveur
- Clé d'API perso (page Compte de nexusmcbe.net) pour afficher ta propre fiche, avec un bouton Coller
- Sur Discord, ta partie Nexus Network s'affiche quand tu y joues
- Ton pseudo est détecté tout seul pour les stats Nexus Network et The Hive (plus besoin de le taper), sans rien lire dans le jeu
- Nouveau design du HUD Nexus Network (cartes sombres, tuiles, barres) et badge PARTNER sur ses modules
- Launcher : Nexus Network mis en avant sur l'accueil, avec le nombre de joueurs en ligne en direct et un bouton REJOINDRE
- Launcher : nouveaux crédits avec liens vers Discord, GitHub et le site ; bannière d'accueil corrigée
- Menu : trier et filtrer la liste des modules ; activer un module affiche directement ses options
- Menu : cliquer un élément du HUD dans l'aperçu ouvre ses options ; aperçus plus réalistes (armure, mini-carte, CPS)
- Menu : Ctrl+V fonctionne enfin dans les champs de texte ; le jeu reste bloqué tant que le menu est ouvert
- Boost FPS : pack de particules allégé, Graphismes éclatants allégés, réglages gourmands désactivés ; options appliquées dès le lancement sans être écrasées pendant le chargement
- Le pack de textures NexusTitle est retiré
- Code de lecture des entités réécrit entièrement pour Nexus

## [0.1.0] - 2026-12-15

- Nouveau launcher : fenêtre sans cadre, onglets en haut, page d'accueil, et en bas le bouton JOUER, le choix de la version et les serveurs toujours à portée de clic
- Nouveau serveur en connexion rapide : Nexus Network (nexusmcbe.net)
- Nouveau menu (INSER) : catégories HUD / Monde / Joueur / Chat, recherche (Ctrl+F), liste des modules et réglages du module choisi à droite
- Le menu peut se détacher dans sa propre fenêtre, pratique sur un deuxième écran
- Le menu s'adapte à la taille de la fenêtre du jeu (de 75 % à 150 %)
- Nouveaux modules HUD : coordonnées, touches, horloge, vitesse, temps de recharge, serveur, repères, durabilité, réticule, compteur d'objets, statistiques de session, chronomètre et liste des modules actifs
- Nouveaux modules Joueur : rappel de pause et capture d'écran à la mort
- The Hive : tes stats en direct (niveau, victoires, K/D, FKDR…), le bilan de ta session et la recherche d'un joueur
- Nouveau module Boost FPS : réglages graphiques allégés pour gagner des images, sans toucher à la distance de rendu ni au champ de vision
- Compatible Minecraft 1.26.70 : mini-carte, entités, caméra et auto-sprint remis en marche
- Barres de vie, mobs sur la mini-carte et vue des grottes réservés au solo (bloqués automatiquement sur les serveurs)
- Correction du crash à l'entrée dans un monde avec les versions récentes de GameInput
- Correction du zoom quand le menu est ouvert
- Corrections de stabilité et finitions

## [0.0.3] - 2026-11-18

- Nouveau module Boussole : nord/sud/est/ouest et intercardinaux en haut de l'écran, flèche de cap en haut et degrés en bas ; position, taille et champ de vision réglables
- Nouvelle Mini-carte ronde façon Xaero, vraies couleurs des blocs, qui marche aussi sur les serveurs : vue en coupe des grottes, coordonnées X/Y/Z, orientation selon la vue ou nord en haut, forme ronde ou carrée
- Têtes des entités façon Minecraft (creeper, zombie, vache, joueur…), avec le choix d'afficher joueurs, monstres et/ou animaux — flèches, items et projectiles ignorés
- Mini-carte qui suit les blocs cassés/posés et reste stable à l'arrêt (plus de tremblement ni de rotation intempestive)
- Optimisations de performances importantes pour les petits PC, côté client comme launcher (rendu identique)
- Nouveau module Capture d'écran : ta touche au choix enregistre l'image avec ton HUD et une confirmation à l'écran, menu ouvert ou fermé, sans bloquer les raccourcis Windows (Impr. écran, Win+Maj+S)
- Nouveau logo Nexus (launcher, menu en jeu, icône) et version du client affichée dans l'en-tête du menu
- Corrections de stabilité et finitions diverses de l'interface

## [0.0.2] - 2026-11-16

- Par défaut, seuls le compteur FPS et la Rich Presence Discord sont activés — les autres modules s'activent à la demande
- Connexions rapides plus compactes, centrées et toujours visibles en haut du launcher, quel que soit l'onglet
- Logos des serveurs affichés sans déformation (recadrage propre), quels que soient leur taille et leur format (PNG, JPG…)
- Barre latérale des onglets fixe (plus de défilement intempestif)
- Notes de version récupérées directement depuis GitHub (onglet Nouveautés toujours à jour, sans réinstaller)
- Finitions et corrections d'interface

## [0.0.1] - 2026-11-16

Première version publique de Nexus, client Minecraft Bedrock (Windows).

- Launcher graphique moderne : barre latérale avec onglets Nouveautés, Paramètres et Journal, animations fluides (survol, clic, transitions)
- Choix de la version de Minecraft depuis le launcher, avec installation automatique au besoin
- Versions récupérées directement et à jour (via OnixClient) : téléchargement indépendant, installation uwp et msixvc, dépendances gérées
- Connexions rapides : serveurs mis en avant par l'équipe Nexus, un clic lance Minecraft et rejoint le serveur directement
- Le client ne s'injecte que sur les versions de Minecraft qu'il prend en charge
- Message d'accueil en jeu rappelant comment ouvrir le menu, à l'arrivée sur un monde ou un serveur
- HUD armure : durabilité des pièces et de l'objet en main, position et taille réglables
- Compteur FPS configurable (position, taille, couleurs)
- Compteur CPS, combos et reach (portée donnée et reçue)
- Indicateur de zoom à l'écran, zoom sur touche configurable (maintenir ou basculer)
- Barres de vie des entités (ne traversent pas les murs)
- Affichage de ton pseudo au-dessus de ta tête en vue F5
- Auto-sprint
- Chat : commandes rapides et pré-commandes affichées à côté du chat du jeu
- Rich Presence Discord (serveur, joueurs connectés, ping)
- HUD : système de position unifié (ancrage, marges, taille, opacité), compensation selon la résolution
- Apparence Rainbow : accent arc-en-ciel animé, appliqué au menu comme au HUD
- Repères jaunes « recommandé petit PC » sur les réglages les plus gourmands
- Menu en jeu et launcher entièrement en français, accents et caractères spéciaux affichés correctement
- Xbox Game Bar neutralisée pendant l'installation d'une version
- Mises à jour automatiques du launcher
