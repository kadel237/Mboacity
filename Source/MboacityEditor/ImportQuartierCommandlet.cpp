#include "ImportQuartierCommandlet.h"

#include "Algo/Reverse.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerStart.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Landscape.h"
#include "LandscapeProxy.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/BodySetup.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogImportQuartier, Log, All);

namespace ImportQuartier
{
	/** Pas d'échantillonnage le long d'une route, et nombre de bandes en travers : la chaussée suit le relief. */
	constexpr double PasRouteCm = 200.0;
	constexpr int32 BandesRoute = 4;
	/** Débord et profondeur de la jupe qui ferme les rives de la chaussée. */
	constexpr double JupeRouteCm = 20.0;

	/** La chaussée est posée juste au-dessus du relief ; les routes principales passent au-dessus des autres aux carrefours. */
	double SureleveRoute(const FString& Type)
	{
		if (Type == TEXT("secondary")) { return 8.0; }
		if (Type == TEXT("tertiary")) { return 7.0; }
		return 6.0;
	}

	/** Relief lu dans la heightmap, dans le repère du monde. */
	struct FRelief
	{
		TArray<uint16> Hauteurs;
		int32 Taille = 0;
		FVector Position = FVector::ZeroVector;
		FVector Echelle = FVector::OneVector;

		double Altitude(double X, double Y) const
		{
			const double U = FMath::Clamp((X - Position.X) / Echelle.X, 0.0, Taille - 1.001);
			const double V = FMath::Clamp((Y - Position.Y) / Echelle.Y, 0.0, Taille - 1.001);
			const int32 U0 = FMath::FloorToInt32(U);
			const int32 V0 = FMath::FloorToInt32(V);
			const double Fu = U - U0;
			const double Fv = V - V0;
			auto H = [this](int32 Col, int32 Ligne) { return double(Hauteurs[Ligne * Taille + Col]); };
			const double Brut = FMath::Lerp(FMath::Lerp(H(U0, V0), H(U0 + 1, V0), Fu), FMath::Lerp(H(U0, V0 + 1), H(U0 + 1, V0 + 1), Fu), Fv);
			// Convention Landscape : 32768 = altitude de l'acteur, 1/128 cm par unité à l'échelle Z de 1.
			return Position.Z + (Brut - 32768.0) * Echelle.Z / 128.0;
		}
	};

	/** Accumule des triangles à faces planes, orientés selon la normale voulue. */
	struct FConstructeurMaillage
	{
		FMeshDescription Description;
		FPolygonGroupID Groupe;
		int32 NbTriangles = 0;

		FConstructeurMaillage()
		{
			FStaticMeshAttributes Attributs(Description);
			Attributs.Register();
			Groupe = Description.CreatePolygonGroup();
			Attributs.GetPolygonGroupMaterialSlotNames()[Groupe] = TEXT("Blocage");
		}

		void Triangle(const FVector& A, FVector B, FVector C, const FVector& NormaleVoulue, const FVector2f& UvA, FVector2f UvB, FVector2f UvC)
		{
			// Unreal voit de face un triangle dont la normale est (C - A) x (B - A).
			FVector Normale = FVector::CrossProduct(C - A, B - A);
			if (Normale.SizeSquared() < UE_SMALL_NUMBER)
			{
				return;
			}
			if (FVector::DotProduct(Normale, NormaleVoulue) < 0.0)
			{
				Swap(B, C);
				Swap(UvB, UvC);
				Normale = -Normale;
			}
			Normale.Normalize();

			FStaticMeshAttributes Attributs(Description);
			TVertexAttributesRef<FVector3f> Positions = Attributs.GetVertexPositions();
			TVertexInstanceAttributesRef<FVector3f> Normales = Attributs.GetVertexInstanceNormals();
			TVertexInstanceAttributesRef<FVector2f> Uvs = Attributs.GetVertexInstanceUVs();

			const FVector Coins[3] = { A, B, C };
			const FVector2f UvCoins[3] = { UvA, UvB, UvC };
			TArray<FVertexInstanceID> Instances;
			for (int32 i = 0; i < 3; ++i)
			{
				const FVertexID Sommet = Description.CreateVertex();
				Positions[Sommet] = FVector3f(Coins[i]);
				const FVertexInstanceID Instance = Description.CreateVertexInstance(Sommet);
				Normales[Instance] = FVector3f(Normale);
				Uvs.Set(Instance, 0, UvCoins[i]);
				Instances.Add(Instance);
			}
			Description.CreatePolygon(Groupe, Instances);
			++NbTriangles;
		}

		void Quadrilatere(const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FVector& NormaleVoulue,
			const FVector2f& UvA, const FVector2f& UvB, const FVector2f& UvC, const FVector2f& UvD)
		{
			Triangle(A, B, C, NormaleVoulue, UvA, UvB, UvC);
			Triangle(A, C, D, NormaleVoulue, UvA, UvC, UvD);
		}
	};

	double AireSignee(const TArray<FVector2D>& Polygone)
	{
		double Aire = 0.0;
		for (int32 i = 0; i < Polygone.Num(); ++i)
		{
			const FVector2D& P = Polygone[i];
			const FVector2D& Q = Polygone[(i + 1) % Polygone.Num()];
			Aire += P.X * Q.Y - Q.X * P.Y;
		}
		return Aire * 0.5;
	}

