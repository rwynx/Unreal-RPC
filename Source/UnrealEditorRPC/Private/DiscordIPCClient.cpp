// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

#include "DiscordIPCClient.h"
#include "UnrealEditorRPCModule.h"

#include "Dom/JsonObject.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "Misc/Guid.h"
#include "Misc/ScopeLock.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if PLATFORM_WINDOWS
	#include "Windows/AllowWindowsPlatformTypes.h"
	#include <windows.h>
	#include "Windows/HideWindowsPlatformTypes.h"
#elif PLATFORM_MAC || PLATFORM_LINUX
	#include <errno.h>
	#include <poll.h>
	#include <sys/socket.h>
	#include <sys/un.h>
	#include <unistd.h>
#endif

namespace DiscordIPCConstants
{
	constexpr int32 MaxPipeIndex = 10;
	constexpr uint32 MaxPayloadBytes = 1024 * 1024;
	constexpr double ReconnectDelaySeconds = 5.0;
	constexpr double MinActivityUpdateIntervalSeconds = 1.5;
	constexpr double HandshakeTimeoutSeconds = 3.0;
	constexpr uint32 LoopWaitMs = 250;
}

FDiscordIPCClient::FDiscordIPCClient()
	: StatusString(TEXT("Not started"))
{
}

FDiscordIPCClient::~FDiscordIPCClient()
{
	Shutdown();
}

void FDiscordIPCClient::Start(const FString& InClientId)
{
	if (WorkerThread != nullptr)
	{
		SetClientId(InClientId);
		return;
	}

	{
		FScopeLock Lock(&StateMutex);
		ClientId = InClientId.TrimStartAndEnd();
		bReconnectRequested = false;
	}

	bShouldStop.Store(false);
	bConnected.Store(false);
	SetStatusString(TEXT("Starting..."));

	WakeEvent = FPlatformProcess::GetSynchEventFromPool(false);
	WorkerThread = FRunnableThread::Create(this, TEXT("UnrealEditorRPC_IPC"), 0, TPri_BelowNormal);
}

void FDiscordIPCClient::Shutdown()
{
	if (WorkerThread != nullptr)
	{
		bShouldStop.Store(true);
		if (WakeEvent != nullptr)
		{
			WakeEvent->Trigger();
		}

		WorkerThread->WaitForCompletion();
		delete WorkerThread;
		WorkerThread = nullptr;
	}

	if (WakeEvent != nullptr)
	{
		FPlatformProcess::ReturnSynchEventToPool(WakeEvent);
		WakeEvent = nullptr;
	}

	bConnected.Store(false);
	SetStatusString(TEXT("Stopped"));
}

void FDiscordIPCClient::SetClientId(const FString& InClientId)
{
	const FString Trimmed = InClientId.TrimStartAndEnd();
	{
		FScopeLock Lock(&StateMutex);
		if (ClientId != Trimmed)
		{
			ClientId = Trimmed;
			bReconnectRequested = true;
		}
	}

	if (WakeEvent != nullptr)
	{
		WakeEvent->Trigger();
	}
}

void FDiscordIPCClient::SetActivity(const FDiscordRPCActivity& InActivity)
{
	{
		FScopeLock Lock(&StateMutex);
		PendingActivity = InActivity;
		bHasPendingActivity = true;
		bClearRequested = false;
	}

	if (WakeEvent != nullptr)
	{
		WakeEvent->Trigger();
	}
}

void FDiscordIPCClient::ClearActivity()
{
	{
		FScopeLock Lock(&StateMutex);
		bClearRequested = true;
		bHasPendingActivity = false;
	}

	if (WakeEvent != nullptr)
	{
		WakeEvent->Trigger();
	}
}

void FDiscordIPCClient::RequestReconnect()
{
	{
		FScopeLock Lock(&StateMutex);
		bReconnectRequested = true;
	}

	if (WakeEvent != nullptr)
	{
		WakeEvent->Trigger();
	}
}

FString FDiscordIPCClient::GetStatusString() const
{
	FScopeLock Lock(&StateMutex);
	return StatusString;
}

void FDiscordIPCClient::SetStatusString(const FString& NewStatus)
{
	FScopeLock Lock(&StateMutex);
	StatusString = NewStatus;
}

