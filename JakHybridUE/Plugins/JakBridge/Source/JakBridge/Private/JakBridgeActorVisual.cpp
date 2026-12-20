#include "JakBridgeActorVisual.h"
#include "JakBridgeModule.h"
#include "JakBridgeSubsystem.h"
#include "JakCoordMath.h"

#include "Animation/MorphTarget.h"
#include "Components/PointLightComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "DrawDebugHelpers.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// Exact bone_index -> joint_name tables dumped from OpenGOAL jgeo (bone 0 unused; 1..N-1 are joints[0..N-2])
static const TCHAR* GEicharJointNames[] = {
	TEXT("root_unused"),
	TEXT("align"), TEXT("prejoint"), TEXT("main"), TEXT("upper_body"), TEXT("chest"),
	TEXT("neckA"), TEXT("neckB"), TEXT("MhairA"), TEXT("MhairB"), TEXT("Learbase"),
	TEXT("Learmid"), TEXT("Rearbase"), TEXT("Rearmid"), TEXT("Lshould"), TEXT("Larm"),
	TEXT("Lforarm"), TEXT("sk_lhand"), TEXT("handLStrapTopTop"), TEXT("handLStrapTopMid"), TEXT("Rshould"),
	TEXT("Rarm"), TEXT("Rforarm"), TEXT("sk_rhand"), TEXT("handRStrapTopTop"), TEXT("handRStrapTopMid"),
	TEXT("hips"), TEXT("Lthigh"), TEXT("Lknee"), TEXT("Lankle"), TEXT("ankleLStrap"),
	TEXT("Rthigh"), TEXT("Rknee"), TEXT("Rankle"), TEXT("ankleRStrap"), TEXT("shirtLthigh"),
	TEXT("shirtRthigh"), TEXT("mouth"), TEXT("browL"), TEXT("browR"), TEXT("lthumA"),
	TEXT("lthumB"), TEXT("lindA"), TEXT("lindB"), TEXT("lmidA"), TEXT("lmidB"),
	TEXT("lringA"), TEXT("lringB"), TEXT("lpinkA"), TEXT("lpinkB"), TEXT("handLStrapBotTop"),
	TEXT("handLStrapBotMid"), TEXT("rthumA"), TEXT("rthumB"), TEXT("rindA"), TEXT("rindB"),
	TEXT("rmidA"), TEXT("rmidB"), TEXT("rringA"), TEXT("rringB"), TEXT("rpinkA"),
	TEXT("rpinkB"), TEXT("handRStrapBotTop"), TEXT("handRStrapBotMid"), TEXT("LshoulderPad"), TEXT("collarL"),
	TEXT("collarR"), TEXT("packStrapTop"), TEXT("packStrapMid"), TEXT("Lball"), TEXT("LbigToe"),
	TEXT("Ltoes"), TEXT("footLStrap"), TEXT("Rball"), TEXT("RbigToe"), TEXT("Rtoes"),
	TEXT("footRStrap"), TEXT("pantsRthigh"), TEXT("pantsRknee"), TEXT("pantsLthigh"), TEXT("pantsLknee"),
	TEXT("belt")
};

static const int32 GEicharParents[] = {
	-1, -1, -1, 2, 3, 4, 5, 6, 7, 8, 7, 10, 7, 12, 5, 14, 15, 16, 17, 18, 5,
	20, 21, 22, 23, 24, 3, 26, 27, 28, 28, 26, 31, 32, 32, 26, 26, 7, 7, 7, 17,
	40, 17, 42, 17, 44, 17, 46, 17, 48, 17, 50, 23, 52, 23, 54, 23, 56, 23, 58, 23,
	60, 23, 62, 5, 5, 5, 4, 67, 29, 69, 69, 29, 33, 73, 73, 33, 26, 77, 26, 79, 3
};

static const TCHAR* GSidekickJointNames[] = {
	TEXT("root_unused"),
	TEXT("align"), TEXT("prejoint"), TEXT("main"), TEXT("upper_body"), TEXT("upper_bodyB"),
	TEXT("chest"), TEXT("neckA"), TEXT("neckB"), TEXT("head"), TEXT("earBaseL"),
	TEXT("earMidL"), TEXT("flapBaseL"), TEXT("flapMidL"), TEXT("flapBaseR"), TEXT("flapMidR"),
	TEXT("earBaseR"), TEXT("earMidR"), TEXT("Lshoulder"), TEXT("Lelbow"), TEXT("Lhand"),
	TEXT("LmiddleA"), TEXT("LmiddleB"), TEXT("LindexA"), TEXT("LindexB"), TEXT("Rshoulder"),
	TEXT("Relbow"), TEXT("Rhand"), TEXT("RmiddleA"), TEXT("RmiddleB"), TEXT("RindexA"),
	TEXT("RindexB"), TEXT("hips"), TEXT("Lthigh"), TEXT("Lknee"), TEXT("Lankle"),
	TEXT("Lball"), TEXT("tailBase"), TEXT("tailMid"), TEXT("tailEnd"), TEXT("Rthigh"),
	TEXT("Rknee"), TEXT("Rankle"), TEXT("Rball"), TEXT("LthumbA"), TEXT("LthumbB"),
	TEXT("RthumbA"), TEXT("RthumbB")
};

static const int32 GSidekickParents[] = {
	-1, -1, -1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 9, 12, 9, 14, 9, 16, 6, 18, 19,
	20, 21, 20, 23, 6, 25, 26, 27, 28, 27, 30, 3, 32, 33, 34, 35, 32, 37, 38, 32,
	40, 41, 42, 20, 44, 27, 46
};

static bool IsOttselSidekickModel(const FString& InModelName)
{
	return InModelName.Equals(TEXT("sidekick"), ESearchCase::IgnoreCase) ||
		InModelName.StartsWith(TEXT("sidekick-lod"), ESearchCase::IgnoreCase) ||
		InModelName.StartsWith(TEXT("sidekick_"), ESearchCase::IgnoreCase);
}
}

AJakBridgeActorVisual::AJakBridgeActorVisual()
{
	PrimaryActorTick.bCanEverTick = false;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = SceneRoot;

	PoseableMesh = CreateDefaultSubobject<UJakPoseableMeshComponent>(TEXT("PoseableMesh"));
	PoseableMesh->SetupAttachment(SceneRoot);
	PoseableMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PoseableMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	PoseableMesh->SetBoundsScale(2.5f);
	PoseableMesh->SetVisibility(false, true);

	StaticMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("StaticMesh"));
	StaticMesh->SetupAttachment(SceneRoot);
	StaticMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StaticMesh->SetVisibility(false, true);

	EcoGlowLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("EcoGlowLight"));
	EcoGlowLight->SetupAttachment(SceneRoot);
	EcoGlowLight->SetMobility(EComponentMobility::Movable);
	EcoGlowLight->SetAttenuationRadius(450.0f);
	EcoGlowLight->SetCastShadows(false);
	EcoGlowLight->SetRelativeLocation(FVector(0.0f, 0.0f, 100.0f));
	EcoGlowLight->SetVisibility(false, true);
}

void AJakBridgeActorVisual::ConfigureModel(const FString& InModelName, USkeletalMesh* SkelMesh, UStaticMesh* StatMesh)
{
	ModelName = InModelName;
	bHasSkeletalMesh = (SkelMesh != nullptr);
	bHasStaticMesh = (StatMesh != nullptr);
	LeftEyeMID = nullptr;
	RightEyeMID = nullptr;
	DefaultLeftEyeTex = nullptr;
	DefaultRightEyeTex = nullptr;
	bLastAppliedHighResEyes = false;
	bIsPlayerJakCached = false;
	EcoMorphMIDs.Reset();
	DestTexBindings.Reset();
	LastAppliedCarTexSeq = 0;
	LastDarkMorphAlpha = -1.0f;
	LastLightMorphAlpha = -1.0f;
	LastEcoMorphFlags = 0xFFFFFFFFu;
	bLoggedNonZeroBlerc = false;
	ZoomerSkinIdx = 0;
	bHasPrevZoomerRoot = false;
	SmoothedZoomerSteer = 0.0f;
	SmoothedZoomerSpeed = 0.0f;
	SmoothedZoomerThrottle = 0.25f;
	SmoothedZoomerBrake = 0.0f;
	HideZoomerVfxComponents();
	if (EcoGlowLight)
	{
		EcoGlowLight->SetVisibility(false, true);
	}

	if (bHasSkeletalMesh)
	{
		if (InModelName.StartsWith(TEXT("water-anim")) ||
			InModelName.StartsWith(TEXT("racer")) ||
			InModelName.StartsWith(TEXT("fishermans-boat")))
		{
			PoseableMesh->SetBoundsScale(12.0f);
		}
		PoseableMesh->bDisableMorphTarget = false;
		PoseableMesh->SetSkinnedAssetAndUpdate(SkelMesh, true);
		PoseableMesh->SetVisibility(true, true);
		StaticMesh->SetVisibility(false, true);
		BuildBoneMap(SkelMesh);

		const FString ModelLow = ModelName.ToLower();
		const bool bIsPlayerJakModel =
			ModelLow.StartsWith(TEXT("eichar")) ||
			ModelLow.Equals(TEXT("jak")) ||
			ModelLow.Equals(TEXT("jakb")) ||
			ModelLow.Equals(TEXT("jakc")) ||
			ModelLow.Equals(TEXT("jakd")) ||
			ModelLow.StartsWith(TEXT("jakb-")) ||
			ModelLow.StartsWith(TEXT("jakb_")) ||
			ModelLow.StartsWith(TEXT("jak-highres")) ||
			ModelLow.StartsWith(TEXT("jakc-highres")) ||
			ModelLow.StartsWith(TEXT("darkjak-highres"));
		bIsPlayerJakCached = bIsPlayerJakModel;

		const TArray<FSkeletalMaterial>& SkelMats = SkelMesh->GetMaterials();
		for (int32 SlotIdx = 0; SlotIdx < SkelMats.Num(); ++SlotIdx)
		{
			const FString SlotStr = SkelMats[SlotIdx].MaterialSlotName.ToString().ToLower();
			const FString MatStr = SkelMats[SlotIdx].MaterialInterface
				? SkelMats[SlotIdx].MaterialInterface->GetName().ToLower()
				: FString();
			const bool bIsLeft = SlotStr.Contains(TEXT("programmer_eye_left")) || MatStr.Contains(TEXT("programmer_eye_left"));
			const bool bIsRight = SlotStr.Contains(TEXT("programmer_eye_right")) || MatStr.Contains(TEXT("programmer_eye_right"));
			if ((bIsLeft || bIsRight) && SkelMats[SlotIdx].MaterialInterface)
			{
				UMaterialInstanceDynamic* MID = PoseableMesh->CreateDynamicMaterialInstance(SlotIdx, SkelMats[SlotIdx].MaterialInterface);
				if (MID)
				{
					UTexture* OrigTex = nullptr;
					MID->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseColorTex")), OrigTex);
					if (bIsLeft && !LeftEyeMID)
					{
						LeftEyeMID = MID;
						DefaultLeftEyeTex = OrigTex;
					}
					else if (bIsRight && !RightEyeMID)
					{
						RightEyeMID = MID;
						DefaultRightEyeTex = OrigTex;
					}
				}
			}
			else if ((SlotStr.Contains(TEXT("-dest")) || MatStr.Contains(TEXT("-dest"))) &&
				SkelMats[SlotIdx].MaterialInterface)
			{
				FString Src = SlotStr.Contains(TEXT("-dest")) ? SlotStr : MatStr;
				if (Src.StartsWith(TEXT("mi_")))
				{
					Src.RightChopInline(3);
				}
				const int32 DestPos = Src.Find(TEXT("-dest"));
				if (DestPos != INDEX_NONE)
				{
					const FString DestKey = Src.Left(DestPos + 5);
					UMaterialInstanceDynamic* DestMID = PoseableMesh->CreateDynamicMaterialInstance(SlotIdx, SkelMats[SlotIdx].MaterialInterface);
					if (DestMID)
					{
						DestTexBindings.Add({ DestMID, DestKey });
					}
				}
			}
			else if (bIsPlayerJakModel && SkelMats[SlotIdx].MaterialInterface)
			{
				UMaterialInstanceDynamic* EcoMID = PoseableMesh->CreateDynamicMaterialInstance(SlotIdx, SkelMats[SlotIdx].MaterialInterface);
				if (EcoMID)
				{
					EcoMorphMIDs.Add(EcoMID);
				}
			}
		}
	}
	else if (bHasStaticMesh)
	{
		StaticMesh->SetStaticMesh(StatMesh);
		StaticMesh->SetVisibility(true, true);
		PoseableMesh->SetVisibility(false, true);
	}
	else
	{
		PoseableMesh->SetVisibility(false, true);
		StaticMesh->SetVisibility(false, true);
	}

	// Setup debug parent array (for eichar/sidekick fast path; JSON Loader populates others)
	if (ModelName.StartsWith(TEXT("eichar")))
	{
		GoalBoneParents.Reset();
		GoalBoneParents.Append(GEicharParents, UE_ARRAY_COUNT(GEicharParents));
	}
	else if (IsOttselSidekickModel(ModelName))
	{
		GoalBoneParents.Reset();
		GoalBoneParents.Append(GSidekickParents, UE_ARRAY_COUNT(GSidekickParents));
	}
}

void UJakPoseableMeshComponent::RefreshBoneTransforms(FActorComponentTickFunction* TickFunction)
{
	if (!GetSkinnedAsset() || GetNumComponentSpaceTransforms() == 0)
	{
		return;
	}

	if (bUseDirectCompSpace && DirectCompSpaceTransforms.Num() == GetNumComponentSpaceTransforms())
	{
		TArray<FTransform>& EditableBases = GetEditableComponentSpaceTransforms();
		FMemory::Memcpy(EditableBases.GetData(), DirectCompSpaceTransforms.GetData(), DirectCompSpaceTransforms.Num() * sizeof(FTransform));
		bNeedToFlipSpaceBaseBuffers = true;
		FinalizeBoneTransform();
		UpdateChildTransforms();
		UpdateBounds();
		MarkRenderTransformDirty();
		MarkRenderDynamicDataDirty();
		return;
	}

	Super::RefreshBoneTransforms(TickFunction);
}

