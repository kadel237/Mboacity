using UnrealBuildTool;

public class MboacityEditor : ModuleRules
{
	public MboacityEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"UnrealEd",
			"Landscape",
			"Json",
			"ImageWrapper",
			"MeshDescription",
			"StaticMeshDescription",
			"AssetRegistry"
		});
	}
}