void FDiscordIPCClient::Stop()
{
	bShouldStop.Store(true);
	if (WakeEvent != nullptr)
	{
		WakeEvent->Trigger();
	}
}

uint32 FDiscordIPCClient::Run()
{
	double LastConnectAttemptTime = -DiscordIPCConstants::ReconnectDelaySeconds;
	double LastActivitySendTime = -DiscordIPCConstants::MinActivityUpdateIntervalSeconds;
	FDiscordRPCActivity LastSentActivity;
	bool bHasSentActivity = false;

	while (!bShouldStop.Load())
	{
		FString CurrentClientId;
		bool bShouldReconnect = false;
		{
			FScopeLock Lock(&StateMutex);
			CurrentClientId = ClientId;
			bShouldReconnect = bReconnectRequested;
			bReconnectRequested = false;
		}

		if (bShouldReconnect && IsPipeOpen())
		{
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("Reconnecting Discord IPC client..."));
			SendClearActivityPayload();
			WriteFrame(EOpcode::Close, TEXT("{}"));
			ClosePipe();
			bConnected.Store(false);
			bHasSentActivity = false;
			LastConnectAttemptTime = -DiscordIPCConstants::ReconnectDelaySeconds;
		}

		if (CurrentClientId.IsEmpty())
		{
			if (IsPipeOpen())
			{
				SendClearActivityPayload();
				WriteFrame(EOpcode::Close, TEXT("{}"));
				ClosePipe();
				bConnected.Store(false);
				bHasSentActivity = false;
			}
			SetStatusString(TEXT("Waiting for Discord Application ID (set it in Editor Preferences -> Plugins -> Discord Rich Presence)"));
			if (WakeEvent != nullptr)
			{
				WakeEvent->Wait(DiscordIPCConstants::LoopWaitMs);
			}
			continue;
		}

		const double Now = FPlatformTime::Seconds();

		if (!bConnected.Load())
		{
			if ((Now - LastConnectAttemptTime) >= DiscordIPCConstants::ReconnectDelaySeconds)
			{
				LastConnectAttemptTime = Now;
				if (ConnectAndHandshake(CurrentClientId))
				{
					bConnected.Store(true);
					bHasSentActivity = false;
					SetStatusString(TEXT("Connected to Discord"));
					UE_LOG(LogUnrealEditorRPC, Log, TEXT("Connected to local Discord IPC client."));

					FScopeLock Lock(&StateMutex);
					if (!bClearRequested && !PendingActivity.Details.IsEmpty())
					{
						bHasPendingActivity = true;
					}
				}
				else
				{
					ClosePipe();
					SetStatusString(TEXT("Discord not detected (retrying automatically)"));
				}
			}

			if (!bConnected.Load())
			{
				if (WakeEvent != nullptr)
				{
					WakeEvent->Wait(DiscordIPCConstants::LoopWaitMs);
				}
				continue;
			}
		}

		DrainIncomingFrames();
		if (!bConnected.Load())
		{
			bHasSentActivity = false;
			LastConnectAttemptTime = FPlatformTime::Seconds();
			continue;
		}

		bool bDoClear = false;
		bool bDoSend = false;
		FDiscordRPCActivity ActivityToSend;

		{
			FScopeLock Lock(&StateMutex);
			if (bClearRequested)
			{
				bDoClear = true;
				bClearRequested = false;
			}
			else if (bHasPendingActivity && (FPlatformTime::Seconds() - LastActivitySendTime) >= DiscordIPCConstants::MinActivityUpdateIntervalSeconds)
			{
				ActivityToSend = PendingActivity;
				bDoSend = (!bHasSentActivity || ActivityToSend != LastSentActivity);
				bHasPendingActivity = false;
			}
		}

		if (bDoClear)
		{
			if (SendClearActivityPayload())
			{
				bHasSentActivity = false;
				LastActivitySendTime = FPlatformTime::Seconds();
			}
			else
			{
				UE_LOG(LogUnrealEditorRPC, Verbose, TEXT("Discord IPC pipe closed while clearing activity."));
				ClosePipe();
				bConnected.Store(false);
				bHasSentActivity = false;
				SetStatusString(TEXT("Disconnected from Discord (retrying)"));
			}
		}
		else if (bDoSend)
		{
			if (SendActivityPayload(ActivityToSend))
			{
				LastSentActivity = ActivityToSend;
				bHasSentActivity = true;
				LastActivitySendTime = FPlatformTime::Seconds();
			}
			else
			{
				UE_LOG(LogUnrealEditorRPC, Verbose, TEXT("Discord IPC pipe closed while sending activity."));
				ClosePipe();
				bConnected.Store(false);
				bHasSentActivity = false;
				SetStatusString(TEXT("Disconnected from Discord (retrying)"));
			}
		}

		if (WakeEvent != nullptr)
		{
			WakeEvent->Wait(DiscordIPCConstants::LoopWaitMs);
		}
	}

	if (bConnected.Load() && IsPipeOpen())
	{
		SendClearActivityPayload();
		WriteFrame(EOpcode::Close, TEXT("{}"));
	}
	ClosePipe();
	bConnected.Store(false);

	return 0;
}

