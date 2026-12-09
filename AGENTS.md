# Règles du dépôt Mboacity — à lire par toute IA (et tout humain) avant de travailler

Mboacity est un jeu Unreal Engine 5.8 situé dans de vrais quartiers de Yaoundé (Cameroun).
Plusieurs personnes y travaillent en parallèle, chacune avec son IA. Ce fichier fixe la
façon de travailler commune. Il s'applique à toutes les IA : Claude, Codex, Cursor, Copilot, etc.

## 1. Niveau visuel visé

On vise un rendu **au niveau de GTA V, ou au-dessus**. Tout ce qu'on ajoute doit servir cet objectif.

- Les matériaux sont photoréalistes et en PBR : couleur, normale, rugosité, occlusion, et
  déplacement quand c'est utile. On prend en priorité les assets Quixel Megascans (via Fab), sinon
  des scans CC0 de qualité équivalente, comme Poly Haven. Pas de couleur unie ni de matériau de
  démonstration dans une livraison finale.
- On utilise les techniques modernes d'UE5 : Nanite pour les maillages détaillés, Lumen pour la
  lumière, Virtual Shadow Maps et Virtual Textures pour les grandes surfaces.
- Les répétitions de texture doivent rester invisibles : macro-variation, mélange de plusieurs
  couches, décals.
- L'échelle et le lieu doivent être réalistes : sol en latérite rouge, végétation tropicale,
  routes et bâtiments tels qu'on les voit à Yaoundé.
- Un livrable « blocage » (volumes provisoires) est permis, à condition de le marquer comme tel
  dans sa note de livraison.

## 2. Qui fait quoi

| Domaine | Responsable | Dossiers |
|---|---|---|
| Carte : relief, quartiers, sol, routes, textures du terrain | équipe carte | `Content/Nsimeyong/` (un dossier par quartier), `Source/MboacityEditor/`, `Tools/`, `SourceArt/` |
| Objets, personnages, déplacements, cinématiques… | autres collègues | leur propre dossier sous `Content/` (ex. `Content/Personnages/`, `Content/Cinematiques/`) |

Les fichiers `.uasset` et `.umap` sont binaires : **git ne sait pas les fusionner**. Il faut donc
respecter ces règles :

- On ne modifie pas un asset qui se trouve dans le dossier d'un autre domaine. Si un changement est
  nécessaire, on le demande au responsable, ou on le dit dans sa note de livraison.
- Pour tester avec les assets des autres, on crée **son propre niveau de test**, qui charge la
  carte en sous-niveau (*level streaming*) ou qui y place ses objets. On ne modifie pas la carte
  d'origine.
- Les fichiers partagés (`Config/*.ini`, `Mboacity.uproject`, `Source/Mboacity/`) se modifient
  avec prudence. Toute modification est signalée dans la note de livraison.

## 3. À chaque push à tester : une note de livraison

**Toute modification poussée sur le dépôt distant pour que d'autres la testent doit inclure une note
de livraison**, dans le même commit ou la même série de commits.

- Emplacement : `Livraisons/AAAA-MM-JJ_domaine_sujet.md`
  (ex. `Livraisons/2026-12-09_carte_textures-sol.md`).
- On part du modèle `Livraisons/MODELE.md` et on remplit toutes les sections. Une section sans
  objet reçoit « Rien ».
- La note est écrite pour **un collègue qui n'a pas suivi le travail** : ce qui a changé, comment le
  récupérer, comment le tester avec ses propres assets, ce qui est connu comme cassé ou provisoire.
- Le message de commit cite le chemin de la note.
- Une note déjà publiée ne se modifie pas. Si quelque chose change ensuite, on écrit une nouvelle
  note qui renvoie à l'ancienne.

Un push qui ne demande aucun test (faute de frappe, commentaire) peut se passer de note.

## 4. Avant de travailler : lire les notes des autres

Au début de chaque session, l'IA doit :

1. faire `git pull` (Git LFS doit être installé : `git lfs install`) ;
2. lire les notes de `Livraisons/` ajoutées depuis sa dernière session
   (`git log --name-only --since=<date> -- Livraisons/`) ;
3. résumer à son utilisateur ce que les collègues ont livré et ce qu'il faut faire pour l'intégrer
   ou le tester.

## 5. Avant chaque push

- Compiler `MboacityEditor` sans erreur.
- Ouvrir la carte ou le niveau concerné dans l'éditeur et vérifier qu'il n'y a ni damier (matériau
  cassé) ni erreur dans `Saved/Logs/Mboacity.log`.
- `git pull --rebase` juste avant de pousser. En cas de conflit sur un binaire, ne jamais écraser le
  travail de l'autre : s'arrêter et demander.
- Ne jamais pousser de fichiers générés (`Binaries/`, `Intermediate/`, `Saved/`,
  `DerivedDataCache/`) ni de secrets.
- Images, `.uasset`, `.umap` et maillages passent par Git LFS (voir `.gitattributes`).

## 6. Langue

Notes de livraison, messages de commit et commentaires en **français**.
