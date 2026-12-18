// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

#include "DiscordRPCEditorSubsystem.h"
#include "DiscordIPCClient.h"
#include "DiscordRPCSettings.h"
#include "UnrealEditorRPCModule.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "ISettingsModule.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DiscordRPCEditorSubsystem)

#define LOCTEXT_NAMESPACE "UnrealEditorRPC"

void UDiscordRPCEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	if (IsRunningCommandlet() || IsRunningDedicatedServer() || GIsAutomationTesting || GEditor == nullptr)
	{
		return;
	}

	Collection.InitializeDependency<UAssetEditorSubsystem>();

	SessionStartUnixTimestamp = FDateTime::UtcNow().ToUnixTimestamp();
	bHasSentInitialActivity = false;
	bIsInPIE = false;
	bIsSimulating = false;

	IPCClient = MakeUnique<FDiscordIPCClient>();

	UDiscordRPCSettings* Settings = GetMutableDefault<UDiscordRPCSettings>();
	if (Settings != nullptr)
	{
		SettingsChangedHandle = Settings->OnSettingChanged().AddUObject(this, &UDiscordRPCEditorSubsystem::HandleSettingsChanged);

		if (Settings->bEnableRichPresence)
		{
			IPCClient->Start(Settings->ApplicationId);
		}
	}

	BeginPIEHandle = FEditorDelegates::BeginPIE.AddUObject(this, &UDiscordRPCEditorSubsystem::HandleBeginPIE);
	EndPIEHandle = FEditorDelegates::EndPIE.AddUObject(this, &UDiscordRPCEditorSubsystem::HandleEndPIE);
	MapOpenedHandle = FEditorDelegates::OnMapOpened.AddUObject(this, &UDiscordRPCEditorSubsystem::HandleMapOpened);

	if (GEditor != nullptr)
	{
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetOpenedHandle = AssetEditorSubsystem->OnAssetOpenedInEditor().AddUObject(this, &UDiscordRPCEditorSubsystem::HandleAssetOpened);
			AssetClosedHandle = AssetEditorSubsystem->OnAssetClosedInEditor().AddUObject(this, &UDiscordRPCEditorSubsystem::HandleAssetClosed);
		}
	}

	const float PollInterval = (Settings != nullptr) ? FMath::Clamp(Settings->PollIntervalSeconds, 1.0f, 30.0f) : 2.0f;
	RestartTicker(PollInterval);
	RegisterConsoleCommands();

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateUObject(this, &UDiscordRPCEditorSubsystem::RegisterStatusBarMenus));

	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
	{
		RefreshPresence(true);
		return false;
	}), 0.5f);
}

void UDiscordRPCEditorSubsystem::Deinitialize()
{
	UnregisterStatusBarMenus();
	UnregisterConsoleCommands();

	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	if (UDiscordRPCSettings* Settings = GetMutableDefault<UDiscordRPCSettings>())
	{
		if (SettingsChangedHandle.IsValid())
		{
			Settings->OnSettingChanged().Remove(SettingsChangedHandle);
			SettingsChangedHandle.Reset();
		}
	}

	if (BeginPIEHandle.IsValid())
	{
		FEditorDelegates::BeginPIE.Remove(BeginPIEHandle);
		BeginPIEHandle.Reset();
	}
	if (EndPIEHandle.IsValid())
	{
		FEditorDelegates::EndPIE.Remove(EndPIEHandle);
		EndPIEHandle.Reset();
	}
	if (MapOpenedHandle.IsValid())
	{
		FEditorDelegates::OnMapOpened.Remove(MapOpenedHandle);
		MapOpenedHandle.Reset();
	}

	if (GEditor != nullptr)
	{
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			if (AssetOpenedHandle.IsValid())
			{
				AssetEditorSubsystem->OnAssetOpenedInEditor().Remove(AssetOpenedHandle);
				AssetOpenedHandle.Reset();
			}
			if (AssetClosedHandle.IsValid())
			{
				AssetEditorSubsystem->OnAssetClosedInEditor().Remove(AssetClosedHandle);
				AssetClosedHandle.Reset();
			}
		}
	}

	if (IPCClient.IsValid())
	{
		IPCClient->Shutdown();
		IPCClient.Reset();
	}

	Super::Deinitialize();
}