bool FDiscordIPCClient::ConnectAndHandshake(const FString& InClientId)
{
	if (!OpenPipe())
	{
		return false;
	}

	TSharedRef<FJsonObject> HandshakeObj = MakeShared<FJsonObject>();
	HandshakeObj->SetNumberField(TEXT("v"), 1);
	HandshakeObj->SetStringField(TEXT("client_id"), InClientId);

	FString HandshakeJson;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&HandshakeJson);
	FJsonSerializer::Serialize(HandshakeObj, Writer);

	if (!WriteFrame(EOpcode::Handshake, HandshakeJson))
	{
		UE_LOG(LogUnrealEditorRPC, Verbose, TEXT("Failed to write Discord IPC handshake."));
		return false;
	}

	const double Deadline = FPlatformTime::Seconds() + DiscordIPCConstants::HandshakeTimeoutSeconds;
	while (!bShouldStop.Load() && FPlatformTime::Seconds() < Deadline)
	{
		EOpcode Opcode = EOpcode::Close;
		FString ResponseJson;
		bool bHasData = false;

		if (!ReadFrameNonBlocking(Opcode, ResponseJson, bHasData))
		{
			return false;
		}

		if (bHasData)
		{
			if (Opcode == EOpcode::Close)
			{
				UE_LOG(LogUnrealEditorRPC, Warning, TEXT("Discord rejected handshake (check Application ID): %s"), *ResponseJson);
				SetStatusString(TEXT("Discord rejected handshake - verify Application ID"));
				return false;
			}

			if (Opcode == EOpcode::Frame)
			{
				TSharedPtr<FJsonObject> RespObj;
				TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseJson);
				if (FJsonSerializer::Deserialize(Reader, RespObj) && RespObj.IsValid())
				{
					FString EventName;
					if (RespObj->TryGetStringField(TEXT("evt"), EventName) && EventName == TEXT("READY"))
					{
						return true;
					}
					if (EventName == TEXT("ERROR"))
					{
						UE_LOG(LogUnrealEditorRPC, Warning, TEXT("Discord IPC error during handshake: %s"), *ResponseJson);
						return false;
					}
				}
				return true;
			}
		}

		FPlatformProcess::Sleep(0.05f);
	}

	UE_LOG(LogUnrealEditorRPC, Verbose, TEXT("Timed out waiting for Discord IPC handshake response."));
	return false;
}

void FDiscordIPCClient::DrainIncomingFrames()
{
	for (int32 MaxReads = 0; MaxReads < 8 && bConnected.Load() && !bShouldStop.Load(); ++MaxReads)
	{
		EOpcode Opcode = EOpcode::Frame;
		FString Payload;
		bool bHasData = false;

		if (!ReadFrameNonBlocking(Opcode, Payload, bHasData))
		{
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("Disconnected from local Discord client."));
			ClosePipe();
			bConnected.Store(false);
			SetStatusString(TEXT("Disconnected from Discord (retrying)"));
			return;
		}

		if (!bHasData)
		{
			return;
		}

		if (Opcode == EOpcode::Ping)
		{
			WriteFrame(EOpcode::Pong, Payload);
		}
		else if (Opcode == EOpcode::Close)
		{
			UE_LOG(LogUnrealEditorRPC, Log, TEXT("Discord requested IPC close: %s"), *Payload);
			ClosePipe();
			bConnected.Store(false);
			SetStatusString(TEXT("Discord closed connection (retrying)"));
			return;
		}
		else if (Opcode == EOpcode::Frame)
		{
			UE_LOG(LogUnrealEditorRPC, VeryVerbose, TEXT("Discord IPC frame: %s"), *Payload);
		}
	}
}

