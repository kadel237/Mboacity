# Carte de Nsimeyong : zone du rond-point (état de départ)

- **Date** : 2026-12-09
- **Auteur** : équipe carte (avec Claude Code)
- **Domaine** : carte
- **Commits** : 448fb51 … 95ad895, plus le commit qui ajoute cette note
- **État** : provisoire (blocage). Le relief et le sol sont en place, les bâtiments sont encore de
  simples volumes.

## Ce qui change

Cette première note récapitule ce qui existe déjà sur la carte :

- le relief réel du quartier Nsimeyong (Yaoundé), importé depuis un modèle de terrain ;
- la zone du rond-point, avec ses routes et des volumes de bâtiments à leurs vraies positions ;
- un sol aplani sous les routes et sous les bâtiments ;
- des matériaux de sol réalistes : latérite rouge, terre, asphalte et herbe (scans Poly Haven en 2k).

## Fichiers touchés

- `Content/Nsimeyong/L_Nsimeyong_RondPoint.umap` : la carte. C'est aussi la carte de démarrage de
  l'éditeur et du jeu.
- `Content/Nsimeyong/Blocage/` : les maillages générés (terrain, routes, volumes). **Ne pas les
  modifier à la main**, car ils sont écrasés à chaque régénération.
- `Content/Nsimeyong/Surfaces/` : les textures et matériaux du sol.
- `Source/MboacityEditor/ImportQuartierCommandlet.cpp` : l'outil qui génère la carte.
- `Tools/creer_surfaces.py`, `SourceArt/PolyHaven/` : le script de création des matériaux et les
  images sources.
- Fichiers partagés modifiés : `Config/DefaultEngine.ini` (carte de démarrage) et
  `Mboacity.uproject` (plugins ModelingToolsEditorMode, ModelContextProtocol, MCPClientToolset,
  EditorToolset).

## Récupérer et lancer

1. `git lfs install`, puis `git pull`.
2. Ouvrir `Mboacity.uproject`. À la question de recompilation des modules, répondre oui. Il faut
   Visual Studio avec la charge de travail C++ de jeu (voir `.vsconfig`).
3. La carte `L_Nsimeyong_RondPoint` s'ouvre toute seule.

Inutile de régénérer la carte : le résultat est déjà dans le dépôt. La régénération demande des
données sources qui ne sont pas versionnées et qu'il faut demander à l'équipe carte.

## Tester avec ses propres assets

1. Créer son propre niveau dans son dossier, par exemple `Content/Personnages/L_Test_Personnages`.
2. Dans la fenêtre *Levels*, ajouter `L_Nsimeyong_RondPoint` comme sous-niveau
   (*Add Existing…*).
3. Placer un PlayerStart, ses personnages ou ses objets dans **son** niveau.
4. Échelle : 1 unité = 1 cm, comme dans Unreal par défaut. Le relief, les routes et les volumes
   de bâtiments ont tous une collision qui suit exactement leur forme.

## Ce qu'il faut vérifier

- [ ] La carte s'ouvre sans damier gris et blanc (signe d'un matériau cassé).
- [ ] Un personnage peut marcher sur les routes et sur la latérite sans passer à travers le sol, et
      il est arrêté par les bâtiments.

## Limites connues, travail provisoire

- Les bâtiments sont des boîtes, en attendant les vrais modèles.
- La lumière n'est pas réglée : la scène est surexposée (herbe beige, bâtiments blancs), et une
  bande sombre apparaît sous l'horizon.
- Les textures Poly Haven en 2k sont temporaires. Elles seront remplacées par des Quixel Megascans
  pour atteindre le niveau visuel visé.
- Les clôtures, les rigoles et les repères ne sont pas encore posés.
- Seule la zone du rond-point est représentée pour l'instant.

## Ce que j'attends des autres

Rien pour l'instant. Si vous ajoutez un niveau de test qui utilise la carte, signalez-le dans votre
note de livraison.