void AJakBridgeActorVisual::BuildBoneMap(USkeletalMesh* SkelMesh)
{
	UEBoneToGoalBone.Reset();
	UEBoneParents.Reset();
	UEBoneNames.Reset();
	UEBoneLiveFollowAlpha.Reset();
	UERefLocal.Reset();
	UERefCompSpace.Reset();
	UERefLocalMatrix.Reset();
	UERefCompMatrix.Reset();
	TempCompMatrix.Reset();
	TempPrevCompMatrix.Reset();
	if (!SkelMesh)
	{
		return;
	}

	const FReferenceSkeleton& RefSkel = SkelMesh->GetRefSkeleton();
	const int32 NumUEBones = RefSkel.GetNum();
	UEBoneToGoalBone.Init(-1, NumUEBones);
	UEBoneParents.SetNum(NumUEBones);
	UEBoneNames.SetNum(NumUEBones);
	UEBoneLiveFollowAlpha.Init(1.0f, NumUEBones);
	CachedMorphTargets.Reset();

	const TArray<TObjectPtr<UMorphTarget>>& SkelMorphs = SkelMesh->GetMorphTargets();
	if (SkelMorphs.Num() > 0)
	{
		CachedMorphTargets.SetNum(SkelMorphs.Num());
		for (int32 m = 0; m < SkelMorphs.Num(); ++m)
		{
			UMorphTarget* MT = SkelMorphs[m].Get();
			if (!MT) continue;
			const FString MName = MT->GetName();
			int32 SlotIdx = m;
			int32 UnderscoreIdx = INDEX_NONE;
			if (MName.FindLastChar(TEXT('_'), UnderscoreIdx))
			{
				const FString Suffix = MName.Mid(UnderscoreIdx + 1);
				if (Suffix.IsNumeric())
				{
					SlotIdx = FCString::Atoi(*Suffix);
				}
			}
			if (SlotIdx >= 0 && SlotIdx < 256)
			{
				if (SlotIdx >= CachedMorphTargets.Num())
				{
					CachedMorphTargets.SetNum(SlotIdx + 1);
				}
				CachedMorphTargets[SlotIdx] = MT;
			}
		}
	}

	const TArray<FTransform>& RefLocal = RefSkel.GetRefBonePose();
	UERefLocal = RefLocal;
	UERefCompSpace.SetNum(NumUEBones);
	UERefLocalMatrix.SetNum(NumUEBones);
	UERefCompMatrix.SetNum(NumUEBones);
	TempCompMatrix.SetNum(NumUEBones);
	TempPrevCompMatrix.SetNum(NumUEBones);
	for (int32 i = 0; i < NumUEBones; ++i)
	{
		UEBoneNames[i] = RefSkel.GetBoneName(i);
		const int32 ParentIdx = RefSkel.GetParentIndex(i);
		UEBoneParents[i] = ParentIdx;
		UERefCompSpace[i] = (ParentIdx >= 0) ? (RefLocal[i] * UERefCompSpace[ParentIdx]) : RefLocal[i];
		UERefLocalMatrix[i] = RefLocal[i].ToMatrixWithScale();
		UERefCompMatrix[i] = (ParentIdx >= 0) ? (UERefLocalMatrix[i] * UERefCompMatrix[ParentIdx]) : UERefLocalMatrix[i];
	}

	struct FParsedJointCache
	{
		TMap<FName, int32> NameToGoalIdx;
		TArray<int32> Parents;
	};
	static TMap<FString, FParsedJointCache> GJointJsonCache;

	EJakGameId GameId = EJakGameId::Jak1;
	if (UWorld* W = GetWorld())
	{
		if (UGameInstance* GI = W->GetGameInstance())
		{
			if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
			{
				GameId = Bridge->GetActiveGameId();
			}
		}
	}
	const FString CacheKey = FString::Printf(TEXT("%d:%s"), static_cast<int32>(GameId), *ModelName);

	TMap<FName, int32> NameToGoalIdx;
	GoalBoneParents.Reset();
	if (GameId == EJakGameId::Jak1 && ModelName.StartsWith(TEXT("eichar")))
	{
		for (int32 i = 1; i < static_cast<int32>(UE_ARRAY_COUNT(GEicharJointNames)); ++i)
		{
			NameToGoalIdx.Add(FName(GEicharJointNames[i]), i);
		}
		GoalBoneParents.Append(GEicharParents, UE_ARRAY_COUNT(GEicharParents));
	}
	else if (GameId == EJakGameId::Jak1 && IsOttselSidekickModel(ModelName))
	{
		for (int32 i = 1; i < static_cast<int32>(UE_ARRAY_COUNT(GSidekickJointNames)); ++i)
		{
			NameToGoalIdx.Add(FName(GSidekickJointNames[i]), i);
		}
		GoalBoneParents.Append(GSidekickParents, UE_ARRAY_COUNT(GSidekickParents));
	}
	else
	{
		const FParsedJointCache* Cached = GJointJsonCache.Find(CacheKey);
		if (Cached && !Cached->NameToGoalIdx.IsEmpty())
		{
			NameToGoalIdx = Cached->NameToGoalIdx;
			GoalBoneParents = Cached->Parents;
		}
		else
		{
			// Dynamically load OpenGOAL joint dump JSON once per (GameId, ModelName)
			const FString DumpDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(UJakBridgeSubsystem::ResolveProjectRootDir(), TEXT("tools/joint_dumps")));
			TArray<FString> StemCands;
			StemCands.Add(ModelName);
			FString Lod0Name = ModelName;
			Lod0Name.ReplaceInline(TEXT("-lod1"), TEXT("-lod0"));
			Lod0Name.ReplaceInline(TEXT("-lod2"), TEXT("-lod0"));
			Lod0Name.ReplaceInline(TEXT("-lod3"), TEXT("-lod0"));
			if (Lod0Name != ModelName)
			{
				StemCands.Add(Lod0Name);
			}
			else if (!ModelName.EndsWith(TEXT("-lod0"), ESearchCase::IgnoreCase) &&
				!ModelName.EndsWith(TEXT("-geo"), ESearchCase::IgnoreCase))
			{
				StemCands.Add(ModelName + TEXT("-lod0"));
				StemCands.Add(ModelName + TEXT("-geo"));
			}
			TArray<FString> Candidates;
			if (GameId == EJakGameId::Jak2)
			{
				for (const FString& S : StemCands) Candidates.Add(FString::Printf(TEXT("jak2/%s"), *S));
			}
			else if (GameId == EJakGameId::Jak3)
			{
				for (const FString& S : StemCands) Candidates.Add(FString::Printf(TEXT("jak3/%s"), *S));
			}
			else if (GameId == EJakGameId::JakX)
			{
				for (const FString& S : StemCands) Candidates.Add(FString::Printf(TEXT("jakx/%s"), *S));
			}
			for (const FString& S : StemCands) Candidates.Add(S);

			FParsedJointCache Parsed;
			for (const FString& Cand : Candidates)
			{
				const FString JsonPath = FPaths::Combine(DumpDir, Cand + TEXT(".json"));
				FString JsonText;
				if (!FPaths::FileExists(JsonPath) || !FFileHelper::LoadFileToString(JsonText, *JsonPath))
				{
					continue;
				}
				TSharedPtr<FJsonObject> RootObj;
				TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
				if (FJsonSerializer::Deserialize(Reader, RootObj) && RootObj.IsValid())
				{
					const int32 NumGoalBones = RootObj->GetIntegerField(TEXT("num_bones"));
					if (NumGoalBones > 0 && NumGoalBones <= 256)
					{
						Parsed.Parents.Init(-1, NumGoalBones);
					}
					const TArray<TSharedPtr<FJsonValue>>* JointsArr = nullptr;
					if (RootObj->TryGetArrayField(TEXT("joints"), JointsArr))
					{
						for (const TSharedPtr<FJsonValue>& Val : *JointsArr)
						{
							const TSharedPtr<FJsonObject>& JObj = Val->AsObject();
							if (!JObj.IsValid()) continue;
							const int32 BoneIdx = JObj->GetIntegerField(TEXT("bone_index"));
							const int32 ParentIdx = JObj->GetIntegerField(TEXT("parent_bone_index"));
							const FString JName = JObj->GetStringField(TEXT("name"));
							if (!JName.IsEmpty() && BoneIdx > 0)
							{
								Parsed.NameToGoalIdx.Add(FName(*JName), BoneIdx);
								if (BoneIdx < Parsed.Parents.Num())
								{
									Parsed.Parents[BoneIdx] = ParentIdx;
								}
							}
						}
					}
					break;
				}
			}
			if (!Parsed.NameToGoalIdx.IsEmpty())
			{
				GJointJsonCache.Add(CacheKey, Parsed);
			}
			NameToGoalIdx = MoveTemp(Parsed.NameToGoalIdx);
			GoalBoneParents = MoveTemp(Parsed.Parents);
		}
	}

	// Load data-driven character bone overrides once from tools/character_bone_overrides.json
	struct FBoneOverrideRule
	{
		FString MatchSubstr;
		TMap<FName, float> BoneAlphas;
	};
	static bool bLoadedBoneOverrides = false;
	static TArray<FBoneOverrideRule> GBoneOverrideRules;
	if (!bLoadedBoneOverrides)
	{
		bLoadedBoneOverrides = true;
		const FString OverridePath = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(UJakBridgeSubsystem::ResolveProjectRootDir(), TEXT("tools/character_bone_overrides.json")));
		FString JsonText;
		if (FPaths::FileExists(OverridePath) && FFileHelper::LoadFileToString(JsonText, *OverridePath))
		{
			TSharedPtr<FJsonObject> RootObj;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
			if (FJsonSerializer::Deserialize(Reader, RootObj) && RootObj.IsValid())
			{
				const TArray<TSharedPtr<FJsonValue>>* RulesArr = nullptr;
				if (RootObj->TryGetArrayField(TEXT("overrides"), RulesArr))
				{
					for (const TSharedPtr<FJsonValue>& RuleVal : *RulesArr)
					{
						const TSharedPtr<FJsonObject>& RuleObj = RuleVal->AsObject();
						if (!RuleObj.IsValid()) continue;
						FBoneOverrideRule Rule;
						Rule.MatchSubstr = RuleObj->GetStringField(TEXT("match")).ToLower();
						const TSharedPtr<FJsonObject>* BonesObj = nullptr;
						if (RuleObj->TryGetObjectField(TEXT("bones"), BonesObj) && BonesObj && BonesObj->IsValid())
						{
							for (const auto& Pair : (*BonesObj)->Values)
							{
								double Val = 1.0;
								if (Pair.Value.IsValid() && Pair.Value->TryGetNumber(Val))
								{
									Rule.BoneAlphas.Add(FName(*Pair.Key), static_cast<float>(Val));
								}
							}
						}
						if (!Rule.MatchSubstr.IsEmpty() && !Rule.BoneAlphas.IsEmpty())
						{
							GBoneOverrideRules.Add(MoveTemp(Rule));
						}
					}
				}
			}
		}
	}

	const FString MeshPathLower = SkelMesh->GetPathName().ToLower();
	const FString ModelNameLower = ModelName.ToLower();
	const bool bIsJakV3 = SkelMesh->GetName().Contains(TEXT("jak_v3"), ESearchCase::IgnoreCase);
	int32 MappedCount = 0;
	for (int32 UEBoneIdx = 0; UEBoneIdx < NumUEBones; ++UEBoneIdx)
	{
		const FName BoneName = RefSkel.GetBoneName(UEBoneIdx);
		if (const int32* FoundIdx = NameToGoalIdx.Find(BoneName))
		{
			UEBoneToGoalBone[UEBoneIdx] = *FoundIdx;
			MappedCount++;
		}
		else if (BoneName == TEXT("Armature") || BoneName == TEXT("Root"))
		{
			// Map GLB Armature wrapper node to OpenGOAL 'main' (bone 3) if needed, or leave unmapped
			UEBoneToGoalBone[UEBoneIdx] = -1;
		}
		else if (NameToGoalIdx.IsEmpty())
		{
			// Generic fallback for NPCs/boats without explicit name table: 1:1 index offset
			UEBoneToGoalBone[UEBoneIdx] = UEBoneIdx + 1;
		}

		// High-poly Jak V3 carries wide shoulder weights on OpenGOAL's wild cloth-tip bones (collarL/collarR/LshoulderPad).
		if (bIsJakV3)
		{
			if (BoneName == TEXT("collarL") || BoneName == TEXT("collarR"))
			{
				UEBoneLiveFollowAlpha[UEBoneIdx] = 0.0f;
			}
			else if (BoneName == TEXT("LshoulderPad"))
			{
				UEBoneLiveFollowAlpha[UEBoneIdx] = 0.15f;
			}
		}

		for (const FBoneOverrideRule& Rule : GBoneOverrideRules)
		{
			if (MeshPathLower.Contains(Rule.MatchSubstr) || ModelNameLower.Contains(Rule.MatchSubstr))
			{
				if (const float* AlphaPtr = Rule.BoneAlphas.Find(BoneName))
				{
					UEBoneLiveFollowAlpha[UEBoneIdx] = FMath::Clamp(*AlphaPtr, 0.0f, 1.0f);
				}
			}
		}
	}

	UE_LOG(LogJakBridge, Log, TEXT("Mapped %d / %d UE bones, %d morphs for '%s' (JakV3ShoulderDamp=%d)"),
		MappedCount, NumUEBones, CachedMorphTargets.Num(), *ModelName, bIsJakV3 ? 1 : 0);
}

static FTransform BlendTransform(const FTransform& A, const FTransform& B, float Alpha)
{
	FQuat Rot = FQuat::Slerp(A.GetRotation(), B.GetRotation(), Alpha);
	Rot.Normalize();
	return FTransform(
		Rot,
		FMath::Lerp(A.GetLocation(), B.GetLocation(), Alpha),
		FMath::Lerp(A.GetScale3D(), B.GetScale3D(), Alpha));
}

void AJakBridgeActorVisual::UpdateEcoGlow(uint8 EcoType, float EcoLevel, float DarkEco, float LightEco, uint8 GunType)
{
	if (!EcoGlowLight)
	{
		return;
	}
	if (EcoType != JAK_ECO_NONE && EcoLevel > 0.01f)
	{
		FLinearColor Color(0.2f, 1.0f, 0.3f, 1.0f);
		switch (EcoType)
		{
			case JAK_ECO_YELLOW: Color = FLinearColor(1.0f, 0.85f, 0.1f, 1.0f); break;
			case JAK_ECO_RED:    Color = FLinearColor(1.0f, 0.2f, 0.05f, 1.0f); break;
			case JAK_ECO_BLUE:   Color = FLinearColor(0.15f, 0.65f, 1.0f, 1.0f); break;
			case JAK_ECO_GREEN:  Color = FLinearColor(0.15f, 1.0f, 0.3f, 1.0f); break;
			case JAK_ECO_DARK:   Color = FLinearColor(0.65f, 0.1f, 1.0f, 1.0f); break;
			default: break;
		}
		EcoGlowLight->SetLightColor(Color);
		EcoGlowLight->SetIntensity(3500.0f * FMath::Clamp(EcoLevel, 0.25f, 1.0f));
		EcoGlowLight->SetVisibility(true, true);
		return;
	}

	if (LightEco > 1.0f && LightEco >= DarkEco)
	{
		EcoGlowLight->SetLightColor(FLinearColor(0.58f, 0.94f, 1.0f, 1.0f));
		EcoGlowLight->SetIntensity(2200.0f * FMath::Clamp(LightEco / 100.0f, 0.25f, 1.0f));
		EcoGlowLight->SetVisibility(true, true);
		return;
	}
	if (DarkEco > 1.0f)
	{
		EcoGlowLight->SetLightColor(FLinearColor(0.68f, 0.14f, 1.0f, 1.0f));
		EcoGlowLight->SetIntensity(2200.0f * FMath::Clamp(DarkEco / 100.0f, 0.25f, 1.0f));
		EcoGlowLight->SetVisibility(true, true);
		return;
	}
	if (GunType > 0)
	{
		FLinearColor GunCol(0.95f, 0.85f, 0.25f, 1.0f);
		switch (GunType)
		{
			case 2: case 27: case 32: case 33: GunCol = FLinearColor(1.0f, 0.26f, 0.14f, 1.0f); break;
			case 3: case 28: case 34: case 35: GunCol = FLinearColor(0.22f, 0.72f, 1.0f, 1.0f); break;
			case 4: case 29: case 36: case 37: GunCol = FLinearColor(0.76f, 0.24f, 1.0f, 1.0f); break;
			default: break;
		}
		EcoGlowLight->SetLightColor(GunCol);
		EcoGlowLight->SetIntensity(950.0f);
		EcoGlowLight->SetVisibility(true, true);
		return;
	}

	EcoGlowLight->SetVisibility(false, true);
}

void AJakBridgeActorVisual::UpdateTrilogyPowerGlow(uint32 TrilogyFlags)
{
	if (!EcoGlowLight)
	{
		return;
	}
	if ((TrilogyFlags & (JAK_TRILOGY_FLAG_DARK_SURGE | JAK_TRILOGY_FLAG_DARK_JAK)) != 0)
	{
		EcoGlowLight->SetLightColor(FLinearColor(0.68f, 0.14f, 1.0f, 1.0f));
		EcoGlowLight->SetIntensity(4200.0f);
		EcoGlowLight->SetVisibility(true, true);
	}
	else if ((TrilogyFlags & (JAK_TRILOGY_FLAG_LIGHT_GLIDE | JAK_TRILOGY_FLAG_LIGHT_FREEZE | JAK_TRILOGY_FLAG_LIGHT_JAK)) != 0)
	{
		EcoGlowLight->SetLightColor(FLinearColor(0.76f, 0.96f, 1.0f, 1.0f));
		EcoGlowLight->SetIntensity(4000.0f);
		EcoGlowLight->SetVisibility(true, true);
	}
}