bool FDiscordIPCClient::SendActivityPayload(const FDiscordRPCActivity& Activity)
{
	TSharedRef<FJsonObject> ActivityObj = MakeShared<FJsonObject>();

	const FString CleanDetails = SanitizeField(Activity.Details, 128);
	if (!CleanDetails.IsEmpty())
	{
		ActivityObj->SetStringField(TEXT("details"), CleanDetails);
	}

	const FString CleanState = SanitizeField(Activity.State, 128);
	if (!CleanState.IsEmpty())
	{
		ActivityObj->SetStringField(TEXT("state"), CleanState);
	}

	if (Activity.StartTimestamp > 0)
	{
		TSharedRef<FJsonObject> TimestampsObj = MakeShared<FJsonObject>();
		TimestampsObj->SetNumberField(TEXT("start"), static_cast<double>(Activity.StartTimestamp));
		ActivityObj->SetObjectField(TEXT("timestamps"), TimestampsObj);
	}

	const FString LargeImg = Activity.LargeImageKey.TrimStartAndEnd();
	const FString LargeTxt = SanitizeField(Activity.LargeImageText, 128);
	const FString SmallImg = Activity.SmallImageKey.TrimStartAndEnd();
	const FString SmallTxt = SanitizeField(Activity.SmallImageText, 128);

	if (!LargeImg.IsEmpty() || !LargeTxt.IsEmpty() || !SmallImg.IsEmpty() || !SmallTxt.IsEmpty())
	{
		TSharedRef<FJsonObject> AssetsObj = MakeShared<FJsonObject>();
		if (!LargeImg.IsEmpty())
		{
			AssetsObj->SetStringField(TEXT("large_image"), LargeImg);
		}
		if (!LargeTxt.IsEmpty())
		{
			AssetsObj->SetStringField(TEXT("large_text"), LargeTxt);
		}
		if (!SmallImg.IsEmpty())
		{
			AssetsObj->SetStringField(TEXT("small_image"), SmallImg);
		}
		if (!SmallTxt.IsEmpty())
		{
			AssetsObj->SetStringField(TEXT("small_text"), SmallTxt);
		}
		ActivityObj->SetObjectField(TEXT("assets"), AssetsObj);
	}

	TSharedRef<FJsonObject> ArgsObj = MakeShared<FJsonObject>();
	ArgsObj->SetNumberField(TEXT("pid"), static_cast<double>(FPlatformProcess::GetCurrentProcessId()));
	ArgsObj->SetObjectField(TEXT("activity"), ActivityObj);

	TSharedRef<FJsonObject> RootObj = MakeShared<FJsonObject>();
	RootObj->SetStringField(TEXT("cmd"), TEXT("SET_ACTIVITY"));
	RootObj->SetObjectField(TEXT("args"), ArgsObj);
	RootObj->SetStringField(TEXT("nonce"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower));

	FString PayloadJson;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&PayloadJson);
	FJsonSerializer::Serialize(RootObj, Writer);

	UE_LOG(LogUnrealEditorRPC, Verbose, TEXT("Sending Discord activity: %s"), *PayloadJson);
	return WriteFrame(EOpcode::Frame, PayloadJson);
}

bool FDiscordIPCClient::SendClearActivityPayload()
{
	TSharedRef<FJsonObject> ArgsObj = MakeShared<FJsonObject>();
	ArgsObj->SetNumberField(TEXT("pid"), static_cast<double>(FPlatformProcess::GetCurrentProcessId()));
	ArgsObj->SetField(TEXT("activity"), MakeShared<FJsonValueNull>());

	TSharedRef<FJsonObject> RootObj = MakeShared<FJsonObject>();
	RootObj->SetStringField(TEXT("cmd"), TEXT("SET_ACTIVITY"));
	RootObj->SetObjectField(TEXT("args"), ArgsObj);
	RootObj->SetStringField(TEXT("nonce"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower));

	FString PayloadJson;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&PayloadJson);
	FJsonSerializer::Serialize(RootObj, Writer);

	return WriteFrame(EOpcode::Frame, PayloadJson);
}

