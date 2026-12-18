// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

struct UNREALEDITORRPC_API FDiscordRPCActivity
{
	FString Details;
	FString State;
	int64 StartTimestamp = 0;
	FString LargeImageKey;
	FString LargeImageText;
	FString SmallImageKey;
	FString SmallImageText;

	bool operator==(const FDiscordRPCActivity& Other) const
	{
		return Details == Other.Details
			&& State == Other.State
			&& StartTimestamp == Other.StartTimestamp
			&& LargeImageKey == Other.LargeImageKey
			&& LargeImageText == Other.LargeImageText
			&& SmallImageKey == Other.SmallImageKey
			&& SmallImageText == Other.SmallImageText;
	}

	bool operator!=(const FDiscordRPCActivity& Other) const
	{
		return !(*this == Other);
	}
};
