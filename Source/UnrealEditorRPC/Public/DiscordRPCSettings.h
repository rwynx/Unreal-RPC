// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "DiscordRPCSettings.generated.h"

UCLASS(Config = EditorSettings, meta = (DisplayName = "Discord - Unreal RPC"))
class UNREALEDITORRPC_API UDiscordRPCSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UDiscordRPCSettings();

	virtual FName GetContainerName() const override;
	virtual FName GetCategoryName() const override;
	virtual FName GetSectionName() const override;
#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;
#endif

public:
	/** Master switch to enable or disable Discord Rich Presence in the Unreal Editor. */
	UPROPERTY(Config, EditAnywhere, Category = "General", meta = (DisplayName = "Enable Rich Presence"))
	bool bEnableRichPresence = true;

	/**
	 * Discord Application ID (Client ID) from the Discord Developer Portal.
	 * Pre-configured with the default Unreal Engine Rich Presence app; you can replace it with your own Application ID anytime.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "General", meta = (DisplayName = "Discord Application ID"))
	FString ApplicationId = TEXT("1583214151440932897");

	/** How often (in seconds) the Editor checks for active tab/asset changes to update Discord. */
	UPROPERTY(Config, EditAnywhere, Category = "General", meta = (DisplayName = "Poll Interval (Seconds)", ClampMin = "1.0", ClampMax = "30.0", UIMin = "1.0", UIMax = "15.0"))
	float PollIntervalSeconds = 2.0f;

	/** Display the current Unreal project name in your Discord status. */
	UPROPERTY(Config, EditAnywhere, Category = "Display & Privacy", meta = (DisplayName = "Show Project Name"))
	bool bShowProjectName = true;

	/**
	 * Optional custom project name to show instead of the real project name (useful for NDA/unannounced projects).
	 * Leave empty to use the actual project name.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Display & Privacy", meta = (DisplayName = "Custom Project Name Override", EditCondition = "bShowProjectName"))
	FString CustomProjectName;

	/** Display the currently open Level / Map name. */
	UPROPERTY(Config, EditAnywhere, Category = "Display & Privacy", meta = (DisplayName = "Show Level Name"))
	bool bShowLevelName = true;

	/** Display the currently focused Asset Editor (Blueprint, Material, Niagara, Mesh, etc.). */
	UPROPERTY(Config, EditAnywhere, Category = "Display & Privacy", meta = (DisplayName = "Show Active Asset"))
	bool bShowActiveAsset = true;

	/** Display Play In Editor (PIE) / Simulate status when playtesting. */
	UPROPERTY(Config, EditAnywhere, Category = "Display & Privacy", meta = (DisplayName = "Show Play In Editor (PIE) Status"))
	bool bShowPlayInEditorState = true;

	/** Display elapsed session time since the Unreal Editor opened. */
	UPROPERTY(Config, EditAnywhere, Category = "Display & Privacy", meta = (DisplayName = "Show Elapsed Time"))
	bool bShowElapsedTime = true;

	/** Include the Unreal Engine version (e.g. "(UE 5.9)") in the status text and icon hover tooltip. Off by default for a cleaner layout. */
	UPROPERTY(Config, EditAnywhere, Category = "Display & Privacy", meta = (DisplayName = "Show Engine Version"))
	bool bShowEngineVersion = false;

	/**
	 * Optional Rich Presence Art Asset key (lowercase) or direct HTTPS image URL for the large icon.
	 * Leave empty to automatically use your Discord Application's default icon.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Appearance", meta = (DisplayName = "Large Image Key or URL"))
	FString LargeImageKey;

	/**
	 * Optional Rich Presence Art Asset key (lowercase) or direct HTTPS image URL for the small corner badge while editing.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Appearance", meta = (DisplayName = "Small Image Key or URL"))
	FString SmallImageKey;

	/**
	 * Optional Rich Presence Art Asset key (lowercase) or direct HTTPS image URL for the small corner badge while Playtesting (PIE).
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Appearance", meta = (DisplayName = "Playtesting Small Image Key or URL"))
	FString PlaytestingSmallImageKey;
};