FString FDiscordIPCClient::SanitizeField(const FString& Input, int32 MaxLength)
{
	FString Result = Input.TrimStartAndEnd();
	if (Result.IsEmpty())
	{
		return FString();
	}

	if (Result.Len() > MaxLength)
	{
		Result = Result.Left(FMath::Max(0, MaxLength - 3)) + TEXT("...");
	}

	if (Result.Len() == 1)
	{
		Result.AppendChar(TEXT(' '));
	}

	return Result;
}

bool FDiscordIPCClient::WriteFrame(EOpcode Opcode, const FString& JsonPayload)
{
	if (!IsPipeOpen())
	{
		return false;
	}

	FTCHARToUTF8 Utf8Payload(*JsonPayload);
	const uint32 PayloadLen = static_cast<uint32>(Utf8Payload.Length());

	struct FFrameHeader
	{
		uint32 Opcode;
		uint32 Length;
	};

	static_assert(sizeof(FFrameHeader) == 8, "Discord IPC header must be 8 bytes.");

	FFrameHeader Header;
	Header.Opcode = static_cast<uint32>(Opcode);
	Header.Length = PayloadLen;

	if (!WriteExactBytes(&Header, sizeof(Header)))
	{
		return false;
	}

	if (PayloadLen > 0 && !WriteExactBytes(Utf8Payload.Get(), PayloadLen))
	{
		return false;
	}

	return true;
}

bool FDiscordIPCClient::ReadFrameNonBlocking(EOpcode& OutOpcode, FString& OutJsonPayload, bool& bOutHasData)
{
	bOutHasData = false;
	OutJsonPayload.Reset();

	if (!IsPipeOpen())
	{
		return false;
	}

	uint32 BytesAvailable = 0;
	if (!HasAvailableBytes(BytesAvailable))
	{
		return false;
	}

	if (BytesAvailable < 8)
	{
		return true;
	}

	struct FFrameHeader
	{
		uint32 Opcode;
		uint32 Length;
	};

	FFrameHeader Header = {};
	if (!ReadExactBytes(&Header, sizeof(Header), 1.0))
	{
		return false;
	}

	if (Header.Length > DiscordIPCConstants::MaxPayloadBytes)
	{
		UE_LOG(LogUnrealEditorRPC, Warning, TEXT("Discord IPC received oversized frame (%u bytes)."), Header.Length);
		return false;
	}

	TArray<uint8> PayloadBytes;
	PayloadBytes.SetNumUninitialized(Header.Length + 1);
	if (Header.Length > 0)
	{
		if (!ReadExactBytes(PayloadBytes.GetData(), Header.Length, 2.0))
		{
			return false;
		}
	}
	PayloadBytes[Header.Length] = 0;

	OutOpcode = static_cast<EOpcode>(Header.Opcode);
	OutJsonPayload = FString(UTF8_TO_TCHAR(reinterpret_cast<const char*>(PayloadBytes.GetData())));
	bOutHasData = true;
	return true;
}

#if PLATFORM_WINDOWS

bool FDiscordIPCClient::OpenPipe()
{
	ClosePipe();

	for (int32 PipeIndex = 0; PipeIndex < DiscordIPCConstants::MaxPipeIndex; ++PipeIndex)
	{
		const FString PipePath = FString::Printf(TEXT("\\\\.\\pipe\\discord-ipc-%d"), PipeIndex);
		HANDLE Handle = ::CreateFileW(
			*PipePath,
			GENERIC_READ | GENERIC_WRITE,
			0,
			nullptr,
			OPEN_EXISTING,
			0,
			nullptr
		);

		if (Handle != INVALID_HANDLE_VALUE)
		{
			PipeHandle = static_cast<void*>(Handle);
			UE_LOG(LogUnrealEditorRPC, Verbose, TEXT("Opened Discord IPC pipe: %s"), *PipePath);
			return true;
		}
	}

	return false;
}

