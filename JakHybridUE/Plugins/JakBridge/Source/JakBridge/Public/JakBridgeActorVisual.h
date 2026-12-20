#pragma once

#include "CoreMinimal.h"
#include "Components/PoseableMeshComponent.h"
#include "GameFramework/Actor.h"
#include "JakBridgeShared.h"
#include "JakBridgeActorVisual.generated.h"

class UMaterialInstanceDynamic;
class UMorphTarget;
class UPointLightComponent;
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
		bool bUseHighResEyes = true);

	void UpdateEcoGlow(uint8 EcoType, float EcoLevel, float DarkEco = 0.0f, float LightEco = 0.0f, uint8 GunType = 0);
	void UpdateTrilogyPowerGlow(uint32 TrilogyFlags);
	void UpdateEcoTransformVisuals(float DarkMorphAlpha, float LightMorphAlpha, uint32 TrilogyFlags);
	void ApplyLiveCarTextures(const UJakBridgeSubsystem* Bridge, const FString& ActorLevelName);

	uint64 GetLastSeenFrameSeq() const { return LastSeenFrameSeq; }
	const FString& GetModelName() const { return ModelName; }

private:
	void BuildBoneMap(USkeletalMesh* SkelMesh);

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
};