	/** Triangulation par oreilles d'un polygone simple d'aire signée positive. */
	void Trianguler(const TArray<FVector2D>& Polygone, TArray<FIntVector>& Triangles)
	{
		TArray<int32> Reste;
		for (int32 i = 0; i < Polygone.Num(); ++i)
		{
			Reste.Add(i);
		}
		auto Croix = [](const FVector2D& O, const FVector2D& P, const FVector2D& Q) { return (P.X - O.X) * (Q.Y - O.Y) - (P.Y - O.Y) * (Q.X - O.X); };

		int32 Garde = Polygone.Num() * Polygone.Num() + 8;
		while (Reste.Num() > 3 && Garde-- > 0)
		{
			bool bOreilleTrouvee = false;
			for (int32 i = 0; i < Reste.Num(); ++i)
			{
				const int32 Ia = Reste[(i + Reste.Num() - 1) % Reste.Num()];
				const int32 Ib = Reste[i];
				const int32 Ic = Reste[(i + 1) % Reste.Num()];
				const FVector2D& A = Polygone[Ia];
				const FVector2D& B = Polygone[Ib];
				const FVector2D& C = Polygone[Ic];
				if (Croix(A, B, C) <= 0.0)
				{
					continue; // sommet rentrant
				}
				bool bContientUnSommet = false;
				for (const int32 Ip : Reste)
				{
					if (Ip == Ia || Ip == Ib || Ip == Ic)
					{
						continue;
					}
					const FVector2D& P = Polygone[Ip];
					if (Croix(A, B, P) >= 0.0 && Croix(B, C, P) >= 0.0 && Croix(C, A, P) >= 0.0)
					{
						bContientUnSommet = true;
						break;
					}
				}
				if (!bContientUnSommet)
				{
					Triangles.Add(FIntVector(Ia, Ib, Ic));
					Reste.RemoveAt(i);
					bOreilleTrouvee = true;
					break;
				}
			}
			if (!bOreilleTrouvee)
			{
				break;
			}
		}
		// Reste : le dernier triangle, ou un éventail de secours si le polygone se recoupe.
		for (int32 i = 1; i + 1 < Reste.Num(); ++i)
		{
			Triangles.Add(FIntVector(Reste[0], Reste[i], Reste[i + 1]));
		}
	}