void AJakBridgeActorVisual::UpdateEcoTransformVisuals(float DarkMorphAlpha, float LightMorphAlpha, uint32 TrilogyFlags)
{
	if ((TrilogyFlags & (JAK_TRILOGY_FLAG_DARK_SURGE | JAK_TRILOGY_FLAG_DARK_JAK)) != 0)
	{
		DarkMorphAlpha = FMath::Max(DarkMorphAlpha, 1.0f);
	}
	if ((TrilogyFlags & (JAK_TRILOGY_FLAG_LIGHT_GLIDE | JAK_TRILOGY_FLAG_LIGHT_FREEZE | JAK_TRILOGY_FLAG_LIGHT_JAK)) != 0)
	{
		LightMorphAlpha = FMath::Max(LightMorphAlpha, 1.0f);
	}
	DarkMorphAlpha = FMath::Clamp(DarkMorphAlpha, 0.0f, 1.0f);
	LightMorphAlpha = FMath::Clamp(LightMorphAlpha, 0.0f, 1.0f);

	if (EcoMorphMIDs.Num() == 0)
	{
		return;
	}
	if (FMath::IsNearlyEqual(DarkMorphAlpha, LastDarkMorphAlpha, 0.01f) &&
		FMath::IsNearlyEqual(LightMorphAlpha, LastLightMorphAlpha, 0.01f) &&
		TrilogyFlags == LastEcoMorphFlags)
	{
		return;
	}
	LastDarkMorphAlpha = DarkMorphAlpha;
	LastLightMorphAlpha = LightMorphAlpha;
	LastEcoMorphFlags = TrilogyFlags;

	FLinearColor EmissiveTint(0.0f, 0.0f, 0.0f, 1.0f);
	FLinearColor BodyTint = FLinearColor::White;
	float EmissiveStrength = 0.0f;
	if (LightMorphAlpha > 0.01f && LightMorphAlpha >= DarkMorphAlpha)
	{
		EmissiveTint = FLinearColor(0.62f, 0.90f, 1.0f, 1.0f);
		EmissiveStrength = 0.16f * LightMorphAlpha;
		BodyTint = FLinearColor(
			1.0f + 0.22f * LightMorphAlpha,
			1.0f + 0.34f * LightMorphAlpha,
			1.0f + 0.45f * LightMorphAlpha,
			1.0f);
	}
	else if (DarkMorphAlpha > 0.01f)
	{
		EmissiveTint = FLinearColor(0.62f, 0.10f, 1.0f, 1.0f);
		EmissiveStrength = 0.08f * DarkMorphAlpha;
	}

	for (const TObjectPtr<UMaterialInstanceDynamic>& MID : EcoMorphMIDs)
	{
		if (!MID)
		{
			continue;
		}
		MID->SetScalarParameterValue(TEXT("DarkMorphAlpha"), DarkMorphAlpha);
		MID->SetScalarParameterValue(TEXT("LightMorphAlpha"), LightMorphAlpha);
		MID->SetVectorParameterValue(TEXT("Tint"), BodyTint);
		MID->SetVectorParameterValue(TEXT("EcoEmissiveTint"), EmissiveTint);
		MID->SetScalarParameterValue(TEXT("EcoEmissiveStrength"), EmissiveStrength);
	}

	// Keep HD eyes synced immediately on eco form transitions (even frame 0 after ConfigureModel)
	if (bLastAppliedHighResEyes && bIsPlayerJakCached && (LeftEyeMID || RightEyeMID))
	{
		UTexture* TargetEye = nullptr;
		if (DarkMorphAlpha > 0.35f)
		{
			if (!DarkJakEyeTex)
			{
				DarkJakEyeTex = LoadObject<UTexture>(nullptr, TEXT("/Game/Sandover/Textures/Eyes/darkjak_eye.darkjak_eye"));
			}
			TargetEye = DarkJakEyeTex.Get();
		}
		else if (LightMorphAlpha > 0.35f)
		{
			if (!LightJakEyeTex)
			{
				LightJakEyeTex = LoadObject<UTexture>(nullptr, TEXT("/Game/Sandover/Textures/Eyes/lightjak_eye.lightjak_eye"));
			}
			TargetEye = LightJakEyeTex.Get();
		}
		if (LeftEyeMID)
		{
			UTexture* LTex = TargetEye ? TargetEye : DefaultLeftEyeTex.Get();
			if (LTex) LeftEyeMID->SetTextureParameterValue(TEXT("BaseColorTex"), LTex);
		}
		if (RightEyeMID)
		{
			UTexture* RTex = TargetEye ? TargetEye : DefaultRightEyeTex.Get();
			if (RTex) RightEyeMID->SetTextureParameterValue(TEXT("BaseColorTex"), RTex);
		}
	}
}

void AJakBridgeActorVisual::ApplyFrameActor(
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
	UTexture2D* LiveEyeAtlas,
	uint64 ValidEyesMask,
	bool bUseHighResEyes,
	const JakBridgeEyeSlotAnim* LiveEyeAnims)
{
	LastSeenFrameSeq = FrameSeq;

	if ((Actor.flags & JAK_ACTOR_WORLD_BONES) == 0 || Actor.bone_count == 0)
	{
		return;
	}
	if (static_cast<uint32>(Actor.bone_offset) + static_cast<uint32>(Actor.bone_count) > BonePoolSize)
	{
		return;
	}

	(void)SkinPool;
	(void)PrevSkinPool;

	const uint16 Count = Actor.bone_count;
	const JakMat4f* Bones = BonePool + Actor.bone_offset;

	uint16 RootIdx = (Count > 3) ? 3 : 0;
	if (!FJakCoordMath::IsNonZeroGoalMat(Bones[RootIdx]))
	{
		for (uint16 b = 0; b < Count; ++b)
		{
			if (FJakCoordMath::IsNonZeroGoalMat(Bones[b]))
			{
				RootIdx = b;
				break;
			}
		}
	}
	const FTransform CurrRootXf = FJakCoordMath::GoalMat4ToUETransform(Bones[RootIdx]);
	FTransform RootXf = CurrRootXf;

	const JakMat4f* PrevBones = nullptr;
	bool bCanBlend = false;

	if (PrevActor && PrevBonePool &&
		PrevActor->bone_count == Count &&
		(PrevActor->flags & JAK_ACTOR_WORLD_BONES) != 0 &&
		(static_cast<uint32>(PrevActor->bone_offset) + static_cast<uint32>(Count) <= PrevBonePoolSize) &&
		InterpAlpha < 0.999f)
	{
		PrevBones = PrevBonePool + PrevActor->bone_offset;
		const FTransform PrevRootXf = FJakCoordMath::GoalMat4ToUETransform(PrevBones[RootIdx]);
		if (FVector::DistSquared(PrevRootXf.GetLocation(), CurrRootXf.GetLocation()) < (250.0 * 250.0))
		{
			bCanBlend = true;
			RootXf = BlendTransform(PrevRootXf, CurrRootXf, InterpAlpha);
		}
	}

	if (bHasSkeletalMesh)
	{
		if (ZoomerSkinIdx > 0 && ModelName.StartsWith(TEXT("racer"), ESearchCase::IgnoreCase))
		{
			const FTransform UprightCurrXf = FJakCoordMath::RacerBone3ToUprightBikeXf(CurrRootXf);
			const FTransform UprightRootXf = FJakCoordMath::RacerBone3ToUprightBikeXf(RootXf);
			const double SimTime = (FrameSeq > 0) ? (static_cast<double>(FrameSeq) / 60.0) : 0.0;
			float Steer = 0.0f;
			float Throttle = 0.25f;
			float Brake = 0.0f;
			float LeanRoll = 0.0f;
			bool bIsParkedIdle = true;

			if (bHasPrevZoomerRoot && SimTime > PrevZoomerSimTime + 1e-4)
			{
				const float Dt = FMath::Clamp(static_cast<float>(SimTime - PrevZoomerSimTime), 1.0f / 240.0f, 0.25f);
				const FVector DeltaPos = UprightCurrXf.GetLocation() - PrevZoomerRootXf.GetLocation();
				const float SpeedCmS = DeltaPos.Size2D() / Dt;
				if (SpeedCmS < 2500.0f) // Ignore teleport snaps
				{
					const float PrevSpeed = SmoothedZoomerSpeed;
					SmoothedZoomerSpeed = FMath::Lerp(SmoothedZoomerSpeed, SpeedCmS, FMath::Clamp(Dt * 8.0f, 0.0f, 1.0f));
					const float Accel = (SmoothedZoomerSpeed - PrevSpeed) / Dt;

					const float CurrYaw = UprightCurrXf.Rotator().Yaw;
					const float PrevYaw = PrevZoomerRootXf.Rotator().Yaw;
					const float YawRate = FMath::FindDeltaAngleDegrees(PrevYaw, CurrYaw) / Dt;
					const float TargetSteer = FMath::Clamp(YawRate / 110.0f, -1.0f, 1.0f);
					SmoothedZoomerSteer = FMath::Lerp(SmoothedZoomerSteer, TargetSteer, FMath::Clamp(Dt * 10.0f, 0.0f, 1.0f));

					bIsParkedIdle = (SmoothedZoomerSpeed < 22.0f && FMath::Abs(SmoothedZoomerSteer) < 0.08f);
					const float TargetThrottle = bIsParkedIdle ? 0.22f : FMath::Clamp(0.32f + SmoothedZoomerSpeed / 1600.0f, 0.22f, 1.0f);
					const float TargetBrake = (!bIsParkedIdle && Accel < -220.0f) ? FMath::Clamp((-Accel - 220.0f) / 900.0f, 0.0f, 1.0f) : 0.0f;
					SmoothedZoomerThrottle = FMath::Lerp(SmoothedZoomerThrottle, TargetThrottle, FMath::Clamp(Dt * 7.0f, 0.0f, 1.0f));
					SmoothedZoomerBrake = FMath::Lerp(SmoothedZoomerBrake, TargetBrake, FMath::Clamp(Dt * 12.0f, 0.0f, 1.0f));
				}
			}
			LeanRoll = FMath::Clamp(UprightRootXf.Rotator().Roll / 28.0f, -1.0f, 1.0f);
			PrevZoomerRootXf = UprightCurrXf;
			PrevZoomerSimTime = SimTime;
			bHasPrevZoomerRoot = true;

			ApplyZoomerProceduralPoseAndVfx(UprightRootXf, SmoothedZoomerSteer, LeanRoll, SmoothedZoomerThrottle, SmoothedZoomerBrake, static_cast<float>(SimTime), bIsParkedIdle);
			return;
		}

		// Place actor at interpolated OpenGOAL world position and write exact Component-Space transforms
		// directly into UJakPoseableMeshComponent, completely bypassing UPoseableMeshComponent's local->comp multiply
		const FVector ActorLoc = RootXf.GetLocation();
		const FVector CurrActorLoc = CurrRootXf.GetLocation();
		const FVector PrevActorLoc = (bCanBlend && PrevBones)
			? FJakCoordMath::GoalPosToUE(PrevBones[RootIdx].m[3])
			: CurrActorLoc;
		SetActorLocationAndRotation(ActorLoc, FQuat::Identity);

		const int32 NumUEBones = UEBoneToGoalBone.Num();
		if (PoseableMesh->BoneSpaceTransforms.Num() != NumUEBones)
		{
			PoseableMesh->AllocateTransformData();
		}
		if (PoseableMesh->DirectCompSpaceTransforms.Num() != NumUEBones)
		{
			PoseableMesh->DirectCompSpaceTransforms.SetNum(NumUEBones);
		}
		PoseableMesh->bUseDirectCompSpace = true;

		if (PoseableMesh->DirectCompSpaceTransforms.Num() == NumUEBones && TempCompMatrix.Num() == NumUEBones)
		{
			auto ComputeCompMatrix = [&](int32 UEBoneIdx, int32 GoalIdx, int32 ParentIdx, float FollowAlpha, const JakMat4f* FrameBones, const FVector& FrameLoc, const TArray<FMatrix>& MatrixCache) -> FMatrix
			{
				const FMatrix RigidMat = (UEBoneIdx == 0)
					? FMatrix::Identity
					: ((ParentIdx >= 0) ? (UERefLocalMatrix[UEBoneIdx] * MatrixCache[ParentIdx]) : UERefLocalMatrix[UEBoneIdx]);

				const bool bValid = FrameBones && (GoalIdx >= 0 && GoalIdx < static_cast<int32>(Count)) &&
					FJakCoordMath::IsNonZeroGoalMat(FrameBones[GoalIdx]);
				if (!bValid || FollowAlpha <= 0.001f)
				{
					return RigidMat;
				}

				FMatrix LiveMat = FJakCoordMath::GoalMat4ToUEMatrix(FrameBones[GoalIdx]);
				LiveMat.M[3][0] -= FrameLoc.X;
				LiveMat.M[3][1] -= FrameLoc.Y;
				LiveMat.M[3][2] -= FrameLoc.Z;

				if (FollowAlpha >= 0.999f || ParentIdx < 0)
				{
					return LiveMat;
				}

				const FTransform LiveXf = FJakCoordMath::UEMatrixToSafeTransform(LiveMat);
				const FTransform RigidXf = FJakCoordMath::UEMatrixToSafeTransform(RigidMat);
				return BlendTransform(RigidXf, LiveXf, FollowAlpha).ToMatrixWithScale();
			};

			for (int32 UEBoneIdx = 0; UEBoneIdx < NumUEBones; ++UEBoneIdx)
			{
				const int32 GoalIdx = UEBoneToGoalBone[UEBoneIdx];
				const int32 ParentIdx = UEBoneParents[UEBoneIdx];
				const float FollowAlpha = (UEBoneIdx < UEBoneLiveFollowAlpha.Num()) ? UEBoneLiveFollowAlpha[UEBoneIdx] : 1.0f;

				const FMatrix CompMat = ComputeCompMatrix(UEBoneIdx, GoalIdx, ParentIdx, FollowAlpha, Bones, CurrActorLoc, TempCompMatrix);
				TempCompMatrix[UEBoneIdx] = CompMat;
				FTransform FinalCompXf = FJakCoordMath::UEMatrixToSafeTransform(CompMat);

				if (bCanBlend)
				{
					const FMatrix PrevCompMat = ComputeCompMatrix(UEBoneIdx, GoalIdx, ParentIdx, FollowAlpha, PrevBones, PrevActorLoc, TempPrevCompMatrix);
					TempPrevCompMatrix[UEBoneIdx] = PrevCompMat;
					const FTransform PrevCompXf = FJakCoordMath::UEMatrixToSafeTransform(PrevCompMat);
					FinalCompXf = BlendTransform(PrevCompXf, FinalCompXf, InterpAlpha);
				}

				PoseableMesh->DirectCompSpaceTransforms[UEBoneIdx] = FinalCompXf;
			}

			if (CachedMorphTargets.Num() > 0)
			{
				PoseableMesh->ActiveMorphTargets.Reset();
				PoseableMesh->MorphTargetWeights.SetNumZeroed(CachedMorphTargets.Num());
				if ((Actor.flags & JAK_ACTOR_HAS_BLERC) != 0 && Actor.blerc_count > 0)
				{
					// PS2 Merc blerc weights are scaled such that 8192.0f == 1.0 (100% morph weight in GLTF/UE).
					constexpr float InvBlercScale = 1.0f / 8192.0f;
					const uint32 MCount = FMath::Min<uint32>(Actor.blerc_count, static_cast<uint32>(CachedMorphTargets.Num()));
					for (uint32 m = 0; m < MCount; ++m)
					{
						UMorphTarget* MT = CachedMorphTargets[m].Get();
						if (!MT) continue;
						const float RawW = Actor.blerc_weights[m];
						float W = RawW * InvBlercScale;
						if (bCanBlend && PrevActor && (PrevActor->flags & JAK_ACTOR_HAS_BLERC) != 0 && m < PrevActor->blerc_count)
						{
							W = FMath::Lerp(PrevActor->blerc_weights[m] * InvBlercScale, W, InterpAlpha);
						}
						W = FMath::Clamp(W, -1.5f, 1.5f);
						PoseableMesh->MorphTargetWeights[m] = W;
						if (FMath::Abs(W) > 0.001f)
						{
							PoseableMesh->ActiveMorphTargets.Add(MT, static_cast<int32>(m));
							if (!bLoggedNonZeroBlerc)
							{
								bLoggedNonZeroBlerc = true;
								UE_LOG(LogJakBridge, Log, TEXT("[Morphs] Model '%s' active blerc[%u] '%s' weight=%.3f raw=%.1f (total=%d)"),
									*ModelName, m, *MT->GetName(), W, RawW, CachedMorphTargets.Num());
							}
						}
					}
				}
			}

			if (LeftEyeMID || RightEyeMID)
			{
				if (bUseHighResEyes)
				{
					const FLinearColor FullRect(0.0f, 0.0f, 1.0f, 1.0f);
					UTexture* TargetLeftTex = DefaultLeftEyeTex.Get();
					UTexture* TargetRightTex = DefaultRightEyeTex.Get();
					if (bIsPlayerJakCached)
					{
						if (LastDarkMorphAlpha > 0.35f)
						{
							if (!DarkJakEyeTex)
							{
								DarkJakEyeTex = LoadObject<UTexture>(nullptr, TEXT("/Game/Sandover/Textures/Eyes/darkjak_eye.darkjak_eye"));
							}
							if (DarkJakEyeTex)
							{
								TargetLeftTex = DarkJakEyeTex.Get();
								TargetRightTex = DarkJakEyeTex.Get();
							}
						}
						else if (LastLightMorphAlpha > 0.35f)
						{
							if (!LightJakEyeTex)
							{
								LightJakEyeTex = LoadObject<UTexture>(nullptr, TEXT("/Game/Sandover/Textures/Eyes/lightjak_eye.lightjak_eye"));
							}
							if (LightJakEyeTex)
							{
								TargetLeftTex = LightJakEyeTex.Get();
								TargetRightTex = LightJakEyeTex.Get();
							}
						}
					}
					auto ApplyHDEyeMID = [&](UMaterialInstanceDynamic* EyeMID, UTexture* HDTex, uint8 EyeSlot)
					{
						if (!EyeMID)
						{
							return;
						}
						if (HDTex)
						{
							EyeMID->SetTextureParameterValue(TEXT("BaseColorTex"), HDTex);
						}
						if (LiveEyeAtlas && LiveEyeAnims && EyeSlot < JAK_EYE_MAX_SLOTS &&
							(ValidEyesMask & (1ULL << EyeSlot)) != 0 &&
							(LiveEyeAnims[EyeSlot].flags & JAK_EYE_ANIM_HAS_IRIS) != 0)
						{
							const uint32 Col = EyeSlot % JAK_EYE_ATLAS_COLS;
							const uint32 Row = EyeSlot / JAK_EYE_ATLAS_COLS;
							const FLinearColor Rect(
								static_cast<float>(Col) / static_cast<float>(JAK_EYE_ATLAS_COLS),
								static_cast<float>(Row) / static_cast<float>(JAK_EYE_ATLAS_ROWS),
								1.0f / static_cast<float>(JAK_EYE_ATLAS_COLS),
								1.0f / static_cast<float>(JAK_EYE_ATLAS_ROWS));
							const JakBridgeEyeSlotAnim& A = LiveEyeAnims[EyeSlot];
							EyeMID->SetTextureParameterValue(TEXT("LiveEyeAtlasTex"), LiveEyeAtlas);
							EyeMID->SetVectorParameterValue(TEXT("EyeUVRect"), Rect);
							EyeMID->SetVectorParameterValue(TEXT("EyeIrisTransform"), FLinearColor(A.iris_cx, A.iris_cy, A.iris_sx, A.iris_sy));
							EyeMID->SetVectorParameterValue(TEXT("EyeLidRect"), FLinearColor(A.lid_x0, A.lid_y0, A.lid_x1, A.lid_y1));
							EyeMID->SetVectorParameterValue(TEXT("EyeAnimParams"), FLinearColor(1.0f, A.pupil_ratio, (A.flags & JAK_EYE_ANIM_HAS_LID) ? 1.0f : 0.0f, 0.0f));
						}
						else
						{
							EyeMID->SetVectorParameterValue(TEXT("EyeUVRect"), FullRect);
							EyeMID->SetVectorParameterValue(TEXT("EyeIrisTransform"), FLinearColor(0.5f, 0.5f, 1.0f, 1.0f));
							EyeMID->SetVectorParameterValue(TEXT("EyeLidRect"), FLinearColor(0.0f, -1.0f, 1.0f, -1.0f));
							EyeMID->SetVectorParameterValue(TEXT("EyeAnimParams"), FLinearColor(0.0f, 1.0f, 0.0f, 0.0f));
						}
					};
					ApplyHDEyeMID(LeftEyeMID.Get(), TargetLeftTex, Actor.eye_slot_left);
					ApplyHDEyeMID(RightEyeMID.Get(), TargetRightTex, Actor.eye_slot_right);
					bLastAppliedHighResEyes = true;
				}
				else if (LiveEyeAtlas)
				{
					auto ApplyEyeMID = [&](UMaterialInstanceDynamic* EyeMID, uint8 EyeSlot)
					{
						if (!EyeMID || EyeSlot >= JAK_EYE_MAX_SLOTS || (ValidEyesMask & (1ULL << EyeSlot)) == 0)
						{
							return;
						}
						const uint32 Col = EyeSlot % JAK_EYE_ATLAS_COLS;
						const uint32 Row = EyeSlot / JAK_EYE_ATLAS_COLS;
						const FLinearColor Rect(
							static_cast<float>(Col) / static_cast<float>(JAK_EYE_ATLAS_COLS),
							static_cast<float>(Row) / static_cast<float>(JAK_EYE_ATLAS_ROWS),
							1.0f / static_cast<float>(JAK_EYE_ATLAS_COLS),
							1.0f / static_cast<float>(JAK_EYE_ATLAS_ROWS));
						EyeMID->SetTextureParameterValue(TEXT("BaseColorTex"), LiveEyeAtlas);
						EyeMID->SetVectorParameterValue(TEXT("EyeUVRect"), Rect);
						EyeMID->SetVectorParameterValue(TEXT("EyeAnimParams"), FLinearColor(0.0f, 1.0f, 0.0f, 0.0f));
					};
					ApplyEyeMID(LeftEyeMID.Get(), Actor.eye_slot_left);
					ApplyEyeMID(RightEyeMID.Get(), Actor.eye_slot_right);
					bLastAppliedHighResEyes = false;
				}
			}

			PoseableMesh->MarkRefreshTransformDirty();
			PoseableMesh->RefreshBoneTransforms(nullptr);
		}
	}
	else if (bHasStaticMesh)
	{
		SetActorTransform(RootXf);
	}
	else
	{
		SetActorTransform(RootXf);
	}

	if (ModelName.StartsWith(TEXT("darkecocan-glow"), ESearchCase::IgnoreCase) && EcoGlowLight)
	{
		const float Pulse = 0.65f + 0.35f * FMath::Sin(static_cast<float>(FrameSeq) * 0.14f);
		EcoGlowLight->SetLightColor(FLinearColor(1.0f, 0.10f, 0.03f, 1.0f));
		EcoGlowLight->SetAttenuationRadius(650.0f);
		EcoGlowLight->SetIntensity(3800.0f * Pulse);
		EcoGlowLight->SetVisibility(true, true);
	}

	if (bDrawDebugBones)
	{
		if (UWorld* World = GetWorld())
		{
			const FColor BoneColor = ModelName.StartsWith(TEXT("eichar"))
				? FColor::Cyan
				: (IsOttselSidekickModel(ModelName) ? FColor::Orange : FColor::Green);

			if (!bHasSkeletalMesh && !bHasStaticMesh)
			{
				DrawDebugSphere(World, RootXf.GetLocation(), 18.0f, 8, BoneColor, false, -1.0f, 0, 1.5f);
				DrawDebugString(World, RootXf.GetLocation() + FVector(0, 0, 35.0f), ModelName, nullptr, FColor::White, 0.0f, true);
			}

			for (int32 b = 1; b < static_cast<int32>(Count); ++b)
			{
				const FVector Pos = FJakCoordMath::GoalPosToUE(Bones[b].m[3]);
				DrawDebugPoint(World, Pos, 4.0f, BoneColor, false, -1.0f);
				if (b < GoalBoneParents.Num())
				{
					const int32 Parent = GoalBoneParents[b];
					if (Parent >= 1 && Parent < static_cast<int32>(Count))
					{
						const FVector ParentPos = FJakCoordMath::GoalPosToUE(Bones[Parent].m[3]);
						DrawDebugLine(World, ParentPos, Pos, BoneColor, false, -1.0f, 0, 1.5f);
					}
				}
			}
		}
	}
}

