#pragma once

#include "CoreMinimal.h"
#include "Components/PoseableMeshComponent.h"
#include "GameFramework/Actor.h"
#include "JakBridgeShared.h"
#include "JakBridgeActorVisual.generated.h"

class UMaterialInstanceDynamic;
class UMorphTarget;
class UPointLightComponent;
class USpotLightComponent;
class UStaticMeshComponent;
class USkeletalMesh;
class UStaticMesh;
class UTexture2D;
class UJakBridgeSubsystem;

/**
 * PoseableMesh subclass that accepts pre-solved Component-Space transforms directly,
 * bypassing UPoseableMeshComponent's FTransform parent-child multiply loop so PS2/OpenGOAL
 * non-uniform squash-and-stretch bones (e.g. Daxter 1.19x/5x spin smear, Jak 2x hands)
 * never corrupt downstream child bones.
 */
UCLASS()
class JAKBRIDGE_API UJakPoseableMeshComponent : public UPoseableMeshComponent
{
	GENERATED_BODY()

public:
	virtual void RefreshBoneTransforms(FActorComponentTickFunction* TickFunction = nullptr) override;

	UPROPERTY(Transient)
	TArray<FTransform> DirectCompSpaceTransforms;

	bool bUseDirectCompSpace = false;
};

UCLASS()
class JAKBRIDGE_API AJakBridgeActorVisual : public AActor
{
	GENERATED_BODY()

public:
	AJakBridgeActorVisual();

	void ConfigureModel(const FString& InModelName, USkeletalMesh* SkelMesh, UStaticMesh* StatMesh);
	void ApplyFrameActor(
		const JakBridgeActor& Actor,
		const JakMat4f* BonePool,
		const JakMat4f* SkinPool,
		uint32 BonePoolSize,
		const JakBridgeActor* PrevActor,
		const JakMat4f* PrevBonePool,
		const JakMat4f* PrevSkinPool,
		uint32 PrevBonePoolSize,
		float InterpAlpha,
		uint64 FrameSeq,
		bool bDrawDebugBones,
		UTexture2D* LiveEyeAtlas = nullptr,
		uint64 ValidEyesMask = 0,
		bool bUseHighResEyes = true,
		const JakBridgeEyeSlotAnim* LiveEyeAnims = nullptr);

	void UpdateEcoGlow(uint8 EcoType, float EcoLevel, float DarkEco = 0.0f, float LightEco = 0.0f, uint8 GunType = 0);
	void UpdateTrilogyPowerGlow(uint32 TrilogyFlags);
	void UpdateEcoTransformVisuals(float DarkMorphAlpha, float LightMorphAlpha, uint32 TrilogyFlags);
	void ApplyLiveCarTextures(const UJakBridgeSubsystem* Bridge, const FString& ActorLevelName);
	void SetZoomerSkinIndex(int32 InSkinIdx);
	int32 GetZoomerSkinIndex() const { return ZoomerSkinIdx; }
	void SetZoomerDamageAlpha(float InDamageAlpha) { ZoomerDamageAlpha = FMath::Clamp(InDamageAlpha, 0.0f, 1.0f); }
	static FVector GetZoomerRiderOffsetUE(int32 InSkinIdx);
	static bool HasZoomerPilotPose(int32 InSkinIdx);
	float GetLastZoomerSteering() const { return SmoothedZoomerSteer; }
	bool ApplyZoomerPilotPoseOverride(
		int32 InZoomerSkinIdx,
		const FTransform& BikeRootWorldXf,
		float Steering,
		float BlendAlpha,
		FTransform* OutOldChestWorldXf = nullptr,
		FTransform* OutNewChestWorldXf = nullptr);
	void ApplyZoomerProceduralPoseAndVfx(
		const FTransform& RootWorldXf,
		float Steering,
		float LeanRoll,
		float Throttle,
		float Brake,
		float SimTimeSec,
		bool bIsParkedIdle,
		float DamageAlpha = -1.0f);
	void TriggerZoomerExplosion(int32 InSkinIdx, const FTransform& BikeRootXf, const FVector& InheritedVelCmS);
	bool TickZoomerExplosion(float DeltaTime);
	bool IsZoomerExploding() const { return bZoomerExploding; }

	uint64 GetLastSeenFrameSeq() const { return LastSeenFrameSeq; }
	const FString& GetModelName() const { return ModelName; }

private:
	void BuildBoneMap(USkeletalMesh* SkelMesh);
	void EnsureZoomerVfxComponents();
	void EnsureZoomerParticlePool();
	void SpawnZoomerParticle(
		const FVector& WorldPos,
		const FVector& VelCmS,
		const FVector& StartScale,
		const FVector& EndScale,
		const FLinearColor& CoreColor,
		const FLinearColor& OuterColor,
		float Intensity,
		float LifeSec,
		float GravityCmS2,
		bool bStretchAlongVel);
	void TickZoomerParticles(float DeltaTime);
	void HideZoomerVfxComponents();

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UJakPoseableMeshComponent> PoseableMesh;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> StaticMesh;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UPointLightComponent> EcoGlowLight;

	FString ModelName;
	uint64 LastSeenFrameSeq = 0;
	bool bHasSkeletalMesh = false;
	bool bHasStaticMesh = false;

