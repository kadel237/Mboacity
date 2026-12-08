"""Importe les surfaces Poly Haven et crée les matériaux de sol et de chaussée de Nsimeyong.

    UnrealEditor-Cmd.exe Mboacity.uproject -run=pythonscript -script=Tools/creer_surfaces.py

Relançable : les textures déjà importées sont réutilisées, les matériaux sont recréés.
"""
import os

import unreal

DOSSIER = "/Game/Nsimeyong/Surfaces"
SOURCES = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()), "SourceArt", "PolyHaven")
JOURNAL = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir()), "creer_surfaces.txt")

# identifiant Poly Haven -> taille réelle couverte par la texture, en cm
SURFACES = {
    "red_laterite_soil_stones": 200.0,
    "red_dirt_mud_01": 150.0,
    "asphalt_02": 300.0,
    "leafy_grass": 200.0,
}

mel = unreal.MaterialEditingLibrary
outils = unreal.AssetToolsHelpers.get_asset_tools()
lignes = []


def noter(*mots):
    lignes.append(" ".join(str(m) for m in mots))


def importer_texture(ident, suffixe):
    nom = "T_%s_%s" % (ident, suffixe)
    chemin = "%s/Textures/%s" % (DOSSIER, nom)
    if not unreal.EditorAssetLibrary.does_asset_exist(chemin):
        fichier = next(os.path.join(SOURCES, f) for f in os.listdir(SOURCES) if os.path.splitext(f)[0] == nom)
        tache = unreal.AssetImportTask()
        tache.filename = fichier
        tache.destination_path = DOSSIER + "/Textures"
        tache.automated = True
        tache.replace_existing = True
        tache.save = False
        outils.import_asset_tasks([tache])
    texture = unreal.EditorAssetLibrary.load_asset(chemin)
    if texture is None:
        raise RuntimeError("import raté : " + nom)
    if suffixe == "N":
        texture.set_editor_property("srgb", False)
        texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        texture.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_WORLD_NORMAL_MAP)
    elif suffixe == "ARM":
        # Compression par défaut, non sRGB : c'est ce qu'attend un échantillon « Linear Color ».
        texture.set_editor_property("srgb", False)
        texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
    unreal.EditorAssetLibrary.save_loaded_asset(texture, False)
    return texture


class Graphe:
    """Petit assistant : crée les noeuds et vérifie chaque branchement."""

    def __init__(self, nom):
        chemin = "%s/%s" % (DOSSIER, nom)
        if unreal.EditorAssetLibrary.does_asset_exist(chemin):
            unreal.EditorAssetLibrary.delete_asset(chemin)
        self.nom = nom
        self.materiau = outils.create_asset(nom, DOSSIER, unreal.Material, unreal.MaterialFactoryNew())
        self.x = -2400
        self.y = 0

    def noeud(self, classe, **proprietes):
        self.y += 140
        if self.y > 1800:
            self.y = 0
            self.x += 320
        n = mel.create_material_expression(self.materiau, classe, self.x, self.y)
        for cle, valeur in proprietes.items():
            n.set_editor_property(cle, valeur)
        return n

    def lier(self, source, sortie, cible, entree):
        if not mel.connect_material_expressions(source, sortie, cible, entree):
            noter("entrées de", cible.get_name(), ":", list(mel.get_material_expression_input_names(cible)))
            raise RuntimeError("%s : branchement impossible %s[%s] -> %s[%s]" % (self.nom, source.get_name(), sortie, cible.get_name(), entree))

    def sortie(self, source, sortie, propriete):
        if not mel.connect_material_property(source, sortie, propriete):
            raise RuntimeError("%s : sortie impossible %s[%s] -> %s" % (self.nom, source.get_name(), sortie, propriete))

    def scalaire(self, nom, valeur, groupe=""):
        return self.noeud(unreal.MaterialExpressionScalarParameter, parameter_name=nom, default_value=valeur, group=groupe)

    def couleur(self, nom, valeur, groupe=""):
        return self.noeud(unreal.MaterialExpressionVectorParameter, parameter_name=nom, default_value=valeur, group=groupe)

    def binaire(self, classe, a, sortie_a, b, sortie_b):
        n = self.noeud(classe)
        self.lier(a, sortie_a, n, "A")
        self.lier(b, sortie_b, n, "B")
        return n

    def melange(self, a, sortie_a, b, sortie_b, alpha, sortie_alpha=""):
        n = self.noeud(unreal.MaterialExpressionLinearInterpolate)
        self.lier(a, sortie_a, n, "A")
        self.lier(b, sortie_b, n, "B")
        self.lier(alpha, sortie_alpha, n, "Alpha")
        return n

    def unaire(self, classe, source, sortie_source="", **proprietes):
        n = self.noeud(classe, **proprietes)
        self.lier(source, sortie_source, n, "")
        return n

    def uv_monde(self, taille_cm):
        """UV plaqués depuis la position du monde : pas d'étirement, raccord entre maillages voisins."""
        position = self.noeud(unreal.MaterialExpressionWorldPosition)
        plan = self.unaire(unreal.MaterialExpressionComponentMask, position, "", r=True, g=True, b=False, a=False)
        return self.binaire(unreal.MaterialExpressionDivide, plan, "", taille_cm, "")

    def surface(self, prefixe, ident, uv):
        """Trois échantillons (couleur, normale, AO/rugosité/métal) d'une surface, en paramètres."""
        cartes = {}
        for suffixe, echantillon in (("D", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR),
                                     ("N", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL),
                                     ("ARM", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)):
            n = self.noeud(unreal.MaterialExpressionTextureSampleParameter2D,
                           parameter_name="%s_%s" % (prefixe, suffixe), group=prefixe,
                           texture=TEXTURES[ident][suffixe], sampler_type=echantillon)
            self.lier(uv, "", n, "UVs")
            cartes[suffixe] = n
        return cartes

    def terminer(self):
        mel.layout_material_expressions(self.materiau)
        mel.recompile_material(self.materiau)
        unreal.EditorAssetLibrary.save_loaded_asset(self.materiau, False)
        noter("matériau", self.materiau.get_path_name(), "noeuds", mel.get_num_material_expressions(self.materiau))
        return self.materiau