void AJakBridgeActorVisual::ApplyLiveCarTextures(const UJakBridgeSubsystem* Bridge, const FString& ActorLevelName)
{
	if (DestTexBindings.IsEmpty() || !Bridge)
	{
		return;
	}
	const uint64 Seq = Bridge->GetLiveCarTexSeq();
	if (Seq == 0 || Seq == LastAppliedCarTexSeq)
	{
		return;
	}
	for (const FJakDestTexBinding& Binding : DestTexBindings)
	{
		if (UMaterialInstanceDynamic* MID = Binding.MID.Get())
		{
			if (UTexture2D* LiveTex = Bridge->FindLiveCarTexture(Binding.DestTexName, ActorLevelName))
			{
				MID->SetTextureParameterValue(TEXT("BaseColorTex"), LiveTex);
				MID->SetTextureParameterValue(TEXT("BaseColorTexture"), LiveTex);
			}
		}
	}
	LastAppliedCarTexSeq = Seq;
}

namespace
{
	struct FZoomerVfxSpec
	{
		int32 SkinIdx = 0;
		FString Key;
		TArray<FVector> Thrusters;
		TArray<FVector> Exhausts;
		FVector HeadlightPos = FVector(0.0f, 180.0f, 0.0f);
		FVector TaillightPos = FVector(0.0f, -250.0f, 25.0f);
		FVector HoverPos = FVector(0.0f, -50.0f, -75.0f);
		FVector RiderOffsetCm = FVector::ZeroVector;
		FLinearColor ThrusterCore = FLinearColor(1.0f, 0.92f, 0.55f, 1.0f);
		FLinearColor ThrusterOuter = FLinearColor(1.0f, 0.38f, 0.06f, 1.0f);
		FLinearColor HeadlightColor = FLinearColor(1.0f, 0.92f, 0.72f, 1.0f);
		FLinearColor TaillightColor = FLinearColor(1.0f, 0.12f, 0.06f, 1.0f);
		FLinearColor HoverColor = FLinearColor(0.25f, 0.68f, 1.0f, 1.0f);
		float FlameWidthCm = 36.0f;
		float FlameLengthCm = 140.0f;
	};

	static const TArray<FZoomerVfxSpec>& GetZoomerVfxSpecs()
	{
		static bool bLoaded = false;
		static TArray<FZoomerVfxSpec> Specs;
		if (bLoaded)
		{
			return Specs;
		}
		bLoaded = true;

		auto ReadVec = [](const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, const FVector& DefaultVal) -> FVector
		{
			const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
			if (Obj.IsValid() && Obj->TryGetArrayField(Field, Arr) && Arr && Arr->Num() >= 3)
			{
				return FVector(
					static_cast<float>((*Arr)[0]->AsNumber()),
					static_cast<float>((*Arr)[1]->AsNumber()),
					static_cast<float>((*Arr)[2]->AsNumber()));
			}
			return DefaultVal;
		};
		auto ReadCol = [](const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, const FLinearColor& DefaultCol) -> FLinearColor
		{
			const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
			if (Obj.IsValid() && Obj->TryGetArrayField(Field, Arr) && Arr && Arr->Num() >= 3)
			{
				const float A = (Arr->Num() >= 4) ? static_cast<float>((*Arr)[3]->AsNumber()) : 1.0f;
				return FLinearColor(
					static_cast<float>((*Arr)[0]->AsNumber()),
					static_cast<float>((*Arr)[1]->AsNumber()),
					static_cast<float>((*Arr)[2]->AsNumber()),
					A);
			}
			return DefaultCol;
		};

		FString ManifestPath = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(UJakBridgeSubsystem::ResolveProjectRootDir(), TEXT("JakHybridUE/RawAssets/ZoomerSkins/zoomer_vfx_manifest.json")));
		if (!FPaths::FileExists(ManifestPath))
		{
			ManifestPath = FPaths::ConvertRelativePathToFull(
				FPaths::Combine(FPaths::ProjectDir(), TEXT("RawAssets/ZoomerSkins/zoomer_vfx_manifest.json")));
		}
		FString JsonText;
		if (FPaths::FileExists(ManifestPath) && FFileHelper::LoadFileToString(JsonText, *ManifestPath))
		{
			TSharedPtr<FJsonObject> Root;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
			if (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid())
			{
				const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
				if (Root->TryGetArrayField(TEXT("zoomers"), Arr) && Arr)
				{
					for (const TSharedPtr<FJsonValue>& V : *Arr)
					{
						const TSharedPtr<FJsonObject>& Obj = V->AsObject();
						if (!Obj.IsValid()) continue;
						FZoomerVfxSpec S;
						S.SkinIdx = Obj->GetIntegerField(TEXT("skin_idx"));
						S.Key = Obj->GetStringField(TEXT("key"));
						double FW = 36.0, FL = 140.0;
						Obj->TryGetNumberField(TEXT("flame_width_cm"), FW);
						Obj->TryGetNumberField(TEXT("flame_length_cm"), FL);
						S.FlameWidthCm = static_cast<float>(FW);
						S.FlameLengthCm = static_cast<float>(FL);
						S.HeadlightPos = ReadVec(Obj, TEXT("headlight_ue_cm"), S.HeadlightPos);
						S.TaillightPos = ReadVec(Obj, TEXT("taillight_ue_cm"), S.TaillightPos);
						S.HoverPos = ReadVec(Obj, TEXT("hover_ue_cm"), S.HoverPos);
						S.RiderOffsetCm = ReadVec(Obj, TEXT("rider_offset_ue_cm"), FVector::ZeroVector);
						S.ThrusterCore = ReadCol(Obj, TEXT("thruster_core"), S.ThrusterCore);
						S.ThrusterOuter = ReadCol(Obj, TEXT("thruster_outer"), S.ThrusterOuter);
						S.HeadlightColor = ReadCol(Obj, TEXT("headlight_color"), S.HeadlightColor);
						S.TaillightColor = ReadCol(Obj, TEXT("taillight_color"), S.TaillightColor);
						S.HoverColor = ReadCol(Obj, TEXT("hover_color"), S.HoverColor);

						const TArray<TSharedPtr<FJsonValue>>* ThArr = nullptr;
						if (Obj->TryGetArrayField(TEXT("thrusters_ue_cm"), ThArr) && ThArr)
						{
							for (const TSharedPtr<FJsonValue>& TV : *ThArr)
							{
								const TArray<TSharedPtr<FJsonValue>>* P = nullptr;
								if (TV->TryGetArray(P) && P && P->Num() >= 3)
								{
									S.Thrusters.Add(FVector(
										static_cast<float>((*P)[0]->AsNumber()),
										static_cast<float>((*P)[1]->AsNumber()),
										static_cast<float>((*P)[2]->AsNumber())));
								}
							}
						}
						const TArray<TSharedPtr<FJsonValue>>* ExArr = nullptr;
						if (Obj->TryGetArrayField(TEXT("exhausts_ue_cm"), ExArr) && ExArr)
						{
							for (const TSharedPtr<FJsonValue>& EV : *ExArr)
							{
								const TArray<TSharedPtr<FJsonValue>>* P = nullptr;
								if (EV->TryGetArray(P) && P && P->Num() >= 3)
								{
									S.Exhausts.Add(FVector(
										static_cast<float>((*P)[0]->AsNumber()),
										static_cast<float>((*P)[1]->AsNumber()),
										static_cast<float>((*P)[2]->AsNumber())));
								}
							}
						}
						Specs.Add(MoveTemp(S));
					}
					UE_LOG(LogJakBridge, Log, TEXT("[ZoomerVFX] Loaded %d specs from %s"), Specs.Num(), *ManifestPath);
				}
			}
		}
		if (Specs.IsEmpty())
		{
			FZoomerVfxSpec Fallback;
			Fallback.Thrusters.Add(FVector(0.0f, -260.0f, 0.0f));
			Specs.Add(Fallback);
		}
		return Specs;
	}

	static const FZoomerVfxSpec& FindZoomerVfxSpec(int32 SkinIdx)
	{
		const TArray<FZoomerVfxSpec>& Specs = GetZoomerVfxSpecs();
		for (const FZoomerVfxSpec& S : Specs)
		{
			if (S.SkinIdx == SkinIdx)
			{
				return S;
			}
		}
		return Specs[0];
	}
}