	// Indexed by UE RefSkeleton bone index -> OpenGOAL bone_pool index (-1 if unmapped)
	TArray<int32> UEBoneToGoalBone;
	TArray<int32> UEBoneParents;
	TArray<FName> UEBoneNames;
	TArray<float> UEBoneLiveFollowAlpha;
	TArray<FTransform> UERefLocal;
	TArray<FTransform> UERefCompSpace;
	TArray<FMatrix> UERefLocalMatrix;
	TArray<FMatrix> UERefCompMatrix;
	TArray<FMatrix> TempCompMatrix;
	TArray<FMatrix> TempPrevCompMatrix;
	// OpenGOAL parent bone index table for debug skeleton rendering
	TArray<int32> GoalBoneParents;

	// Indexed by BLERC morph target slot (target_0..target_N)
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMorphTarget>> CachedMorphTargets;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> LeftEyeMID;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> RightEyeMID;

	UPROPERTY(Transient)
	TObjectPtr<UTexture> DefaultLeftEyeTex;

	UPROPERTY(Transient)
	TObjectPtr<UTexture> DefaultRightEyeTex;

	UPROPERTY(Transient)
	TObjectPtr<UTexture> DarkJakEyeTex;

	UPROPERTY(Transient)
	TObjectPtr<UTexture> LightJakEyeTex;

	bool bLastAppliedHighResEyes = false;
	bool bIsPlayerJakCached = false;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> EcoMorphMIDs;

	struct FJakDestTexBinding
	{
		TWeakObjectPtr<UMaterialInstanceDynamic> MID;
		FString DestTexName;
	};
	TArray<FJakDestTexBinding> DestTexBindings;
	uint64 LastAppliedCarTexSeq = 0;

	float LastDarkMorphAlpha = -1.0f;
	float LastLightMorphAlpha = -1.0f;
	uint32 LastEcoMorphFlags = 0xFFFFFFFFu;

	bool bLoggedNonZeroBlerc = false;

	// Zoomer skin procedural animation + native VFX state
	int32 ZoomerSkinIdx = 0; // 0=Classic Jak 1, 1..7=Jak II bikes
	bool bZoomerVfxActive = false;
	bool bHasPrevZoomerRoot = false;
	FTransform PrevZoomerRootXf = FTransform::Identity;
	double PrevZoomerSimTime = 0.0;
	float SmoothedZoomerSteer = 0.0f;
	float SmoothedZoomerSpeed = 0.0f;
	float SmoothedZoomerThrottle = 0.25f;
	float SmoothedZoomerBrake = 0.0f;
	float ZoomerDamageAlpha = 0.0f;
	float ZoomerExhaustEmitAccum = 0.0f;
	float ZoomerHoverEmitAccum = 0.0f;
	float ZoomerSmokeEmitAccum = 0.0f;
	float LastZoomerParticleSimTime = -1.0f;

	// Authentic Jak II joint-exploder flying-pieces explosion state
	struct FZoomerDebrisPiece
	{
		int32 BoneIdx = INDEX_NONE;
		FVector WorldPos = FVector::ZeroVector;
		FQuat WorldRot = FQuat::Identity;
		FVector VelCmS = FVector::ZeroVector;
		FVector AngVelAxis = FVector::UpVector;
		float AngVelRad = 0.0f;
		float GroundZ = 0.0f;
	};
	bool bZoomerExploding = false;
	float ExplosionElapsedSec = 0.0f;
	FVector ExplosionOriginLoc = FVector::ZeroVector;
	TArray<FZoomerDebrisPiece> ExplosionDebris;

	struct FZoomerWorldParticle
	{
		TWeakObjectPtr<UStaticMeshComponent> Comp;
		TWeakObjectPtr<UMaterialInstanceDynamic> MID;
		FVector WorldPos = FVector::ZeroVector;
		FVector VelCmS = FVector::ZeroVector;
		FVector StartScale = FVector(0.15f);
		FVector EndScale = FVector(0.45f);
		FLinearColor CoreColor = FLinearColor::White;
		FLinearColor OuterColor = FLinearColor(1.0f, 0.45f, 0.08f, 1.0f);
		float BaseIntensity = 4.0f;
		float AgeSec = 0.0f;
		float LifeSec = 0.0f;
		float GravityCmS2 = 0.0f;
		bool bStretchAlongVel = false;
	};
	TArray<FZoomerWorldParticle> ZoomerParticles;
	int32 NextZoomerParticleIdx = 0;

	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> ZoomerVfxRoot;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ZoomerThrusterCones[2];

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ZoomerThrusterMIDs[2];

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ZoomerThrusterCoreCones[2];

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ZoomerThrusterCoreMIDs[2];

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ZoomerExplosionFireball;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ZoomerExplosionFireballMID;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ZoomerExplosionShockwave;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ZoomerExplosionShockwaveMID;

	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> ZoomerExplosionLight;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ZoomerExhaustOrbs[2];

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ZoomerExhaustMIDs[2];

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ZoomerHeadlightOrb;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ZoomerHeadlightMID;

	UPROPERTY(Transient)
	TObjectPtr<USpotLightComponent> ZoomerHeadlightSpot;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ZoomerTaillightOrb;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ZoomerTaillightMID;

	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> ZoomerThrusterLight;

	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> ZoomerHoverLight;
};
