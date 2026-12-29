#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "JakBridgeShared.h"
#include "JakBridgeSubsystem.generated.h"

class APlayerController;
class UTexture2D;
struct FJakLobbySceneData;

struct FJakLobbyMusicData
{
	uint32 SampleRate = 48000;
	uint16 NumChannels = 2;
	TArray<uint8> PcmBytes;
	bool IsValid() const { return SampleRate > 0 && NumChannels > 0 && PcmBytes.Num() > 0; }
};

UENUM(BlueprintType)
enum class EJakGameId : uint8
{
	None = 0 UMETA(Hidden),
	Jak1 = 1,
	Jak2 = 2,
	Jak3 = 3,
	JakX = 4,
};

UENUM(BlueprintType)
enum class EJakLaunchMode : uint8
{
	Continue = 0,
	NewGameCutscenes = 1,
	OriginalTitle = 2,
	FastSandbox = 3,
};

struct FJakTrilogyCampaignState
{
	EJakGameId LastGame = EJakGameId::Jak1;
	FString LastCheckpoints[4] = { TEXT("village1-hut"), TEXT("vinroom-start"), TEXT("wascitya-start"), TEXT("menu2-start") };
	TArray<FString> UnlockedDestinations;
	bool bHasSavedProgress = false;
	FString LastUpdatedIso;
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
	virtual bool IsTickable() const override { return bBridgeActive || bIsolatedLobbyActive; }
	virtual bool IsTickableInEditor() const override { return false; }

	/** Starts/attaches gk.exe --ue-bridge for the specified trilogy entry. */
	UFUNCTION(BlueprintCallable, Category = "JakBridge")
	bool StartBridgeForGame(EJakGameId InGame, const FString& StartLevel = TEXT(""));

	/** Switches the live ambient lobby world (Sandover Village / Haven City Port / Spargus City / Kras City Garage). */
	UFUNCTION(BlueprintCallable, Category = "JakBridge")
	bool SwitchAmbientLobbyGame(EJakGameId TargetGame);

	/** Starts a live OpenGOAL capture session to record scene.jaklobby + music.wav for a lobby game. */
	bool BeginLobbySceneCapture(EJakGameId TargetGame);
	bool IsLobbySceneCaptureInProgress() const { return bLobbyCaptureActive; }
	bool IsLobbySceneCaptureComplete() const;
	bool HasIsolatedLobbyScene(EJakGameId Game) const;
	bool HasLobbyMusicFile(EJakGameId Game) const;
	bool IsUsingIsolatedLobbyScene() const { return bIsolatedLobbyActive; }
	TSharedPtr<FJakLobbyMusicData> GetLobbyMusicData(EJakGameId Game) const;
	void StopIsolatedLobbyScene();

