using UnrealBuildTool;
using System.IO;

public class JakBridge : ModuleRules
{
	public JakBridge(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		string SharedDir = Path.GetFullPath(Path.Combine(PluginDirectory, "..", "..", "..", "Shared"));
		PublicIncludePaths.Add(SharedDir);

		PublicDependencyModuleNames.AddRange(new string[] {
			"AssetRegistry",
			"Core",
			"CoreUObject",
			"Engine",
			"HTTP",
			"InputCore",
			"Json",
			"JsonUtilities",
			"RenderCore",
			"RHI",
			"Slate",
			"SlateCore",
			"UMG"
		});

		PublicSystemLibraries.Add("Comdlg32.lib");
	}
}