void UDiscordRPCEditorSubsystem::RefreshPresence(bool bForceSend)
{
	if (!IPCClient.IsValid())
	{
		return;
	}

	const UDiscordRPCSettings* Settings = GetDefault<UDiscordRPCSettings>();
	if (Settings == nullptr || !Settings->bEnableRichPresence)
	{
		IPCClient->ClearActivity();
		bHasSentInitialActivity = false;
		return;
	}

	const FDiscordRPCActivity NewActivity = BuildCurrentActivity();
	if (bForceSend || !bHasSentInitialActivity || NewActivity != LastActivity)
	{
		LastActivity = NewActivity;
		bHasSentInitialActivity = true;
		IPCClient->SetActivity(NewActivity);
	}
}

void UDiscordRPCEditorSubsystem::Reconnect()
{
	if (IPCClient.IsValid())
	{
		const UDiscordRPCSettings* Settings = GetDefault<UDiscordRPCSettings>();
		if (Settings != nullptr && Settings->bEnableRichPresence)
		{
			IPCClient->Start(Settings->ApplicationId);
			IPCClient->RequestReconnect();
			RefreshPresence(true);
		}
	}
}

bool UDiscordRPCEditorSubsystem::IsConnectedToDiscord() const
{
	return IPCClient.IsValid() && IPCClient->IsConnected();
}

void UDiscordRPCEditorSubsystem::ToggleRichPresence()
{
	UDiscordRPCSettings* Settings = GetMutableDefault<UDiscordRPCSettings>();
	if (Settings == nullptr)
	{
		return;
	}

	Settings->bEnableRichPresence = !Settings->bEnableRichPresence;
	Settings->SaveConfig();

	if (!IPCClient.IsValid())
	{
		return;
	}

	if (Settings->bEnableRichPresence)
	{
		UE_LOG(LogUnrealEditorRPC, Log, TEXT("Discord Rich Presence enabled via Status Bar."));
		IPCClient->Start(Settings->ApplicationId);
		RefreshPresence(true);
	}
	else
	{
		UE_LOG(LogUnrealEditorRPC, Log, TEXT("Discord Rich Presence paused via Status Bar."));
		IPCClient->ClearActivity();
		bHasSentInitialActivity = false;
	}
}

bool UDiscordRPCEditorSubsystem::IsRichPresenceEnabled() const
{
	const UDiscordRPCSettings* Settings = GetDefault<UDiscordRPCSettings>();
	return Settings != nullptr && Settings->bEnableRichPresence;
}

FString UDiscordRPCEditorSubsystem::GetConnectionStatusText() const
{
	if (!IsRichPresenceEnabled())
	{
		return TEXT("Paused (Off)");
	}

	return IPCClient.IsValid() ? IPCClient->GetStatusString() : TEXT("Not initialized");
}

void UDiscordRPCEditorSubsystem::OpenSettings() const
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->ShowViewer(TEXT("Editor"), TEXT("Plugins"), TEXT("DiscordRichPresence"));
	}
}

