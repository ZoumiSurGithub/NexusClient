# Outils

## `fix_offsets.py` : réparer `offsets.ini` tout seul après une mise à jour

C'est ce que lance `verifier.bat` (dépôt privé NexusOffsets). Tant que tout est `OK`, il
enregistre une **référence** de la version (octets des fonctions visées, chaînes, endroits
où les offsets de champs et index de vtable sont utilisés) dans `references/`. Après une
mise à jour de Minecraft, il compare la nouvelle version à cette référence :

- chaque signature `INTROUVABLE` / `AMBIGUE` est retrouvée (même forme d'instructions,
  registres ignorés, mêmes chaînes, même voisinage que les signatures encore valides),
  puis une nouvelle signature unique est générée au même endroit (`call:` / `ref:` gardés) ;
- `actor_resolver_rva` est revérifiée et recalculée si la fonction a bougé ;
- les offsets de champs et index de vtable sont relus dans les instructions équivalentes
  (`MODIFIE` = changé et sûr, `A_VERIFIER` = pas assez d'indices : à voir en jeu) ;
- `offsets.ini` est réécrit (commentaires gardés, ancien fichier en `.bak`), revérifié, et
  la référence de la nouvelle version est enregistrée.

```powershell
python -m pip install iced-x86          # une fois (desassembleur)
python tools/fix_offsets.py auto --ini offsets.ini --refs references --process
python tools/fix_offsets.py repair --ini offsets.ini --refs references --process --dry-run
```

Les références contiennent des octets du jeu et les offsets : elles vont dans le dépôt
**privé** NexusOffsets, jamais ici. Il faut une référence d'une version qui marchait :
la toute première se prend quand tout est `OK`, avant la mise à jour suivante.
Tests : `python -m unittest discover tools/tests` (faux jeu compilé avec MinGW).

## `check_offsets.py` : vérifier `offsets.ini` contre une version du jeu

Après une mise à jour de Minecraft, lance-le avant de publier : il dit quelles signatures
ne marchent plus, sans avoir à injecter la DLL.

```powershell
# Jeu lancé (recommandé : marche même si l'exe installé est chiffré)
python tools/check_offsets.py --ini offsets.ini --process

# Exe ou dump mémoire sur disque
python tools/check_offsets.py --ini offsets.ini --exe "C:\XboxGames\Minecraft for Windows\Content\Minecraft.Windows.exe"
```

Python 3.9+ suffit, sans dépendance. Code de sortie `1` si une signature est cassée
(pratique en CI), `--json` pour une sortie machine, `--lint` pour vérifier
seulement le format sans le jeu.

| Statut | Sens |
|---|---|
| `OK` | une seule occurrence, cible cohérente |
| `INTROUVABLE` | la signature n'existe plus dans cette version : à refaire |
| `AMBIGUE` | plusieurs occurrences : le client prend la 1re, qui peut être la mauvaise fonction (crash possible) |
| `ERREUR` | signature mal formée, `call:`/`ref:` qui sort du code, patch qui ne vise pas un `74 ??`, RVA qui ne tombe pas sur une fonction |
| `ATTENTION` | trouvée mais suspecte (cible pas en début de fonction, clé inconnue du client…) |
| `ABSENTE` | non renseignée : le module reste inactif |

Les clés absentes de `offsets.ini` qui ont une valeur par défaut dans `Config.cpp`
(zoom, combo, nametag 3e personne, `Options::getPerspective`) sont vérifiées avec ce défaut.

Limite : les offsets de champs (`options_offset`, `lrp_offset`…) et les index de vtable
ne se vérifient pas sans le jeu en cours de partie ; regarde la page Diagnostic du menu.