void AJakBridgeActorVisual::EnsureZoomerVfxComponents()
{
	if (!ZoomerVfxRoot)
	{
		ZoomerVfxRoot = NewObject<USceneComponent>(this, TEXT("ZoomerVfxRoot"));
		ZoomerVfxRoot->SetupAttachment(SceneRoot);
		ZoomerVfxRoot->SetMobility(EComponentMobility::Movable);
		ZoomerVfxRoot->RegisterComponent();
	}

	UStaticMesh* ConeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* VfxMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Vehicles/ZoomerSkins/M_ZoomerVFX_Additive.M_ZoomerVFX_Additive"));
	if (!VfxMat)
	{
		UE_LOG(LogJakBridge, Warning, TEXT("[ZoomerVFX] Failed to load /Game/Vehicles/ZoomerSkins/M_ZoomerVFX_Additive!"));
	}

	for (int32 i = 0; i < 2; ++i)
	{
		if (!ZoomerThrusterCones[i])
		{
			UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, *FString::Printf(TEXT("ZoomerThrusterCone_%d"), i));
			Comp->SetupAttachment(ZoomerVfxRoot);
			Comp->SetMobility(EComponentMobility::Movable);
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Comp->SetCastShadow(false);
			if (ConeMesh) Comp->SetStaticMesh(ConeMesh);
			Comp->RegisterComponent();
			ZoomerThrusterCones[i] = Comp;
		}
		if (!ZoomerThrusterMIDs[i] && VfxMat)
		{
			ZoomerThrusterMIDs[i] = ZoomerThrusterCones[i]->CreateDynamicMaterialInstance(0, VfxMat);
		}

		if (!ZoomerThrusterCoreCones[i])
		{
			UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, *FString::Printf(TEXT("ZoomerThrusterCoreCone_%d"), i));
			Comp->SetupAttachment(ZoomerVfxRoot);
			Comp->SetMobility(EComponentMobility::Movable);
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Comp->SetCastShadow(false);
			if (ConeMesh) Comp->SetStaticMesh(ConeMesh);
			Comp->RegisterComponent();
			ZoomerThrusterCoreCones[i] = Comp;
		}
		if (!ZoomerThrusterCoreMIDs[i] && VfxMat)
		{
			ZoomerThrusterCoreMIDs[i] = ZoomerThrusterCoreCones[i]->CreateDynamicMaterialInstance(0, VfxMat);
		}

		if (!ZoomerExhaustOrbs[i])
		{
			UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, *FString::Printf(TEXT("ZoomerExhaustOrb_%d"), i));
			Comp->SetupAttachment(ZoomerVfxRoot);
			Comp->SetMobility(EComponentMobility::Movable);
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Comp->SetCastShadow(false);
			if (SphereMesh) Comp->SetStaticMesh(SphereMesh);
			Comp->RegisterComponent();
			ZoomerExhaustOrbs[i] = Comp;
		}
		if (!ZoomerExhaustMIDs[i] && VfxMat)
		{
			ZoomerExhaustMIDs[i] = ZoomerExhaustOrbs[i]->CreateDynamicMaterialInstance(0, VfxMat);
		}
	}

	if (!ZoomerHeadlightOrb)
	{
		ZoomerHeadlightOrb = NewObject<UStaticMeshComponent>(this, TEXT("ZoomerHeadlightOrb"));
		ZoomerHeadlightOrb->SetupAttachment(ZoomerVfxRoot);
		ZoomerHeadlightOrb->SetMobility(EComponentMobility::Movable);
		ZoomerHeadlightOrb->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ZoomerHeadlightOrb->SetCastShadow(false);
		if (SphereMesh) ZoomerHeadlightOrb->SetStaticMesh(SphereMesh);
		ZoomerHeadlightOrb->RegisterComponent();
	}
	if (!ZoomerHeadlightMID && VfxMat)
	{
		ZoomerHeadlightMID = ZoomerHeadlightOrb->CreateDynamicMaterialInstance(0, VfxMat);
	}

	if (!ZoomerHeadlightSpot)
	{
		ZoomerHeadlightSpot = NewObject<USpotLightComponent>(this, TEXT("ZoomerHeadlightSpot"));
		ZoomerHeadlightSpot->SetupAttachment(ZoomerVfxRoot);
		ZoomerHeadlightSpot->SetMobility(EComponentMobility::Movable);
		ZoomerHeadlightSpot->SetCastShadows(false);
		ZoomerHeadlightSpot->SetAttenuationRadius(1500.0f);
		ZoomerHeadlightSpot->SetInnerConeAngle(18.0f);
		ZoomerHeadlightSpot->SetOuterConeAngle(42.0f);
		ZoomerHeadlightSpot->RegisterComponent();
	}

	if (!ZoomerTaillightOrb)
	{
		ZoomerTaillightOrb = NewObject<UStaticMeshComponent>(this, TEXT("ZoomerTaillightOrb"));
		ZoomerTaillightOrb->SetupAttachment(ZoomerVfxRoot);
		ZoomerTaillightOrb->SetMobility(EComponentMobility::Movable);
		ZoomerTaillightOrb->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ZoomerTaillightOrb->SetCastShadow(false);
		if (SphereMesh) ZoomerTaillightOrb->SetStaticMesh(SphereMesh);
		ZoomerTaillightOrb->RegisterComponent();
	}
	if (!ZoomerTaillightMID && VfxMat)
	{
		ZoomerTaillightMID = ZoomerTaillightOrb->CreateDynamicMaterialInstance(0, VfxMat);
	}

	if (!ZoomerThrusterLight)
	{
		ZoomerThrusterLight = NewObject<UPointLightComponent>(this, TEXT("ZoomerThrusterLight"));
		ZoomerThrusterLight->SetupAttachment(ZoomerVfxRoot);
		ZoomerThrusterLight->SetMobility(EComponentMobility::Movable);
		ZoomerThrusterLight->SetCastShadows(false);
		ZoomerThrusterLight->SetAttenuationRadius(620.0f);
		ZoomerThrusterLight->RegisterComponent();
	}

	if (!ZoomerHoverLight)
	{
		ZoomerHoverLight = NewObject<UPointLightComponent>(this, TEXT("ZoomerHoverLight"));
		ZoomerHoverLight->SetupAttachment(ZoomerVfxRoot);
		ZoomerHoverLight->SetMobility(EComponentMobility::Movable);
		ZoomerHoverLight->SetCastShadows(false);
		ZoomerHoverLight->SetAttenuationRadius(480.0f);
		ZoomerHoverLight->RegisterComponent();
	}
}

void AJakBridgeActorVisual::HideZoomerVfxComponents()
{
	bZoomerVfxActive = false;
	for (int32 i = 0; i < 2; ++i)
	{
		if (ZoomerThrusterCones[i]) ZoomerThrusterCones[i]->SetVisibility(false, true);
		if (ZoomerExhaustOrbs[i]) ZoomerExhaustOrbs[i]->SetVisibility(false, true);
	}
	if (ZoomerHeadlightOrb) ZoomerHeadlightOrb->SetVisibility(false, true);
	if (ZoomerHeadlightSpot) ZoomerHeadlightSpot->SetVisibility(false, true);
	if (ZoomerTaillightOrb) ZoomerTaillightOrb->SetVisibility(false, true);
	if (ZoomerThrusterLight) ZoomerThrusterLight->SetVisibility(false, true);
	if (ZoomerHoverLight) ZoomerHoverLight->SetVisibility(false, true);
	for (int32 i = 0; i < 2; ++i)
	{
		if (ZoomerThrusterCoreCones[i]) ZoomerThrusterCoreCones[i]->SetVisibility(false, true);
	}
	if (ZoomerExplosionFireball) ZoomerExplosionFireball->SetVisibility(false, true);
	if (ZoomerExplosionShockwave) ZoomerExplosionShockwave->SetVisibility(false, true);
	if (ZoomerExplosionLight) ZoomerExplosionLight->SetVisibility(false, true);
	for (FZoomerWorldParticle& P : ZoomerParticles)
	{
		P.LifeSec = 0.0f;
		if (P.Comp.IsValid())
		{
			P.Comp->SetVisibility(false, true);
		}
	}
}

void AJakBridgeActorVisual::EnsureZoomerParticlePool()
{
	if (ZoomerParticles.Num() > 0)
	{
		return;
	}
	UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* VfxMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Vehicles/ZoomerSkins/M_ZoomerVFX_Additive.M_ZoomerVFX_Additive"));
	if (!SphereMesh || !VfxMat)
	{
		return;
	}
	constexpr int32 kPoolSize = 48;
	ZoomerParticles.SetNum(kPoolSize);
	for (int32 i = 0; i < kPoolSize; ++i)
	{
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, *FString::Printf(TEXT("ZoomerParticle_%d"), i));
		Comp->SetupAttachment(SceneRoot);
		Comp->SetAbsolute(true, true, true);
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetCastShadow(false);
		Comp->SetStaticMesh(SphereMesh);
		Comp->SetVisibility(false, true);
		Comp->RegisterComponent();
		UMaterialInstanceDynamic* MID = Comp->CreateDynamicMaterialInstance(0, VfxMat);
		ZoomerParticles[i].Comp = Comp;
		ZoomerParticles[i].MID = MID;
	}
}

void AJakBridgeActorVisual::SpawnZoomerParticle(
	const FVector& WorldPos,
	const FVector& VelCmS,
	const FVector& StartScale,
	const FVector& EndScale,
	const FLinearColor& CoreColor,
	const FLinearColor& OuterColor,
	float Intensity,
	float LifeSec,
	float GravityCmS2,
	bool bStretchAlongVel)
{
	EnsureZoomerParticlePool();
	if (ZoomerParticles.IsEmpty())
	{
		return;
	}
	FZoomerWorldParticle& P = ZoomerParticles[NextZoomerParticleIdx];
	NextZoomerParticleIdx = (NextZoomerParticleIdx + 1) % ZoomerParticles.Num();
	P.WorldPos = WorldPos;
	P.VelCmS = VelCmS;
	P.StartScale = StartScale;
	P.EndScale = EndScale;
	P.CoreColor = CoreColor;
	P.OuterColor = OuterColor;
	P.BaseIntensity = Intensity;
	P.AgeSec = 0.0f;
	P.LifeSec = FMath::Max(0.05f, LifeSec);
	P.GravityCmS2 = GravityCmS2;
	P.bStretchAlongVel = bStretchAlongVel;
	if (P.Comp.IsValid())
	{
		P.Comp->SetWorldLocationAndRotation(WorldPos, bStretchAlongVel && !VelCmS.IsNearlyZero() ? FRotationMatrix::MakeFromX(VelCmS).Rotator() : FRotator::ZeroRotator);
		P.Comp->SetWorldScale3D(StartScale);
		P.Comp->SetVisibility(true, true);
	}
	if (P.MID.IsValid())
	{
		P.MID->SetVectorParameterValue(TEXT("CoreColor"), CoreColor);
		P.MID->SetVectorParameterValue(TEXT("OuterColor"), OuterColor);
		P.MID->SetScalarParameterValue(TEXT("Intensity"), Intensity);
	}
}

void AJakBridgeActorVisual::TickZoomerParticles(float DeltaTime)
{
	if (DeltaTime <= 0.0f)
	{
		return;
	}
	for (FZoomerWorldParticle& P : ZoomerParticles)
	{
		if (P.LifeSec <= 0.0f || !P.Comp.IsValid())
		{
			continue;
		}
		P.AgeSec += DeltaTime;
		if (P.AgeSec >= P.LifeSec)
		{
			P.LifeSec = 0.0f;
			P.Comp->SetVisibility(false, true);
			continue;
		}
		const float T = P.AgeSec / P.LifeSec;
		P.VelCmS.Z += P.GravityCmS2 * DeltaTime;
		P.WorldPos += P.VelCmS * DeltaTime;
		P.Comp->SetWorldLocation(P.WorldPos);
		if (P.bStretchAlongVel && !P.VelCmS.IsNearlyZero())
		{
			P.Comp->SetWorldRotation(FRotationMatrix::MakeFromX(P.VelCmS).Rotator());
		}
		const FVector S = FMath::Lerp(P.StartScale, P.EndScale, T);
		P.Comp->SetWorldScale3D(S);
		if (P.MID.IsValid())
		{
			const float Fade = FMath::Square(1.0f - T);
			P.MID->SetScalarParameterValue(TEXT("Intensity"), P.BaseIntensity * Fade);
		}
	}
}

void AJakBridgeActorVisual::SetZoomerSkinIndex(int32 InSkinIdx)
{
	const int32 Clamped = FMath::Clamp(InSkinIdx, 0, 7);
	if (ZoomerSkinIdx != Clamped)
	{
		ZoomerSkinIdx = Clamped;
		bHasPrevZoomerRoot = false;
	}
	if (Clamped == 0)
	{
		HideZoomerVfxComponents();
		ZoomerDamageAlpha = 0.0f;
	}
	if (ZoomerSkinIdx > 0 || ModelName.StartsWith(TEXT("racer"), ESearchCase::IgnoreCase))
	{
		PoseableMesh->SetBoundsScale(12.0f);
	}
}

FVector AJakBridgeActorVisual::GetZoomerRiderOffsetUE(int32 InSkinIdx)
{
	return (InSkinIdx > 0) ? FindZoomerVfxSpec(InSkinIdx).RiderOffsetCm : FVector::ZeroVector;
}

namespace
{
	struct FZoomerPilotSnapshot
	{
		FVector HipsPosUE = FVector::ZeroVector;
		TMap<FName, FQuat> BoneAnimRels;
	};

	struct FZoomerPilotStance
	{
		FZoomerPilotSnapshot Center;
		FZoomerPilotSnapshot Left;
		FZoomerPilotSnapshot Right;
		bool bValid = false;
	};

	struct FZoomerPilotBikeCfg
	{
		FString StanceKey;
		FVector SeatCalUE = FVector::ZeroVector;
		bool bHasHandGrips = false;
		FVector GripLeftSeatUE = FVector::ZeroVector;
		FVector GripRightSeatUE = FVector::ZeroVector;
	};

	struct FZoomerPilotDatabase
	{
		bool bLoaded = false;
		TMap<FString, FZoomerPilotStance> Stances;
		TMap<int32, FZoomerPilotBikeCfg> Bikes;
		TSet<FName> KeepLiveBones;
	};

	static const FZoomerPilotDatabase& GetZoomerPilotDb()
	{
		static FZoomerPilotDatabase Db;
		if (Db.bLoaded)
		{
			return Db;
		}
		Db.bLoaded = true;

		FString Path = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(UJakBridgeSubsystem::ResolveProjectRootDir(), TEXT("JakHybridUE/RawAssets/ZoomerSkins/jak2_pilot_poses.json")));
		if (!FPaths::FileExists(Path))
		{
			Path = FPaths::ConvertRelativePathToFull(
				FPaths::Combine(FPaths::ProjectDir(), TEXT("RawAssets/ZoomerSkins/jak2_pilot_poses.json")));
		}

		FString JsonText;
		if (!FPaths::FileExists(Path) || !FFileHelper::LoadFileToString(JsonText, *Path))
		{
			UE_LOG(LogJakBridge, Warning, TEXT("[ZoomerPilot] Missing %s — falling back to rider offset"), *Path);
			return Db;
		}

		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			UE_LOG(LogJakBridge, Warning, TEXT("[ZoomerPilot] Failed to parse %s"), *Path);
			return Db;
		}

		auto ReadVec3 = [](const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, const FVector& Def) -> FVector
		{
			const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
			if (Obj.IsValid() && Obj->TryGetArrayField(Field, Arr) && Arr && Arr->Num() >= 3)
			{
				return FVector((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber(), (*Arr)[2]->AsNumber());
			}
			return Def;
		};

		auto ReadSnapshot = [&](const TSharedPtr<FJsonObject>& SnapObj, FZoomerPilotSnapshot& Out) -> bool
		{
			if (!SnapObj.IsValid()) return false;
			Out.HipsPosUE = ReadVec3(SnapObj, TEXT("hips_pos_ue"), FVector::ZeroVector);
			const TSharedPtr<FJsonObject>* BonesObj = nullptr;
			if (SnapObj->TryGetObjectField(TEXT("bones"), BonesObj) && BonesObj && BonesObj->IsValid())
			{
				for (const auto& Pair : (*BonesObj)->Values)
				{
					const TArray<TSharedPtr<FJsonValue>>* QArr = nullptr;
					if (Pair.Value.IsValid() && Pair.Value->TryGetArray(QArr) && QArr && QArr->Num() >= 4)
					{
						FQuat Q((*QArr)[0]->AsNumber(), (*QArr)[1]->AsNumber(), (*QArr)[2]->AsNumber(), (*QArr)[3]->AsNumber());
						Q.Normalize();
						Out.BoneAnimRels.Add(FName(*Pair.Key), Q);
					}
				}
			}
			return Out.BoneAnimRels.Num() > 0;
		};

		const TArray<TSharedPtr<FJsonValue>>* KeepArr = nullptr;
		if (Root->TryGetArrayField(TEXT("keep_live_bones"), KeepArr) && KeepArr)
		{
			for (const TSharedPtr<FJsonValue>& V : *KeepArr)
			{
				if (V.IsValid())
				{
					Db.KeepLiveBones.Add(FName(*V->AsString()));
				}
			}
		}

		const TSharedPtr<FJsonObject>* StancesObj = nullptr;
		if (Root->TryGetObjectField(TEXT("stances"), StancesObj) && StancesObj && StancesObj->IsValid())
		{
			for (const auto& Pair : (*StancesObj)->Values)
			{
				const TSharedPtr<FJsonObject> SObj = Pair.Value.IsValid() ? Pair.Value->AsObject() : nullptr;
				if (!SObj.IsValid()) continue;
				FZoomerPilotStance St;
				const bool bC = ReadSnapshot(SObj->GetObjectField(TEXT("center")), St.Center);
				const bool bL = ReadSnapshot(SObj->GetObjectField(TEXT("left")), St.Left);
				const bool bR = ReadSnapshot(SObj->GetObjectField(TEXT("right")), St.Right);
				if (bC)
				{
					if (!bL) St.Left = St.Center;
					if (!bR) St.Right = St.Center;
					St.bValid = true;
					Db.Stances.Add(FString(Pair.Key), MoveTemp(St));
				}
			}
		}

		const TSharedPtr<FJsonObject>* BikesObj = nullptr;
		if (Root->TryGetObjectField(TEXT("bikes"), BikesObj) && BikesObj && BikesObj->IsValid())
		{
			for (const auto& Pair : (*BikesObj)->Values)
			{
				const TSharedPtr<FJsonObject> BObj = Pair.Value.IsValid() ? Pair.Value->AsObject() : nullptr;
				if (!BObj.IsValid()) continue;
				const int32 SkinIdx = FCString::Atoi(*Pair.Key);
				FZoomerPilotBikeCfg Cfg;
				Cfg.StanceKey = BObj->GetStringField(TEXT("stance"));
				Cfg.SeatCalUE = ReadVec3(BObj, TEXT("seat_cal_ue_cm"), FVector::ZeroVector);
				if (BObj->HasField(TEXT("grip_left_seat_ue_cm")) && BObj->HasField(TEXT("grip_right_seat_ue_cm")))
				{
					Cfg.bHasHandGrips = true;
					Cfg.GripLeftSeatUE = ReadVec3(BObj, TEXT("grip_left_seat_ue_cm"), FVector::ZeroVector);
					Cfg.GripRightSeatUE = ReadVec3(BObj, TEXT("grip_right_seat_ue_cm"), FVector::ZeroVector);
				}
				if (SkinIdx > 0 && Db.Stances.Contains(Cfg.StanceKey))
				{
					Db.Bikes.Add(SkinIdx, MoveTemp(Cfg));
				}
			}
		}

		UE_LOG(LogJakBridge, Log, TEXT("[ZoomerPilot] Loaded %d stances, %d bikes, %d keep-live bones from %s"),
			Db.Stances.Num(), Db.Bikes.Num(), Db.KeepLiveBones.Num(), *Path);
		return Db;
	}
}

