// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

#include "DiscordRPCSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DiscordRPCSettings)

UDiscordRPCSettings::UDiscordRPCSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("DiscordRichPresence");
}

FName UDiscordRPCSettings::GetContainerName() const
{
	return TEXT("Editor");
}

FName UDiscordRPCSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

FName UDiscordRPCSettings::GetSectionName() const
{
	return TEXT("DiscordRichPresence");
}

#if WITH_EDITOR
FText UDiscordRPCSettings::GetSectionText() const
{
	return NSLOCTEXT("UnrealEditorRPC", "SettingsSectionText", "Discord - Unreal RPC");
}

FText UDiscordRPCSettings::GetSectionDescription() const
{
	return NSLOCTEXT("UnrealEditorRPC", "SettingsSectionDesc", "Native Discord Rich Presence - github.com/rwynx/Unreal-RPC");
}
#endif