FDiscordRPCActivity UDiscordRPCEditorSubsystem::BuildCurrentActivity() const
{
	FDiscordRPCActivity Activity;
	const UDiscordRPCSettings* Settings = GetDefault<UDiscordRPCSettings>();
	if (Settings == nullptr)
	{
		return Activity;
	}

	const FEngineVersion& Ver = FEngineVersion::Current();
	const FString ShortEngineVer = FString::Printf(TEXT("UE %u.%u"), Ver.GetMajor(), Ver.GetMinor());

	const FString RawProjectName = ResolveProjectName();
	FString ProjectDisplay = RawProjectName;
	if (Settings->bShowEngineVersion && !ProjectDisplay.IsEmpty())
	{
		ProjectDisplay = FString::Printf(TEXT("%s (%s)"), *ProjectDisplay, *ShortEngineVer);
	}

	const FString LevelName = Settings->bShowLevelName ? ResolveCurrentLevelName() : FString();

	const bool bPlaytesting = Settings->bShowPlayInEditorState && (bIsInPIE || (GEditor != nullptr && GEditor->PlayWorld != nullptr));

	FString AssetName;
	FString AssetType;
	const bool bHasFocusedAsset = !bPlaytesting && Settings->bShowActiveAsset && ResolveFocusedAsset(AssetName, AssetType);

	if (bPlaytesting)
	{
		const bool bSim = bIsSimulating || (GEditor != nullptr && GEditor->bIsSimulatingInEditor);
		const FString Verb = bSim ? TEXT("Simulating") : TEXT("Playtesting");
		Activity.Details = !LevelName.IsEmpty()
			? FString::Printf(TEXT("%s: %s"), *Verb, *LevelName)
			: Verb;

		if (!ProjectDisplay.IsEmpty())
		{
			Activity.State = FString::Printf(TEXT("Project: %s"), *ProjectDisplay);
		}
		else if (Settings->bShowEngineVersion)
		{
			Activity.State = ShortEngineVer;
		}
	}
	else if (bHasFocusedAsset)
	{
		Activity.Details = !AssetType.IsEmpty()
			? FString::Printf(TEXT("Editing %s: %s"), *AssetType, *AssetName)
			: FString::Printf(TEXT("Editing: %s"), *AssetName);

		if (!ProjectDisplay.IsEmpty() && !LevelName.IsEmpty())
		{
			Activity.State = FString::Printf(TEXT("%s | %s"), *ProjectDisplay, *LevelName);
		}
		else if (!ProjectDisplay.IsEmpty())
		{
			Activity.State = FString::Printf(TEXT("Project: %s"), *ProjectDisplay);
		}
		else if (!LevelName.IsEmpty())
		{
			Activity.State = Settings->bShowEngineVersion
				? FString::Printf(TEXT("%s | %s"), *ShortEngineVer, *LevelName)
				: FString::Printf(TEXT("Level: %s"), *LevelName);
		}
	}
	else
	{
		if (!ProjectDisplay.IsEmpty())
		{
			Activity.Details = FString::Printf(TEXT("Project: %s"), *ProjectDisplay);
		}
		else if (Settings->bShowEngineVersion)
		{
			Activity.Details = FString::Printf(TEXT("Unreal Editor %u.%u"), Ver.GetMajor(), Ver.GetMinor());
		}
		else
		{
			Activity.Details = TEXT("Developing in Unreal Editor");
		}

		if (!LevelName.IsEmpty())
		{
			Activity.State = FString::Printf(TEXT("Level: %s"), *LevelName);
		}
		else
		{
			Activity.State = TEXT("Editing Level");
		}
	}

	if (Settings->bShowElapsedTime)
	{
		Activity.StartTimestamp = SessionStartUnixTimestamp;
	}

	Activity.LargeImageKey = Settings->LargeImageKey.TrimStartAndEnd();
	if (Settings->bShowEngineVersion)
	{
		Activity.LargeImageText = FString::Printf(TEXT("Unreal Editor %u.%u.%u"), Ver.GetMajor(), Ver.GetMinor(), Ver.GetPatch());
	}
	else
	{
		Activity.LargeImageText = TEXT("Unreal Editor");
	}

	if (bPlaytesting && !Settings->PlaytestingSmallImageKey.TrimStartAndEnd().IsEmpty())
	{
		Activity.SmallImageKey = Settings->PlaytestingSmallImageKey.TrimStartAndEnd();
		Activity.SmallImageText = bIsSimulating ? TEXT("Simulating") : TEXT("Play In Editor");
	}
	else if (!Settings->SmallImageKey.TrimStartAndEnd().IsEmpty())
	{
		Activity.SmallImageKey = Settings->SmallImageKey.TrimStartAndEnd();
		Activity.SmallImageText = bHasFocusedAsset && !AssetType.IsEmpty() ? AssetType : TEXT("Unreal Editor");
	}

	return Activity;
}