bool AJakBridgeActorVisual::HasZoomerPilotPose(int32 InSkinIdx)
{
	return InSkinIdx > 0 && GetZoomerPilotDb().Bikes.Contains(InSkinIdx);
}

bool AJakBridgeActorVisual::ApplyZoomerPilotPoseOverride(
	int32 InZoomerSkinIdx,
	const FTransform& BikeRootWorldXf,
	float Steering,
	float BlendAlpha,
	FTransform* OutOldChestWorldXf,
	FTransform* OutNewChestWorldXf)
{
	if (!bHasSkeletalMesh || !PoseableMesh || !PoseableMesh->bUseDirectCompSpace || BlendAlpha <= 0.001f)
	{
		return false;
	}
	const FZoomerPilotDatabase& Db = GetZoomerPilotDb();
	const FZoomerPilotBikeCfg* BikeCfg = Db.Bikes.Find(InZoomerSkinIdx);
	if (!BikeCfg)
	{
		return false;
	}
	const FZoomerPilotStance* Stance = Db.Stances.Find(BikeCfg->StanceKey);
	if (!Stance || !Stance->bValid)
	{
		return false;
	}

	const int32 NumUEBones = UEBoneNames.Num();
	if (NumUEBones == 0 || PoseableMesh->DirectCompSpaceTransforms.Num() != NumUEBones || UERefCompSpace.Num() != NumUEBones)
	{
		return false;
	}

	const float ClampedAlpha = FMath::Clamp(BlendAlpha, 0.0f, 1.0f);
	const float SteerAbs = FMath::Clamp(FMath::Abs(Steering), 0.0f, 1.0f);
	const FZoomerPilotSnapshot& SteerSnap = (Steering < 0.0f) ? Stance->Left : Stance->Right;

	const FQuat BikeRot = BikeRootWorldXf.GetRotation();
	const FVector SeatWorldPos = BikeRootWorldXf.TransformPosition(BikeCfg->SeatCalUE);
	const FVector HipsSeatRelUE = FMath::Lerp(Stance->Center.HipsPosUE, SteerSnap.HipsPosUE, SteerAbs);
	const FVector ActorLoc = GetActorLocation();
	const FVector TargetHipsCompPos = (SeatWorldPos + BikeRot.RotateVector(HipsSeatRelUE)) - ActorLoc;

	// Snapshot original live Jak 1 component-space transforms
	TArray<FTransform> OrigCompXfs = PoseableMesh->DirectCompSpaceTransforms;

	int32 MainIdx = INDEX_NONE;
	int32 HipsIdx = INDEX_NONE;
	int32 ChestIdx = INDEX_NONE;
	for (int32 i = 0; i < NumUEBones; ++i)
	{
		const FName B = UEBoneNames[i];
		if (B == TEXT("main")) MainIdx = i;
		else if (B == TEXT("hips")) HipsIdx = i;
		else if (B == TEXT("chest")) ChestIdx = i;
	}

	if (OutOldChestWorldXf && ChestIdx != INDEX_NONE)
	{
		*OutOldChestWorldXf = FTransform(OrigCompXfs[ChestIdx].GetRotation(), OrigCompXfs[ChestIdx].GetLocation() + ActorLoc, FVector::OneVector);
	}

	// Preserve exact live limb scale (handles 1.0x vs 0.707x rigs seamlessly)
	float LiveScale = 1.0f;
	if (ChestIdx != INDEX_NONE && HipsIdx != INDEX_NONE)
	{
		const double RefDist = FVector::Dist(UERefCompSpace[ChestIdx].GetLocation(), UERefCompSpace[HipsIdx].GetLocation());
		const double LiveDist = FVector::Dist(OrigCompXfs[ChestIdx].GetLocation(), OrigCompXfs[HipsIdx].GetLocation());
		if (RefDist > 1.0 && LiveDist > 1.0)
		{
			LiveScale = FMath::Clamp(static_cast<float>(LiveDist / RefDist), 0.5f, 1.5f);
		}
	}

	auto SampleAnimRel = [&](FName BoneName, FQuat& OutQ) -> bool
	{
		const FQuat* CQ = Stance->Center.BoneAnimRels.Find(BoneName);
		if (!CQ) return false;
		const FQuat* SQ = SteerSnap.BoneAnimRels.Find(BoneName);
		OutQ = (SQ && SteerAbs > 0.001f) ? FQuat::Slerp(*CQ, *SQ, SteerAbs) : *CQ;
		OutQ.Normalize();
		return true;
	};

	TArray<FTransform> TargetCompXfs;
	TargetCompXfs.SetNum(NumUEBones);
	TArray<FQuat> TargetAnimWorldQs;
	TargetAnimWorldQs.Init(FQuat::Identity, NumUEBones);

	// Subtle forward torso lean on city bikes so Jak's shorter 0.75m Jak 1 arms comfortably reach Jak II's grips
	const FVector BikeRightAxis = BikeRot.RotateVector(FVector::XAxisVector).GetSafeNormal();
	const FQuat TorsoLeanQ = BikeCfg->bHasHandGrips ? FQuat(BikeRightAxis, FMath::DegreesToRadians(-14.0f)) : FQuat::Identity;
	const FQuat NeckCounterQ = BikeCfg->bHasHandGrips ? FQuat(BikeRightAxis, FMath::DegreesToRadians(+11.0f)) : FQuat::Identity;

	for (int32 i = 0; i < NumUEBones; ++i)
	{
		const FName BName = UEBoneNames[i];
		const int32 ParentIdx = UEBoneParents[i];
		const FString BLow = BName.ToString().ToLower();

		if (i == 0 || BLow == TEXT("align") || BLow == TEXT("prejoint"))
		{
			TargetCompXfs[i] = OrigCompXfs[i];
			TargetAnimWorldQs[i] = BikeRot;
			continue;
		}

		FQuat AnimRelQ;
		const bool bKeepLive = Db.KeepLiveBones.Contains(BName);
		const bool bHasMapped = !bKeepLive && SampleAnimRel(BName, AnimRelQ);

		if (i == MainIdx || i == HipsIdx)
		{
			const FQuat AnimWorldQ = bHasMapped ? (BikeRot * AnimRelQ) : BikeRot;
			const FQuat TargetRot = (AnimWorldQ * UERefCompSpace[i].GetRotation()).GetNormalized();
			TargetCompXfs[i] = FTransform(TargetRot, TargetHipsCompPos, OrigCompXfs[i].GetScale3D());
			TargetAnimWorldQs[i] = AnimWorldQ;
		}
		else if (bHasMapped && ParentIdx >= 0)
		{
			FQuat AnimWorldQ = (BikeRot * AnimRelQ).GetNormalized();
			if (BikeCfg->bHasHandGrips)
			{
				if (BName == TEXT("upper_body") || BName == TEXT("chest"))
				{
					AnimWorldQ = (TorsoLeanQ * AnimWorldQ).GetNormalized();
				}
				else if (BName == TEXT("neckA") || BName == TEXT("neckB"))
				{
					AnimWorldQ = (NeckCounterQ * AnimWorldQ).GetNormalized();
				}
			}
			const FQuat ParentAnimWorldQ = TargetAnimWorldQs[ParentIdx];
			const FVector RefOffset = UERefCompSpace[i].GetLocation() - UERefCompSpace[ParentIdx].GetLocation();
			const FVector TargetPos = TargetCompXfs[ParentIdx].GetLocation() + ParentAnimWorldQ.RotateVector(RefOffset) * LiveScale;
			const FQuat TargetRot = (AnimWorldQ * UERefCompSpace[i].GetRotation()).GetNormalized();
			TargetCompXfs[i] = FTransform(TargetRot, TargetPos, OrigCompXfs[i].GetScale3D());
			TargetAnimWorldQs[i] = AnimWorldQ;
		}
		else if (ParentIdx >= 0)
		{
			// Preserve exact live Jak 1 relative transform for straps, clothing, ears, hair, brows, eyes, mouth
			const FTransform LiveLocalXf = OrigCompXfs[i].GetRelativeTransform(OrigCompXfs[ParentIdx]);
			FTransform FinalXf = LiveLocalXf * TargetCompXfs[ParentIdx];
			FinalXf.SetScale3D(OrigCompXfs[i].GetScale3D());
			TargetCompXfs[i] = FinalXf;
			TargetAnimWorldQs[i] = TargetAnimWorldQs[ParentIdx];
		}
		else
		{
			TargetCompXfs[i] = OrigCompXfs[i];
			TargetAnimWorldQs[i] = BikeRot;
		}
	}

	// Analytic 2-bone Arm IK pinning Jak 1's hands physically onto the city-bike handlebar grips
	if (BikeCfg->bHasHandGrips)
	{
		auto SolveTwoBoneArmIK = [&](FName ArmName, FName ForeName, FName HandName, const FVector& TargetGripSeatUE, const FVector& PoleLocal)
		{
			int32 ArmIdx = INDEX_NONE, ForeIdx = INDEX_NONE, HandIdx = INDEX_NONE;
			for (int32 i = 0; i < NumUEBones; ++i)
			{
				if (UEBoneNames[i] == ArmName) ArmIdx = i;
				else if (UEBoneNames[i] == ForeName) ForeIdx = i;
				else if (UEBoneNames[i] == HandName) HandIdx = i;
			}
			if (ArmIdx == INDEX_NONE || ForeIdx == INDEX_NONE || HandIdx == INDEX_NONE)
			{
				return;
			}

			// Snapshot pre-IK hand descendant relative transforms (fingers + wrist straps)
			TArray<int32> HandDesc;
			TArray<FTransform> HandDescLocal;
			for (int32 i = 0; i < NumUEBones; ++i)
			{
				int32 P = UEBoneParents[i];
				while (P != INDEX_NONE && P != HandIdx)
				{
					P = UEBoneParents[P];
				}
				if (P == HandIdx)
				{
					HandDesc.Add(i);
					HandDescLocal.Add(TargetCompXfs[i].GetRelativeTransform(TargetCompXfs[UEBoneParents[i]]));
				}
			}

			const FVector ArmPos = TargetCompXfs[ArmIdx].GetLocation();
			const FVector ForePos = TargetCompXfs[ForeIdx].GetLocation();
			const FVector HandPos = TargetCompXfs[HandIdx].GetLocation();
			const float L1 = FMath::Max(1.0f, static_cast<float>(FVector::Dist(ArmPos, ForePos)));
			const float L2 = FMath::Max(1.0f, static_cast<float>(FVector::Dist(ForePos, HandPos)));

			const FVector TargetCompPos = (SeatWorldPos + BikeRot.RotateVector(TargetGripSeatUE)) - ActorLoc;
			const FVector ToTarget = TargetCompPos - ArmPos;
			const float RawDist = static_cast<float>(ToTarget.Size());
			if (RawDist < 1e-3f)
			{
				return;
			}
			const FVector DirToTarget = ToTarget / RawDist;
			const float MinDist = FMath::Abs(L1 - L2) + 1.0f;
			const float MaxDist = (L1 + L2) * 0.985f;
			const float Dist = FMath::Clamp(RawDist, MinDist, MaxDist);

			const float CosA = FMath::Clamp((L1 * L1 + Dist * Dist - L2 * L2) / (2.0f * L1 * Dist), -1.0f, 1.0f);
			const float SinA = FMath::Sqrt(FMath::Max(0.0f, 1.0f - CosA * CosA));

			const FVector PoleWorld = BikeRot.RotateVector(PoleLocal).GetSafeNormal();
			FVector BendDir = (PoleWorld - DirToTarget * FVector::DotProduct(PoleWorld, DirToTarget)).GetSafeNormal();
			if (BendDir.IsNearlyZero())
			{
				BendDir = FVector::CrossProduct(DirToTarget, FVector::UpVector).GetSafeNormal();
			}

			const FVector NewForePos = ArmPos + DirToTarget * (L1 * CosA) + BendDir * (L1 * SinA);
			const FVector ClampedHandPos = ArmPos + DirToTarget * Dist;
			const FVector OldUpperDir = (ForePos - ArmPos).GetSafeNormal();
			const FVector NewUpperDir = (NewForePos - ArmPos).GetSafeNormal();
			const FVector OldForeDir = (HandPos - ForePos).GetSafeNormal();
			const FVector NewForeDir = (ClampedHandPos - NewForePos).GetSafeNormal();

			const FQuat UpperDelta = FQuat::FindBetweenNormals(OldUpperDir, NewUpperDir);
			const FQuat NewArmRot = (UpperDelta * TargetCompXfs[ArmIdx].GetRotation()).GetNormalized();
			TargetCompXfs[ArmIdx].SetRotation(NewArmRot);

			const FQuat ForeDelta = FQuat::FindBetweenNormals(OldForeDir, NewForeDir);
			const FQuat NewForeRot = (ForeDelta * TargetCompXfs[ForeIdx].GetRotation()).GetNormalized();
			TargetCompXfs[ForeIdx].SetLocation(NewForePos);
			TargetCompXfs[ForeIdx].SetRotation(NewForeRot);

			const FQuat NewHandRot = (ForeDelta * TargetCompXfs[HandIdx].GetRotation()).GetNormalized();
			TargetCompXfs[HandIdx].SetLocation(ClampedHandPos);
			TargetCompXfs[HandIdx].SetRotation(NewHandRot);

			// Re-propagate fingers and wrist straps in topological order
			for (int32 k = 0; k < HandDesc.Num(); ++k)
			{
				const int32 DIdx = HandDesc[k];
				const int32 PIdx = UEBoneParents[DIdx];
				const FVector SavedScale = TargetCompXfs[DIdx].GetScale3D();
				FTransform NewXf = HandDescLocal[k] * TargetCompXfs[PIdx];
				NewXf.SetScale3D(SavedScale);
				TargetCompXfs[DIdx] = NewXf;
			}
		};

		SolveTwoBoneArmIK(TEXT("Larm"), TEXT("Lforarm"), TEXT("sk_lhand"), BikeCfg->GripLeftSeatUE, FVector(0.85f, -0.35f, -0.40f));
		SolveTwoBoneArmIK(TEXT("Rarm"), TEXT("Rforarm"), TEXT("sk_rhand"), BikeCfg->GripRightSeatUE, FVector(-0.85f, -0.35f, -0.40f));
	}

	for (int32 i = 0; i < NumUEBones; ++i)
	{
		PoseableMesh->DirectCompSpaceTransforms[i] = (ClampedAlpha >= 0.999f)
			? TargetCompXfs[i]
			: BlendTransform(OrigCompXfs[i], TargetCompXfs[i], ClampedAlpha);
	}

	PoseableMesh->MarkRefreshTransformDirty();

	if (OutNewChestWorldXf && ChestIdx != INDEX_NONE)
	{
		const FTransform& NewC = PoseableMesh->DirectCompSpaceTransforms[ChestIdx];
		*OutNewChestWorldXf = FTransform(NewC.GetRotation(), NewC.GetLocation() + ActorLoc, FVector::OneVector);
	}
	return true;
}