void FDiscordIPCClient::ClosePipe()
{
	if (PipeHandle != nullptr)
	{
		::CloseHandle(static_cast<HANDLE>(PipeHandle));
		PipeHandle = nullptr;
	}
}

bool FDiscordIPCClient::IsPipeOpen() const
{
	return PipeHandle != nullptr;
}

bool FDiscordIPCClient::HasAvailableBytes(uint32& OutBytesAvailable)
{
	OutBytesAvailable = 0;
	if (PipeHandle == nullptr)
	{
		return false;
	}

	DWORD Avail = 0;
	if (!::PeekNamedPipe(static_cast<HANDLE>(PipeHandle), nullptr, 0, nullptr, &Avail, nullptr))
	{
		return false;
	}

	OutBytesAvailable = static_cast<uint32>(Avail);
	return true;
}

bool FDiscordIPCClient::WriteExactBytes(const void* Buffer, uint32 ByteCount)
{
	if (PipeHandle == nullptr)
	{
		return false;
	}

	const uint8* Ptr = static_cast<const uint8*>(Buffer);
	uint32 Remaining = ByteCount;

	while (Remaining > 0)
	{
		DWORD Written = 0;
		if (!::WriteFile(static_cast<HANDLE>(PipeHandle), Ptr, Remaining, &Written, nullptr))
		{
			return false;
		}
		if (Written == 0)
		{
			return false;
		}
		Ptr += Written;
		Remaining -= Written;
	}

	return true;
}

bool FDiscordIPCClient::ReadExactBytes(void* Buffer, uint32 ByteCount, double TimeoutSeconds)
{
	if (PipeHandle == nullptr)
	{
		return false;
	}

	uint8* Ptr = static_cast<uint8*>(Buffer);
	uint32 Remaining = ByteCount;
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;

	while (Remaining > 0 && !bShouldStop.Load())
	{
		uint32 Avail = 0;
		if (!HasAvailableBytes(Avail))
		{
			return false;
		}

		if (Avail == 0)
		{
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return false;
			}
			FPlatformProcess::Sleep(0.01f);
			continue;
		}

		const DWORD ToRead = FMath::Min<DWORD>(Remaining, Avail);
		DWORD ReadNow = 0;
		if (!::ReadFile(static_cast<HANDLE>(PipeHandle), Ptr, ToRead, &ReadNow, nullptr))
		{
			return false;
		}
		if (ReadNow == 0)
		{
			return false;
		}

		Ptr += ReadNow;
		Remaining -= ReadNow;
	}

	return Remaining == 0;
}

#elif PLATFORM_MAC || PLATFORM_LINUX

bool FDiscordIPCClient::OpenPipe()
{
	ClosePipe();

	TArray<FString> BaseDirs;
	auto AddEnvDir = [&BaseDirs](const TCHAR* EnvVar)
	{
		FString Val = FPlatformMisc::GetEnvironmentVariable(EnvVar);
		if (!Val.IsEmpty())
		{
			BaseDirs.AddUnique(Val);
		}
	};

	AddEnvDir(TEXT("XDG_RUNTIME_DIR"));
	AddEnvDir(TEXT("TMPDIR"));
	AddEnvDir(TEXT("TMP"));
	AddEnvDir(TEXT("TEMP"));
	BaseDirs.AddUnique(TEXT("/tmp"));

	TArray<FString> CandidateSubDirs = {
		TEXT(""),
		TEXT("app/com.discordapp.Discord"),
		TEXT("snap.discord"),
	};

	for (const FString& BaseDir : BaseDirs)
	{
		for (const FString& SubDir : CandidateSubDirs)
		{
			for (int32 PipeIndex = 0; PipeIndex < DiscordIPCConstants::MaxPipeIndex; ++PipeIndex)
			{
				const FString SocketPath = SubDir.IsEmpty()
					? FPaths::Combine(BaseDir, FString::Printf(TEXT("discord-ipc-%d"), PipeIndex))
					: FPaths::Combine(BaseDir, SubDir, FString::Printf(TEXT("discord-ipc-%d"), PipeIndex));

				const int32 Fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
				if (Fd < 0)
				{
					continue;
				}

				struct sockaddr_un Addr = {};
				Addr.sun_family = AF_UNIX;
				FTCHARToUTF8 PathUtf8(*SocketPath);
				if (static_cast<size_t>(PathUtf8.Length()) >= sizeof(Addr.sun_path))
				{
					::close(Fd);
					continue;
				}

				FMemory::Memcpy(Addr.sun_path, PathUtf8.Get(), PathUtf8.Length() + 1);
				if (::connect(Fd, reinterpret_cast<struct sockaddr*>(&Addr), sizeof(Addr)) == 0)
				{
					SocketFd = Fd;
					UE_LOG(LogUnrealEditorRPC, Verbose, TEXT("Opened Discord IPC socket: %s"), *SocketPath);
					return true;
				}

				::close(Fd);
			}
		}
	}

	return false;
}