	static FString GetLobbyBackdropLabel(EJakGameId Game);
	static FString GetLobbyCheckPackagePath(EJakGameId Game);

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
	void PulseOriginalMenuButton(uint16 BtnMask, int32 Frames = 3);
	bool IsOriginalMenuOrTitleOpen() const;
	bool IsCutsceneActive() const;
	void SetOverlayAlways(bool bAlways) { bOverlayAlways = bAlways; }
	bool IsOverlayAlways() const { return bOverlayAlways; }
	void SetNextLaunchMode(EJakLaunchMode Mode) { NextLaunchMode = Mode; }
	EJakLaunchMode GetNextLaunchMode() const { return NextLaunchMode; }
	void SetNextLaunchStoryIntro(bool bEnable) { NextLaunchMode = bEnable ? EJakLaunchMode::NewGameCutscenes : EJakLaunchMode::FastSandbox; }
	bool GetNextLaunchStoryIntro() const { return NextLaunchMode == EJakLaunchMode::NewGameCutscenes; }
	void SetPendingContinueWarp(const FString& ContinueName) { PendingContinueWarp = ContinueName; }
	bool HasPendingContinueWarp() const { return !PendingContinueWarp.IsEmpty(); }
	void SendBoatZoomerMode(int32 Mode);
	void SendTrilogyPower(const FString& PowerCmd);
	bool CopyLatestOverlay(TArray<uint8>& OutRGBA, uint32& OutWidth, uint32& OutHeight, bool& bOutActive, uint64& InOutLastSeq);
	UTexture2D* GetLiveEyeAtlasTexture() const { return LiveEyeAtlasTexture; }
	uint64 GetValidEyesMask() const { return ValidEyesMask; }
	const JakBridgeEyeSlotAnim* GetLiveEyeSlotAnims() const { return LiveEyeSlotAnims; }
	UTexture2D* FindLiveCarTexture(const FString& TexName, const FString& LevelName) const;
	uint64 GetLiveCarTexSeq() const { return LastCarTexGlobalSeq; }
	bool HasLiveCarPaintTex() const { return bHasLiveCarPaintTex; }
	bool TransitionToTrilogyChapter(UWorld* World, EJakGameId TargetGame, bool bStoryIntro = false, const FString& OptionalCheckpoint = TEXT(""));
	bool TransitionToTrilogyChapterWithMode(UWorld* World, EJakGameId TargetGame, EJakLaunchMode LaunchMode, const FString& OptionalCheckpoint = TEXT(""));
	bool IsGameReady(EJakGameId Game) const;
	bool IsChapterContentAvailable(EJakGameId Game) const;
	static FString GetChapterAssetCheckPackagePath(EJakGameId Game);
	FString DetectMisplacedChapterPackFolder(EJakGameId Game) const;
	static FString ResolveProjectRootDir();
	static bool FindGameSaveFile(EJakGameId Game, int32 SlotIdx, FDateTime* OutStamp = nullptr);
	static int32 FindFirstGameSaveSlot(EJakGameId Game);
	FString GetProjectRootDir() const;
	FString GetCampaignSavePath() const;
	FJakTrilogyCampaignState LoadTrilogyCampaign() const;
	void SaveTrilogyCampaign(EJakGameId Game, const FString& Checkpoint);
	bool IsDestinationUnlocked(EJakGameId Game, const FString& ContinueName) const;
	void SetFovOffsetDeg(float InOffsetDeg) { FovOffsetDeg = InOffsetDeg; }
	float GetFovOffsetDeg() const { return FovOffsetDeg; }

	void SetSyntheticInputOverride(bool bEnable, uint16 InButtons = 0, uint8 InLX = 127, uint8 InLY = 127, uint8 InRX = 127, uint8 InRY = 127);

	void SetDevModeEnabled(bool bEnable) { bDevModeEnabled = bEnable; }
	bool IsDevModeEnabled() const { return bDevModeEnabled; }
	void SetDevHudToggle(bool bEnable) { bDevHudToggle = bEnable; }
	bool IsAnyDevModeActive() const { return bDevModeEnabled || bDevHudToggle; }

	void SetAmbientLauncherMode(bool bEnable) { bAmbientLauncherMode = bEnable; }
	bool IsAmbientLauncherMode() const { return bAmbientLauncherMode; }
	const FString& GetLastLaunchError() const { return LastLaunchError; }

private:
	bool OpenOrCreateSharedMemory();
	bool LaunchOpenGoalProcess(const FString& StartLevel);
	void CloseSharedMemory();
	void SendBridgeCommand(uint32 CmdType, const FString& Arg);

	void PollAndWriteInput(float DeltaTime);
	bool ReadLatestSlotLockFree();
	void UpdateLiveEyeAtlas();
	void UpdateLiveCarTextures();
	void SampleLobbySceneCaptureFrame();
	void FinalizeLobbySceneCapture();
	void UploadIsolatedLobbyTextures(const FJakLobbySceneData& Scene);
	TSharedPtr<FJakLobbySceneData> LoadOrGetCachedLobbyScene(EJakGameId Game);
	TSharedPtr<FJakLobbyMusicData> LoadOrGetCachedLobbyMusic(EJakGameId Game);