void AJakBridgeActorVisual::ApplyZoomerProceduralPoseAndVfx(
	const FTransform& RootWorldXf,
	float Steering,
	float LeanRoll,
	float Throttle,
	float Brake,
	float SimTimeSec,
	bool bIsParkedIdle,
	float DamageAlpha)
{
	if (!bHasSkeletalMesh)
	{
		return;
	}
	const float EffDamage = (DamageAlpha >= 0.0f) ? FMath::Clamp(DamageAlpha, 0.0f, 1.0f) : ZoomerDamageAlpha;

	EnsureZoomerVfxComponents();
	bZoomerVfxActive = true;

	const FVector RootLoc = RootWorldXf.GetLocation();
	const FQuat RootRot = RootWorldXf.GetRotation().GetNormalized();
	SetActorLocationAndRotation(RootLoc, FQuat::Identity);

	const int32 NumUEBones = UEBoneToGoalBone.Num();
	if (PoseableMesh->BoneSpaceTransforms.Num() != NumUEBones)
	{
		PoseableMesh->AllocateTransformData();
	}
	if (PoseableMesh->DirectCompSpaceTransforms.Num() != NumUEBones)
	{
		PoseableMesh->DirectCompSpaceTransforms.SetNum(NumUEBones);
	}
	PoseableMesh->bUseDirectCompSpace = true;

	if (PoseableMesh->DirectCompSpaceTransforms.Num() == NumUEBones && TempCompMatrix.Num() == NumUEBones)
	{
		// Exact Jak II bike.gc & racebike.gc angles (radians)
		const float SteerAngle = FMath::DegreesToRadians(30.0f) * FMath::Clamp(Steering, -1.0f, 1.0f);
		const float LeanAngle = FMath::DegreesToRadians(-30.0f) * FMath::Clamp(LeanRoll, -1.0f, 1.0f);
		const float BrakeAngle = FMath::DegreesToRadians(-75.0f) * FMath::Clamp(Brake, 0.0f, 1.0f);
		const float ForkAngle = FMath::DegreesToRadians(-30.0f) * FMath::Clamp(Steering, -1.0f, 1.0f);
		const float PropSpin = SimTimeSec * (bIsParkedIdle ? 14.0f : (22.0f + Throttle * 28.0f));

		const FMatrix RootRotMat = RootRot.ToMatrix();

		for (int32 i = 0; i < NumUEBones; ++i)
		{
			const int32 ParentIdx = UEBoneParents[i];
			const FName BName = UEBoneNames[i];
			const FString BLow = BName.ToString().ToLower();

			FMatrix LocalMat = UERefLocalMatrix[i];
			if (i == 0 || BLow == TEXT("align") || BLow == TEXT("prejoint"))
			{
				const FMatrix CompMat = (ParentIdx >= 0) ? (LocalMat * TempCompMatrix[ParentIdx]) : FMatrix::Identity;
				TempCompMatrix[i] = CompMat;
				PoseableMesh->DirectCompSpaceTransforms[i] = FJakCoordMath::UEMatrixToSafeTransform(CompMat);
				continue;
			}
			if (BLow == TEXT("main_") || BLow == TEXT("main") || BLow == TEXT("racer"))
			{
				// Classic Jak 1 racer has its mesh relative to racer bone offset; keep identity translation for preview
				FMatrix CompMat = RootRotMat;
				if (BLow == TEXT("racer"))
				{
					CompMat = LocalMat * ((ParentIdx >= 0) ? TempCompMatrix[ParentIdx] : FMatrix::Identity);
					CompMat = FMatrix(CompMat.GetScaledAxis(EAxis::X), CompMat.GetScaledAxis(EAxis::Y), CompMat.GetScaledAxis(EAxis::Z), FVector::ZeroVector);
					CompMat = CompMat * RootRotMat;
				}
				TempCompMatrix[i] = CompMat;
				PoseableMesh->DirectCompSpaceTransforms[i] = FJakCoordMath::UEMatrixToSafeTransform(CompMat);
				continue;
			}

			// Procedural control surfaces matching bike.gc / racebike.gc
			FQuat DeltaLocal = FQuat::Identity;
			if (ZoomerSkinIdx == 0)
			{
				if (BLow == TEXT("mainprop"))
				{
					DeltaLocal = FQuat(FVector::YAxisVector, PropSpin);
				}
				else if (BLow == TEXT("bottomprop"))
				{
					DeltaLocal = FQuat(FVector::ZAxisVector, PropSpin * 1.15f);
				}
				else if (BLow == TEXT("leftstick") || BLow == TEXT("rightstick"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, SteerAngle * 0.65f);
				}
			}
			else if (ZoomerSkinIdx >= 1 && ZoomerSkinIdx <= 3) // bikea / bikeb / bikec
			{
				if (BLow == TEXT("rudder_"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, SteerAngle);
				}
				else if (BLow == TEXT("frontfinl_") || BLow == TEXT("nosefinlh_") || BLow == TEXT("nosefinlb_"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, -((-LeanAngle * 0.2f) + SteerAngle));
				}
				else if (BLow == TEXT("frontfinr_") || BLow == TEXT("nosefinrh_") || BLow == TEXT("nosefinrb_"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, -((LeanAngle * 0.2f) + SteerAngle));
				}
				else if (BLow == TEXT("frontfin_"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, -SteerAngle);
				}
				else if (BLow == TEXT("tailfinl_"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, LeanAngle + SteerAngle * 0.2f);
				}
				else if (BLow == TEXT("tailfinr_"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, -LeanAngle + SteerAngle * 0.2f);
				}
				else if (BLow == TEXT("rearbrakel_") || BLow == TEXT("rearbraker_") || BLow == TEXT("brakel_") || BLow == TEXT("braker_"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, BrakeAngle);
				}
				else if (BLow == TEXT("spoilerl_") || BLow == TEXT("spoilerr_"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, BrakeAngle * 0.5f + LeanAngle * 0.25f);
				}
			}
			else if (ZoomerSkinIdx == 4) // crimson-bike
			{
				if (BLow == TEXT("wheel"))
				{
					DeltaLocal = FQuat(FVector::ZAxisVector, -SteerAngle * 0.75f);
				}
				else if (BLow == TEXT("gun"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, Brake * 0.12f - Throttle * 0.06f);
				}
			}
			else if (ZoomerSkinIdx >= 5 && ZoomerSkinIdx <= 7) // race-bike-a/b/c
			{
				if (BLow == TEXT("forks"))
				{
					DeltaLocal = FQuat(FVector::YAxisVector, ForkAngle);
				}
				else if (BLow == TEXT("tailfin"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, SteerAngle * 0.45f - Brake * 0.35f);
				}
				else if (BLow == TEXT("tailfin_l"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, LeanAngle * 0.7f - Brake * 0.45f);
				}
				else if (BLow == TEXT("tailfin_r"))
				{
					DeltaLocal = FQuat(FVector::XAxisVector, -LeanAngle * 0.7f - Brake * 0.45f);
				}
			}

			if (!DeltaLocal.IsIdentity(1e-5f))
			{
				LocalMat = DeltaLocal.ToMatrix() * LocalMat;
			}
			const FMatrix CompMat = (ParentIdx >= 0) ? (LocalMat * TempCompMatrix[ParentIdx]) : LocalMat;
			TempCompMatrix[i] = CompMat;
			PoseableMesh->DirectCompSpaceTransforms[i] = FJakCoordMath::UEMatrixToSafeTransform(CompMat);
		}

		PoseableMesh->MarkRefreshTransformDirty();
		PoseableMesh->RefreshBoneTransforms(nullptr);
	}

	// Update authentic per-zoomer VFX attached to ZoomerVfxRoot (matching RootRot + RootLoc 1:1)
	const FZoomerVfxSpec& Spec = FindZoomerVfxSpec(ZoomerSkinIdx);
	ZoomerVfxRoot->SetWorldLocationAndRotation(RootLoc, RootRot);

	const float EffThrottle = FMath::Clamp(bIsParkedIdle ? FMath::Min(Throttle, 0.25f) : Throttle, 0.12f, 1.0f);
	const float Flicker = 1.0f + 0.16f * FMath::Sin(SimTimeSec * 29.0f) + 0.08f * FMath::Sin(SimTimeSec * 53.0f);
	const float ConeLen = Spec.FlameLengthCm * (0.28f + 0.92f * EffThrottle) * Flicker;
	const float ConeWid = Spec.FlameWidthCm * (0.68f + 0.38f * EffThrottle) * (0.94f + 0.06f * Flicker);
	const FRotator BackRot = FRotationMatrix::MakeFromZ(FVector(0.0f, -1.0f, 0.0f)).Rotator();

	for (int32 i = 0; i < 2; ++i)
	{
		if (ZoomerThrusterCones[i])
		{
			if (i < Spec.Thrusters.Num())
			{
				const FVector Nozzle = Spec.Thrusters[i];
				ZoomerThrusterCones[i]->SetRelativeLocationAndRotation(Nozzle + FVector(0.0f, -ConeLen * 0.5f, 0.0f), BackRot);
				ZoomerThrusterCones[i]->SetRelativeScale3D(FVector(ConeWid / 100.0f, ConeWid / 100.0f, ConeLen / 100.0f));
				ZoomerThrusterCones[i]->SetVisibility(true, true);
				if (ZoomerThrusterMIDs[i])
				{
					ZoomerThrusterMIDs[i]->SetVectorParameterValue(TEXT("CoreColor"), Spec.ThrusterCore);
					ZoomerThrusterMIDs[i]->SetVectorParameterValue(TEXT("OuterColor"), Spec.ThrusterOuter);
					ZoomerThrusterMIDs[i]->SetScalarParameterValue(TEXT("Intensity"), 4.5f + 11.0f * EffThrottle);
				}
				if (ZoomerThrusterCoreCones[i])
				{
					const float CoreFlicker = 1.0f + 0.24f * FMath::Sin(SimTimeSec * 47.0f + i * 1.9f);
					const float CoreLen = Spec.FlameLengthCm * (0.30f + 1.15f * EffThrottle) * CoreFlicker;
					const float CoreWid = Spec.FlameWidthCm * 0.48f * (0.75f + 0.30f * EffThrottle);
					ZoomerThrusterCoreCones[i]->SetRelativeLocationAndRotation(Nozzle + FVector(0.0f, -CoreLen * 0.46f, 0.0f), BackRot);
					ZoomerThrusterCoreCones[i]->SetRelativeScale3D(FVector(CoreWid / 100.0f, CoreWid / 100.0f, CoreLen / 100.0f));
					ZoomerThrusterCoreCones[i]->SetVisibility(true, true);
					if (ZoomerThrusterCoreMIDs[i])
					{
						ZoomerThrusterCoreMIDs[i]->SetVectorParameterValue(TEXT("CoreColor"), FLinearColor::White);
						ZoomerThrusterCoreMIDs[i]->SetVectorParameterValue(TEXT("OuterColor"), Spec.ThrusterCore);
						ZoomerThrusterCoreMIDs[i]->SetScalarParameterValue(TEXT("Intensity"), 9.5f + 18.0f * EffThrottle);
					}
				}
			}
			else
			{
				ZoomerThrusterCones[i]->SetVisibility(false, true);
				if (ZoomerThrusterCoreCones[i]) ZoomerThrusterCoreCones[i]->SetVisibility(false, true);
			}
		}

		if (ZoomerExhaustOrbs[i])
		{
			if (i < Spec.Exhausts.Num())
			{
				const float ExScale = (0.14f + 0.14f * EffThrottle) * (0.90f + 0.10f * Flicker);
				ZoomerExhaustOrbs[i]->SetRelativeLocation(Spec.Exhausts[i]);
				ZoomerExhaustOrbs[i]->SetRelativeScale3D(FVector(ExScale));
				ZoomerExhaustOrbs[i]->SetVisibility(true, true);
				if (ZoomerExhaustMIDs[i])
				{
					ZoomerExhaustMIDs[i]->SetVectorParameterValue(TEXT("CoreColor"), Spec.ThrusterCore);
					ZoomerExhaustMIDs[i]->SetVectorParameterValue(TEXT("OuterColor"), Spec.ThrusterOuter);
					ZoomerExhaustMIDs[i]->SetScalarParameterValue(TEXT("Intensity"), 2.0f + 5.0f * EffThrottle);
				}
			}
			else
			{
				ZoomerExhaustOrbs[i]->SetVisibility(false, true);
			}
		}
	}

	if (ZoomerHeadlightOrb)
	{
		ZoomerHeadlightOrb->SetRelativeLocation(Spec.HeadlightPos);
		ZoomerHeadlightOrb->SetRelativeScale3D(FVector(0.16f));
		ZoomerHeadlightOrb->SetVisibility(true, true);
		if (ZoomerHeadlightMID)
		{
			ZoomerHeadlightMID->SetVectorParameterValue(TEXT("CoreColor"), FLinearColor::White);
			ZoomerHeadlightMID->SetVectorParameterValue(TEXT("OuterColor"), Spec.HeadlightColor);
			ZoomerHeadlightMID->SetScalarParameterValue(TEXT("Intensity"), 7.0f);
		}
	}

	if (ZoomerHeadlightSpot)
	{
		const FRotator SpotRot = FRotationMatrix::MakeFromX(FVector(0.0f, 1.0f, -0.14f).GetSafeNormal()).Rotator();
		ZoomerHeadlightSpot->SetRelativeLocationAndRotation(Spec.HeadlightPos + FVector(0.0f, 10.0f, 0.0f), SpotRot);
		ZoomerHeadlightSpot->SetLightColor(Spec.HeadlightColor);
		ZoomerHeadlightSpot->SetIntensity(bIsParkedIdle ? 9000.0f : 16000.0f);
		ZoomerHeadlightSpot->SetVisibility(true, true);
	}

	if (ZoomerTaillightOrb)
	{
		const float TailScale = 0.15f + 0.22f * FMath::Clamp(Brake, 0.0f, 1.0f);
		ZoomerTaillightOrb->SetRelativeLocation(Spec.TaillightPos);
		ZoomerTaillightOrb->SetRelativeScale3D(FVector(TailScale));
		ZoomerTaillightOrb->SetVisibility(true, true);
		if (ZoomerTaillightMID)
		{
			ZoomerTaillightMID->SetVectorParameterValue(TEXT("CoreColor"), Spec.TaillightColor * 1.4f);
			ZoomerTaillightMID->SetVectorParameterValue(TEXT("OuterColor"), Spec.TaillightColor);
			ZoomerTaillightMID->SetScalarParameterValue(TEXT("Intensity"), 5.5f + 16.0f * FMath::Clamp(Brake, 0.0f, 1.0f));
		}
	}

	if (ZoomerThrusterLight)
	{
		FVector AvgTail(0.0f, -240.0f, 0.0f);
		if (Spec.Thrusters.Num() > 0)
		{
			AvgTail = FVector::ZeroVector;
			for (const FVector& P : Spec.Thrusters) AvgTail += P;
			AvgTail /= static_cast<float>(Spec.Thrusters.Num());
		}
		ZoomerThrusterLight->SetRelativeLocation(AvgTail + FVector(0.0f, -55.0f, 0.0f));
		ZoomerThrusterLight->SetLightColor(Spec.ThrusterOuter);
		ZoomerThrusterLight->SetIntensity((3200.0f + 9800.0f * EffThrottle) * Flicker);
		ZoomerThrusterLight->SetVisibility(true, true);
	}

	if (ZoomerHoverLight)
	{
		const float HoverPulse = 0.88f + 0.12f * FMath::Sin(SimTimeSec * 4.5f);
		ZoomerHoverLight->SetRelativeLocation(Spec.HoverPos);
		ZoomerHoverLight->SetLightColor(Spec.HoverColor);
		ZoomerHoverLight->SetIntensity(3600.0f * HoverPulse);
		ZoomerHoverLight->SetVisibility(true, true);
	}

	// Jak II moving world-space VFX: exhaust trails (part-id 776), hover wake sparks (part-id 773), overheat smoke/fire (part-id 778/781)
	const float ParticleDt = (LastZoomerParticleSimTime >= 0.0f && SimTimeSec > LastZoomerParticleSimTime && (SimTimeSec - LastZoomerParticleSimTime) < 0.2f)
		? (SimTimeSec - LastZoomerParticleSimTime)
		: (1.0f / 60.0f);
	LastZoomerParticleSimTime = SimTimeSec;

	const FVector BikeFwd = RootRot.GetAxisY().GetSafeNormal();
	const FVector BikeRight = RootRot.GetAxisX().GetSafeNormal();
	const float SpeedNorm = FMath::Clamp(SmoothedZoomerSpeed / 1400.0f, 0.0f, 1.0f);

	// 1. Velocity-driven exhaust trails from Spec.Exhausts[] (quiet soft wisps at idle; fiery sparks when moving/boosting)
	const bool bQuietIdle = bIsParkedIdle || (SpeedNorm < 0.12f && EffThrottle < 0.35f);
	const float ExhaustRate = bQuietIdle ? 3.2f : (14.0f + 26.0f * FMath::Max(EffThrottle, SpeedNorm));
	ZoomerExhaustEmitAccum += ExhaustRate * ParticleDt;
	while (ZoomerExhaustEmitAccum >= 1.0f)
	{
		ZoomerExhaustEmitAccum -= 1.0f;
		if (Spec.Exhausts.Num() > 0)
		{
			const FVector LocalEx = Spec.Exhausts[FMath::RandRange(0, Spec.Exhausts.Num() - 1)];
			const FVector WorldEx = RootWorldXf.TransformPosition(LocalEx);
			const FVector Jitter = FVector(FMath::FRandRange(-18.0f, 18.0f), FMath::FRandRange(-18.0f, 18.0f), FMath::FRandRange(-10.0f, 22.0f));
			const FVector PVel = -BikeFwd * (180.0f + 520.0f * EffThrottle + 320.0f * SpeedNorm) + Jitter;
			const bool bSpark = !bQuietIdle && (FMath::FRand() < (0.35f + 0.4f * EffThrottle));
			if (bSpark)
			{
				SpawnZoomerParticle(WorldEx, PVel * 1.35f, FVector(0.28f, 0.05f, 0.05f), FVector(0.55f, 0.02f, 0.02f),
					FLinearColor::White, Spec.ThrusterOuter, 9.0f, FMath::FRandRange(0.20f, 0.34f), -120.0f, true);
			}
			else if (bQuietIdle)
			{
				SpawnZoomerParticle(WorldEx, PVel * 0.42f, FVector(0.07f), FVector(0.22f),
					Spec.ThrusterOuter * 0.50f, Spec.ThrusterOuter * 0.22f, 0.85f, FMath::FRandRange(0.22f, 0.36f), 35.0f, false);
			}
			else
			{
				SpawnZoomerParticle(WorldEx, PVel * 0.65f, FVector(0.16f), FVector(0.52f),
					Spec.ThrusterCore * 0.85f, Spec.ThrusterOuter * 0.55f, 3.2f, FMath::FRandRange(0.28f, 0.46f), 45.0f, false);
			}
		}
	}

	// 2. Hover ground wake sparks radiating below hover_ue_cm when moving
	if (!bIsParkedIdle || SpeedNorm > 0.08f)
	{
		ZoomerHoverEmitAccum += (8.0f + 22.0f * SpeedNorm) * ParticleDt;
		while (ZoomerHoverEmitAccum >= 1.0f)
		{
			ZoomerHoverEmitAccum -= 1.0f;
			const FVector HoverWorld = RootWorldXf.TransformPosition(Spec.HoverPos);
			const FVector OutDir = (BikeRight * FMath::FRandRange(-1.0f, 1.0f) - BikeFwd * FMath::FRandRange(0.2f, 1.1f)).GetSafeNormal();
			SpawnZoomerParticle(HoverWorld + FVector(0, 0, 8.0f), OutDir * FMath::FRandRange(120.0f, 280.0f) + FVector(0, 0, FMath::FRandRange(30.0f, 110.0f)),
				FVector(0.12f), FVector(0.36f), FLinearColor::White, Spec.HoverColor, 4.5f, FMath::FRandRange(0.22f, 0.38f), -260.0f, true);
		}
	}

	// 3. Overheat / low-health engine smoke & flames (matches Jak II vehicle-effects.gc:488-550)
	if (EffDamage > 0.30f)
	{
		ZoomerSmokeEmitAccum += (8.0f + 22.0f * EffDamage) * ParticleDt;
		while (ZoomerSmokeEmitAccum >= 1.0f)
		{
			ZoomerSmokeEmitAccum -= 1.0f;
			const FVector EngineWorld = RootWorldXf.TransformPosition(FVector(FMath::FRandRange(-20.0f, 20.0f), -65.0f, 20.0f));
			const bool bFlame = (EffDamage > 0.65f && FMath::FRand() < 0.5f);
			SpawnZoomerParticle(EngineWorld, -BikeFwd * 90.0f + FVector(FMath::FRandRange(-35.0f, 35.0f), FMath::FRandRange(-35.0f, 35.0f), FMath::FRandRange(90.0f, 210.0f)),
				FVector(0.18f), FVector(bFlame ? 0.42f : 0.72f),
				bFlame ? FLinearColor(1.0f, 0.85f, 0.3f, 1.0f) : FLinearColor(0.35f, 0.30f, 0.25f, 1.0f),
				bFlame ? FLinearColor(1.0f, 0.18f, 0.02f, 1.0f) : FLinearColor(0.15f, 0.13f, 0.12f, 1.0f),
				bFlame ? 8.5f : 1.6f, FMath::FRandRange(0.35f, 0.65f), 85.0f, false);
		}
	}

	TickZoomerParticles(ParticleDt);
}

