// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

using UnrealBuildTool;

public class UnrealEditorRPC : ModuleRules
{
	public UnrealEditorRPC(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"EditorSubsystem",
				"DeveloperSettings",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"UnrealEd",
				"Json",
				"JsonUtilities",
				"Projects",
				"Slate",
				"SlateCore",
				"InputCore",
				"ToolMenus",
				"Settings",
			}
		);
	}
}
