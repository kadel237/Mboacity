#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "ImportQuartierCommandlet.generated.h"

/**
 * Construit la carte d'un quartier depuis l'export de tools/unreal/export_quartier.py :
 * relief (heightmap), routes drapées sur le relief et volumes des bâtiments.
 *
 *   UnrealEditor-Cmd.exe Mboacity.uproject -run=ImportQuartier
 *       -Json=<dossier>/Nsimeyong_RondPoint_unreal.json [-Carte=/Game/Nsimeyong/L_Nsimeyong_RondPoint]
 *
 * La heightmap est celle que nomme le JSON, cherchée à côté de lui.
 */
UCLASS()
class UImportQuartierCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UImportQuartierCommandlet();

	virtual int32 Main(const FString& Params) override;
};