void AJakBridgeActorVisual::TriggerZoomerExplosion(int32 InSkinIdx, const FTransform& BikeRootXf, const FVector& InheritedVelCmS)
{
	if (!bHasSkeletalMesh || !PoseableMesh)
	{
		return;
	}
	SetZoomerSkinIndex(InSkinIdx);
	EnsureZoomerVfxComponents();
	HideZoomerVfxComponents();
	EnsureZoomerParticlePool();

	bZoomerExploding = true;
	ExplosionElapsedSec = 0.0f;
	ExplosionOriginLoc = BikeRootXf.GetLocation();
	SetActorLocationAndRotation(ExplosionOriginLoc, FQuat::Identity);

	const int32 NumUEBones = UEBoneNames.Num();
	if (PoseableMesh->BoneSpaceTransforms.Num() != NumUEBones)
	{
		PoseableMesh->AllocateTransformData();
	}
	if (PoseableMesh->DirectCompSpaceTransforms.Num() != NumUEBones)
	{
		PoseableMesh->DirectCompSpaceTransforms.SetNum(NumUEBones);
	}
	PoseableMesh->bUseDirectCompSpace = true;

	const float GroundZ = ExplosionOriginLoc.Z - 95.0f;
	ExplosionDebris.Reset();
	for (int32 i = 0; i < NumUEBones; ++i)
	{
		const FString BLow = UEBoneNames[i].ToString().ToLower();
		if (i < 2 || BLow == TEXT("align") || BLow == TEXT("prejoint"))
		{
			PoseableMesh->DirectCompSpaceTransforms[i] = FTransform::Identity;
			continue;
		}
		FZoomerDebrisPiece Piece;
		Piece.BoneIdx = i;
		const FTransform RefComp = (i < UERefCompSpace.Num()) ? UERefCompSpace[i] : FTransform::Identity;
		Piece.WorldPos = BikeRootXf.TransformPosition(RefComp.GetLocation());
		Piece.WorldRot = (BikeRootXf.GetRotation() * RefComp.GetRotation()).GetNormalized();
		// Matches Jak II vehicle-states.gc:420-424 joint-exploder fountain params (converted 4096 = 1m -> 100cm)
		FVector Scatter(FMath::FRandRange(-720.0f, 720.0f), FMath::FRandRange(-720.0f, 720.0f), FMath::FRandRange(520.0f, 1180.0f));
		if (Scatter.Size2D() < 260.0f)
		{
			const float Ang = static_cast<float>(i) * 2.39996f;
			Scatter.X = FMath::Cos(Ang) * 580.0f;
			Scatter.Y = FMath::Sin(Ang) * 580.0f;
		}
		Piece.VelCmS = Scatter + InheritedVelCmS * 0.25f;
		Piece.AngVelAxis = FVector(FMath::FRandRange(-1.0f, 1.0f), FMath::FRandRange(-1.0f, 1.0f), FMath::FRandRange(-1.0f, 1.0f)).GetSafeNormal();
		if (Piece.AngVelAxis.IsNearlyZero()) Piece.AngVelAxis = FVector::UpVector;
		Piece.AngVelRad = FMath::FRandRange(4.5f, 10.2f);
		Piece.GroundZ = GroundZ;
		ExplosionDebris.Add(Piece);
	}

	UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UStaticMesh* CylMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UMaterialInterface* VfxMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Vehicles/ZoomerSkins/M_ZoomerVFX_Additive.M_ZoomerVFX_Additive"));

	if (!ZoomerExplosionFireball)
	{
		ZoomerExplosionFireball = NewObject<UStaticMeshComponent>(this, TEXT("ZoomerExplosionFireball"));
		ZoomerExplosionFireball->SetupAttachment(SceneRoot);
		ZoomerExplosionFireball->SetAbsolute(true, true, true);
		ZoomerExplosionFireball->SetMobility(EComponentMobility::Movable);
		ZoomerExplosionFireball->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ZoomerExplosionFireball->SetCastShadow(false);
		if (SphereMesh) ZoomerExplosionFireball->SetStaticMesh(SphereMesh);
		ZoomerExplosionFireball->RegisterComponent();
		if (VfxMat) ZoomerExplosionFireballMID = ZoomerExplosionFireball->CreateDynamicMaterialInstance(0, VfxMat);
	}
	if (!ZoomerExplosionShockwave)
	{
		ZoomerExplosionShockwave = NewObject<UStaticMeshComponent>(this, TEXT("ZoomerExplosionShockwave"));
		ZoomerExplosionShockwave->SetupAttachment(SceneRoot);
		ZoomerExplosionShockwave->SetAbsolute(true, true, true);
		ZoomerExplosionShockwave->SetMobility(EComponentMobility::Movable);
		ZoomerExplosionShockwave->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ZoomerExplosionShockwave->SetCastShadow(false);
		if (CylMesh) ZoomerExplosionShockwave->SetStaticMesh(CylMesh);
		ZoomerExplosionShockwave->RegisterComponent();
		if (VfxMat) ZoomerExplosionShockwaveMID = ZoomerExplosionShockwave->CreateDynamicMaterialInstance(0, VfxMat);
	}
	if (!ZoomerExplosionLight)
	{
		ZoomerExplosionLight = NewObject<UPointLightComponent>(this, TEXT("ZoomerExplosionLight"));
		ZoomerExplosionLight->SetupAttachment(SceneRoot);
		ZoomerExplosionLight->SetAbsolute(true, true, true);
		ZoomerExplosionLight->SetMobility(EComponentMobility::Movable);
		ZoomerExplosionLight->SetCastShadows(false);
		ZoomerExplosionLight->SetAttenuationRadius(1800.0f);
		ZoomerExplosionLight->SetLightColor(FLinearColor(1.0f, 0.45f, 0.08f, 1.0f));
		ZoomerExplosionLight->RegisterComponent();
	}

	const FVector BlastCenter = BikeRootXf.TransformPosition(FVector(0.0f, -110.0f, 15.0f));
	ZoomerExplosionFireball->SetWorldLocation(BlastCenter);
	ZoomerExplosionShockwave->SetWorldLocation(BlastCenter);
	ZoomerExplosionLight->SetWorldLocation(BlastCenter + FVector(0, 0, 35));

	// Burst all 48 pooled particles outward as fireball embers & streaking sparks!
	for (int32 i = 0; i < 48; ++i)
	{
		const float Phi = static_cast<float>(i) * 2.39996f;
		const float Elev = FMath::FRandRange(-0.15f, 0.92f);
		const FVector Dir(FMath::Cos(Phi) * FMath::Sqrt(1.0f - Elev * Elev), FMath::Sin(Phi) * FMath::Sqrt(1.0f - Elev * Elev), Elev);
		const bool bStreak = (i % 2) == 0;
		const float Speed = bStreak ? FMath::FRandRange(650.0f, 1450.0f) : FMath::FRandRange(180.0f, 520.0f);
		SpawnZoomerParticle(
			BlastCenter + Dir * FMath::FRandRange(10.0f, 55.0f),
			Dir * Speed + InheritedVelCmS * 0.2f,
			bStreak ? FVector(0.95f, 0.10f, 0.10f) : FVector(0.75f),
			bStreak ? FVector(1.65f, 0.04f, 0.04f) : FVector(2.25f),
			bStreak ? FLinearColor::White : FLinearColor(1.0f, 0.85f, 0.35f, 1.0f),
			bStreak ? FLinearColor(1.0f, 0.38f, 0.04f, 1.0f) : FLinearColor(1.0f, 0.14f, 0.02f, 1.0f),
			bStreak ? 18.0f : 10.5f,
			bStreak ? FMath::FRandRange(0.55f, 1.15f) : FMath::FRandRange(0.85f, 1.65f),
			bStreak ? -950.0f : 180.0f,
			bStreak);
	}

	TickZoomerExplosion(0.016f);
	UE_LOG(LogJakBridge, Log, TEXT("[ZoomerExplode] Triggered Jak II joint-exploder on skin=%d (%d debris pieces) at (%.0f,%.0f,%.0f)"),
		InSkinIdx, ExplosionDebris.Num(), BlastCenter.X, BlastCenter.Y, BlastCenter.Z);
}

bool AJakBridgeActorVisual::TickZoomerExplosion(float DeltaTime)
{
	if (!bZoomerExploding || !PoseableMesh)
	{
		return false;
	}
	const float Dt = FMath::Clamp(DeltaTime, 0.001f, 0.05f);
	ExplosionElapsedSec += Dt;
	constexpr float kExplosionDuration = 3.5f;
	constexpr float kGravity = -2100.0f;

	for (FZoomerDebrisPiece& P : ExplosionDebris)
	{
		P.VelCmS.Z += kGravity * Dt;
		P.WorldPos += P.VelCmS * Dt;
		if (P.WorldPos.Z < P.GroundZ)
		{
			P.WorldPos.Z = P.GroundZ;
			P.VelCmS.Z = -P.VelCmS.Z * 0.45f;
			P.VelCmS.X *= 0.72f;
			P.VelCmS.Y *= 0.72f;
			P.AngVelRad *= 0.78f;
		}
		P.WorldRot = (FQuat(P.AngVelAxis, P.AngVelRad * Dt) * P.WorldRot).GetNormalized();
		const FVector CompPos = P.WorldPos - ExplosionOriginLoc;
		PoseableMesh->DirectCompSpaceTransforms[P.BoneIdx] = FTransform(P.WorldRot, CompPos, FVector::OneVector);
	}
	PoseableMesh->MarkRefreshTransformDirty();
	PoseableMesh->RefreshBoneTransforms(nullptr);

	const float FireT = FMath::Clamp(ExplosionElapsedSec / 1.1f, 0.0f, 1.0f);
	if (ZoomerExplosionFireball)
	{
		const float S = FMath::InterpEaseOut(1.6f, 4.8f, FireT, 2.8f);
		ZoomerExplosionFireball->SetWorldScale3D(FVector(S));
		ZoomerExplosionFireball->SetVisibility(FireT < 1.0f, true);
		if (ZoomerExplosionFireballMID)
		{
			ZoomerExplosionFireballMID->SetVectorParameterValue(TEXT("CoreColor"), FLinearColor(1.0f, 0.94f, 0.65f, 1.0f));
			ZoomerExplosionFireballMID->SetVectorParameterValue(TEXT("OuterColor"), FLinearColor(1.0f, 0.22f, 0.02f, 1.0f));
			ZoomerExplosionFireballMID->SetScalarParameterValue(TEXT("Intensity"), 26.0f * FMath::Square(1.0f - FireT));
		}
	}
	const float WaveT = FMath::Clamp(ExplosionElapsedSec / 0.85f, 0.0f, 1.0f);
	if (ZoomerExplosionShockwave)
	{
		const float WS = FMath::Lerp(1.8f, 11.5f, WaveT);
		ZoomerExplosionShockwave->SetWorldScale3D(FVector(WS, WS, 0.14f));
		ZoomerExplosionShockwave->SetVisibility(WaveT < 1.0f, true);
		if (ZoomerExplosionShockwaveMID)
		{
			ZoomerExplosionShockwaveMID->SetVectorParameterValue(TEXT("CoreColor"), FLinearColor(1.0f, 0.85f, 0.45f, 1.0f));
			ZoomerExplosionShockwaveMID->SetVectorParameterValue(TEXT("OuterColor"), FLinearColor(1.0f, 0.35f, 0.05f, 1.0f));
			ZoomerExplosionShockwaveMID->SetScalarParameterValue(TEXT("Intensity"), 14.0f * FMath::Square(1.0f - WaveT));
		}
	}
	if (ZoomerExplosionLight)
	{
		ZoomerExplosionLight->SetIntensity(85000.0f * FMath::Square(1.0f - FireT));
		ZoomerExplosionLight->SetVisibility(FireT < 1.0f, true);
	}

	TickZoomerParticles(Dt);

	if (ExplosionElapsedSec >= kExplosionDuration)
	{
		bZoomerExploding = false;
		HideZoomerVfxComponents();
		return false;
	}
	return true;
}
