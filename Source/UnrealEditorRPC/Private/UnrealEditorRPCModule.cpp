// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

#include "UnrealEditorRPCModule.h"

DEFINE_LOG_CATEGORY(LogUnrealEditorRPC);

void FUnrealEditorRPCModule::StartupModule()
{
	UE_LOG(LogUnrealEditorRPC, Log, TEXT("UnrealEditorRPC module started."));
}

void FUnrealEditorRPCModule::ShutdownModule()
{
	UE_LOG(LogUnrealEditorRPC, Log, TEXT("UnrealEditorRPC module shut down."));
}

IMPLEMENT_MODULE(FUnrealEditorRPCModule, UnrealEditorRPC)
