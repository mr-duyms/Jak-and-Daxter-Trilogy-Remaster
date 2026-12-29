#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JakBridgeSubsystem.h"
#include "JakBridgeWorldManager.generated.h"

class AJakBridgeActorVisual;
class ADirectionalLight;
class AExponentialHeightFog;
class APostProcessVolume;
class ASkyLight;
class UAudioComponent;
class UInstancedStaticMeshComponent;
class ULevelStreamingDynamic;
class UMaterialInterface;
class USkeletalMesh;
class USoundWaveProcedural;
class UStaticMesh;

UCLASS()
class JAKBRIDGE_API AJakBridgeWorldManager : public AActor
{
	GENERATED_BODY()

public:
	AJakBridgeWorldManager();

	void SetUseAuthenticCharacters(bool bAuthentic);
	bool GetUseAuthenticCharacters() const { return bUseAuthenticCharacters; }

	static int32 GetCharacterSkinCount(EJakGameId Game);
	static FString GetCharacterSkinLabel(EJakGameId Game, int32 SkinIdx);

	void SetCharacterSkinForGame(EJakGameId Game, int32 SkinIdx);
	int32 GetCharacterSkinForGame(EJakGameId Game) const;

	static int32 GetDaxterSkinCount(EJakGameId Game);
	static FString GetDaxterSkinLabel(EJakGameId Game, int32 SkinIdx);

	void SetDaxterSkinForGame(EJakGameId Game, int32 SkinIdx);
	int32 GetDaxterSkinForGame(EJakGameId Game) const;

	static int32 GetZoomerSkinCount();
	static FString GetZoomerSkinLabel(int32 SkinIdx);

	void SetZoomerSkin(int32 SkinIdx);
	int32 GetZoomerSkin() const { return ZoomerSkinIdx; }

	void SetLobbyStudioMode(bool bEnabled);
	void SetLobbyStudioEcoTest(int32 EcoTestIdx);
	void SetLobbyStudioZoomerTest(int32 ZoomerTestIdx);
	void SetLobbyStudioTimeOfDay(int32 TodPresetIdx);
	bool IsLobbyStudioMode() const { return bLobbyStudioMode; }
	FVector GetLobbyPreviewZoomerLocationUE() const { return LobbyPreviewZoomerLocUE; }
	bool HasLiveRacer() const { return bHasLiveRacer; }
	bool HasLastRacerOrExplosionXf() const { return bHasLiveRacer || bHasLastLiveRacerXf; }
	bool IsRidingZoomerLive() const { return bIsRidingZoomerLive; }
	FTransform GetLastRacerRootXf() const { return LastRacerRootXf; }
	FTransform GetLastExplosionOrRacerXf() const { return bHasLiveRacer ? LastRacerRootXf : LastLiveRacerWorldXf; }
	FVector GetLastRacerGoalMeters() const { return LastRacerGoalMeters; }
	FString GetLastRidingDebug() const { return LastRidingDebug; }
	void TriggerMarketingZoomerExplosion(int32 OverrideSkinIdx = -1);

	void SetUseHighResEyes(bool bEnable);
	bool GetUseHighResEyes() const { return bUseHighResEyes; }

	void SetFoliageDensityMode(int32 Mode);
	int32 GetFoliageDensityMode() const { return FoliageDensityMode; }

	void SetVolumetricCloudsEnabled(bool bEnable);
	bool GetVolumetricCloudsEnabled() const { return bVolumetricCloudsEnabled; }

	void SetPostProcessVisualOverrides(float InExposureBias, float InColorVibrance, float InBloomIntensity);
	void SetVisualGradePreset(int32 PresetIdx);

	bool AreActiveSublevelsVisible() const;
	bool IsLevelStreamedAndVisible(const FString& LevelName) const;

	void LoadCustomOverridesManifest();
	bool IsNearRiftGate(FString& OutLabel, EJakGameId& OutTargetGame) const;
	bool IsAtStoryProgressionSpot(FString& OutLabel, EJakGameId& OutNextGame, bool& OutUnlockedByDevOnly) const;
	void ResetForGameSwitch(EJakGameId NewGameId);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;

private:
	void ResolveDefaultAssets();
	void LoadCharacterSettingsFromJson();
	void ScanCharacterSkinAssets();
	USkeletalMesh* ResolveSkinOverrideMesh(EJakGameId Game, const FString& NormKey);
	void ApplyCharacterSkinToActiveAndPooledActors(EJakGameId Game);
	void ApplyAuthenticCharactersState(bool bAuthentic);
	void ResolveModelMeshes(const FString& NormKey, USkeletalMesh*& OutSkel, UStaticMesh*& OutStat);
	void SyncStreamingLevels(const struct JakBridgeFrameSlot& Frame);
	void UpdateBiomeAtmosphere(const struct JakBridgeFrameSlot& Frame);
	void UpdateSunFromTimeOfDay(float TimeOfDayHours);
	void UpdateEcoSprites(const struct JakBridgeFrameSlot& Frame);
	void UpdateRiftGate(const struct JakBridgeFrameSlot& Frame, float DeltaTime);
	void UpdateZoomerBoatVisual(const struct JakBridgeFrameSlot& Frame);
	void UpdateLobbyStudioPreview(const struct JakBridgeFrameSlot& Frame, float DeltaTime);
	void UpdateLobbyMusic(class UJakBridgeSubsystem* Bridge, float DeltaTime);
	void PreloadOtherLobbySublevels(UWorld* World, EJakGameId CurrentGame);
	void HideOrShowCachedSublevel(ULevelStreamingDynamic* Stream, bool bVisible);