FString UDiscordRPCEditorSubsystem::ResolveProjectName() const
{
	const UDiscordRPCSettings* Settings = GetDefault<UDiscordRPCSettings>();
	if (Settings == nullptr || !Settings->bShowProjectName)
	{
		return FString();
	}

	const FString OverrideName = Settings->CustomProjectName.TrimStartAndEnd();
	if (!OverrideName.IsEmpty())
	{
		return OverrideName;
	}

	const FString RawProjectName = FApp::GetProjectName();
	return RawProjectName.IsEmpty() ? TEXT("Untitled Project") : RawProjectName;
}

FString UDiscordRPCEditorSubsystem::ResolveCurrentLevelName() const
{
	if (GEditor == nullptr)
	{
		return FString();
	}

	for (const FWorldContext& Context : GEditor->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Editor)
		{
			if (UWorld* EditorWorld = Context.World())
			{
				return UWorld::RemovePIEPrefix(EditorWorld->GetMapName());
			}
		}
	}

	return FString();
}

bool UDiscordRPCEditorSubsystem::ResolveFocusedAsset(FString& OutAssetName, FString& OutFriendlyType) const
{
	OutAssetName.Reset();
	OutFriendlyType.Reset();

	if (GEditor == nullptr)
	{
		return false;
	}

	if (FSlateApplication::IsInitialized())
	{
		if (TSharedPtr<SDockTab> ActiveTab = FGlobalTabmanager::Get()->GetActiveTab())
		{
			const FName TabType = ActiveTab->GetLayoutIdentifier().TabType;
			if (TabType == FName(TEXT("LevelEditor")))
			{
				return false;
			}
		}
	}

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (AssetEditorSubsystem == nullptr)
	{
		return false;
	}

	const TArray<UObject*> EditedAssets = AssetEditorSubsystem->GetAllEditedAssets();
	UObject* BestAsset = nullptr;
	IAssetEditorInstance* BestEditor = nullptr;
	double BestActivationTime = -1.0;

	for (UObject* Asset : EditedAssets)
	{
		if (!IsValid(Asset) || Asset->IsA<UWorld>())
		{
			continue;
		}

		IAssetEditorInstance* EditorInstance = AssetEditorSubsystem->FindEditorForAsset(Asset, false);
		if (EditorInstance == nullptr)
		{
			continue;
		}

		const double ActivationTime = EditorInstance->GetLastActivationTime();
		if (ActivationTime > BestActivationTime)
		{
			BestActivationTime = ActivationTime;
			BestAsset = Asset;
			BestEditor = EditorInstance;
		}
	}

	if (BestAsset == nullptr)
	{
		return false;
	}

	OutAssetName = BestAsset->GetName();
	OutFriendlyType = FormatFriendlyAssetType(BestAsset, BestEditor);
	return true;
}

FString UDiscordRPCEditorSubsystem::FormatFriendlyAssetType(const UObject* Asset, const IAssetEditorInstance* EditorInstance)
{
	if (Asset == nullptr)
	{
		return FString();
	}

	const FString ClassName = Asset->GetClass() ? Asset->GetClass()->GetName() : FString();

	if (ClassName == TEXT("WidgetBlueprint"))        return TEXT("Widget Blueprint");
	if (ClassName == TEXT("AnimBlueprint"))          return TEXT("Anim Blueprint");
	if (ClassName == TEXT("Blueprint"))              return TEXT("Blueprint");
	if (ClassName == TEXT("Material"))               return TEXT("Material");
	if (ClassName == TEXT("MaterialInstanceConstant")) return TEXT("Material Instance");
	if (ClassName == TEXT("MaterialFunction"))       return TEXT("Material Function");
	if (ClassName == TEXT("StaticMesh"))             return TEXT("Static Mesh");
	if (ClassName == TEXT("SkeletalMesh"))           return TEXT("Skeletal Mesh");
	if (ClassName == TEXT("Skeleton"))               return TEXT("Skeleton");
	if (ClassName == TEXT("AnimSequence"))           return TEXT("Animation");
	if (ClassName == TEXT("AnimMontage"))            return TEXT("Anim Montage");
	if (ClassName == TEXT("NiagaraSystem"))          return TEXT("Niagara System");
	if (ClassName == TEXT("NiagaraEmitter"))         return TEXT("Niagara Emitter");
	if (ClassName == TEXT("LevelSequence"))          return TEXT("Level Sequence");
	if (ClassName == TEXT("DataTable"))              return TEXT("Data Table");
	if (ClassName == TEXT("BehaviorTree"))           return TEXT("Behavior Tree");
	if (ClassName == TEXT("BlackboardData"))         return TEXT("Blackboard");
	if (ClassName == TEXT("SoundCue"))               return TEXT("Sound Cue");
	if (ClassName == TEXT("MetaSoundSource"))        return TEXT("MetaSound");
	if (ClassName == TEXT("Texture2D"))              return TEXT("Texture");
	if (ClassName == TEXT("PhysicsAsset"))           return TEXT("Physics Asset");
	if (ClassName == TEXT("UserDefinedStruct"))      return TEXT("Struct");
	if (ClassName == TEXT("UserDefinedEnum"))        return TEXT("Enum");
	if (ClassName == TEXT("InputAction"))            return TEXT("Input Action");
	if (ClassName == TEXT("InputMappingContext"))    return TEXT("Input Mapping");

	if (EditorInstance != nullptr)
	{
		const FName TypeName = EditorInstance->GetEditingAssetTypeName();
		if (!TypeName.IsNone())
		{
			return TypeName.ToString();
		}
	}

	return ClassName;
}

