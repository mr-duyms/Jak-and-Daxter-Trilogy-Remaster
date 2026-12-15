#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "JakBridgeShared.h"
#include "JakBridgeSubsystem.generated.h"

class APlayerController;

UENUM(BlueprintType)
enum class EJakGameId : uint8
{
	None = 0 UMETA(Hidden),
	Jak1 = 1,
	Jak2 = 2,
	Jak3 = 3,
};

/**
 * Manages the headless OpenGOAL (gk.exe --ue-bridge) child process, Windows Shared Memory mapping,
 * lock-free triple-buffered 60Hz state snapshots, and UE5 -> OpenGOAL controller/keyboard injection.
 */
UCLASS()
class JAKBRIDGE_API UJakBridgeSubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return bBridgeActive; }
	virtual bool IsTickableInEditor() const override { return false; }

	/** Starts/attaches gk.exe --ue-bridge for the specified trilogy entry. */
	UFUNCTION(BlueprintCallable, Category = "JakBridge")
	bool StartBridgeForGame(EJakGameId InGame, const FString& StartLevel = TEXT(""));

	/** Starts/attaches gk.exe --ue-bridge and opens shared memory. Safe to call multiple times. */
	UFUNCTION(BlueprintCallable, Category = "JakBridge")
	bool StartBridge(const FString& StartLevel = TEXT("village1"));

	UFUNCTION(BlueprintCallable, Category = "JakBridge")
	void StopBridge();

	EJakGameId GetActiveGameId() const { return ActiveGameId; }
	static FString GetGameCliName(EJakGameId Game);

	bool IsBridgeConnected() const { return bBridgeActive && ShmPtr != nullptr && ShmPtr->gk_ready != 0; }
	bool HasValidFrame() const { return bHasCurrFrame; }
	bool HasPreviousFrame() const { return bHasPrevFrame; }
	bool IsSimAdvancing() const;

	const JakBridgeFrameSlot& GetCurrentFrame() const { return CurrFrame; }
	const JakBridgeFrameSlot& GetPreviousFrame() const { return PrevFrame; }
	float GetInterpolationAlpha() const { return InterpAlpha; }
	double GetOpenGoalHz() const { return MeasuredOpenGoalHz; }
	uint32 GetDroppedOrRepeatedFrames() const { return RepeatedFrameCount; }

	void SetMenuPaused(bool bPaused);
	bool IsMenuPaused() const { return bMenuPaused; }
	void SendSetTimeOfDay(float Hour, bool bLock = true);
	void SendTeleportMeters(float X, float Y, float Z);
	void SendDevRefillAndOrbs();
	void SendContinueWarp(const FString& ContinueName);
	void RestartBridge();
	void PulseOpenGoalStart();
	void SetFovOffsetDeg(float InOffsetDeg) { FovOffsetDeg = InOffsetDeg; }
	float GetFovOffsetDeg() const { return FovOffsetDeg; }

	void SetSyntheticInputOverride(bool bEnable, uint16 InButtons = 0, uint8 InLX = 127, uint8 InLY = 127, uint8 InRX = 127, uint8 InRY = 127);

	void SetDevModeEnabled(bool bEnable) { bDevModeEnabled = bEnable; }
	bool IsDevModeEnabled() const { return bDevModeEnabled; }

	void SetAmbientLauncherMode(bool bEnable) { bAmbientLauncherMode = bEnable; }
	bool IsAmbientLauncherMode() const { return bAmbientLauncherMode; }

private:
	bool OpenOrCreateSharedMemory();
	bool LaunchOpenGoalProcess(const FString& StartLevel);
	void CloseSharedMemory();

	void PollAndWriteInput(float DeltaTime);
	bool ReadLatestSlotLockFree();

	void* ShmHandle = nullptr;
	void* FrameEventHandle = nullptr;
	JakBridgeSharedMemory* ShmPtr = nullptr;

	FProcHandle GkProcHandle;
	bool bWeSpawnedGk = false;
	bool bBridgeActive = false;
	EJakGameId ActiveGameId = EJakGameId::Jak1;
	FString LastStartLevel = TEXT("village1");
	int32 GkRestartCount = 0;
	double LastRestartAttemptTime = 0.0;

	JakBridgeFrameSlot CurrFrame{};
	JakBridgeFrameSlot PrevFrame{};
	bool bHasCurrFrame = false;
	bool bHasPrevFrame = false;

	double LastNewFrameWallTime = 0.0;
	double MeasuredOpenGoalHz = 60.0;
	uint64 LastHzSampleSeq = 0;
	double LastHzSampleTime = 0.0;
	uint32 RepeatedFrameCount = 0;
	float InterpAlpha = 1.0f;

	double MouseLookAccumX = 0.0;
	double MouseLookAccumY = 0.0;
	double SmoothedUEDeltaTime = 1.0 / 60.0;

	bool bUseSyntheticInput = false;
	bool bMenuPaused = false;
	bool bDevModeEnabled = false;
	bool bAmbientLauncherMode = false;
	double MenuCloseCooldownUntil = 0.0;
	float FovOffsetDeg = 0.0f;
	int32 PulseStartFrames = 0;
	uint16 SynthButtons = 0;
	uint8 SynthLX = 127;
	uint8 SynthLY = 127;
	uint8 SynthRX = 127;
	uint8 SynthRY = 127;
};