	struct FLobbyGameCache
	{
		bool bAssetsIndexed = false;
		TMap<FString, FSoftObjectPath> SkelMeshPaths;
		TMap<FString, FSoftObjectPath> AuthenticSkelMeshPaths;
		TMap<FString, FSoftObjectPath> StaticMeshPaths;
		TMap<FString, FSoftObjectPath> CuratedStaticOverridePaths;
		TMap<uint32, TObjectPtr<AJakBridgeActorVisual>> ActorPool;
		TMap<FString, TObjectPtr<ULevelStreamingDynamic>> Sublevels;
		TMap<FString, bool> SublevelPostProcessed;
	};
	FLobbyGameCache LobbyGameCaches[4];
	bool bLobbyPreloadScheduled = false;

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> LobbyMusicAudioComp;

	UPROPERTY(Transient)
	TObjectPtr<USoundWaveProcedural> LobbyMusicWave;

	EJakGameId LobbyMusicActiveGame = EJakGameId::None;
	int32 LobbyMusicByteOffset = 0;
	float LobbyMusicFadeAlpha = 0.0f;

	UPROPERTY()
	TMap<uint32, TObjectPtr<AJakBridgeActorVisual>> ActiveActors;

	UPROPERTY()
	TMap<FString, TObjectPtr<USkeletalMesh>> SkelMeshCache;

	UPROPERTY()
	TMap<FString, TObjectPtr<USkeletalMesh>> AuthenticSkelMeshCache;

	UPROPERTY()
	TMap<FString, TObjectPtr<USkeletalMesh>> SkinOverrideSkelCache;

	TMap<FString, FSoftObjectPath> SkinFolderToSkelPath;
	bool bCharacterSkinsScanned = false;

	UPROPERTY()
	TMap<FString, TObjectPtr<UStaticMesh>> StaticMeshCache;

	TMap<FString, FSoftObjectPath> SkelMeshPaths;
	TMap<FString, FSoftObjectPath> AuthenticSkelMeshPaths;
	TMap<FString, FSoftObjectPath> StaticMeshPaths;
	TMap<FString, FSoftObjectPath> CuratedStaticOverridePaths;
	TArray<FString> ActivePrimaryLevels;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> SpriteAdditiveISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> SpriteAlphaISM;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> SpriteAdditiveMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> SpriteAlphaMaterial;

	UPROPERTY()
	TMap<FString, TObjectPtr<ULevelStreamingDynamic>> StreamedLevels;

	TMap<FString, uint64> LevelLastSeenFrame;
	TMap<FString, bool> LevelFoliageApplied;

	bool bUseAuthenticCharacters = false;
	bool bUserAuthenticCharsPref = false;
	int32 CharacterSkinIdx[4] = { 0, 0, 0, 0 };
	int32 DaxterSkinIdx[4] = { 0, 0, 0, 0 };
	int32 ZoomerSkinIdx = 0;
	float ZoomerRiderBlendAlpha = 0.0f;
	bool bHasLiveRacer = false;
	bool bIsRidingZoomerLive = false;
	FTransform LastRacerRootXf = FTransform::Identity;
	FVector LastRacerGoalMeters = FVector::ZeroVector;
	FString LastRidingDebug;
	bool bLobbyStudioMode = false;
	int32 LobbyStudioEcoTestIdx = 0;
	int32 LobbyStudioZoomerTestIdx = 0;
	int32 LobbyStudioTimeOfDayIdx = 0;
	bool bLobbyStudioWasActive = false;
	int32 LastPreviewZoomerSkinConfigured = -1;
	FVector LobbyPreviewZoomerLocUE = FVector::ZeroVector;
	double LobbyStudioTimeSec = 0.0;
	bool bUseHighResEyes = true;
	uint8 CurrentEcoForm = 0; // 0=Normal, 1=Dark Jak (horned mesh), 2=Light Jak (radiant tint/glow)
	int32 FoliageDensityMode = 3; // 0=Off, 1=Low, 2=Normal, 3=Lush, 4=Ultra Lush
	bool bVolumetricCloudsEnabled = true;
	bool bHasUserPostOverrides = false;
	int32 VisualGradePreset = 0; // 0=Auto Biome, 1=Tropical Vibrant, 2=Golden Sunset, 3=Crisp Classic HD
	float UserExposureBias = 0.25f;
	float UserColorVibrance = 1.15f;
	float UserBloomIntensity = 0.42f;
	FString CurrentPrimaryBiome;
	FString LastPrimaryStreamLevel;

