#include "JakBridgeActorVisual.h"
#include "JakBridgeModule.h"
#include "JakBridgeSubsystem.h"
#include "JakCoordMath.h"

#include "Animation/MorphTarget.h"
#include "Components/PointLightComponent.h"
#include "Components/PoseableMeshComponent.h"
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
			const FString DumpDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../tools/joint_dumps")));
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
			GJointJsonCache.Add(CacheKey, Parsed);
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
			FPaths::Combine(FPaths::ProjectDir(), TEXT("../tools/character_bone_overrides.json")));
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
			LeftEyeMID->SetVectorParameterValue(TEXT("EyeUVRect"), FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
		}
		if (RightEyeMID)
		{
			UTexture* RTex = TargetEye ? TargetEye : DefaultRightEyeTex.Get();
			if (RTex) RightEyeMID->SetTextureParameterValue(TEXT("BaseColorTex"), RTex);
			RightEyeMID->SetVectorParameterValue(TEXT("EyeUVRect"), FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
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
	bool bUseHighResEyes)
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
		// Place actor at interpolated OpenGOAL world position and write exact Component-Space transforms
		// directly into UJakPoseableMeshComponent, completely bypassing UPoseableMeshComponent's local->comp multiply
		const FVector ActorLoc = RootXf.GetLocation();
		const FVector PrevActorLoc = (bCanBlend && PrevBones)
			? FJakCoordMath::GoalPosToUE(PrevBones[RootIdx].m[3])
			: ActorLoc;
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

				const FMatrix CompMat = ComputeCompMatrix(UEBoneIdx, GoalIdx, ParentIdx, FollowAlpha, Bones, ActorLoc, TempCompMatrix);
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
					if (LeftEyeMID)
					{
						if (TargetLeftTex)
						{
							LeftEyeMID->SetTextureParameterValue(TEXT("BaseColorTex"), TargetLeftTex);
						}
						LeftEyeMID->SetVectorParameterValue(TEXT("EyeUVRect"), FullRect);
					}
					if (RightEyeMID)
					{
						if (TargetRightTex)
						{
							RightEyeMID->SetTextureParameterValue(TEXT("BaseColorTex"), TargetRightTex);
						}
						RightEyeMID->SetVectorParameterValue(TEXT("EyeUVRect"), FullRect);
					}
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