	bool LirePoints(const TSharedPtr<FJsonObject>& Objet, const TCHAR* Champ, TArray<FVector>& Points)
	{
		const TArray<TSharedPtr<FJsonValue>>* Liste = nullptr;
		if (!Objet->TryGetArrayField(Champ, Liste))
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Valeur : *Liste)
		{
			const TArray<TSharedPtr<FJsonValue>>& Xyz = Valeur->AsArray();
			if (Xyz.Num() >= 3)
			{
				Points.Add(FVector(Xyz[0]->AsNumber(), Xyz[1]->AsNumber(), Xyz[2]->AsNumber()));
			}
		}
		return Points.Num() > 0;
	}

	bool LireVecteur(const TSharedPtr<FJsonObject>& Objet, const TCHAR* Champ, FVector& Vecteur)
	{
		const TArray<TSharedPtr<FJsonValue>>* Xyz = nullptr;
		if (!Objet->TryGetArrayField(Champ, Xyz) || Xyz->Num() < 3)
		{
			return false;
		}
		Vecteur = FVector((*Xyz)[0]->AsNumber(), (*Xyz)[1]->AsNumber(), (*Xyz)[2]->AsNumber());
		return true;
	}

	bool Enregistrer(UPackage* Paquet, UObject* Objet, const FString& Extension)
	{
		// Un paquet d'un import précédent existe peut-être sur le disque : on le remplace en entier.
		Paquet->MarkAsFullyLoaded();
		const FString Fichier = FPackageName::LongPackageNameToFilename(Paquet->GetName(), Extension);
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		const bool bOk = UPackage::SavePackage(Paquet, Objet, *Fichier, Args);
		if (!bOk)
		{
			UE_LOG(LogImportQuartier, Error, TEXT("Enregistrement impossible : %s"), *Fichier);
		}
		return bOk;
	}

	UMaterial* CreerMateriau(const FString& Dossier, const FString& Nom, const FLinearColor& Couleur, TArray<UPackage*>& Paquets)
	{
		UPackage* Paquet = CreatePackage(*(Dossier / Nom));
		UMaterial* Materiau = NewObject<UMaterial>(Paquet, *Nom, RF_Public | RF_Standalone);

		UMaterialExpressionConstant3Vector* Teinte = NewObject<UMaterialExpressionConstant3Vector>(Materiau);
		Teinte->Constant = Couleur;
		Materiau->GetExpressionCollection().AddExpression(Teinte);
		Materiau->GetEditorOnlyData()->BaseColor.Expression = Teinte;

		UMaterialExpressionConstant* Rugosite = NewObject<UMaterialExpressionConstant>(Materiau);
		Rugosite->R = 0.9f;
		Materiau->GetExpressionCollection().AddExpression(Rugosite);
		Materiau->GetEditorOnlyData()->Roughness.Expression = Rugosite;

		Materiau->PostEditChange();
		FAssetRegistryModule::AssetCreated(Materiau);
		Paquet->MarkPackageDirty();
		Paquets.Add(Paquet);
		return Materiau;
	}

	UStaticMesh* CreerMaillage(const FString& Dossier, const FString& Nom, FConstructeurMaillage& Constructeur, UMaterialInterface* Materiau, TArray<UPackage*>& Paquets)
	{
		UPackage* Paquet = CreatePackage(*(Dossier / Nom));
		UStaticMesh* Maillage = NewObject<UStaticMesh>(Paquet, *Nom, RF_Public | RF_Standalone);
		Maillage->GetStaticMaterials().Add(FStaticMaterial(Materiau, TEXT("Blocage")));

		Maillage->SetNumSourceModels(1);
		FMeshBuildSettings& Reglages = Maillage->GetSourceModel(0).BuildSettings;
		Reglages.bRecomputeNormals = false;
		Reglages.bRecomputeTangents = true;
		Reglages.bGenerateLightmapUVs = false;
		Reglages.bRemoveDegenerates = true;

		Maillage->CreateMeshDescription(0, MoveTemp(Constructeur.Description));
		Maillage->CommitMeshDescription(0);

		// Emprises concaves et rubans de route : la collision suit le maillage.
		Maillage->CreateBodySetup();
		Maillage->GetBodySetup()->CollisionTraceFlag = CTF_UseComplexAsSimple;

		Maillage->Build(true);
		Maillage->PostEditChange();
		FAssetRegistryModule::AssetCreated(Maillage);
		Paquet->MarkPackageDirty();
		Paquets.Add(Paquet);
		return Maillage;
	}

	AStaticMeshActor* PoserMaillage(UWorld* Monde, UStaticMesh* Maillage, const FVector& Position, const FString& Etiquette, const FName& Dossier)
	{
		AStaticMeshActor* Acteur = Monde->SpawnActor<AStaticMeshActor>(Position, FRotator::ZeroRotator);
		Acteur->GetStaticMeshComponent()->SetStaticMesh(Maillage);
		Acteur->SetActorLabel(Etiquette);
		Acteur->SetFolderPath(Dossier);
		return Acteur;
	}

	bool EstBoucle(const TArray<FVector>& Trace)
	{
		return Trace.Num() > 3 && FVector::DistSquared2D(Trace[0], Trace.Last()) < 1.0;
	}

	/** Rééchantillonnage régulier de l'axe d'une route. */
	void Reechantillonner(const TArray<FVector>& Trace, TArray<FVector2D>& Axe)
	{
		for (int32 i = 0; i + 1 < Trace.Num(); ++i)
		{
			const FVector2D A(Trace[i]);
			const FVector2D B(Trace[i + 1]);
			const int32 Pas = FMath::Max(1, FMath::CeilToInt32(FVector2D::Distance(A, B) / PasRouteCm));
			for (int32 k = 0; k < Pas; ++k)
			{
				Axe.Add(FMath::Lerp(A, B, double(k) / Pas));
			}
		}
		Axe.Add(FVector2D(Trace.Last()));
	}

	/** Emprise d'un bâtiment : sommets sans doublon, aire signée positive. Renvoie faux si elle est dégénérée. */
	bool LireEmprise(const TSharedPtr<FJsonObject>& Batiment, TArray<FVector2D>& Emprise, double& Sommet)
	{
		TArray<FVector> Points;
		if (!LirePoints(Batiment, TEXT("points"), Points))
		{
			return false;
		}
		Sommet = -UE_BIG_NUMBER;
		for (const FVector& P : Points)
		{
			const FVector2D Q(P);
			if (Emprise.Num() == 0 || !Emprise.Last().Equals(Q, 1.0))
			{
				Emprise.Add(Q);
			}
			Sommet = FMath::Max(Sommet, P.Z);
		}
		if (Emprise.Num() > 1 && Emprise[0].Equals(Emprise.Last(), 1.0))
		{
			Emprise.Pop();
		}
		if (Emprise.Num() < 3)
		{
			return false;
		}
		if (AireSignee(Emprise) < 0.0)
		{
			Algo::Reverse(Emprise);
		}
		return true;
	}

	/**
	 * Terrassement : aplanit le relief sous les routes (profil en long lissé, profil en travers plat)
	 * et sous les bâtiments (plateforme à l'altitude du sol), avec un talus de raccord au terrain naturel.
	 */
	struct FTerrassement
	{
		/** Accotement plat de part et d'autre de la chaussée, puis talus. */
		static constexpr double AccotementCm = 60.0;
		static constexpr double TalusRouteCm = 350.0;
		/** Bande plate autour des murs, puis talus. */
		static constexpr double MargeBatimentCm = 120.0;
		static constexpr double TalusBatimentCm = 300.0;

		FRelief& Relief;
		TArray<double> Somme;
		TArray<double> SommePoids;
		TArray<float> PoidsMax;

		explicit FTerrassement(FRelief& InRelief) : Relief(InRelief)
		{
			Somme.SetNumZeroed(Relief.Hauteurs.Num());
			SommePoids.SetNumZeroed(Relief.Hauteurs.Num());
			PoidsMax.SetNumZeroed(Relief.Hauteurs.Num());
		}

		static double Poids(double Distance, double Coeur, double Talus)
		{
			if (Distance <= Coeur) { return 1.0; }
			if (Distance >= Coeur + Talus) { return 0.0; }
			const double T = (Distance - Coeur) / Talus;
			return 1.0 - T * T * (3.0 - 2.0 * T);
		}

		/** Parcourt les sommets du relief dont la position tombe dans le rectangle donné, élargi de Marge. */
		template <typename TFonction>
		void PourChaqueSommet(const FBox2D& Boite, double Marge, TFonction&& Fonction)
		{
			const int32 U0 = FMath::Max(0, FMath::FloorToInt32((Boite.Min.X - Marge - Relief.Position.X) / Relief.Echelle.X));
			const int32 U1 = FMath::Min(Relief.Taille - 1, FMath::CeilToInt32((Boite.Max.X + Marge - Relief.Position.X) / Relief.Echelle.X));
			const int32 V0 = FMath::Max(0, FMath::FloorToInt32((Boite.Min.Y - Marge - Relief.Position.Y) / Relief.Echelle.Y));
			const int32 V1 = FMath::Min(Relief.Taille - 1, FMath::CeilToInt32((Boite.Max.Y + Marge - Relief.Position.Y) / Relief.Echelle.Y));
			for (int32 V = V0; V <= V1; ++V)
			{
				for (int32 U = U0; U <= U1; ++U)
				{
					Fonction(V * Relief.Taille + U, FVector2D(Relief.Position.X + U * Relief.Echelle.X, Relief.Position.Y + V * Relief.Echelle.Y));
				}
			}
		}

		void Voter(int32 Indice, double Cible, double P)
		{
			if (P <= 0.0)
			{
				return;
			}
			// Puissance 4 : le coeur d'un ouvrage l'emporte sur le talus d'un voisin.
			const double Voix = P * P * P * P;
			Somme[Indice] += Voix * Cible;
			SommePoids[Indice] += Voix;
			PoidsMax[Indice] = FMath::Max(PoidsMax[Indice], float(P));
		}

		void Route(const TArray<FVector>& Trace, double Largeur)
		{
			TArray<FVector2D> Axe;
			Reechantillonner(Trace, Axe);
			if (Axe.Num() < 2)
			{
				return;
			}
			const bool bBoucle = EstBoucle(Trace);

			// Profil en long : le relief naturel sur l'axe, lissé pour gommer les bosses.
			TArray<double> Profil;
			for (const FVector2D& P : Axe)
			{
				Profil.Add(Relief.Altitude(P.X, P.Y));
			}
			for (int32 Passe = 0; Passe < 6; ++Passe)
			{
				TArray<double> Lisse = Profil;
				const int32 N = Profil.Num();
				for (int32 i = 0; i < N; ++i)
				{
					int32 Avant = i - 1;
					int32 Apres = i + 1;
					if (bBoucle)
					{
						Avant = (i == 0) ? N - 2 : Avant;
						Apres = (i == N - 1) ? 1 : Apres;
					}
					else if (i == 0 || i == N - 1)
					{
						continue; // les extrémités restent sur le terrain naturel
					}
					Lisse[i] = 0.25 * Profil[Avant] + 0.5 * Profil[i] + 0.25 * Profil[Apres];
				}
				Profil = MoveTemp(Lisse);
			}

			const double Coeur = Largeur * 0.5 + AccotementCm;
			for (int32 i = 0; i + 1 < Axe.Num(); ++i)
			{
				const FVector2D A = Axe[i];
				const FVector2D AB = Axe[i + 1] - A;
				const double Longueur2 = AB.SizeSquared();
				if (Longueur2 < UE_SMALL_NUMBER)
				{
					continue;
				}
				FBox2D Boite(ForceInit);
				Boite += A;
				Boite += Axe[i + 1];
				PourChaqueSommet(Boite, Coeur + TalusRouteCm, [&](int32 Indice, const FVector2D& P)
				{
					const double T = FMath::Clamp(FVector2D::DotProduct(P - A, AB) / Longueur2, 0.0, 1.0);
					const double Distance = FVector2D::Distance(P, A + AB * T);
					Voter(Indice, FMath::Lerp(Profil[i], Profil[i + 1], T), Poids(Distance, Coeur, TalusRouteCm));
				});
			}
		}

		void Batiment(const TArray<FVector2D>& Emprise, double Sol)
		{
			FBox2D Boite(ForceInit);
			for (const FVector2D& P : Emprise)
			{
				Boite += P;
			}
			PourChaqueSommet(Boite, MargeBatimentCm + TalusBatimentCm, [&](int32 Indice, const FVector2D& P)
			{
				bool bDedans = false;
				double Distance2 = UE_BIG_NUMBER;
				for (int32 i = 0; i < Emprise.Num(); ++i)
				{
					const FVector2D& A = Emprise[i];
					const FVector2D& B = Emprise[(i + 1) % Emprise.Num()];
					if ((A.Y > P.Y) != (B.Y > P.Y) && P.X < A.X + (B.X - A.X) * (P.Y - A.Y) / (B.Y - A.Y))
					{
						bDedans = !bDedans;
					}
					const FVector2D AB = B - A;
					const double T = FMath::Clamp(FVector2D::DotProduct(P - A, AB) / FMath::Max(AB.SizeSquared(), UE_SMALL_NUMBER), 0.0, 1.0);
					Distance2 = FMath::Min(Distance2, FVector2D::DistSquared(P, A + AB * T));
				}
				Voter(Indice, Sol, Poids(bDedans ? 0.0 : FMath::Sqrt(Distance2), MargeBatimentCm, TalusBatimentCm));
			});
		}

		/** Écrit le relief terrassé dans la heightmap et journalise l'ampleur des mouvements de terre. */
		void Appliquer()
		{
			const double CmParUnite = Relief.Echelle.Z / 128.0;
			int32 NbModifies = 0;
			double Deblai = 0.0;
			double Remblai = 0.0;
			for (int32 i = 0; i < Relief.Hauteurs.Num(); ++i)
			{
				if (PoidsMax[i] <= 0.f)
				{
					continue;
				}
				const double Naturel = Relief.Position.Z + (double(Relief.Hauteurs[i]) - 32768.0) * CmParUnite;
				const double Final = FMath::Lerp(Naturel, Somme[i] / SommePoids[i], double(PoidsMax[i]));
				Deblai = FMath::Max(Deblai, Naturel - Final);
				Remblai = FMath::Max(Remblai, Final - Naturel);
				Relief.Hauteurs[i] = uint16(FMath::Clamp(FMath::RoundToInt32(32768.0 + (Final - Relief.Position.Z) / CmParUnite), 0, 65535));
				++NbModifies;
			}
			UE_LOG(LogImportQuartier, Display, TEXT("Terrassement : %d sommets modifiés, déblai maximal %.0f cm, remblai maximal %.0f cm."), NbModifies, Deblai, Remblai);
		}
	};

	/** Ruban de chaussée drapé sur le relief, en coordonnées locales à Pivot. */
	void ConstruireRoute(const TArray<FVector>& Trace, double Largeur, double Sureleve, const FRelief& Relief, const FVector& Pivot, FConstructeurMaillage& Constructeur)
	{
		const bool bBoucle = EstBoucle(Trace);

		TArray<FVector2D> Axe;
		Reechantillonner(Trace, Axe);
		if (Axe.Num() < 2)
		{
			return;
		}

		// Profils en travers : BandesRoute + 1 points, chacun posé sur le relief.
		TArray<TArray<FVector>> Profils;
		TArray<FVector2D> TraversParProfil;
		TArray<double> Abscisses;
		double Abscisse = 0.0;
		for (int32 i = 0; i < Axe.Num(); ++i)
		{
			int32 Avant = i - 1;
			int32 Apres = i + 1;
			if (bBoucle)
			{
				// Le dernier point répète le premier : on saute le doublon.
				Avant = (i == 0) ? Axe.Num() - 2 : Avant;
				Apres = (i == Axe.Num() - 1) ? 1 : Apres;
			}
			else
			{
				Avant = FMath::Max(Avant, 0);
				Apres = FMath::Min(Apres, Axe.Num() - 1);
			}
			const FVector2D Direction = (Axe[Apres] - Axe[Avant]).GetSafeNormal();
			const FVector2D Travers(-Direction.Y, Direction.X);
			if (i > 0)
			{
				Abscisse += FVector2D::Distance(Axe[i - 1], Axe[i]);
			}
			Abscisses.Add(Abscisse);
			TraversParProfil.Add(Travers);

			TArray<FVector>& Profil = Profils.AddDefaulted_GetRef();
			for (int32 b = 0; b <= BandesRoute; ++b)
			{
				const FVector2D P = Axe[i] + Travers * Largeur * (double(b) / BandesRoute - 0.5);
				Profil.Add(FVector(P.X, P.Y, Relief.Altitude(P.X, P.Y) + Sureleve) - Pivot);
			}
		}

		for (int32 i = 0; i + 1 < Profils.Num(); ++i)
		{
			for (int32 b = 0; b < BandesRoute; ++b)
			{
				const float U0 = float(b) / BandesRoute;
				const float U1 = float(b + 1) / BandesRoute;
				const float V0 = float(Abscisses[i] / Largeur);
				const float V1 = float(Abscisses[i + 1] / Largeur);
				Constructeur.Quadrilatere(Profils[i][b], Profils[i][b + 1], Profils[i + 1][b + 1], Profils[i + 1][b], FVector::UpVector,
					FVector2f(U0, V0), FVector2f(U1, V0), FVector2f(U1, V1), FVector2f(U0, V1));
			}

			// Rives : une jupe qui plonge dans le sol, pour que la chaussée ne paraisse pas flotter.
			for (int32 Cote = 0; Cote < 2; ++Cote)
			{
				const double Sens = (Cote == 0) ? -1.0 : 1.0;
				const int32 b = (Cote == 0) ? 0 : BandesRoute;
				const FVector Dehors0(TraversParProfil[i] * Sens, 0.0);
				const FVector Dehors1(TraversParProfil[i + 1] * Sens, 0.0);
				const FVector Chute(0.0, 0.0, -(Sureleve + JupeRouteCm));
				const float U = float(Cote);
				const float V0 = float(Abscisses[i] / Largeur);
				const float V1 = float(Abscisses[i + 1] / Largeur);
				Constructeur.Quadrilatere(Profils[i][b], Profils[i + 1][b], Profils[i + 1][b] + Dehors1 * JupeRouteCm + Chute, Profils[i][b] + Dehors0 * JupeRouteCm + Chute,
					Dehors0 + FVector::UpVector, FVector2f(U, V0), FVector2f(U, V1), FVector2f(U, V1), FVector2f(U, V0));
			}
		}
	}

	/** Emprise extrudée du sol jusqu'au toit plat, en coordonnées locales à Pivot. */
	void ConstruireVolume(const TArray<FVector2D>& Emprise, double Sol, double Hauteur, const FVector& Pivot, FConstructeurMaillage& Constructeur)
	{
		const double Bas = Sol - Pivot.Z;
		const double Haut = Bas + Hauteur;
		auto Local = [&Pivot](const FVector2D& P, double Z) { return FVector(P.X - Pivot.X, P.Y - Pivot.Y, Z); };

		TArray<FIntVector> Triangles;
		Trianguler(Emprise, Triangles);
		for (const FIntVector& T : Triangles)
		{
			const FVector2D& A = Emprise[T.X];
			const FVector2D& B = Emprise[T.Y];
			const FVector2D& C = Emprise[T.Z];
			Constructeur.Triangle(Local(A, Haut), Local(B, Haut), Local(C, Haut), FVector::UpVector,
				FVector2f(A / 100.0), FVector2f(B / 100.0), FVector2f(C / 100.0));
		}

		double Perimetre = 0.0;
		for (int32 i = 0; i < Emprise.Num(); ++i)
		{
			const FVector2D& A = Emprise[i];
			const FVector2D& B = Emprise[(i + 1) % Emprise.Num()];
			const double Longueur = FVector2D::Distance(A, B);
			// Emprise d'aire signée positive : l'extérieur est à droite du sens de parcours.
			const FVector Exterieur(B.Y - A.Y, A.X - B.X, 0.0);
			const float U0 = float(Perimetre / 100.0);
			const float U1 = float((Perimetre + Longueur) / 100.0);
			const float V = float(Hauteur / 100.0);
			Constructeur.Quadrilatere(Local(A, Bas), Local(B, Bas), Local(B, Haut), Local(A, Haut), Exterieur,
				FVector2f(U0, V), FVector2f(U1, V), FVector2f(U1, 0.f), FVector2f(U0, 0.f));
			Perimetre += Longueur;
		}
	}
}