	// Per-biome baseline atmosphere values modulated dynamically by 24h Time-of-Day
	float BiomeSunInt = 7.2f;
	FLinearColor BiomeSunCol = FLinearColor(1.0f, 0.94f, 0.82f);
	float BiomeSkyInt = 1.65f;
	float BiomeFogDen = 0.00078f;
	FLinearColor BiomeFogCol = FLinearColor(0.54f, 0.74f, 0.94f);
	FLinearColor BiomeDirInscatterCol = FLinearColor(1.0f, 0.88f, 0.66f);
	float BiomeExpBias = 0.20f;
	float LastAppliedTodHour = -100.0f;
	float LastSkyRecaptureHour = -100.0f;

	TWeakObjectPtr<ADirectionalLight> CachedSunLight;
	TWeakObjectPtr<ADirectionalLight> CachedMoonLight;
	TWeakObjectPtr<ASkyLight> CachedSkyLight;
	TWeakObjectPtr<AExponentialHeightFog> CachedHeightFog;
	TWeakObjectPtr<APostProcessVolume> CachedPostProcess;
	TWeakObjectPtr<AActor> CachedOceanActor;
	bool bHasRiftGatePos = false;
	FVector RiftGateLocationUE = FVector::ZeroVector;
	EJakGameId RiftGateTargetGame = EJakGameId::Jak2;
	FString RiftGateLabel;
	bool bPlayerNearRiftGate = false;
	bool bAtStoryProgressionSpot = false;
	bool bStoryProgressionDevOnly = false;
	EJakGameId StoryProgressionTargetGame = EJakGameId::Jak2;
	FString StoryProgressionLabel;

	TWeakObjectPtr<AActor> ZoomerBoatActor;
	TWeakObjectPtr<class UStaticMeshComponent> ZoomerBoatMesh;
	TWeakObjectPtr<class USkeletalMeshComponent> ZoomerBoatSkelMesh;

	void SpawnAndTriggerZoomerExplosion(int32 InSkinIdx, const FTransform& BikeRootXf, const FVector& VelCmS);

	UPROPERTY(Transient)
	TObjectPtr<AJakBridgeActorVisual> LobbyPreviewZoomer;

	UPROPERTY(Transient)
	TObjectPtr<AJakBridgeActorVisual> ExplodingZoomerVisual;

	TMap<uint32, uint32> PrevActorById;
	bool bWasRidingZoomerPrevFrame = false;
	double LastLiveRacerSeenTime = -100.0;
	double LastRidingZoomerTime = -100.0;
	bool bHasLastLiveRacerXf = false;
	FTransform LastLiveRacerWorldXf = FTransform::Identity;
	FVector LastLiveRacerVelCmS = FVector::ZeroVector;
	float PrevFrameHealth = 3.0f;
	int32 LastStudioZoomerTestIdx = 0;
	int32 LastStudioExplodeSkinIdx = -1;
	float StudioExplodeCooldownSec = 0.0f;

	EJakGameId ActiveGameId = EJakGameId::Jak1;
	int32 AutoVerifyShotFrame = 0;
	int32 AutoVerifyActionMode = 0;
	int32 AutoVerifyBoatMode = 0;
	int32 BridgeTickCounter = 0;
	int32 AutoShotVisibleTicks = 0;
	FString AutoShotPath;
	double AutoShotStartWallTime = 0.0;
	double AutoShotCapturedWallTime = 0.0;
	bool bRequestedAutoShot = false;
	bool bCapturedActionIdleShot = false;
	bool bCapturedActionMoveShot = false;
	FVector StartActionPosGoal = FVector::ZeroVector;
	float MaxActionJumpGoal = 0.0f;
	bool bBoatVerifyBoarded = false;
	bool bBoatVerifyShot = false;
	bool bBoatVerifyDismounted = false;
	FVector BoatStartPosGoal = FVector::ZeroVector;
	float BoatMaxSpeedMps = 0.0f;
	float BoatMinYM = 999.0f;
	float BoatMaxYM = -999.0f;
};