void FDiscordIPCClient::ClosePipe()
{
	if (SocketFd >= 0)
	{
		::close(SocketFd);
		SocketFd = -1;
	}
}

bool FDiscordIPCClient::IsPipeOpen() const
{
	return SocketFd >= 0;
}

bool FDiscordIPCClient::HasAvailableBytes(uint32& OutBytesAvailable)
{
	OutBytesAvailable = 0;
	if (SocketFd < 0)
	{
		return false;
	}

	struct pollfd PollFd = {};
	PollFd.fd = SocketFd;
	PollFd.events = POLLIN;
	const int32 Res = ::poll(&PollFd, 1, 0);
	if (Res < 0)
	{
		return false;
	}
	if (PollFd.revents & (POLLERR | POLLHUP | POLLNVAL))
	{
		return false;
	}
	if (Res > 0 && (PollFd.revents & POLLIN))
	{
		OutBytesAvailable = 8;
	}
	return true;
}

bool FDiscordIPCClient::WriteExactBytes(const void* Buffer, uint32 ByteCount)
{
	if (SocketFd < 0)
	{
		return false;
	}

	const uint8* Ptr = static_cast<const uint8*>(Buffer);
	uint32 Remaining = ByteCount;
	while (Remaining > 0)
	{
		const ssize_t Written = ::send(SocketFd, Ptr, Remaining, 0);
		if (Written <= 0)
		{
			return false;
		}
		Ptr += Written;
		Remaining -= static_cast<uint32>(Written);
	}
	return true;
}

bool FDiscordIPCClient::ReadExactBytes(void* Buffer, uint32 ByteCount, double TimeoutSeconds)
{
	if (SocketFd < 0)
	{
		return false;
	}

	uint8* Ptr = static_cast<uint8*>(Buffer);
	uint32 Remaining = ByteCount;
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;

	while (Remaining > 0 && !bShouldStop.Load())
	{
		const double RemainingTime = Deadline - FPlatformTime::Seconds();
		if (RemainingTime <= 0.0)
		{
			return false;
		}

		struct pollfd PollFd = {};
		PollFd.fd = SocketFd;
		PollFd.events = POLLIN;
		const int32 Res = ::poll(&PollFd, 1, FMath::Clamp(static_cast<int32>(RemainingTime * 1000.0), 1, 50));
		if (Res < 0)
		{
			return false;
		}
		if (Res == 0)
		{
			continue;
		}
		if (PollFd.revents & (POLLERR | POLLHUP | POLLNVAL))
		{
			return false;
		}

		const ssize_t ReadNow = ::recv(SocketFd, Ptr, Remaining, 0);
		if (ReadNow <= 0)
		{
			return false;
		}
		Ptr += ReadNow;
		Remaining -= static_cast<uint32>(ReadNow);
	}

	return Remaining == 0;
}

#else

bool FDiscordIPCClient::OpenPipe() { return false; }
void FDiscordIPCClient::ClosePipe() {}
bool FDiscordIPCClient::IsPipeOpen() const { return false; }
bool FDiscordIPCClient::HasAvailableBytes(uint32& OutBytesAvailable) { OutBytesAvailable = 0; return false; }
bool FDiscordIPCClient::WriteExactBytes(const void* Buffer, uint32 ByteCount) { return false; }
bool FDiscordIPCClient::ReadExactBytes(void* Buffer, uint32 ByteCount, double TimeoutSeconds) { return false; }

#endif
