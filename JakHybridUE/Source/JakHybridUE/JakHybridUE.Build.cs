using UnrealBuildTool;

public class JakHybridUE : ModuleRules
{
	public JakHybridUE(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"JakBridge"
		});
	}
}