UImportQuartierCommandlet::UImportQuartierCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UImportQuartierCommandlet::Main(const FString& Params)
{
	using namespace ImportQuartier;

	FString CheminJson;
	if (!FParse::Value(*Params, TEXT("Json="), CheminJson))
	{
		UE_LOG(LogImportQuartier, Error, TEXT("Argument manquant : -Json=<fichier _unreal.json>"));
		return 1;
	}

	FString TexteJson;
	TSharedPtr<FJsonObject> Plan;
	if (!FFileHelper::LoadFileToString(TexteJson, *CheminJson) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TexteJson), Plan) || !Plan.IsValid())
	{
		UE_LOG(LogImportQuartier, Error, TEXT("JSON illisible : %s"), *CheminJson);
		return 1;
	}

	const FString Quartier = Plan->GetStringField(TEXT("quartier"));
	FString Zone;
	FVector CentreZone = FVector::ZeroVector;
	const TSharedPtr<FJsonObject>* ObjetZone = nullptr;
	if (Plan->TryGetObjectField(TEXT("zone"), ObjetZone))
	{
		Zone = (*ObjetZone)->GetStringField(TEXT("nom"));
		LireVecteur(*ObjetZone, TEXT("centre"), CentreZone);
	}
	const FString NomCarte = Zone.IsEmpty() ? FString::Printf(TEXT("L_%s"), *Quartier) : FString::Printf(TEXT("L_%s_%s"), *Quartier, *Zone);
	const FString DossierQuartier = FString::Printf(TEXT("/Game/%s"), *Quartier);
	const FString DossierBlocage = Zone.IsEmpty() ? DossierQuartier / TEXT("Blocage") : DossierQuartier / TEXT("Blocage") / Zone;

	FString PaquetCarte = DossierQuartier / NomCarte;
	FParse::Value(*Params, TEXT("Carte="), PaquetCarte);

	// --- Relief -----------------------------------------------------------------------------
	const TSharedPtr<FJsonObject> ObjetRelief = Plan->GetObjectField(TEXT("landscape"));
	FRelief Relief;
	Relief.Taille = ObjetRelief->GetIntegerField(TEXT("taille_sommets"));
	if (!LireVecteur(ObjetRelief, TEXT("position"), Relief.Position) || !LireVecteur(ObjetRelief, TEXT("echelle"), Relief.Echelle))
	{
		UE_LOG(LogImportQuartier, Error, TEXT("Bloc « landscape » incomplet dans le JSON."));
		return 1;
	}

	const FString CheminHeightmap = FPaths::GetPath(CheminJson) / ObjetRelief->GetStringField(TEXT("heightmap"));
	TArray64<uint8> Png;
	if (!FFileHelper::LoadFileToArray(Png, *CheminHeightmap))
	{
		UE_LOG(LogImportQuartier, Error, TEXT("Heightmap introuvable : %s"), *CheminHeightmap);
		return 1;
	}
	IImageWrapperModule& ModuleImage = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	const TSharedPtr<IImageWrapper> Image = ModuleImage.CreateImageWrapper(EImageFormat::PNG);
	TArray64<uint8> Brut;
	if (!Image.IsValid() || !Image->SetCompressed(Png.GetData(), Png.Num()) || Image->GetWidth() != Relief.Taille || Image->GetHeight() != Relief.Taille
		|| Image->GetBitDepth() != 16 || !Image->GetRaw(ERGBFormat::Gray, 16, Brut))
	{
		UE_LOG(LogImportQuartier, Error, TEXT("Heightmap invalide (PNG 16 bits en niveaux de gris de %d x %d attendu) : %s"), Relief.Taille, Relief.Taille, *CheminHeightmap);
		return 1;
	}
	Relief.Hauteurs.SetNumUninitialized(Relief.Taille * Relief.Taille);
	FMemory::Memcpy(Relief.Hauteurs.GetData(), Brut.GetData(), Relief.Hauteurs.Num() * sizeof(uint16));

	// --- Terrassement -------------------------------------------------------------------------
	if (!FParse::Param(*Params, TEXT("SansTerrassement")))
	{
		FTerrassement Terrassement(Relief);
		const TArray<TSharedPtr<FJsonValue>>* Liste = nullptr;
		if (Plan->TryGetArrayField(TEXT("routes"), Liste))
		{
			for (const TSharedPtr<FJsonValue>& Valeur : *Liste)
			{
				TArray<FVector> Trace;
				if (LirePoints(Valeur->AsObject(), TEXT("points"), Trace) && Trace.Num() >= 2)
				{
					Terrassement.Route(Trace, Valeur->AsObject()->GetNumberField(TEXT("largeur_cm")));
				}
			}
		}
		if (Plan->TryGetArrayField(TEXT("batiments"), Liste))
		{
			for (const TSharedPtr<FJsonValue>& Valeur : *Liste)
			{
				TArray<FVector2D> Emprise;
				double Sommet = 0.0;
				if (LireEmprise(Valeur->AsObject(), Emprise, Sommet))
				{
					Terrassement.Batiment(Emprise, Valeur->AsObject()->GetNumberField(TEXT("sol_cm")));
				}
			}
		}
		Terrassement.Appliquer();
	}

	// 2 x 2 sections de 63 quads par composant, comme l'indique le LISEZMOI de l'export.
	constexpr int32 QuadsParSection = 63;
	constexpr int32 SectionsParComposant = 2;
	constexpr int32 QuadsParComposant = QuadsParSection * SectionsParComposant;
	if ((Relief.Taille - 1) % QuadsParComposant != 0)
	{
		UE_LOG(LogImportQuartier, Error, TEXT("Taille de relief %d incompatible avec des composants de %d quads."), Relief.Taille, QuadsParComposant);
		return 1;
	}

	// --- Carte ------------------------------------------------------------------------------
	UPackage* PaquetMonde = CreatePackage(*PaquetCarte);
	UWorld* Monde = UWorld::CreateWorld(EWorldType::Editor, false, *FPackageName::GetShortName(PaquetCarte), PaquetMonde, true);
	Monde->SetFlags(RF_Public | RF_Standalone);
	UWorld* MondePrecedent = GWorld;
	GWorld = Monde;

	ALandscape* Paysage = Monde->SpawnActor<ALandscape>(Relief.Position, FRotator::ZeroRotator);
	Paysage->SetActorRelativeScale3D(Relief.Echelle);
	Paysage->SetActorLabel(FString::Printf(TEXT("Relief_%s"), *Quartier));

	// Surfaces réalistes créées par Tools/creer_surfaces.py : utilisées si elles existent, sinon blocage.
	const FString DossierSurfaces = DossierQuartier / TEXT("Surfaces");
	auto ChargerSurface = [&DossierSurfaces](const FString& Nom) -> UMaterialInterface*
	{
		const FString Chemin = DossierSurfaces / Nom + TEXT(".") + Nom;
		return FPackageName::DoesPackageExist(DossierSurfaces / Nom) ? LoadObject<UMaterialInterface>(nullptr, *Chemin) : nullptr;
	};
	UMaterialInterface* SurfaceSol = ChargerSurface(FString::Printf(TEXT("M_Sol_%s"), *Quartier));
	UMaterialInterface* SurfaceBitume = ChargerSurface(TEXT("MI_Route_Bitume"));
	UMaterialInterface* SurfaceTerre = ChargerSurface(TEXT("MI_Route_Terre"));
	if (SurfaceSol)
	{
		Paysage->LandscapeMaterial = SurfaceSol;
	}
	{
		TMap<FGuid, TArray<uint16>> HauteursParCalque;
		HauteursParCalque.Add(FGuid(), Relief.Hauteurs);
		TMap<FGuid, TArray<FLandscapeImportLayerInfo>> PeinturesParCalque;
		PeinturesParCalque.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());
		Paysage->Import(FGuid::NewGuid(), 0, 0, Relief.Taille - 1, Relief.Taille - 1, SectionsParComposant, QuadsParSection,
			HauteursParCalque, *CheminHeightmap, PeinturesParCalque, ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
	}
	UE_LOG(LogImportQuartier, Display, TEXT("Relief importé : %d x %d sommets, %d composants."), Relief.Taille, Relief.Taille, Paysage->LandscapeComponents.Num());

	TArray<UPackage*> Paquets;
	UMaterial* MateriauRoute = CreerMateriau(DossierQuartier / TEXT("Blocage"), TEXT("M_Blocage_Route"), FLinearColor(0.035f, 0.035f, 0.04f), Paquets);
	UMaterial* MateriauVolume = CreerMateriau(DossierQuartier / TEXT("Blocage"), TEXT("M_Blocage_Batiment"), FLinearColor(0.62f, 0.56f, 0.47f), Paquets);

	const FString RacineOutliner = Zone.IsEmpty() ? Quartier : Quartier / Zone;

	// --- Routes -----------------------------------------------------------------------------
	int32 NbRoutes = 0;
	const TArray<TSharedPtr<FJsonValue>>* Routes = nullptr;
	if (Plan->TryGetArrayField(TEXT("routes"), Routes))
	{
		for (int32 i = 0; i < Routes->Num(); ++i)
		{
			const TSharedPtr<FJsonObject> Route = (*Routes)[i]->AsObject();
			TArray<FVector> Trace;
			if (!LirePoints(Route, TEXT("points"), Trace) || Trace.Num() < 2)
			{
				continue;
			}
			const FString Type = Route->GetStringField(TEXT("type"));
			const double Largeur = Route->GetNumberField(TEXT("largeur_cm"));
			const FVector Pivot(Trace[0].X, Trace[0].Y, Relief.Altitude(Trace[0].X, Trace[0].Y));

			FConstructeurMaillage Constructeur;
			ConstruireRoute(Trace, Largeur, SureleveRoute(Type), Relief, Pivot, Constructeur);
			if (Constructeur.NbTriangles == 0)
			{
				continue;
			}
			const FString Nom = FString::Printf(TEXT("SM_Route_%02d_%s"), i, *Type);
			// Voies de quartier en terre, axes secondaires et tertiaires bitumés.
			UMaterialInterface* Surface = (Type == TEXT("residential")) ? SurfaceTerre : SurfaceBitume;
			UStaticMesh* Maillage = CreerMaillage(DossierBlocage / TEXT("Routes"), Nom, Constructeur, Surface ? Surface : MateriauRoute, Paquets);
			PoserMaillage(Monde, Maillage, Pivot, FString::Printf(TEXT("Route_%02d_%s"), i, *Type), *(RacineOutliner / TEXT("Routes")));
			++NbRoutes;
		}
	}

	// --- Volumes des bâtiments ---------------------------------------------------------------
	int32 NbVolumes = 0;
	int32 NbToitsSousLeRelief = 0;
	const TArray<TSharedPtr<FJsonValue>>* Batiments = nullptr;
	if (Plan->TryGetArrayField(TEXT("batiments"), Batiments))
	{
		for (const TSharedPtr<FJsonValue>& Valeur : *Batiments)
		{
			const TSharedPtr<FJsonObject> Batiment = Valeur->AsObject();
			TArray<FVector2D> Emprise;
			double Sommet = 0.0;
			if (!LireEmprise(Batiment, Emprise, Sommet))
			{
				continue;
			}

			const int64 Id = int64(Batiment->GetNumberField(TEXT("id")));
			const double Hauteur = Batiment->GetNumberField(TEXT("hauteur_cm"));
			const double Sol = Batiment->GetNumberField(TEXT("sol_cm"));
			if (Sommet > Sol + Hauteur)
			{
				++NbToitsSousLeRelief;
				UE_LOG(LogImportQuartier, Warning, TEXT("Bâtiment %lld : le relief brut monte à %.0f cm, au-dessus du toit (%.0f cm)."), Id, Sommet, Sol + Hauteur);
			}

			FVector2D Centre = FVector2D::ZeroVector;
			for (const FVector2D& P : Emprise)
			{
				Centre += P;
			}
			Centre /= Emprise.Num();
			const FVector Pivot(Centre.X, Centre.Y, Sol);

			FConstructeurMaillage Constructeur;
			ConstruireVolume(Emprise, Sol, Hauteur, Pivot, Constructeur);
			if (Constructeur.NbTriangles == 0)
			{
				continue;
			}
			const FString Nom = FString::Printf(TEXT("SM_Batiment_%lld"), Id);
			UStaticMesh* Maillage = CreerMaillage(DossierBlocage / TEXT("Batiments"), Nom, Constructeur, MateriauVolume, Paquets);
			PoserMaillage(Monde, Maillage, Pivot, FString::Printf(TEXT("Batiment_%lld"), Id), *(RacineOutliner / TEXT("Batiments")));
			++NbVolumes;
		}
	}

	// --- Éclairage et point de départ ---------------------------------------------------------
	const FName DossierAmbiance = *(RacineOutliner / TEXT("Ambiance"));
	ADirectionalLight* Soleil = Monde->SpawnActor<ADirectionalLight>(FVector(0.0, 0.0, 5000.0), FRotator(-50.0, 35.0, 0.0));
	Soleil->SetActorLabel(TEXT("Soleil"));
	Soleil->SetFolderPath(DossierAmbiance);
	UDirectionalLightComponent* LumiereSoleil = CastChecked<UDirectionalLightComponent>(Soleil->GetLightComponent());
	LumiereSoleil->SetMobility(EComponentMobility::Movable);
	LumiereSoleil->SetAtmosphereSunLight(true);

	ASkyAtmosphere* Atmosphere = Monde->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator);
	Atmosphere->SetActorLabel(TEXT("Atmosphere"));
	Atmosphere->SetFolderPath(DossierAmbiance);

	ASkyLight* Ciel = Monde->SpawnActor<ASkyLight>(FVector(0.0, 0.0, 5000.0), FRotator::ZeroRotator);
	Ciel->SetActorLabel(TEXT("Ciel"));
	Ciel->SetFolderPath(DossierAmbiance);
	Ciel->GetLightComponent()->SetMobility(EComponentMobility::Movable);
	Ciel->GetLightComponent()->SetRealTimeCapture(true);

	APlayerStart* Depart = Monde->SpawnActor<APlayerStart>(FVector(CentreZone.X, CentreZone.Y, Relief.Altitude(CentreZone.X, CentreZone.Y) + 150.0), FRotator::ZeroRotator);
	Depart->SetActorLabel(Zone.IsEmpty() ? TEXT("Depart") : *FString::Printf(TEXT("Depart_%s"), *Zone));

	// --- Enregistrement -----------------------------------------------------------------------
	bool bOk = true;
	for (UPackage* Paquet : Paquets)
	{
		bOk &= Enregistrer(Paquet, Paquet->FindAssetInPackage(), FPackageName::GetAssetPackageExtension());
	}
	FAssetRegistryModule::AssetCreated(Monde);
	bOk &= Enregistrer(PaquetMonde, Monde, FPackageName::GetMapPackageExtension());

	GWorld = MondePrecedent;
	Monde->DestroyWorld(false);
	Monde->RemoveFromRoot();

	UE_LOG(LogImportQuartier, Display, TEXT("%s : %d routes, %d volumes (%d sous le relief brut), carte %s."), *NomCarte, NbRoutes, NbVolumes, NbToitsSousLeRelief, *PaquetCarte);
	return bOk ? 0 : 1;
}
