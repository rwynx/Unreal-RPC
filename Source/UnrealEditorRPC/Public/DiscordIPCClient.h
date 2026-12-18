// Copyright (c) 2026 Rwyn (rwyn.app) - Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"
#include "HAL/ThreadSafeBool.h"
#include "DiscordRPCTypes.h"

class FRunnableThread;
class FEvent;

class UNREALEDITORRPC_API FDiscordIPCClient : public FRunnable
{
public:
	FDiscordIPCClient();
	virtual ~FDiscordIPCClient() override;

	FDiscordIPCClient(const FDiscordIPCClient&) = delete;
	FDiscordIPCClient& operator=(const FDiscordIPCClient&) = delete;

	void Start(const FString& InClientId);
	void Shutdown();
	void SetClientId(const FString& InClientId);
	void SetActivity(const FDiscordRPCActivity& InActivity);
	void ClearActivity();
	void RequestReconnect();

	bool IsConnected() const { return bConnected.Load(); }
	FString GetStatusString() const;

	virtual uint32 Run() override;
	virtual void Stop() override;

private:
	enum class EOpcode : uint32
	{
		Handshake = 0,
		Frame = 1,
		Close = 2,
		Ping = 3,
		Pong = 4,
	};

	bool ConnectAndHandshake(const FString& InClientId);
	bool OpenPipe();
	void ClosePipe();
	bool IsPipeOpen() const;

	bool WriteFrame(EOpcode Opcode, const FString& JsonPayload);
	bool ReadFrameNonBlocking(EOpcode& OutOpcode, FString& OutJsonPayload, bool& bOutHasData);
	bool ReadExactBytes(void* Buffer, uint32 ByteCount, double TimeoutSeconds);
	bool WriteExactBytes(const void* Buffer, uint32 ByteCount);
	bool HasAvailableBytes(uint32& OutBytesAvailable);

	bool SendActivityPayload(const FDiscordRPCActivity& Activity);
	bool SendClearActivityPayload();
	void DrainIncomingFrames();

	static FString SanitizeField(const FString& Input, int32 MaxLength = 128);
	void SetStatusString(const FString& NewStatus);

private:
	FRunnableThread* WorkerThread = nullptr;
	FEvent* WakeEvent = nullptr;

	TAtomic<bool> bShouldStop{ false };
	TAtomic<bool> bConnected{ false };

	mutable FCriticalSection StateMutex;
	FString ClientId;
	FDiscordRPCActivity PendingActivity;
	bool bHasPendingActivity = false;
	bool bClearRequested = false;
	bool bReconnectRequested = false;
	FString StatusString;

#if PLATFORM_WINDOWS
	void* PipeHandle = nullptr;
#else
	int32 SocketFd = -1;
#endif
};