bool UDiscordRPCEditorSubsystem::HandleTicker(float DeltaTime)
{
	RefreshPresence(false);
	return true;
}

void UDiscordRPCEditorSubsystem::HandleSettingsChanged(UObject* SettingsObject, FPropertyChangedEvent& PropertyChangedEvent)
{
	const UDiscordRPCSettings* Settings = GetDefault<UDiscordRPCSettings>();
	if (Settings == nullptr || !IPCClient.IsValid())
	{
		return;
	}

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UDiscordRPCSettings, PollIntervalSeconds))
	{
		RestartTicker(FMath::Clamp(Settings->PollIntervalSeconds, 1.0f, 30.0f));
	}

	if (!Settings->bEnableRichPresence)
	{
		IPCClient->ClearActivity();
		bHasSentInitialActivity = false;
		return;
	}

	IPCClient->Start(Settings->ApplicationId);
	RefreshPresence(true);
}

void UDiscordRPCEditorSubsystem::HandleBeginPIE(const bool bInIsSimulating)
{
	bIsInPIE = true;
	bIsSimulating = bInIsSimulating;
	RefreshPresence(false);
}

void UDiscordRPCEditorSubsystem::HandleEndPIE(const bool bInIsSimulating)
{
	bIsInPIE = false;
	bIsSimulating = false;
	RefreshPresence(false);
}

void UDiscordRPCEditorSubsystem::HandleMapOpened(const FString& Filename, bool bAsTemplate)
{
	RefreshPresence(false);
}

void UDiscordRPCEditorSubsystem::HandleAssetOpened(UObject* Asset, IAssetEditorInstance* EditorInstance)
{
	RefreshPresence(false);
}

void UDiscordRPCEditorSubsystem::HandleAssetClosed(UObject* Asset, IAssetEditorInstance* EditorInstance)
{
	RefreshPresence(false);
}

void UDiscordRPCEditorSubsystem::RestartTicker(float IntervalSeconds)
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UDiscordRPCEditorSubsystem::HandleTicker),
		IntervalSeconds
	);
}

void UDiscordRPCEditorSubsystem::RegisterConsoleCommands()
{
	ConsoleCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("UnrealEditorRPC.Status"),
		TEXT("Prints the current Discord Rich Presence connection status and active payload."),
		FConsoleCommandDelegate::CreateWeakLambda(this, [this]()
		{
			const UDiscordRPCSettings* Settings = GetDefault<UDiscordRPCSettings>();
			const FString Status = IPCClient.IsValid() ? IPCClient->GetStatusString() : TEXT("Client not initialized");
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("=== UnrealEditorRPC Status ==="));
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("Enabled: %s"), (Settings && Settings->bEnableRichPresence) ? TEXT("Yes") : TEXT("No"));
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("Connection: %s"), *Status);
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("Details: %s"), *LastActivity.Details);
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("State: %s"), *LastActivity.State);
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("LargeImage: %s (%s)"), *LastActivity.LargeImageKey, *LastActivity.LargeImageText);
		}),
		ECVF_Default
	));

	ConsoleCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("UnrealEditorRPC.Reconnect"),
		TEXT("Forces a reconnect to the local Discord client and refreshes Rich Presence."),
		FConsoleCommandDelegate::CreateWeakLambda(this, [this]()
		{
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("Manual reconnect requested."));
			Reconnect();
		}),
		ECVF_Default
	));
}

