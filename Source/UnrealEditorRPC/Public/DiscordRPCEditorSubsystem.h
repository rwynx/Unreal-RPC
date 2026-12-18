// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "Containers/Ticker.h"
#include "DiscordRPCTypes.h"
#include "DiscordRPCEditorSubsystem.generated.h"

class FDiscordIPCClient;
class IAssetEditorInstance;
class IConsoleObject;

UCLASS()
class UNREALEDITORRPC_API UDiscordRPCEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void RefreshPresence(bool bForceSend = false);
	void Reconnect();
	void ToggleRichPresence();

	bool IsRichPresenceEnabled() const;
	bool IsConnectedToDiscord() const;
	FString GetConnectionStatusText() const;
	void OpenSettings() const;

	const FDiscordRPCActivity& GetLastActivity() const { return LastActivity; }

private:
	FDiscordRPCActivity BuildCurrentActivity() const;
	FString ResolveProjectName() const;
	FString ResolveCurrentLevelName() const;
	bool ResolveFocusedAsset(FString& OutAssetName, FString& OutFriendlyType) const;
	static FString FormatFriendlyAssetType(const UObject* Asset, const IAssetEditorInstance* EditorInstance);

	bool HandleTicker(float DeltaTime);
	void HandleSettingsChanged(UObject* SettingsObject, struct FPropertyChangedEvent& PropertyChangedEvent);
	void HandleBeginPIE(const bool bIsSimulating);
	void HandleEndPIE(const bool bIsSimulating);
	void HandleMapOpened(const FString& Filename, bool bAsTemplate);
	void HandleAssetOpened(UObject* Asset, IAssetEditorInstance* EditorInstance);
	void HandleAssetClosed(UObject* Asset, IAssetEditorInstance* EditorInstance);

	void RegisterStatusBarMenus();
	void UnregisterStatusBarMenus();
	void RegisterConsoleCommands();
	void UnregisterConsoleCommands();
	void RestartTicker(float IntervalSeconds);

private:
	TUniquePtr<FDiscordIPCClient> IPCClient;
	FDiscordRPCActivity LastActivity;
	bool bHasSentInitialActivity = false;

	int64 SessionStartUnixTimestamp = 0;
	bool bIsInPIE = false;
	bool bIsSimulating = false;

	FTSTicker::FDelegateHandle TickerHandle;
	FDelegateHandle SettingsChangedHandle;
	FDelegateHandle BeginPIEHandle;
	FDelegateHandle EndPIEHandle;
	FDelegateHandle MapOpenedHandle;
	FDelegateHandle AssetOpenedHandle;
	FDelegateHandle AssetClosedHandle;

	TArray<IConsoleObject*> ConsoleCommands;
};