	void* ShmHandle = nullptr;
	void* FrameEventHandle = nullptr;
	JakBridgeSharedMemory* ShmPtr = nullptr;
	void* OverlayShmHandle = nullptr;
	JakBridgeOverlayShared* OverlayShmPtr = nullptr;
	void* EyesShmHandle = nullptr;
	JakBridgeEyesShared* EyesShmPtr = nullptr;
	void* CarTexShmHandle = nullptr;
	JakBridgeCarTexShared* CarTexShmPtr = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> LiveEyeAtlasTexture;

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> LiveCarTextures;

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> LiveCarTexturesFallback;

	TArray<uint8> EyeAtlasStagingRGBA;
	JakBridgeEyeSlotAnim LiveEyeSlotAnims[JAK_EYE_MAX_SLOTS]{};
	uint64 LastEyesSeq = 0;
	uint64 ValidEyesMask = 0;
	uint64 LastCarTexGlobalSeq = 0;
	bool bHasLiveCarPaintTex = false;
	uint64 CarTexSlotLastSeq[JAK_CARTEX_MAX_SLOTS]{};

	FProcHandle GkProcHandle;
	bool bWeSpawnedGk = false;
	bool bBridgeActive = false;
	bool bGkCrashPendingRestart = false;
	int32 LastGkExitCode = 0;
	EJakGameId ActiveGameId = EJakGameId::Jak1;
	FString LastStartLevel = TEXT("village1");
	int32 GkRestartCount = 0;
	double LastRestartAttemptTime = 0.0;

	// Isolated lobby diorama playback & capture state
	bool bIsolatedLobbyActive = false;
	double IsolatedLobbyElapsedSec = 0.0;
	uint64 IsolatedLobbyFrameSeq = 100;
	int32 IsolatedLobbyLastSampleIdx = -1;
	TMap<EJakGameId, TSharedPtr<FJakLobbySceneData>> CachedLobbyScenes;
	TMap<EJakGameId, TSharedPtr<FJakLobbyMusicData>> CachedLobbyMusic;

	bool bLobbyCaptureActive = false;
	bool bLobbyCaptureSceneSaved = false;
	EJakGameId LobbyCaptureGame = EJakGameId::None;
	int32 LobbyCaptureTargetSettleFrames = 0;
	int32 LobbyCaptureFrameToggle = 0;
	uint64 LobbyCaptureStartSeq = 0;
	double LobbyCaptureStartedWallTime = 0.0;
	FString PendingAudioCaptureWavPath;
	TSharedPtr<FJakLobbySceneData> ActiveLobbyCaptureData;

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
	bool bSubFrameInterpActive = false;
	double InterpRenderSeq = 0.0;

	double MouseLookAccumX = 0.0;
	double MouseLookAccumY = 0.0;
	double SmoothedUEDeltaTime = 1.0 / 60.0;

	uint32 GetCommonInputFlags() const
	{
		return JAK_INPUT_UE_CONNECTED | (IsAnyDevModeActive() ? JAK_INPUT_DEV_MODE : 0u);
	}

	bool bUseSyntheticInput = false;
	bool bMenuPaused = false;
	bool bDevModeEnabled = false;
	bool bDevHudToggle = false;
	bool bAmbientLauncherMode = false;
	bool bOverlayAlways = false;
	EJakLaunchMode NextLaunchMode = EJakLaunchMode::FastSandbox;
	FString PendingContinueWarp;
	FString LastLaunchError;
	double LastCampaignSaveTime = 0.0;
	FString LastSavedCampaignKey;
	double MenuCloseCooldownUntil = 0.0;
	float FovOffsetDeg = 0.0f;
	int32 PulseStartFrames = 0;
	uint16 PulsedMenuButtons = 0;
	int32 PulsedMenuButtonFrames = 0;
	uint16 SynthButtons = 0;
	uint8 SynthLX = 127;
	uint8 SynthLY = 127;
	uint8 SynthRX = 127;
	uint8 SynthRY = 127;
};