void UDiscordRPCEditorSubsystem::UnregisterConsoleCommands()
{
	for (IConsoleObject* Cmd : ConsoleCommands)
	{
		if (Cmd != nullptr)
		{
			IConsoleManager::Get().UnregisterConsoleObject(Cmd);
		}
	}
	ConsoleCommands.Empty();
}

void UDiscordRPCEditorSubsystem::RegisterStatusBarMenus()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (ToolMenus == nullptr)
	{
		return;
	}

	FToolMenuOwnerScoped OwnerScoped(this);
	UToolMenu* StatusBarMenu = ToolMenus->ExtendMenu(TEXT("LevelEditor.StatusBar.ToolBar"));
	if (StatusBarMenu == nullptr)
	{
		return;
	}

	FToolMenuSection& Section = StatusBarMenu->AddSection(
		TEXT("DiscordRPC"),
		FText::GetEmpty(),
		FToolMenuInsert(TEXT("SourceControl"), EToolMenuInsertType::Before)
	);

	TWeakObjectPtr<UDiscordRPCEditorSubsystem> WeakThis(this);

	TSharedRef<SWidget> ToggleWidget = SNew(SButton)
		.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
		.ContentPadding(FMargin(6.0f, 1.0f))
		.OnClicked_Lambda([WeakThis]() -> FReply
		{
			if (UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get())
			{
				StrongThis->ToggleRichPresence();
			}
			return FReply::Handled();
		})
		.ToolTipText_Lambda([WeakThis]() -> FText
		{
			const UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get();
			if (StrongThis == nullptr)
			{
				return FText::GetEmpty();
			}

			const FString StatusStr = StrongThis->GetConnectionStatusText();
			if (!StrongThis->IsRichPresenceEnabled())
			{
				return FText::Format(
					LOCTEXT("StatusBarTooltipOff", "Discord Rich Presence: {0}\n\nClick to turn ON"),
					FText::FromString(StatusStr)
				);
			}

			const FDiscordRPCActivity& Act = StrongThis->GetLastActivity();
			return FText::Format(
				LOCTEXT("StatusBarTooltipOn", "Discord Rich Presence: {0}\n{1}\n{2}\n\nClick to turn OFF"),
				FText::FromString(StatusStr),
				FText::FromString(Act.Details),
				FText::FromString(Act.State)
			);
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 5.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("\u25CF")))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity_Lambda([WeakThis]() -> FSlateColor
				{
					const UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get();
					if (StrongThis == nullptr || !StrongThis->IsRichPresenceEnabled())
					{
						return FSlateColor(FLinearColor(0.45f, 0.45f, 0.45f, 0.8f));
					}
					return StrongThis->IsConnectedToDiscord()
						? FStyleColors::AccentGreen
						: FStyleColors::AccentYellow;
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle("SmallFont"))
				.Text_Lambda([WeakThis]() -> FText
				{
					const UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get();
					if (StrongThis == nullptr || !StrongThis->IsRichPresenceEnabled())
					{
						return LOCTEXT("StatusBarLabelOff", "Discord RPC: Off");
					}
					return LOCTEXT("StatusBarLabelOn", "Discord RPC");
				})
				.ColorAndOpacity_Lambda([WeakThis]() -> FSlateColor
				{
					const UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get();
					if (StrongThis == nullptr || !StrongThis->IsRichPresenceEnabled())
					{
						return FStyleColors::ForegroundHover;
					}
					return FStyleColors::Foreground;
				})
			]
		];

	Section.AddEntry(FToolMenuEntry::InitWidget(
		TEXT("DiscordRPCToggleButton"),
		ToggleWidget,
		FText::GetEmpty(),
		/*bNoIndent=*/ true,
		/*bSearchable=*/ false,
		/*bNoPadding=*/ true
	));

	Section.AddEntry(FToolMenuEntry::InitComboButton(
		TEXT("DiscordRPCOptionsCombo"),
		FUIAction(),
		FNewToolMenuDelegate::CreateLambda([WeakThis](UToolMenu* SubMenu)
		{
			FToolMenuSection& OptionsSection = SubMenu->AddSection(TEXT("DiscordRPCOptions"), LOCTEXT("DiscordRPCOptionsHeader", "Unreal-RPC (by Rwyn)"));

			OptionsSection.AddMenuEntry(
				TEXT("ToggleDiscordRPC"),
				LOCTEXT("ToggleDiscordRPCLabel", "Enable Rich Presence"),
				LOCTEXT("ToggleDiscordRPCTooltip", "Toggle Discord Rich Presence on or off."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([WeakThis]()
					{
						if (UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get())
						{
							StrongThis->ToggleRichPresence();
						}
					}),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([WeakThis]() -> bool
					{
						const UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get();
						return StrongThis != nullptr && StrongThis->IsRichPresenceEnabled();
					})
				),
				EUserInterfaceActionType::ToggleButton
			);

			OptionsSection.AddMenuEntry(
				TEXT("ReconnectDiscordRPC"),
				LOCTEXT("ReconnectDiscordRPCLabel", "Reconnect to Discord"),
				LOCTEXT("ReconnectDiscordRPCTooltip", "Reconnect to the local Discord client and refresh Rich Presence."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([WeakThis]()
					{
						if (UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get())
						{
							StrongThis->Reconnect();
						}
					}),
					FCanExecuteAction::CreateLambda([WeakThis]() -> bool
					{
						const UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get();
						return StrongThis != nullptr && StrongThis->IsRichPresenceEnabled();
					})
				)
			);

			OptionsSection.AddSeparator(TEXT("DiscordRPCSettingsSep"));

			OptionsSection.AddMenuEntry(
				TEXT("OpenDiscordRPCSettings"),
				LOCTEXT("OpenDiscordRPCSettingsLabel", "Unreal-RPC Settings..."),
				LOCTEXT("OpenDiscordRPCSettingsTooltip", "Open Editor Preferences for Unreal-RPC."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([WeakThis]()
					{
						if (const UDiscordRPCEditorSubsystem* StrongThis = WeakThis.Get())
						{
							StrongThis->OpenSettings();
						}
					})
				)
			);

			OptionsSection.AddMenuEntry(
				TEXT("OpenUnrealRPCGitHub"),
				LOCTEXT("OpenUnrealRPCGitHubLabel", "GitHub Repository (rwynx/Unreal-RPC)"),
				LOCTEXT("OpenUnrealRPCGitHubTooltip", "Open the Unreal-RPC GitHub page in your browser."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([]()
					{
						FPlatformProcess::LaunchURL(TEXT("https://github.com/rwynx/Unreal-RPC"), nullptr, nullptr);
					})
				)
			);

			OptionsSection.AddMenuEntry(
				TEXT("OpenRwynWebsite"),
				LOCTEXT("OpenRwynWebsiteLabel", "rwyn.app"),
				LOCTEXT("OpenRwynWebsiteTooltip", "Visit rwyn.app in your browser."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([]()
					{
						FPlatformProcess::LaunchURL(TEXT("https://rwyn.app/apps.html"), nullptr, nullptr);
					})
				)
			);
		}),
		FText::GetEmpty(),
		LOCTEXT("DiscordRPCOptionsTooltip", "Discord Rich Presence options"),
		FSlateIcon(),
		/*bInSimpleComboBox=*/ true
	));
}

void UDiscordRPCEditorSubsystem::UnregisterStatusBarMenus()
{
	UToolMenus::UnRegisterStartupCallback(this);
	if (UToolMenus* ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->UnregisterOwner(this);
	}
}

#undef LOCTEXT_NAMESPACE