def creer_materiau_chaussee():
    """M_Chaussee : une surface plaquée depuis le monde, teinte et rugosité réglables par instance."""
    g = Graphe("M_Chaussee")
    uv = g.uv_monde(g.scalaire("Taille_cm", 300.0, "Surface"))
    s = g.surface("Surface", "asphalt_02", uv)
    teinte = g.couleur("Teinte", unreal.LinearColor(1.0, 1.0, 1.0, 1.0), "Surface")
    couleur = g.binaire(unreal.MaterialExpressionMultiply, s["D"], "RGB", teinte, "")
    rugosite = g.binaire(unreal.MaterialExpressionMultiply, s["ARM"], "G", g.scalaire("Rugosite", 1.0, "Surface"), "")
    g.sortie(couleur, "", unreal.MaterialProperty.MP_BASE_COLOR)
    g.sortie(s["N"], "RGB", unreal.MaterialProperty.MP_NORMAL)
    g.sortie(g.unaire(unreal.MaterialExpressionSaturate, rugosite), "", unreal.MaterialProperty.MP_ROUGHNESS)
    g.sortie(s["ARM"], "R", unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    return g.terminer()


def creer_materiau_sol():
    """M_Sol_Nsimeyong : latérite nue, herbe par plaques (bruit large) et sur les pentes."""
    g = Graphe("M_Sol_Nsimeyong")
    uv_terre = g.uv_monde(g.scalaire("Terre_Taille_cm", SURFACES["red_laterite_soil_stones"], "Terre"))
    uv_herbe = g.uv_monde(g.scalaire("Herbe_Taille_cm", SURFACES["leafy_grass"], "Herbe"))
    terre = g.surface("Terre", "red_laterite_soil_stones", uv_terre)
    herbe = g.surface("Herbe", "leafy_grass", uv_herbe)

    # Bruit large : plaques d'herbe de quelques dizaines de mètres.
    position = g.noeud(unreal.MaterialExpressionWorldPosition)
    echelle = g.binaire(unreal.MaterialExpressionDivide, position, "", g.scalaire("Plaques_Taille_cm", 2500.0, "Repartition"), "")
    bruit = g.noeud(unreal.MaterialExpressionNoise, scale=1.0, levels=3, output_min=0.0, output_max=1.0, turbulence=False)
    g.lier(echelle, "", bruit, "World Position")

    # Pente : 0 à plat, 1 à la verticale.
    normale = g.noeud(unreal.MaterialExpressionVertexNormalWS)
    vertical = g.unaire(unreal.MaterialExpressionComponentMask, normale, "", r=False, g=False, b=True, a=False)
    pente = g.unaire(unreal.MaterialExpressionOneMinus, vertical)
    pente_ponderee = g.binaire(unreal.MaterialExpressionMultiply, pente, "", g.scalaire("Herbe_Sur_Pente", 6.0, "Repartition"), "")

    # masque = saturate((bruit + pente - seuil) * contraste)
    somme = g.binaire(unreal.MaterialExpressionAdd, bruit, "", pente_ponderee, "")
    decale = g.binaire(unreal.MaterialExpressionSubtract, somme, "", g.scalaire("Herbe_Seuil", 0.55, "Repartition"), "")
    contraste = g.binaire(unreal.MaterialExpressionMultiply, decale, "", g.scalaire("Herbe_Contraste", 5.0, "Repartition"), "")
    masque = g.unaire(unreal.MaterialExpressionSaturate, contraste)

    # Variation lente de teinte pour casser la répétition vue de loin.
    position2 = g.noeud(unreal.MaterialExpressionWorldPosition)
    echelle2 = g.binaire(unreal.MaterialExpressionDivide, position2, "", g.scalaire("Variation_Taille_cm", 900.0, "Repartition"), "")
    bruit2 = g.noeud(unreal.MaterialExpressionNoise, scale=1.0, levels=2, output_min=0.78, output_max=1.12, turbulence=False)
    g.lier(echelle2, "", bruit2, "World Position")

    teinte_terre = g.binaire(unreal.MaterialExpressionMultiply, terre["D"], "RGB",
                             g.couleur("Terre_Teinte", unreal.LinearColor(1.0, 1.0, 1.0, 1.0), "Terre"), "")
    teinte_herbe = g.binaire(unreal.MaterialExpressionMultiply, herbe["D"], "RGB",
                             g.couleur("Herbe_Teinte", unreal.LinearColor(1.0, 1.0, 1.0, 1.0), "Herbe"), "")
    couleur = g.melange(teinte_terre, "", teinte_herbe, "", masque)
    couleur = g.binaire(unreal.MaterialExpressionMultiply, couleur, "", bruit2, "")
    normale_finale = g.melange(terre["N"], "RGB", herbe["N"], "RGB", masque)
    arm = g.melange(terre["ARM"], "RGB", herbe["ARM"], "RGB", masque)
    ao = g.unaire(unreal.MaterialExpressionComponentMask, arm, "", r=True, g=False, b=False, a=False)
    rugosite = g.unaire(unreal.MaterialExpressionComponentMask, arm, "", r=False, g=True, b=False, a=False)

    g.sortie(couleur, "", unreal.MaterialProperty.MP_BASE_COLOR)
    g.sortie(normale_finale, "", unreal.MaterialProperty.MP_NORMAL)
    g.sortie(rugosite, "", unreal.MaterialProperty.MP_ROUGHNESS)
    g.sortie(ao, "", unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    return g.terminer()


def creer_instance(nom, parent, ident):
    chemin = "%s/%s" % (DOSSIER, nom)
    if unreal.EditorAssetLibrary.does_asset_exist(chemin):
        unreal.EditorAssetLibrary.delete_asset(chemin)
    instance = outils.create_asset(nom, DOSSIER, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(instance, parent)
    for suffixe in ("D", "N", "ARM"):
        mel.set_material_instance_texture_parameter_value(instance, "Surface_" + suffixe, TEXTURES[ident][suffixe])
    mel.set_material_instance_scalar_parameter_value(instance, "Taille_cm", SURFACES[ident])
    mel.update_material_instance(instance)
    # Le retour des « set » ne distingue pas un refus d'une valeur déjà égale au défaut : on relit.
    for suffixe in ("D", "N", "ARM"):
        if mel.get_material_instance_texture_parameter_value(instance, "Surface_" + suffixe) != TEXTURES[ident][suffixe]:
            raise RuntimeError("%s : paramètre Surface_%s non appliqué" % (nom, suffixe))
    if abs(mel.get_material_instance_scalar_parameter_value(instance, "Taille_cm") - SURFACES[ident]) > 0.01:
        raise RuntimeError("%s : paramètre Taille_cm non appliqué" % nom)
    unreal.EditorAssetLibrary.save_loaded_asset(instance, False)
    noter("instance", instance.get_path_name())
    return instance


try:
    TEXTURES = {ident: {s: importer_texture(ident, s) for s in ("D", "N", "ARM")} for ident in SURFACES}
    for ident, cartes in TEXTURES.items():
        noter("textures", ident, [(s, t.blueprint_get_size_x(), t.blueprint_get_size_y()) for s, t in cartes.items()])
    chaussee = creer_materiau_chaussee()
    creer_materiau_sol()
    creer_instance("MI_Route_Bitume", chaussee, "asphalt_02")
    creer_instance("MI_Route_Terre", chaussee, "red_dirt_mud_01")
    noter("OK")
except Exception as erreur:  # le journal doit dire ce qui a échoué
    import traceback
    noter("ECHEC", repr(erreur))
    noter(traceback.format_exc())
finally:
    with open(JOURNAL, "w", encoding="utf-8") as f:
        f.write("\n".join(lignes) + "\n")
