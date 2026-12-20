#include "JakBridgeWorldManager.h"
#include "JakBridgeActorVisual.h"
#include "JakBridgeCameraActor.h"
#include "JakBridgeModule.h"
#include "JakBridgeSubsystem.h"
#include "JakCoordMath.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/AudioComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameInstance.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundWaveProcedural.h"
#include "UnrealClient.h"

#if WITH_EDITOR
#include "TextureCompiler.h"
#endif

static TAutoConsoleVariable<int32> CVarJakDebugBones(
	TEXT("jak.DebugBones"),
	0,
	TEXT("Draw live OpenGOAL world-space bones and labels in UE5 (0=off, 1=on)"),
	ECVF_Default);

AJakBridgeWorldManager::AJakBridgeWorldManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
}

static FString NormalizeModelKey(const FString& ModelName)
{
	FString Key = ModelName.ToLower();
	for (const TCHAR* Suffix : { TEXT("-lod0"), TEXT("-lod1"), TEXT("-lod2"), TEXT("-lod3") })
	{
		if (Key.EndsWith(Suffix))
		{
			Key.LeftChopInline(FCString::Strlen(Suffix));
			break;
		}
	}
	if (Key.EndsWith(TEXT("-geo")))
	{
		Key.LeftChopInline(4);
	}
	return Key;
}

namespace
{
void QueryAssetsInPaths(
	IAssetRegistry& AssetRegistry,
	const TArray<FString>& RootPaths,
	const TArray<FTopLevelAssetPath>& ClassPaths,
	TArray<FAssetData>& OutAssets)
{
	OutAssets.Reset();
	if (!FPlatformProperties::RequiresCookedData())
	{
		AssetRegistry.ScanPathsSynchronous(RootPaths, true);
	}
	else if (AssetRegistry.IsLoadingAssets())
	{
		AssetRegistry.WaitForCompletion();
	}

	FARFilter Filter;
	for (const FString& P : RootPaths)
	{
		Filter.PackagePaths.Add(FName(*P));
	}
	Filter.bRecursivePaths = true;
	Filter.bIncludeOnlyOnDiskAssets = false;
	for (const FTopLevelAssetPath& C : ClassPaths)
	{
		Filter.ClassPaths.Add(C);
	}
	AssetRegistry.GetAssets(Filter, OutAssets);

	if (OutAssets.IsEmpty())
	{
		TArray<FString> LowerPrefixes;
		LowerPrefixes.Reserve(RootPaths.Num());
		for (const FString& P : RootPaths)
		{
			FString Low = P.ToLower();
			if (!Low.EndsWith(TEXT("/")))
			{
				Low += TEXT("/");
			}
			LowerPrefixes.Add(MoveTemp(Low));
		}

		TArray<FAssetData> AllAssets;
		AssetRegistry.GetAllAssets(AllAssets, false);
		UE_LOG(LogJakBridge, Log, TEXT("[AssetQuery] FARFilter returned 0; scanning %d AssetRegistry entries directly."), AllAssets.Num());
		for (const FAssetData& AD : AllAssets)
		{
			if (!ClassPaths.Contains(AD.AssetClassPath))
			{
				continue;
			}
			const FString PkgLow = AD.PackageName.ToString().ToLower();
			for (const FString& Pref : LowerPrefixes)
			{
				if (PkgLow.StartsWith(Pref))
				{
					OutAssets.Add(AD);
					break;
				}
			}
		}
	}

	if (FPlatformProperties::RequiresCookedData() && OutAssets.Num() > 0)
	{
		// Filter out assets belonging to unmounted optional chapter chunks (pakchunk2/3/4)
		OutAssets.RemoveAllSwap([](const FAssetData& AD)
		{
			return !FPackageName::DoesPackageExist(AD.PackageName.ToString());
		});
	}
}
} // namespace

void AJakBridgeWorldManager::ResolveDefaultAssets()
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	if (ActiveGameId != EJakGameId::Jak1)
	{
		const FString GameNs = (ActiveGameId == EJakGameId::Jak2)
			? TEXT("Jak2")
			: ((ActiveGameId == EJakGameId::JakX) ? TEXT("JakX") : TEXT("Jak3"));
		const FString MercRoot = FString::Printf(TEXT("/Game/%s/MercActors"), *GameNs);
		const FString SearchPrefix = FString::Printf(TEXT("/game/%s/mercactors/"), *GameNs.ToLower());

		const FTopLevelAssetPath SkelClassPath = USkeletalMesh::StaticClass()->GetClassPathName();
		const FTopLevelAssetPath StatClassPath = UStaticMesh::StaticClass()->GetClassPathName();

		TArray<FAssetData> Assets;
		QueryAssetsInPaths(AssetRegistry, { MercRoot }, { SkelClassPath, StatClassPath }, Assets);

		for (const FAssetData& AssetData : Assets)
		{
			const FString FullPath = AssetData.GetSoftObjectPath().ToString().ToLower();
			const FSoftObjectPath SoftPath = AssetData.GetSoftObjectPath();
			const int32 MercIdx = FullPath.Find(SearchPrefix);
			if (MercIdx == INDEX_NONE) continue;
			FString Rem = FullPath.Mid(MercIdx + SearchPrefix.Len());
			FString Key;
			if (!Rem.Split(TEXT("/"), &Key, nullptr) || Key.IsEmpty()) continue;

			if (AssetData.AssetClassPath == SkelClassPath && !SkelMeshPaths.Contains(Key))
			{
				SkelMeshPaths.Add(Key, SoftPath);
			}
			else if (AssetData.AssetClassPath == StatClassPath && !StaticMeshPaths.Contains(Key))
			{
				StaticMeshPaths.Add(Key, SoftPath);
			}
		}

		USkeletalMesh* DummySkel = nullptr;
		UStaticMesh* DummyStat = nullptr;
		for (const TCHAR* CoreKey : { TEXT("jakb"), TEXT("jakb-c"), TEXT("daxter"), TEXT("crate"), TEXT("gem"), TEXT("skill") })
		{
			ResolveModelMeshes(CoreKey, DummySkel, DummyStat);
		}
		UE_LOG(LogJakBridge, Log, TEXT("[%s] Indexed %d SkelMeshPaths and %d StaticMeshPaths under %s"),
			*GameNs, SkelMeshPaths.Num(), StaticMeshPaths.Num(), *MercRoot);
		LoadCustomOverridesManifest();
		return;
	}

	TArray<FString> ScanPaths = {
		TEXT("/Game/Characters"),
		TEXT("/Game/NPCs"),
		TEXT("/Game/Collectables"),
		TEXT("/Game/RiggedProps"),
		TEXT("/Game/Props"),
		TEXT("/Game/MercActors")
	};

	const FTopLevelAssetPath SkelClassPath = USkeletalMesh::StaticClass()->GetClassPathName();
	const FTopLevelAssetPath StatClassPath = UStaticMesh::StaticClass()->GetClassPathName();

	TArray<FAssetData> Assets;
	QueryAssetsInPaths(AssetRegistry, ScanPaths, { SkelClassPath, StatClassPath }, Assets);

	for (const FAssetData& AssetData : Assets)
	{
		const FString LowerName = AssetData.AssetName.ToString().ToLower();
		const FString FullPathStr = AssetData.GetSoftObjectPath().ToString();
		const FString FullPath = FullPathStr.ToLower();
		const FSoftObjectPath SoftPath = AssetData.GetSoftObjectPath();

		if (AssetData.AssetClassPath == SkelClassPath)
		{
			auto BindSkelPath = [this, &SoftPath](const TCHAR* ModelKey)
			{
				SkelMeshPaths.Add(ModelKey, SoftPath);
			};

			if (FullPath.Contains(TEXT("/authenticjak/")))
			{
				AuthenticSkelMeshPaths.Add(TEXT("eichar"), SoftPath);
			}
			else if (FullPath.Contains(TEXT("/authenticdaxter/")))
			{
				AuthenticSkelMeshPaths.Add(TEXT("sidekick"), SoftPath);
			}
			else if (FullPath.Contains(TEXT("/characters/jak/")))
			{
				if (FullPath.Contains(TEXT("eichar_upgraded")))
				{
					SkelMeshPaths.Add(TEXT("eichar"), SoftPath);
				}
				else if (!SkelMeshPaths.Contains(TEXT("eichar")))
				{
					BindSkelPath(TEXT("eichar"));
				}
			}
			else if (FullPath.Contains(TEXT("/characters/daxter/")))
			{
				if (FullPath.Contains(TEXT("sidekick_upgraded")))
				{
					SkelMeshPaths.Add(TEXT("sidekick"), SoftPath);
				}
				else if (!SkelMeshPaths.Contains(TEXT("sidekick")))
				{
					BindSkelPath(TEXT("sidekick"));
				}
			}
			else if (FullPath.Contains(TEXT("/characters/babak/")))
			{
				SkelMeshPaths.Add(TEXT("babak"), SoftPath);
			}
			else if (LowerName.Contains(TEXT("fuel-cell")) || LowerName.Contains(TEXT("fuelcell")) || FullPath.Contains(TEXT("/collectables/fuel-cell")))
			{
				BindSkelPath(TEXT("fuel-cell"));
			}
			else if (FullPath.Contains(TEXT("/collectables/")) && LowerName.Contains(TEXT("buzzer")))
			{
				BindSkelPath(TEXT("buzzer"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("sage")) && !LowerName.Contains(TEXT("sagesail")))
			{
				BindSkelPath(TEXT("sage"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("assistant")))
			{
				BindSkelPath(TEXT("assistant"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("mayor")))
			{
				BindSkelPath(TEXT("mayor"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && (LowerName.Contains(TEXT("sculptor-muse")) || LowerName.Contains(TEXT("muse"))))
			{
				BindSkelPath(TEXT("sculptor-muse"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("sculptor")))
			{
				BindSkelPath(TEXT("sculptor"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("explorer")))
			{
				BindSkelPath(TEXT("explorer"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("farmer")))
			{
				BindSkelPath(TEXT("farmer"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("fisher")) && !LowerName.Contains(TEXT("boat")))
			{
				BindSkelPath(TEXT("fisher"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("oracle")))
			{
				BindSkelPath(TEXT("oracle"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("yakow")))
			{
				BindSkelPath(TEXT("yakow"));
			}
			else if (FullPath.Contains(TEXT("/npcs/")) && LowerName.Contains(TEXT("sharkey")))
			{
				BindSkelPath(TEXT("sharkey"));
			}
			else if (FullPath.Contains(TEXT("/riggedprops/")) && (FullPath.Contains(TEXT("ropebridge-32")) || LowerName.Contains(TEXT("ropebridge-32"))))
			{
				BindSkelPath(TEXT("ropebridge-32"));
			}
			else if (FullPath.Contains(TEXT("/riggedprops/")) && (FullPath.Contains(TEXT("ropebridge-36")) || LowerName.Contains(TEXT("ropebridge-36"))))
			{
				BindSkelPath(TEXT("ropebridge-36"));
			}
			else if (FullPath.Contains(TEXT("/riggedprops/")) && (FullPath.Contains(TEXT("ropebridge-52")) || LowerName.Contains(TEXT("ropebridge-52"))))
			{
				BindSkelPath(TEXT("ropebridge-52"));
			}
			else if (FullPath.Contains(TEXT("/riggedprops/")) && (FullPath.Contains(TEXT("ropebridge-70")) || LowerName.Contains(TEXT("ropebridge-70"))))
			{
				BindSkelPath(TEXT("ropebridge-70"));
			}
			else
			{
				const int32 MercIdx = FullPath.Find(TEXT("/game/mercactors/"));
				if (MercIdx != INDEX_NONE)
				{
					FString Rem = FullPath.Mid(MercIdx + 17);
					FString Key;
					if (Rem.Split(TEXT("/"), &Key, nullptr) && !Key.IsEmpty() && !SkelMeshPaths.Contains(Key))
					{
						SkelMeshPaths.Add(Key, SoftPath);
					}
				}
			}
		}
		else if (AssetData.AssetClassPath == StatClassPath)
		{
			auto BindStatPath = [this, &SoftPath](const TCHAR* ModelKey)
			{
				StaticMeshPaths.Add(ModelKey, SoftPath);
			};

			if (FullPath.Contains(TEXT("/props/")) && (LowerName.Contains(TEXT("orb-cache")) || FullPath.Contains(TEXT("orb-cache-top"))))
			{
				BindStatPath(TEXT("orb-cache-top"));
			}
			else if (FullPath.Contains(TEXT("/collectables/")) && FullPath.Contains(TEXT("sm_jakorb_clean")))
			{
				CuratedStaticOverridePaths.Add(TEXT("money"), SoftPath);
				BindStatPath(TEXT("money"));
			}
			else if (FullPath.Contains(TEXT("/collectables/")) && FullPath.Contains(TEXT("sm_jakcratewoodv2_aligned")))
			{
				CuratedStaticOverridePaths.Add(TEXT("crate-wood"), SoftPath);
				CuratedStaticOverridePaths.Add(TEXT("crate"), SoftPath);
				BindStatPath(TEXT("crate-wood"));
				BindStatPath(TEXT("crate"));
			}
			else if (FullPath.Contains(TEXT("/collectables/")) && FullPath.Contains(TEXT("sm_jakcrateironv2_aligned")))
			{
				CuratedStaticOverridePaths.Add(TEXT("crate-iron"), SoftPath);
				BindStatPath(TEXT("crate-iron"));
			}
			else if (FullPath.Contains(TEXT("/collectables/")) && LowerName.Contains(TEXT("orb")) && !CuratedStaticOverridePaths.Contains(TEXT("money")))
			{
				BindStatPath(TEXT("money"));
			}
			else if (FullPath.Contains(TEXT("/collectables/")) && LowerName.Contains(TEXT("crate")) && LowerName.Contains(TEXT("iron")) && !CuratedStaticOverridePaths.Contains(TEXT("crate-iron")))
			{
				BindStatPath(TEXT("crate-iron"));
			}
			else if (FullPath.Contains(TEXT("/collectables/")) && LowerName.Contains(TEXT("crate")) && !CuratedStaticOverridePaths.Contains(TEXT("crate")))
			{
				BindStatPath(TEXT("crate"));
			}
			else if (FullPath.Contains(TEXT("/props/")) && (LowerName.Contains(TEXT("fishermans")) || LowerName.Contains(TEXT("boat"))))
			{
				BindStatPath(TEXT("fishermans-boat"));
			}
			else if (FullPath.Contains(TEXT("/props/")) && LowerName.Contains(TEXT("warp-gate-switch")))
			{
				BindStatPath(TEXT("warp-gate-switch"));
			}
			else if (FullPath.Contains(TEXT("/props/")) && LowerName.Contains(TEXT("windmill")))
			{
				BindStatPath(TEXT("windmill-sail"));
			}
			else if (FullPath.Contains(TEXT("/props/")) && LowerName.Contains(TEXT("windspinner")))
			{
				BindStatPath(TEXT("windspinner"));
			}
			else if (FullPath.Contains(TEXT("/props/")) && LowerName.Contains(TEXT("sagesail")))
			{
				BindStatPath(TEXT("sagesail"));
			}
			else if (FullPath.Contains(TEXT("/props/")) && LowerName.Contains(TEXT("hutlamp")))
			{
				BindStatPath(TEXT("hutlamp"));
			}
			else if (FullPath.Contains(TEXT("/props/")) && LowerName.Contains(TEXT("revcycleprop")))
			{
				BindStatPath(TEXT("revcycleprop"));
			}
			else
			{
				const int32 MercIdx = FullPath.Find(TEXT("/game/mercactors/"));
				if (MercIdx != INDEX_NONE)
				{
					FString Rem = FullPath.Mid(MercIdx + 17);
					FString Key;
					if (Rem.Split(TEXT("/"), &Key, nullptr) && !Key.IsEmpty() && !StaticMeshPaths.Contains(Key))
					{
						StaticMeshPaths.Add(Key, SoftPath);
					}
				}
			}
		}
	}

	// Eagerly preload core player & pickup meshes so frame 0 has zero stall
	USkeletalMesh* DummySkel = nullptr;
	UStaticMesh* DummyStat = nullptr;
	for (const TCHAR* CoreKey : { TEXT("eichar"), TEXT("sidekick"), TEXT("money"), TEXT("crate-wood"), TEXT("crate"), TEXT("crate-iron") })
	{
		ResolveModelMeshes(CoreKey, DummySkel, DummyStat);
	}
	LoadCustomOverridesManifest();
	UE_LOG(LogJakBridge, Log, TEXT("Indexed %d SkelMeshPaths (%d Authentic), %d CuratedOverrides, %d StaticMeshPaths across curated + /Game/MercActors"),
		SkelMeshPaths.Num(), AuthenticSkelMeshPaths.Num(), CuratedStaticOverridePaths.Num(), StaticMeshPaths.Num());
}

void AJakBridgeWorldManager::LoadCustomOverridesManifest()
{
	const FString RootDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("..")));
	const FString ManifestPath = FPaths::Combine(RootDir, TEXT("CustomOverrides"), TEXT("override_manifest.json"));
	FString JsonStr;
	if (!FFileHelper::LoadFileToString(JsonStr, *ManifestPath))
	{
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return;
	}

	int32 LoadedCount = 0;
	const TSharedPtr<FJsonObject>* SkelObj = nullptr;
	if (Root->TryGetObjectField(TEXT("skeletal_overrides"), SkelObj) && SkelObj && SkelObj->IsValid())
	{
		for (const auto& Pair : (*SkelObj)->Values)
		{
			FString AssetStr;
			if (Pair.Value.IsValid() && Pair.Value->TryGetString(AssetStr) && !AssetStr.IsEmpty())
			{
				const FString Key = NormalizeModelKey(FString(*Pair.Key));
				const FSoftObjectPath ObjPath(AssetStr);
				if (ObjPath.IsValid())
				{
					AuthenticSkelMeshPaths.Add(Key, ObjPath);
					SkelMeshPaths.Add(Key, ObjPath);
					AuthenticSkelMeshCache.Remove(Key);
					SkelMeshCache.Remove(Key);
					LoadedCount++;
				}
			}
		}
	}

	const TSharedPtr<FJsonObject>* StatObj = nullptr;
	if (Root->TryGetObjectField(TEXT("static_overrides"), StatObj) && StatObj && StatObj->IsValid())
	{
		for (const auto& Pair : (*StatObj)->Values)
		{
			FString AssetStr;
			if (Pair.Value.IsValid() && Pair.Value->TryGetString(AssetStr) && !AssetStr.IsEmpty())
			{
				const FString Key = NormalizeModelKey(FString(*Pair.Key));
				const FSoftObjectPath ObjPath(AssetStr);
				if (ObjPath.IsValid())
				{
					CuratedStaticOverridePaths.Add(Key, ObjPath);
					StaticMeshCache.Remove(Key);
					LoadedCount++;
				}
			}
		}
	}

	UE_LOG(LogJakBridge, Log, TEXT("Applied %d entries from CustomOverrides/override_manifest.json"), LoadedCount);
}

bool AJakBridgeWorldManager::IsNearRiftGate(FString& OutLabel, EJakGameId& OutTargetGame) const
{
	if (!bPlayerNearRiftGate || !bHasRiftGatePos)
	{
		return false;
	}
	OutLabel = RiftGateLabel;
	OutTargetGame = RiftGateTargetGame;
	return true;
}

void AJakBridgeWorldManager::ResolveModelMeshes(const FString& NormKey, USkeletalMesh*& OutSkel, UStaticMesh*& OutStat)
{
	OutSkel = nullptr;
	OutStat = nullptr;
	bool bDidLazyLoad = false;

	// Curated StaticMesh overrides (e.g. Bronze SM_JakOrb_Clean, bottom-aligned V2 crates) beat legacy MercActors
	if (const FSoftObjectPath* OverridePath = CuratedStaticOverridePaths.Find(NormKey))
	{
		if (TObjectPtr<UStaticMesh>* FoundStat = StaticMeshCache.Find(NormKey))
		{
			OutStat = FoundStat->Get();
		}
		else if (UStaticMesh* Loaded = Cast<UStaticMesh>(OverridePath->TryLoad()))
		{
			StaticMeshCache.Add(NormKey, Loaded);
			OutStat = Loaded;
			bDidLazyLoad = true;
			UE_LOG(LogJakBridge, Log, TEXT("Lazy-loaded Curated Override StaticMesh for '%s': %s"), *NormKey, *OverridePath->ToString());
		}
	}

	if (!OutStat)
	{
		OutSkel = ResolveSkinOverrideMesh(ActiveGameId, NormKey);
	}

	if (!OutStat && !OutSkel && bUseAuthenticCharacters)
	{
		if (TObjectPtr<USkeletalMesh>* FoundAuth = AuthenticSkelMeshCache.Find(NormKey))
		{
			OutSkel = FoundAuth->Get();
		}
		else if (const FSoftObjectPath* AuthPath = AuthenticSkelMeshPaths.Find(NormKey))
		{
			if (USkeletalMesh* Loaded = Cast<USkeletalMesh>(AuthPath->TryLoad()))
			{
				AuthenticSkelMeshCache.Add(NormKey, Loaded);
				OutSkel = Loaded;
				bDidLazyLoad = true;
				UE_LOG(LogJakBridge, Log, TEXT("Lazy-loaded Authentic SkeletalMesh for '%s': %s"), *NormKey, *AuthPath->ToString());
			}
		}
	}

	if (!OutStat && !OutSkel)
	{
		if (TObjectPtr<USkeletalMesh>* FoundSkel = SkelMeshCache.Find(NormKey))
		{
			OutSkel = FoundSkel->Get();
		}
		else if (const FSoftObjectPath* SkelPath = SkelMeshPaths.Find(NormKey))
		{
			if (USkeletalMesh* Loaded = Cast<USkeletalMesh>(SkelPath->TryLoad()))
			{
				SkelMeshCache.Add(NormKey, Loaded);
				OutSkel = Loaded;
				bDidLazyLoad = true;
				UE_LOG(LogJakBridge, Log, TEXT("Lazy-loaded SkeletalMesh for '%s': %s"), *NormKey, *SkelPath->ToString());
			}
		}
	}

	if (!OutStat && !OutSkel)
	{
		if (TObjectPtr<UStaticMesh>* FoundStat = StaticMeshCache.Find(NormKey))
		{
			OutStat = FoundStat->Get();
		}
		else if (const FSoftObjectPath* StatPath = StaticMeshPaths.Find(NormKey))
		{
			if (UStaticMesh* Loaded = Cast<UStaticMesh>(StatPath->TryLoad()))
			{
				StaticMeshCache.Add(NormKey, Loaded);
				OutStat = Loaded;
				bDidLazyLoad = true;
				UE_LOG(LogJakBridge, Log, TEXT("Lazy-loaded StaticMesh for '%s': %s"), *NormKey, *StatPath->ToString());
			}
		}
	}

#if WITH_EDITOR
	if (bDidLazyLoad && FTextureCompilingManager::Get().GetNumRemainingTextures() > 0)
	{
		FTextureCompilingManager::Get().FinishAllCompilation();
	}
#endif
}

void AJakBridgeWorldManager::BeginPlay()
{
	Super::BeginPlay();
	if (UGameInstance* GI = GetGameInstance())
	{
		if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
		{
			ActiveGameId = Bridge->GetActiveGameId();
		}
	}
	int32 AuthCharsFlag = 0;
	const bool bHasAuthCli = FParse::Value(FCommandLine::Get(), TEXT("JakAuthenticChars="), AuthCharsFlag);
	LoadCharacterSettingsFromJson();
	if (bHasAuthCli)
	{
		bUserAuthenticCharsPref = (AuthCharsFlag > 0);
		bUseAuthenticCharacters = bUserAuthenticCharsPref;
		if (bUseAuthenticCharacters)
		{
			const int32 GameIdx = FMath::Clamp(static_cast<int32>(ActiveGameId) - 1, 0, 3);
			CharacterSkinIdx[GameIdx] = GetCharacterSkinCount(ActiveGameId) - 1;
		}
	}
	ScanCharacterSkinAssets();
	ResolveDefaultAssets();

	FParse::Value(FCommandLine::Get(), TEXT("JakAutoVerifyShot="), AutoVerifyShotFrame);
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoVerifyAction="), AutoVerifyActionMode);
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoVerifyBoat="), AutoVerifyBoatMode);
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoShot="), AutoShotPath);
	AutoShotStartWallTime = FPlatformTime::Seconds();
	AutoShotCapturedWallTime = 0.0;
	BridgeTickCounter = 0;
	AutoShotVisibleTicks = 0;
	bRequestedAutoShot = false;
	bCapturedActionIdleShot = false;
	bCapturedActionMoveShot = false;
	StartActionPosGoal = FVector::ZeroVector;
	MaxActionJumpGoal = 0.0f;
	bBoatVerifyBoarded = false;
	bBoatVerifyShot = false;
	bBoatVerifyDismounted = false;
	BoatStartPosGoal = FVector::ZeroVector;
	BoatMaxSpeedMps = 0.0f;
	BoatMinYM = 999.0f;
	BoatMaxYM = -999.0f;

	if (UWorld* World = GetWorld())
	{
		TArray<ADirectionalLight*> DirLights;
		for (TActorIterator<ADirectionalLight> It(World); It; ++It)
		{
			DirLights.Add(*It);
		}
		ADirectionalLight* ChosenSun = nullptr;
		for (ADirectionalLight* DL : DirLights)
		{
			if (DL && DL->GetActorNameOrLabel().Contains(TEXT("Sun_DirectionalLight")))
			{
				ChosenSun = DL;
				break;
			}
		}
		if (!ChosenSun && DirLights.Num() > 0)
		{
			ChosenSun = DirLights[0];
		}
		if (ChosenSun)
		{
			CachedSunLight = ChosenSun;
			if (UDirectionalLightComponent* LightComp = Cast<UDirectionalLightComponent>(ChosenSun->GetLightComponent()))
			{
				LightComp->SetForwardShadingPriority(1);
				LightComp->SetEnableLightShaftBloom(true);
				LightComp->SetBloomScale(0.22f);
				LightComp->SetBloomThreshold(1.15f);
				LightComp->SetBloomTint(FColor(255, 228, 178));
				LightComp->SetLightSourceAngle(1.8f);
			}
		}
		for (ADirectionalLight* DL : DirLights)
		{
			if (DL && DL != ChosenSun)
			{
				if (DL->GetActorNameOrLabel().Contains(TEXT("Jak_MoonLight")))
				{
					CachedMoonLight = DL;
					continue;
				}
				DL->SetActorHiddenInGame(true);
				if (UDirectionalLightComponent* ExtraComp = Cast<UDirectionalLightComponent>(DL->GetLightComponent()))
				{
					ExtraComp->SetVisibility(false);
					ExtraComp->SetForwardShadingPriority(0);
				}
			}
		}
		if (!CachedMoonLight.IsValid())
		{
			FActorSpawnParameters MoonParams;
			MoonParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			if (ADirectionalLight* Moon = World->SpawnActor<ADirectionalLight>(
					ADirectionalLight::StaticClass(),
					FVector(0.0f, 0.0f, 600.0f),
					FRotator(-42.0f, 55.0f, 0.0f),
					MoonParams))
			{
#if WITH_EDITOR
				Moon->SetActorLabel(TEXT("Jak_MoonLight"));
#endif
				if (UDirectionalLightComponent* MC = Cast<UDirectionalLightComponent>(Moon->GetLightComponent()))
				{
					MC->SetMobility(EComponentMobility::Movable);
					MC->SetLightColor(FLinearColor(0.46f, 0.66f, 1.0f));
					MC->SetIntensity(0.0f);
					MC->SetCastShadows(true);
					MC->SetAtmosphereSunLight(false);
					MC->SetForwardShadingPriority(0);
				}
				CachedMoonLight = Moon;
			}
		}

		for (TActorIterator<APostProcessVolume> It(World); It; ++It)
		{
			if (APostProcessVolume* PPV = *It)
			{
				CachedPostProcess = PPV;
				PPV->Settings.bOverride_AutoExposureMinBrightness = true;
				PPV->Settings.AutoExposureMinBrightness = -1.0f;
				PPV->Settings.bOverride_AutoExposureMaxBrightness = true;
				PPV->Settings.AutoExposureMaxBrightness = 2.0f;
				PPV->Settings.bOverride_AutoExposureBias = true;
				PPV->Settings.AutoExposureBias = 0.25f;
				break;
			}
		}

		for (TActorIterator<ASkyLight> It(World); It; ++It)
		{
			CachedSkyLight = *It;
			break;
		}
		for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
		{
			CachedHeightFog = *It;
			break;
		}
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Act = *It;
			if (!Act) continue;
			const FString Lbl = Act->GetActorNameOrLabel();
			if (Lbl.Contains(TEXT("Global_OceanGrid")) || Lbl.Contains(TEXT("Sandover_OceanGrid")))
			{
				CachedOceanActor = Act;
				break;
			}
		}

		// Live instanced billboard renderers for bridged OpenGOAL BucketId::SPRITE effects (additive & alpha)
		SpriteAdditiveMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Sandover/M_JakSpriteAdditive.M_JakSpriteAdditive"));
		SpriteAlphaMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Sandover/M_JakSpriteAlpha.M_JakSpriteAlpha"));
		if (UStaticMesh* SpritePlaneMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")))
		{
			SpriteAdditiveISM = NewObject<UInstancedStaticMeshComponent>(this, TEXT("JakSpriteAdditiveISM"));
			if (SpriteAdditiveISM)
			{
				SpriteAdditiveISM->SetStaticMesh(SpritePlaneMesh);
				if (SpriteAdditiveMaterial)
				{
					SpriteAdditiveISM->SetMaterial(0, SpriteAdditiveMaterial);
				}
				SpriteAdditiveISM->SetAbsolute(true, true, true);
				SpriteAdditiveISM->SetMobility(EComponentMobility::Movable);
				SpriteAdditiveISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				SpriteAdditiveISM->SetCastShadow(false);
				SpriteAdditiveISM->bAffectDistanceFieldLighting = false;
				SpriteAdditiveISM->NumCustomDataFloats = 5;
				SetRootComponent(SpriteAdditiveISM);
				SpriteAdditiveISM->RegisterComponent();
			}

			SpriteAlphaISM = NewObject<UInstancedStaticMeshComponent>(this, TEXT("JakSpriteAlphaISM"));
			if (SpriteAlphaISM)
			{
				SpriteAlphaISM->SetStaticMesh(SpritePlaneMesh);
				if (SpriteAlphaMaterial)
				{
					SpriteAlphaISM->SetMaterial(0, SpriteAlphaMaterial);
				}
				SpriteAlphaISM->SetAbsolute(true, true, true);
				SpriteAlphaISM->SetMobility(EComponentMobility::Movable);
				SpriteAlphaISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				SpriteAlphaISM->SetCastShadow(false);
				SpriteAlphaISM->bAffectDistanceFieldLighting = false;
				SpriteAlphaISM->NumCustomDataFloats = 5;
				if (SpriteAdditiveISM)
				{
					SpriteAlphaISM->AttachToComponent(SpriteAdditiveISM, FAttachmentTransformRules::KeepWorldTransform);
				}
				SpriteAlphaISM->RegisterComponent();
			}
		}
	}
}

int32 AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak1: return 3;
		case EJakGameId::Jak2: return 4;
		case EJakGameId::Jak3: return 4;
		case EJakGameId::JakX: return 5;
		default: return 1;
	}
}

FString AJakBridgeWorldManager::GetCharacterSkinLabel(EJakGameId Game, int32 SkinIdx)
{
	switch (Game)
	{
		case EJakGameId::Jak1:
			switch (FMath::Clamp(SkinIdx, 0, 2))
			{
				case 0: return TEXT("Remastered V15 (4K PBR)");
				case 1: return TEXT("Jak 2 Cutscene High-Res");
				case 2: return TEXT("Authentic PS2 Classic");
			}
			break;
		case EJakGameId::Jak2:
			switch (FMath::Clamp(SkinIdx, 0, 3))
			{
				case 0: return TEXT("Cutscene High-Res");
				case 1: return TEXT("Prison Jumpsuit High-Res");
				case 2: return TEXT("Jak 1 Young Jak High-Res");
				case 3: return TEXT("Authentic PS2 Classic");
			}
			break;
		case EJakGameId::Jak3:
			switch (FMath::Clamp(SkinIdx, 0, 3))
			{
				case 0: return TEXT("Desert Armor High-Res");
				case 1: return TEXT("Haven Tunic (Jak II)");
				case 2: return TEXT("Jak 1 Young Jak High-Res");
				case 3: return TEXT("Authentic PS2 Classic");
			}
			break;
		case EJakGameId::JakX:
			switch (FMath::Clamp(SkinIdx, 0, 4))
			{
				case 0: return TEXT("Jak X High-Res");
				case 1: return TEXT("Classic Jak 1 High-Res");
				case 2: return TEXT("Classic Jak 2 High-Res");
				case 3: return TEXT("Classic Jak 3 High-Res");
				case 4: return TEXT("Authentic PS2 Classic");
			}
			break;
		default:
			break;
	}
	return TEXT("Default");
}

int32 AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak1:
		case EJakGameId::Jak2:
		case EJakGameId::Jak3:
		case EJakGameId::JakX:
			return 3;
		default:
			return 1;
	}
}

FString AJakBridgeWorldManager::GetDaxterSkinLabel(EJakGameId Game, int32 SkinIdx)
{
	if (Game == EJakGameId::JakX)
	{
		switch (FMath::Clamp(SkinIdx, 0, 2))
		{
			case 0: return TEXT("Jak X High-Res (Pants)");
			case 1: return TEXT("Classic High-Res (No Pants)");
			case 2: return TEXT("Authentic PS2 Classic");
		}
	}
	else
	{
		switch (FMath::Clamp(SkinIdx, 0, 2))
		{
			case 0: return TEXT("Jak 3 High-Res (Classic)");
			case 1: return TEXT("Jak X High-Res (Pants)");
			case 2: return TEXT("Authentic PS2 Classic");
		}
	}
	return TEXT("Default");
}

void AJakBridgeWorldManager::LoadCharacterSettingsFromJson()
{
	const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Config/JakRemasterSettings.json");
	FString JsonStr;
	if (!FFileHelper::LoadFileToString(JsonStr, *SavePath))
	{
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return;
	}
	bool bAuthLegacy = false;
	const bool bHasAuthLegacy = Root->TryGetBoolField(TEXT("bUseAuthenticChars"), bAuthLegacy);
	int32 Val = 0;
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak1"), Val))
	{
		CharacterSkinIdx[0] = FMath::Clamp(Val, 0, GetCharacterSkinCount(EJakGameId::Jak1) - 1);
	}
	else if (bHasAuthLegacy && bAuthLegacy)
	{
		CharacterSkinIdx[0] = GetCharacterSkinCount(EJakGameId::Jak1) - 1;
	}
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak2"), Val))
	{
		CharacterSkinIdx[1] = FMath::Clamp(Val, 0, GetCharacterSkinCount(EJakGameId::Jak2) - 1);
	}
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak3"), Val))
	{
		CharacterSkinIdx[2] = FMath::Clamp(Val, 0, GetCharacterSkinCount(EJakGameId::Jak3) - 1);
	}
	if (Root->TryGetNumberField(TEXT("CharacterSkinJakX"), Val))
	{
		CharacterSkinIdx[3] = FMath::Clamp(Val, 0, GetCharacterSkinCount(EJakGameId::JakX) - 1);
	}
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak1"), Val))
	{
		DaxterSkinIdx[0] = FMath::Clamp(Val, 0, GetDaxterSkinCount(EJakGameId::Jak1) - 1);
	}
	else if (bHasAuthLegacy && bAuthLegacy)
	{
		DaxterSkinIdx[0] = GetDaxterSkinCount(EJakGameId::Jak1) - 1;
	}
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak2"), Val))
	{
		DaxterSkinIdx[1] = FMath::Clamp(Val, 0, GetDaxterSkinCount(EJakGameId::Jak2) - 1);
	}
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak3"), Val))
	{
		DaxterSkinIdx[2] = FMath::Clamp(Val, 0, GetDaxterSkinCount(EJakGameId::Jak3) - 1);
	}
	if (Root->TryGetNumberField(TEXT("DaxterSkinJakX"), Val))
	{
		DaxterSkinIdx[3] = FMath::Clamp(Val, 0, GetDaxterSkinCount(EJakGameId::JakX) - 1);
	}
	if (Root->TryGetNumberField(TEXT("ZoomerSkinJak1"), Val))
	{
		ZoomerSkinIdx = FMath::Clamp(Val, 0, GetZoomerSkinCount() - 1);
	}
	bool bHighRes = true;
	if (Root->TryGetBoolField(TEXT("bUseHighResEyes"), bHighRes))
	{
		bUseHighResEyes = bHighRes;
	}
	const int32 ActiveIdx = FMath::Clamp(static_cast<int32>(ActiveGameId) - 1, 0, 3);
	bUseAuthenticCharacters = (CharacterSkinIdx[ActiveIdx] == GetCharacterSkinCount(ActiveGameId) - 1);
	bUserAuthenticCharsPref = bUseAuthenticCharacters;
	UE_LOG(LogJakBridge, Log, TEXT("[Settings] Loaded character skins: Jak=%d/%d/%d/%d | Daxter=%d/%d/%d/%d | Zoomer=%d | HighResEyes=%d"),
		CharacterSkinIdx[0], CharacterSkinIdx[1], CharacterSkinIdx[2], CharacterSkinIdx[3],
		DaxterSkinIdx[0], DaxterSkinIdx[1], DaxterSkinIdx[2], DaxterSkinIdx[3],
		ZoomerSkinIdx,
		bUseHighResEyes ? 1 : 0);
}

void AJakBridgeWorldManager::ScanCharacterSkinAssets()
{
	if (bCharacterSkinsScanned)
	{
		return;
	}
	bCharacterSkinsScanned = true;

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	TArray<FString> ScanPaths = {
		TEXT("/Game/Characters/Skins"),
		TEXT("/Game/Characters/AuthenticJak"),
		TEXT("/Game/Characters/AuthenticDaxter"),
		TEXT("/Game/Jak3/MercActors/jakb-normal"),
		TEXT("/Game/JakX/MercActors/jak"),
		TEXT("/Game/JakX/MercActors/jakb"),
		TEXT("/Game/JakX/MercActors/jakc"),
		TEXT("/Game/Vehicles/ZoomerSkins"),
	};
	TArray<FAssetData> Assets;
	QueryAssetsInPaths(AssetRegistry, ScanPaths, { USkeletalMesh::StaticClass()->GetClassPathName() }, Assets);

	const FString SkinRoots[] = {
		TEXT("/game/characters/skins/jak1_jakonehighres"),
		TEXT("/game/characters/skins/jak2_prisonhighres"),
		TEXT("/game/characters/skins/jak2_jakonehighres"),
		TEXT("/game/characters/skins/jak2_authentic_jakb"),
		TEXT("/game/characters/skins/jak2_authentic_daxter"),
		TEXT("/game/characters/skins/jak3_jakonehighres"),
		TEXT("/game/characters/skins/jak3_authentic_jakb_c"),
		TEXT("/game/characters/skins/jak3_authentic_daxter"),
		TEXT("/game/characters/skins/jakx_authentic_jakd"),
		TEXT("/game/characters/skins/jakx_jak1onjakd"),
		TEXT("/game/characters/skins/jakx_jak2onjakd"),
		TEXT("/game/characters/skins/jakx_jak3onjakd"),
		TEXT("/game/characters/skins/jak1_daxterjakxpants"),
		TEXT("/game/characters/skins/jak2_daxterjakxpants"),
		TEXT("/game/characters/skins/jak3_daxterjakxpants"),
		TEXT("/game/characters/skins/jakx_daxterclassichighres"),
		TEXT("/game/characters/skins/jakx_daxdriverclassichighres"),
		TEXT("/game/characters/skins/jakx_authentic_daxter"),
		TEXT("/game/characters/skins/jakx_authentic_dax_driver"),
		TEXT("/game/characters/skins/jak1_darkjakhighres"),
		TEXT("/game/characters/skins/jak2_darkjakhighres"),
		TEXT("/game/characters/skins/jak3_darkjakhighres"),
		TEXT("/game/characters/authenticjak"),
		TEXT("/game/characters/authenticdaxter"),
		TEXT("/game/jak3/mercactors/jakb-normal"),
		TEXT("/game/jakx/mercactors/jak/"),
		TEXT("/game/jakx/mercactors/jakb/"),
		TEXT("/game/jakx/mercactors/jakc/"),
		TEXT("/game/vehicles/zoomerskins/jak2_bikea"),
		TEXT("/game/vehicles/zoomerskins/jak2_bikeb"),
		TEXT("/game/vehicles/zoomerskins/jak2_bikec"),
		TEXT("/game/vehicles/zoomerskins/jak2_crimsonbike"),
		TEXT("/game/vehicles/zoomerskins/jak2_racebikea"),
		TEXT("/game/vehicles/zoomerskins/jak2_racebikeb"),
		TEXT("/game/vehicles/zoomerskins/jak2_racebikec"),
	};

	for (const FAssetData& AD : Assets)
	{
		const FString LowPath = AD.GetSoftObjectPath().ToString().ToLower();
		const FSoftObjectPath SoftPath = AD.GetSoftObjectPath();
		for (const FString& Root : SkinRoots)
		{
			if (LowPath.StartsWith(Root))
			{
				FString Key = Root;
				if (Key.EndsWith(TEXT("/")))
				{
					Key.LeftChopInline(1);
				}
				if (!SkinFolderToSkelPath.Contains(Key))
				{
					SkinFolderToSkelPath.Add(Key, SoftPath);
				}
				break;
			}
		}
	}
	UE_LOG(LogJakBridge, Log, TEXT("[Skins] Indexed %d character skin SkeletalMesh roots"), SkinFolderToSkelPath.Num());
}

USkeletalMesh* AJakBridgeWorldManager::ResolveSkinOverrideMesh(EJakGameId Game, const FString& NormKey)
{
	ScanCharacterSkinAssets();
	const int32 GameIdx = FMath::Clamp(static_cast<int32>(Game) - 1, 0, 3);
	const int32 SkinIdx = FMath::Clamp(CharacterSkinIdx[GameIdx], 0, GetCharacterSkinCount(Game) - 1);
	const int32 DaxIdx = FMath::Clamp(DaxterSkinIdx[GameIdx], 0, GetDaxterSkinCount(Game) - 1);

	const FString KeyLow = NormKey.ToLower();
	const TCHAR* TargetRoot = nullptr;
	// Priority override: swap Jak to horned Dark Jak model whenever Dark Eco form is active
	if (Game == ActiveGameId && CurrentEcoForm == 1)
	{
		if (Game == EJakGameId::Jak1 && KeyLow == TEXT("eichar"))
		{
			TargetRoot = TEXT("/game/characters/skins/jak1_darkjakhighres");
		}
		else if (Game == EJakGameId::Jak2 && (KeyLow == TEXT("jakb") || KeyLow == TEXT("jak-highres")))
		{
			TargetRoot = TEXT("/game/characters/skins/jak2_darkjakhighres");
		}
		else if (Game == EJakGameId::Jak3 && (KeyLow == TEXT("jakb-c") || KeyLow == TEXT("jakc-highres")))
		{
			TargetRoot = TEXT("/game/characters/skins/jak3_darkjakhighres");
		}
	}
	if (!TargetRoot)
	switch (Game)
	{
		case EJakGameId::Jak1:
			if (KeyLow == TEXT("eichar") && SkinIdx > 0)
			{
				if (SkinIdx == 1) TargetRoot = TEXT("/game/characters/skins/jak1_jakonehighres");
				else if (SkinIdx == 2) TargetRoot = TEXT("/game/characters/authenticjak");
			}
			else if (KeyLow == TEXT("sidekick") && DaxIdx > 0)
			{
				if (DaxIdx == 1) TargetRoot = TEXT("/game/characters/skins/jak1_daxterjakxpants");
				else if (DaxIdx == 2) TargetRoot = TEXT("/game/characters/authenticdaxter");
			}
			else if (KeyLow == TEXT("racer") && ZoomerSkinIdx > 0)
			{
				static const TCHAR* kZoomerRoots[8] = {
					nullptr,
					TEXT("/game/vehicles/zoomerskins/jak2_bikea"),
					TEXT("/game/vehicles/zoomerskins/jak2_bikeb"),
					TEXT("/game/vehicles/zoomerskins/jak2_bikec"),
					TEXT("/game/vehicles/zoomerskins/jak2_crimsonbike"),
					TEXT("/game/vehicles/zoomerskins/jak2_racebikea"),
					TEXT("/game/vehicles/zoomerskins/jak2_racebikeb"),
					TEXT("/game/vehicles/zoomerskins/jak2_racebikec"),
				};
				TargetRoot = kZoomerRoots[FMath::Clamp(ZoomerSkinIdx, 0, 7)];
			}
			break;
		case EJakGameId::Jak2:
			if ((KeyLow == TEXT("jakb") || KeyLow == TEXT("jak-highres")) && SkinIdx > 0)
			{
				if (SkinIdx == 1) TargetRoot = TEXT("/game/characters/skins/jak2_prisonhighres");
				else if (SkinIdx == 2) TargetRoot = TEXT("/game/characters/skins/jak2_jakonehighres");
				else if (SkinIdx == 3) TargetRoot = TEXT("/game/characters/skins/jak2_authentic_jakb");
			}
			else if ((KeyLow == TEXT("daxter") || KeyLow == TEXT("daxter-highres")) && DaxIdx > 0)
			{
				if (DaxIdx == 1) TargetRoot = TEXT("/game/characters/skins/jak2_daxterjakxpants");
				else if (DaxIdx == 2) TargetRoot = TEXT("/game/characters/skins/jak2_authentic_daxter");
			}
			break;
		case EJakGameId::Jak3:
			if ((KeyLow == TEXT("jakb-c") || KeyLow == TEXT("jakc-highres")) && SkinIdx > 0)
			{
				if (SkinIdx == 1) TargetRoot = TEXT("/game/jak3/mercactors/jakb-normal");
				else if (SkinIdx == 2) TargetRoot = TEXT("/game/characters/skins/jak3_jakonehighres");
				else if (SkinIdx == 3) TargetRoot = TEXT("/game/characters/skins/jak3_authentic_jakb_c");
			}
			else if ((KeyLow == TEXT("daxter") || KeyLow == TEXT("daxter-highres")) && DaxIdx > 0)
			{
				if (DaxIdx == 1) TargetRoot = TEXT("/game/characters/skins/jak3_daxterjakxpants");
				else if (DaxIdx == 2) TargetRoot = TEXT("/game/characters/skins/jak3_authentic_daxter");
			}
			break;
		case EJakGameId::JakX:
			if ((KeyLow == TEXT("jakd") || KeyLow == TEXT("jakd-hr-cred")) && SkinIdx > 0)
			{
				if (SkinIdx == 1) TargetRoot = TEXT("/game/characters/skins/jakx_jak1onjakd");
				else if (SkinIdx == 2) TargetRoot = TEXT("/game/characters/skins/jakx_jak2onjakd");
				else if (SkinIdx == 3) TargetRoot = TEXT("/game/characters/skins/jakx_jak3onjakd");
				else if (SkinIdx == 4) TargetRoot = TEXT("/game/characters/skins/jakx_authentic_jakd");
			}
			else if ((KeyLow == TEXT("daxter") || KeyLow == TEXT("daxter-highres")) && DaxIdx > 0)
			{
				if (DaxIdx == 1) TargetRoot = TEXT("/game/characters/skins/jakx_daxterclassichighres");
				else if (DaxIdx == 2) TargetRoot = TEXT("/game/characters/skins/jakx_authentic_daxter");
			}
			else if ((KeyLow == TEXT("dax-driver") || KeyLow == TEXT("dax-hr-cred")) && DaxIdx > 0)
			{
				if (DaxIdx == 1) TargetRoot = TEXT("/game/characters/skins/jakx_daxdriverclassichighres");
				else if (DaxIdx == 2) TargetRoot = TEXT("/game/characters/skins/jakx_authentic_dax_driver");
			}
			break;
		default:
			break;
	}
	if (!TargetRoot)
	{
		return nullptr;
	}

	const FString RootKey(TargetRoot);
	if (TObjectPtr<USkeletalMesh>* Cached = SkinOverrideSkelCache.Find(RootKey))
	{
		return Cached->Get();
	}
	if (const FSoftObjectPath* FoundPath = SkinFolderToSkelPath.Find(RootKey))
	{
		if (USkeletalMesh* Loaded = Cast<USkeletalMesh>(FoundPath->TryLoad()))
		{
			SkinOverrideSkelCache.Add(RootKey, Loaded);
#if WITH_EDITOR
			if (FTextureCompilingManager::Get().GetNumRemainingTextures() > 0)
			{
				FTextureCompilingManager::Get().FinishAllCompilation();
			}
#endif
			UE_LOG(LogJakBridge, Log, TEXT("[Skins] Loaded override SkeletalMesh '%s' -> %s"), *RootKey, *FoundPath->ToString());
			return Loaded;
		}
	}
	UE_LOG(LogJakBridge, Warning, TEXT("[Skins] Override SkeletalMesh NOT found for root '%s' (game=%d key=%s skin=%d)"),
		TargetRoot, static_cast<int32>(Game), *NormKey, SkinIdx);
	return nullptr;
}

static bool IsSwappableCharacterKey(EJakGameId Game, const FString& NormKey)
{
	switch (Game)
	{
		case EJakGameId::Jak1:
			return NormKey == TEXT("eichar") || NormKey == TEXT("sidekick") || NormKey == TEXT("racer");
		case EJakGameId::Jak2:
			return NormKey == TEXT("jakb") || NormKey == TEXT("jak-highres") || NormKey == TEXT("daxter") || NormKey == TEXT("daxter-highres");
		case EJakGameId::Jak3:
			return NormKey == TEXT("jakb-c") || NormKey == TEXT("jakc-highres") || NormKey == TEXT("daxter") || NormKey == TEXT("daxter-highres");
		case EJakGameId::JakX:
			return NormKey == TEXT("jakd") || NormKey == TEXT("jakd-hr-cred") ||
				NormKey == TEXT("daxter") || NormKey == TEXT("daxter-highres") ||
				NormKey == TEXT("dax-driver") || NormKey == TEXT("dax-hr-cred");
		default:
			return false;
	}
}

void AJakBridgeWorldManager::ApplyCharacterSkinToActiveAndPooledActors(EJakGameId Game)
{
	const int32 GameIdx = FMath::Clamp(static_cast<int32>(Game) - 1, 0, 3);
	const int32 SkinIdx = FMath::Clamp(CharacterSkinIdx[GameIdx], 0, GetCharacterSkinCount(Game) - 1);
	auto SwapActorMap = [&](const TMap<uint32, TObjectPtr<AJakBridgeActorVisual>>& ActorMap, bool bUseGamePoolPaths)
	{
		int32 SwappedCount = 0;
		for (const auto& Pair : ActorMap)
		{
			AJakBridgeActorVisual* Visual = Pair.Value.Get();
			if (!Visual)
			{
				continue;
			}
			const FString NormKey = NormalizeModelKey(Visual->GetModelName());
			if (!IsSwappableCharacterKey(Game, NormKey))
			{
				continue;
			}
			USkeletalMesh* TargetSkel = ResolveSkinOverrideMesh(Game, NormKey);
			if (!TargetSkel)
			{
				const TMap<FString, FSoftObjectPath>& PoolSkelPaths = bUseGamePoolPaths
					? LobbyGameCaches[GameIdx].SkelMeshPaths
					: SkelMeshPaths;
				if (const FSoftObjectPath* DefaultPath = PoolSkelPaths.Find(NormKey))
				{
					TargetSkel = Cast<USkeletalMesh>(DefaultPath->TryLoad());
				}
			}
			if (!TargetSkel && Game == ActiveGameId)
			{
				UStaticMesh* DummyStat = nullptr;
				ResolveModelMeshes(NormKey, TargetSkel, DummyStat);
			}
			if (TargetSkel)
			{
				Visual->ConfigureModel(Visual->GetModelName(), TargetSkel, nullptr);
				if (Game == EJakGameId::Jak1 && NormKey == TEXT("racer"))
				{
					Visual->SetZoomerSkinIndex(ZoomerSkinIdx);
				}
				SwappedCount++;
				UE_LOG(LogJakBridge, Log, TEXT("[Skins] Swapped actor '%s' (game=%d skin=%d '%s') -> %s"),
					*Visual->GetModelName(), static_cast<int32>(Game), SkinIdx,
					*GetCharacterSkinLabel(Game, SkinIdx), *TargetSkel->GetPathName());
			}
		}
		return SwappedCount;
	};

	if (Game == ActiveGameId)
	{
		SwapActorMap(ActiveActors, false);
	}
	SwapActorMap(LobbyGameCaches[GameIdx].ActorPool, true);
}

void AJakBridgeWorldManager::SetCharacterSkinForGame(EJakGameId Game, int32 SkinIdx)
{
	if (Game == EJakGameId::None)
	{
		return;
	}
	const int32 GameIdx = FMath::Clamp(static_cast<int32>(Game) - 1, 0, 3);
	const int32 Clamped = FMath::Clamp(SkinIdx, 0, GetCharacterSkinCount(Game) - 1);
	if (CharacterSkinIdx[GameIdx] == Clamped)
	{
		return;
	}
	CharacterSkinIdx[GameIdx] = Clamped;
	if (Game == ActiveGameId)
	{
		bUseAuthenticCharacters = (Clamped == GetCharacterSkinCount(Game) - 1);
		bUserAuthenticCharsPref = bUseAuthenticCharacters;
	}
	UE_LOG(LogJakBridge, Log, TEXT("[Skins] SetCharacterSkinForGame(game=%d, skin=%d '%s')"),
		static_cast<int32>(Game), Clamped, *GetCharacterSkinLabel(Game, Clamped));
	ApplyCharacterSkinToActiveAndPooledActors(Game);
}

int32 AJakBridgeWorldManager::GetCharacterSkinForGame(EJakGameId Game) const
{
	const int32 GameIdx = FMath::Clamp(static_cast<int32>(Game) - 1, 0, 3);
	return FMath::Clamp(CharacterSkinIdx[GameIdx], 0, GetCharacterSkinCount(Game) - 1);
}

void AJakBridgeWorldManager::SetDaxterSkinForGame(EJakGameId Game, int32 SkinIdx)
{
	if (Game == EJakGameId::None)
	{
		return;
	}
	const int32 GameIdx = FMath::Clamp(static_cast<int32>(Game) - 1, 0, 3);
	const int32 Clamped = FMath::Clamp(SkinIdx, 0, GetDaxterSkinCount(Game) - 1);
	if (DaxterSkinIdx[GameIdx] == Clamped)
	{
		return;
	}
	DaxterSkinIdx[GameIdx] = Clamped;
	UE_LOG(LogJakBridge, Log, TEXT("[Skins] SetDaxterSkinForGame(game=%d, skin=%d '%s')"),
		static_cast<int32>(Game), Clamped, *GetDaxterSkinLabel(Game, Clamped));
	ApplyCharacterSkinToActiveAndPooledActors(Game);
}

int32 AJakBridgeWorldManager::GetDaxterSkinForGame(EJakGameId Game) const
{
	const int32 GameIdx = FMath::Clamp(static_cast<int32>(Game) - 1, 0, 3);
	return FMath::Clamp(DaxterSkinIdx[GameIdx], 0, GetDaxterSkinCount(Game) - 1);
}

int32 AJakBridgeWorldManager::GetZoomerSkinCount()
{
	return 8;
}

FString AJakBridgeWorldManager::GetZoomerSkinLabel(int32 SkinIdx)
{
	switch (FMath::Clamp(SkinIdx, 0, 7))
	{
		case 0: return TEXT("Classic Jak 1 Zoomer");
		case 1: return TEXT("Jak II Civilian (Bike A)");
		case 2: return TEXT("Jak II Twin-Seat (Bike B)");
		case 3: return TEXT("Jak II Sport (Bike C)");
		case 4: return TEXT("Jak II Krimzon Guard");
		case 5: return TEXT("Jak II Class 3 Racer");
		case 6: return TEXT("Jak II Class 2 Racer");
		case 7: return TEXT("Jak II Class 1 Racer");
		default: return TEXT("Classic Jak 1 Zoomer");
	}
}

void AJakBridgeWorldManager::SetZoomerSkin(int32 SkinIdx)
{
	const int32 Clamped = FMath::Clamp(SkinIdx, 0, GetZoomerSkinCount() - 1);
	if (ZoomerSkinIdx == Clamped)
	{
		return;
	}
	ZoomerSkinIdx = Clamped;
	LastPreviewZoomerSkinConfigured = -1;
	UE_LOG(LogJakBridge, Log, TEXT("[Skins] SetZoomerSkin(%d '%s')"), Clamped, *GetZoomerSkinLabel(Clamped));
	ApplyCharacterSkinToActiveAndPooledActors(EJakGameId::Jak1);
}

void AJakBridgeWorldManager::SetLobbyStudioMode(bool bEnabled)
{
	if (bLobbyStudioMode == bEnabled)
	{
		return;
	}
	bLobbyStudioMode = bEnabled;
	if (!bLobbyStudioMode)
	{
		LobbyStudioEcoTestIdx = 0;
		LobbyStudioZoomerTestIdx = 0;
		LobbyStudioTimeOfDayIdx = 0;
		LastAppliedTodHour = -100.0f;
	}
	else
	{
		LastPreviewZoomerSkinConfigured = -1;
	}
	UE_LOG(LogJakBridge, Log, TEXT("[LobbyStudio] Mode=%d"), bLobbyStudioMode ? 1 : 0);
}

void AJakBridgeWorldManager::SetLobbyStudioEcoTest(int32 EcoTestIdx)
{
	LobbyStudioEcoTestIdx = FMath::Clamp(EcoTestIdx, 0, 6);
}

void AJakBridgeWorldManager::SetLobbyStudioZoomerTest(int32 ZoomerTestIdx)
{
	LobbyStudioZoomerTestIdx = FMath::Clamp(ZoomerTestIdx, 0, 6);
}

void AJakBridgeWorldManager::SetLobbyStudioTimeOfDay(int32 TodPresetIdx)
{
	LobbyStudioTimeOfDayIdx = FMath::Clamp(TodPresetIdx, 0, 4);
	LastAppliedTodHour = -100.0f;
}

void AJakBridgeWorldManager::SetUseHighResEyes(bool bEnable)
{
	bUseHighResEyes = bEnable;
	UE_LOG(LogJakBridge, Log, TEXT("[Skins] SetUseHighResEyes(%d)"), bUseHighResEyes ? 1 : 0);
}

void AJakBridgeWorldManager::SetUseAuthenticCharacters(bool bAuthentic)
{
	bUserAuthenticCharsPref = bAuthentic;
	ApplyAuthenticCharactersState(bAuthentic);
}

void AJakBridgeWorldManager::ApplyAuthenticCharactersState(bool bAuthentic)
{
	bUseAuthenticCharacters = bAuthentic;
	const int32 TargetSkin = bAuthentic ? (GetCharacterSkinCount(ActiveGameId) - 1) : 0;
	const int32 TargetDaxSkin = bAuthentic ? (GetDaxterSkinCount(ActiveGameId) - 1) : 0;
	const int32 GameIdx = FMath::Clamp(static_cast<int32>(ActiveGameId) - 1, 0, 3);
	CharacterSkinIdx[GameIdx] = TargetSkin;
	DaxterSkinIdx[GameIdx] = TargetDaxSkin;
	ApplyCharacterSkinToActiveAndPooledActors(ActiveGameId);
}

void AJakBridgeWorldManager::SetFoliageDensityMode(int32 Mode)
{
	FoliageDensityMode = FMath::Clamp(Mode, 0, 4);
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const bool bVisible = (FoliageDensityMode > 0);
	int32 GrassStart = 7500;
	int32 GrassEnd   = 13500;
	int32 FolStart   = 11500;
	int32 FolEnd     = 17500;
	switch (FoliageDensityMode)
	{
		case 1: GrassStart = 2400; GrassEnd = 4200;  FolStart = 5000;  FolEnd = 8500;  break; // Low
		case 2: GrassStart = 4500; GrassEnd = 7800;  FolStart = 8500;  FolEnd = 13500; break; // Normal
		case 3: GrassStart = 7500; GrassEnd = 13500; FolStart = 11500; FolEnd = 17500; break; // Lush (Default)
		case 4: GrassStart = 9800; GrassEnd = 16500; FolStart = 14000; FolEnd = 22000; break; // Ultra Lush
		default: break;
	}

	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Act = *It;
		if (!Act) continue;
		const FString Label = Act->GetActorNameOrLabel();
		const bool bIsGrass = Label.Contains(TEXT("_GrassHISM"));
		const bool bIsFol = Label.Contains(TEXT("_FoliageBoostHISM"));
		if (!bIsGrass && !bIsFol)
		{
			continue;
		}
		Act->SetActorHiddenInGame(!bVisible);
		TArray<UHierarchicalInstancedStaticMeshComponent*> Comps;
		Act->GetComponents<UHierarchicalInstancedStaticMeshComponent>(Comps);
		for (UHierarchicalInstancedStaticMeshComponent* HISM : Comps)
		{
			if (!HISM) continue;
			HISM->SetVisibility(bVisible, true);
			if (bIsGrass)
			{
				HISM->SetCullDistances(GrassStart, GrassEnd);
			}
			else
			{
				HISM->SetCullDistances(FolStart, FolEnd);
			}
			HISM->MarkRenderStateDirty();
		}
	}
}

void AJakBridgeWorldManager::SetVolumetricCloudsEnabled(bool bEnable)
{
	bVolumetricCloudsEnabled = bEnable;
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Act = *It;
		if (!Act) continue;
		const FString Lbl = Act->GetActorNameOrLabel();
		const FString Cls = Act->GetClass() ? Act->GetClass()->GetName() : TEXT("");
		if (Lbl.Contains(TEXT("VolumetricCloud")) || Cls.Contains(TEXT("VolumetricCloud")))
		{
			Act->SetActorHiddenInGame(!bEnable);
			TArray<UActorComponent*> Comps;
			Act->GetComponents(Comps);
			for (UActorComponent* C : Comps)
			{
				if (USceneComponent* SC = Cast<USceneComponent>(C))
				{
					SC->SetVisibility(bEnable, true);
				}
			}
		}
	}
}

void AJakBridgeWorldManager::SetPostProcessVisualOverrides(float InExposureBias, float InColorVibrance, float InBloomIntensity)
{
	bHasUserPostOverrides = true;
	UserExposureBias = InExposureBias;
	UserColorVibrance = InColorVibrance;
	UserBloomIntensity = InBloomIntensity;
	SetVisualGradePreset(VisualGradePreset);
}

void AJakBridgeWorldManager::SetVisualGradePreset(int32 PresetIdx)
{
	VisualGradePreset = FMath::Clamp(PresetIdx, 0, 3);
	APostProcessVolume* PPV = CachedPostProcess.Get();
	if (!PPV)
	{
		return;
	}
	float GradeSat = bHasUserPostOverrides ? UserColorVibrance : 1.08f;
	float GradeBloom = bHasUserPostOverrides ? UserBloomIntensity : 0.30f;
	float GradeExpDelta = 0.0f;
	FLinearColor Tint(1.0f, 1.0f, 1.0f, 1.0f);

	switch (VisualGradePreset)
	{
		case 1: // Tropical Vibrant
			GradeSat = FMath::Max(GradeSat, 1.14f);
			GradeBloom = FMath::Max(GradeBloom, 0.34f);
			GradeExpDelta = 0.04f;
			Tint = FLinearColor(1.01f, 1.01f, 0.99f, 1.0f);
			break;
		case 2: // Golden Sunset
			GradeSat = FMath::Max(GradeSat, 1.20f);
			GradeBloom = FMath::Max(GradeBloom, 0.48f);
			GradeExpDelta = 0.08f;
			Tint = FLinearColor(1.04f, 0.95f, 0.86f, 1.0f);
			break;
		case 3: // Crisp Classic HD
			GradeSat = 1.04f;
			GradeBloom = 0.24f;
			break;
		default: // Auto Biome
			break;
	}

	PPV->Settings.bOverride_AutoExposureBias = true;
	PPV->Settings.AutoExposureBias = (bHasUserPostOverrides ? UserExposureBias : BiomeExpBias) + GradeExpDelta;
	PPV->Settings.bOverride_ColorSaturation = true;
	PPV->Settings.ColorSaturation = FVector4(GradeSat, GradeSat, GradeSat, 1.0);
	PPV->Settings.bOverride_BloomIntensity = true;
	PPV->Settings.BloomIntensity = GradeBloom;
	PPV->Settings.bOverride_SceneColorTint = (VisualGradePreset != 0);
	PPV->Settings.SceneColorTint = Tint;
}

static void GatherHubHorizonNeighbors(EJakGameId GameId, const FString& PrimaryLvl, TArray<FString>& OutNeighbors)
{
	if (GameId == EJakGameId::Jak2)
	{
		if (PrimaryLvl == TEXT("prison") || PrimaryLvl == TEXT("forexita") || PrimaryLvl == TEXT("forexitb"))
		{
			OutNeighbors = { TEXT("prison"), TEXT("forexita"), TEXT("forexitb") };
		}
		else if (PrimaryLvl.StartsWith(TEXT("cty")))
		{
			OutNeighbors = { TEXT("ctywide"), TEXT("ctyport"), TEXT("ctysluma"), TEXT("ctyslumb"), TEXT("ctyslumc"),
			                 TEXT("ctymarka"), TEXT("ctymarkb"), TEXT("ctygena"), TEXT("ctygenb"),
			                 TEXT("ctyinda"), TEXT("ctyindb"), TEXT("ctyasha"), TEXT("ctyfarma"), TEXT("ctyfarmb"), TEXT("ctypal") };
		}
		else if (PrimaryLvl.StartsWith(TEXT("forest")))
		{
			OutNeighbors = { TEXT("forest"), TEXT("forestb") };
		}
		else if (PrimaryLvl.StartsWith(TEXT("sew")))
		{
			OutNeighbors = { TEXT("sewer"), TEXT("sewerb"), TEXT("sewesc") };
		}
		else if (PrimaryLvl.StartsWith(TEXT("atoll")))
		{
			OutNeighbors = { TEXT("atoll"), TEXT("atollext") };
		}
		return;
	}
	if (GameId == EJakGameId::Jak3)
	{
		// NEVER prefetch waspala over wascitya/waswide: Spargus Palace floor sits at Z=+24m directly overhead!
		if (PrimaryLvl == TEXT("wascitya") || PrimaryLvl == TEXT("wascityb") || PrimaryLvl == TEXT("waswide") ||
		    PrimaryLvl == TEXT("wasall") || PrimaryLvl == TEXT("wasdoors") || PrimaryLvl == TEXT("wasstada") || PrimaryLvl == TEXT("wasstadb"))
		{
			OutNeighbors = { TEXT("wascitya"), TEXT("wascityb"), TEXT("waswide"), TEXT("wasall"), TEXT("wasdoors") };
		}
		else if (PrimaryLvl == TEXT("waspala") || PrimaryLvl == TEXT("waspalb"))
		{
			OutNeighbors = { TEXT("waspala"), TEXT("waspalb"), TEXT("wascityb"), TEXT("waswide") };
		}
		else if (PrimaryLvl.StartsWith(TEXT("desert")) || PrimaryLvl == TEXT("oasis"))
		{
			OutNeighbors = { TEXT("deserta"), TEXT("desertb"), TEXT("desertc"), TEXT("desertd"), TEXT("deserte"), TEXT("oasis") };
		}
		else if (PrimaryLvl.StartsWith(TEXT("cty")))
		{
			OutNeighbors = { TEXT("ctywide"), TEXT("ctyport"), TEXT("ctysluma"), TEXT("ctyslumb"),
			                 TEXT("ctygenb"), TEXT("ctyinda"), TEXT("ctyindb"), TEXT("ctypal") };
		}
		else if (PrimaryLvl.StartsWith(TEXT("forest")))
		{
			OutNeighbors = { TEXT("foresta"), TEXT("forestb") };
		}
		return;
	}
	if (GameId == EJakGameId::JakX)
	{
		return;
	}
	if (PrimaryLvl == TEXT("village1"))
	{
		OutNeighbors = { TEXT("beach"), TEXT("jungle"), TEXT("misty"), TEXT("firecanyon"), TEXT("training") };
	}
	else if (PrimaryLvl == TEXT("beach"))
	{
		OutNeighbors = { TEXT("village1"), TEXT("jungle"), TEXT("misty") };
	}
	else if (PrimaryLvl == TEXT("jungle"))
	{
		OutNeighbors = { TEXT("village1"), TEXT("beach"), TEXT("jungleb") };
	}
	else if (PrimaryLvl == TEXT("training"))
	{
		OutNeighbors = { TEXT("village1"), TEXT("beach") };
	}
	else if (PrimaryLvl == TEXT("misty"))
	{
		OutNeighbors = { TEXT("village1"), TEXT("beach") };
	}
	else if (PrimaryLvl == TEXT("firecanyon"))
	{
		OutNeighbors = { TEXT("village1"), TEXT("village2") };
	}
	else if (PrimaryLvl == TEXT("village2"))
	{
		OutNeighbors = { TEXT("firecanyon"), TEXT("sunken"), TEXT("rolling"), TEXT("swamp"), TEXT("ogre") };
	}
	else if (PrimaryLvl == TEXT("rolling") || PrimaryLvl == TEXT("swamp") || PrimaryLvl == TEXT("sunken"))
	{
		OutNeighbors = { TEXT("village2") };
	}
	else if (PrimaryLvl == TEXT("ogre"))
	{
		OutNeighbors = { TEXT("village2") };
	}
	else if (PrimaryLvl == TEXT("village3"))
	{
		OutNeighbors = { TEXT("snow"), TEXT("lavatube"), TEXT("maincave"), TEXT("darkcave"), TEXT("robocave") };
	}
	else if (PrimaryLvl == TEXT("snow"))
	{
		OutNeighbors = { TEXT("village3") };
	}
	else if (PrimaryLvl == TEXT("lavatube"))
	{
		OutNeighbors = { TEXT("village3"), TEXT("citadel") };
	}
	else if (PrimaryLvl == TEXT("citadel") || PrimaryLvl == TEXT("finalboss"))
	{
		OutNeighbors = { TEXT("lavatube"), TEXT("citadel"), TEXT("finalboss") };
	}
}

static bool IsInvisibleCollisionName(const FString& InName)
{
	const FString L = InName.ToLower();
	return L.Contains(TEXT("col-driving")) || L.Contains(TEXT("col_driving")) ||
		L.Contains(TEXT("col-regular")) || L.Contains(TEXT("col_regular")) ||
		L.Contains(TEXT("common-transparent")) || L.Contains(TEXT("common_transparent")) ||
		L.Contains(TEXT("coli-stand-frame")) || L.Contains(TEXT("coli_stand_frame")) ||
		L.Contains(TEXT("anim-slot-")) || L.Contains(TEXT("anim_slot_")) ||
		L.Contains(TEXT("kras-sign-h1")) || L.Contains(TEXT("kras_sign_h1")) ||
		L.Contains(TEXT("kras-sign-h2")) || L.Contains(TEXT("kras_sign_h2")) ||
		L.Contains(TEXT("kras-sign-h3")) || L.Contains(TEXT("kras_sign_h3"));
}

static void HideInvisibleCollisionMeshesInLevel(ULevel* LoadedLevel, const FString& LevelKey)
{
	if (!LoadedLevel)
	{
		return;
	}
	int32 HiddenCount = 0;
	for (AActor* Act : LoadedLevel->Actors)
	{
		AStaticMeshActor* SMA = Cast<AStaticMeshActor>(Act);
		if (!SMA)
		{
			continue;
		}
		UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent();
		if (!SMC)
		{
			continue;
		}
		bool bShouldHide = IsInvisibleCollisionName(SMA->GetName()) || IsInvisibleCollisionName(SMA->GetActorNameOrLabel());
		if (!bShouldHide)
		{
			if (UStaticMesh* SM = SMC->GetStaticMesh())
			{
				bShouldHide = IsInvisibleCollisionName(SM->GetName());
			}
		}
		if (!bShouldHide)
		{
			const int32 NumMats = SMC->GetNumMaterials();
			int32 CheckedMats = 0;
			int32 ColMats = 0;
			for (int32 i = 0; i < NumMats; ++i)
			{
				if (UMaterialInterface* Mat = SMC->GetMaterial(i))
				{
					++CheckedMats;
					if (IsInvisibleCollisionName(Mat->GetName()))
					{
						++ColMats;
					}
				}
			}
			if (CheckedMats > 0 && ColMats == CheckedMats)
			{
				bShouldHide = true;
			}
		}
		if (bShouldHide)
		{
			SMA->SetActorHiddenInGame(true);
			SMA->SetActorEnableCollision(false);
			SMC->SetVisibility(false, true);
			SMC->SetCastShadow(false);
			++HiddenCount;
		}
	}
	if (HiddenCount > 0)
	{
		UE_LOG(LogJakBridge, Log, TEXT("Hid %d invisible collision mesh(es) in L_%s"), HiddenCount, *LevelKey);
	}
}

void AJakBridgeWorldManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (LobbyMusicAudioComp)
	{
		LobbyMusicAudioComp->Stop();
		LobbyMusicAudioComp->SetSound(nullptr);
		LobbyMusicAudioComp = nullptr;
	}
	LobbyMusicWave = nullptr;
	LobbyMusicActiveGame = EJakGameId::None;
	LobbyMusicByteOffset = 0;
	LobbyMusicFadeAlpha = 0.0f;
	Super::EndPlay(EndPlayReason);
}

void AJakBridgeWorldManager::HideOrShowCachedSublevel(ULevelStreamingDynamic* Stream, bool bVisible)
{
	if (!Stream)
	{
		return;
	}
	if (bVisible)
	{
		Stream->SetShouldBeLoaded(true);
		Stream->SetShouldBeVisible(true);
	}
	else
	{
		Stream->SetShouldBeVisible(false);
	}
}

void AJakBridgeWorldManager::PreloadOtherLobbySublevels(UWorld* World, EJakGameId CurrentGame)
{
	if (!World || bLobbyPreloadScheduled)
	{
		return;
	}
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	if (!Bridge)
	{
		return;
	}
	bLobbyPreloadScheduled = true;

	for (int32 idx = 0; idx < 4; ++idx)
	{
		const EJakGameId CandGame = static_cast<EJakGameId>(idx + 1);
		if (CandGame == CurrentGame || !Bridge->IsGameReady(CandGame))
		{
			continue;
		}
		const FString PkgName = UJakBridgeSubsystem::GetLobbyCheckPackagePath(CandGame);
		if (!FPackageName::DoesPackageExist(PkgName))
		{
			continue;
		}
		const FString ShortLvl = (CandGame == EJakGameId::Jak2)
			? TEXT("ctyport")
			: ((CandGame == EJakGameId::Jak3)
				? TEXT("wascitya")
				: ((CandGame == EJakGameId::JakX) ? TEXT("menu2") : TEXT("village1")));
		FLobbyGameCache& Cache = LobbyGameCaches[idx];
		if (!Cache.Sublevels.Contains(ShortLvl))
		{
			bool bOutSuccess = false;
			ULevelStreamingDynamic* Stream = ULevelStreamingDynamic::LoadLevelInstance(
				World, PkgName, FVector::ZeroVector, FRotator::ZeroRotator, bOutSuccess);
			if (bOutSuccess && Stream)
			{
				Stream->bShouldBlockOnLoad = false;
				Stream->SetShouldBeLoaded(true);
				Stream->SetShouldBeVisible(false);
				Cache.Sublevels.Add(ShortLvl, Stream);
				Cache.SublevelPostProcessed.Add(ShortLvl, false);
				UE_LOG(LogJakBridge, Log, TEXT("[LobbyPreload] Queued async preload for %s (%s)"), *PkgName, *ShortLvl);
			}
		}
	}
}

void AJakBridgeWorldManager::UpdateLobbyMusic(UJakBridgeSubsystem* Bridge, float DeltaTime)
{
	if (!Bridge || !Bridge->IsAmbientLauncherMode() || !Bridge->IsUsingIsolatedLobbyScene())
	{
		if (LobbyMusicAudioComp && LobbyMusicAudioComp->IsPlaying())
		{
			LobbyMusicAudioComp->Stop();
		}
		LobbyMusicActiveGame = EJakGameId::None;
		LobbyMusicFadeAlpha = 0.0f;
		return;
	}

	const EJakGameId DesiredGame = Bridge->GetActiveGameId();
	TSharedPtr<FJakLobbyMusicData> Music = Bridge->GetLobbyMusicData(DesiredGame);
	if (!Music.IsValid() || !Music->IsValid())
	{
		if (LobbyMusicAudioComp && LobbyMusicAudioComp->IsPlaying())
		{
			LobbyMusicAudioComp->Stop();
		}
		LobbyMusicActiveGame = DesiredGame;
		LobbyMusicFadeAlpha = 0.0f;
		return;
	}

	if (DesiredGame != LobbyMusicActiveGame || !LobbyMusicAudioComp || !LobbyMusicWave)
	{
		if (!LobbyMusicAudioComp)
		{
			LobbyMusicAudioComp = NewObject<UAudioComponent>(this, TEXT("JakLobbyMusicAudio"));
			if (LobbyMusicAudioComp)
			{
				LobbyMusicAudioComp->bAutoActivate = false;
				LobbyMusicAudioComp->bIsUISound = true;
				LobbyMusicAudioComp->bAllowSpatialization = false;
				LobbyMusicAudioComp->RegisterComponent();
			}
		}

		const bool bFormatChanged = (!LobbyMusicWave) ||
			(static_cast<uint32>(LobbyMusicWave->GetSampleRateForCurrentPlatform()) != Music->SampleRate) ||
			(LobbyMusicWave->NumChannels != Music->NumChannels);

		if (bFormatChanged)
		{
			if (LobbyMusicAudioComp)
			{
				LobbyMusicAudioComp->Stop();
			}
			LobbyMusicWave = NewObject<USoundWaveProcedural>(this);
			if (LobbyMusicWave)
			{
				LobbyMusicWave->SetSampleRate(Music->SampleRate);
				LobbyMusicWave->NumChannels = Music->NumChannels;
				LobbyMusicWave->Duration = INDEFINITELY_LOOPING_DURATION;
				LobbyMusicWave->SoundGroup = SOUNDGROUP_Music;
				LobbyMusicWave->bLooping = false;
				LobbyMusicWave->bProcedural = true;
			}
		}
		else
		{
			LobbyMusicWave->ResetAudio();
		}

		LobbyMusicActiveGame = DesiredGame;
		LobbyMusicByteOffset = 0;
		LobbyMusicFadeAlpha = 0.0f;

		if (LobbyMusicAudioComp && LobbyMusicWave)
		{
			LobbyMusicAudioComp->SetSound(LobbyMusicWave);
			LobbyMusicAudioComp->SetVolumeMultiplier(0.0f);
		}
		UE_LOG(LogJakBridge, Log, TEXT("[LobbyMusic] Playing looping track for %s (%u Hz, %u ch, %.2f MB)"),
			*UJakBridgeSubsystem::GetGameCliName(DesiredGame), Music->SampleRate, Music->NumChannels,
			Music->PcmBytes.Num() / (1024.0 * 1024.0));
	}

	if (!LobbyMusicWave || !LobbyMusicAudioComp)
	{
		return;
	}

	// Keep ~2.0 seconds of PCM queued ahead, wrapping seamlessly at EOF
	const int32 BytesPerFrame = static_cast<int32>(Music->NumChannels) * 2;
	const int32 TargetQueuedBytes = static_cast<int32>(Music->SampleRate) * BytesPerFrame * 2;
	const int32 TotalBytes = Music->PcmBytes.Num();
	if (TotalBytes >= BytesPerFrame)
	{
		while (LobbyMusicWave->GetAvailableAudioByteCount() < TargetQueuedBytes)
		{
			int32 Remaining = TotalBytes - LobbyMusicByteOffset;
			if (Remaining < BytesPerFrame)
			{
				LobbyMusicByteOffset = 0;
				Remaining = TotalBytes;
			}
			const int32 ChunkBytes = FMath::Min(Remaining, static_cast<int32>(Music->SampleRate) * BytesPerFrame / 2);
			const int32 AlignedChunk = (ChunkBytes / BytesPerFrame) * BytesPerFrame;
			if (AlignedChunk <= 0)
			{
				break;
			}
			LobbyMusicWave->QueueAudio(Music->PcmBytes.GetData() + LobbyMusicByteOffset, AlignedChunk);
			LobbyMusicByteOffset = (LobbyMusicByteOffset + AlignedChunk) % TotalBytes;
		}
	}

	if (!LobbyMusicAudioComp->IsPlaying())
	{
		LobbyMusicAudioComp->Play();
	}

	// Smooth 0.35s fade-in on game switch
	LobbyMusicFadeAlpha = FMath::Min(1.0f, LobbyMusicFadeAlpha + FMath::Max(DeltaTime, 0.0f) / 0.35f);
	LobbyMusicAudioComp->SetVolumeMultiplier(LobbyMusicFadeAlpha * 0.72f);
}

void AJakBridgeWorldManager::SyncStreamingLevels(const JakBridgeFrameSlot& Frame)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	const bool bLobbyMode = (Bridge && Bridge->IsAmbientLauncherMode());

	if (bLobbyMode)
	{
		const int32 ActiveIdx = FMath::Clamp(static_cast<int32>(ActiveGameId) - 1, 0, 3);
		FLobbyGameCache& ActiveCache = LobbyGameCaches[ActiveIdx];
		TArray<FString> ActiveOrder;
		FString PrimaryLvl;
		const uint8 Cnt = FMath::Min(Frame.world.active_level_count, static_cast<uint8>(JAK_BRIDGE_MAX_LEVELS));
		for (uint8 i = 0; i < Cnt; ++i)
		{
			FString Lvl = UTF8_TO_TCHAR(Frame.world.active_levels[i]);
			Lvl = Lvl.ToLower().TrimStartAndEnd();
			Lvl.ReplaceInline(TEXT("-vis"), TEXT(""));
			if (ActiveGameId == EJakGameId::Jak3 && Lvl == TEXT("dst"))
			{
				Lvl = TEXT("desert");
			}
			if (Lvl.IsEmpty() || Lvl == TEXT("none") || Lvl == TEXT("#f") || Lvl == TEXT("title"))
			{
				continue;
			}
			if (PrimaryLvl.IsEmpty())
			{
				PrimaryLvl = Lvl;
			}
			ActiveOrder.AddUnique(Lvl);
		}
		ActivePrimaryLevels = ActiveOrder;

		// Only show the active game's isolated lobby sublevels; keep other games loaded but hidden!
		bool bNeedFlush = false;
		for (const FString& Lvl : ActiveOrder)
		{
			TObjectPtr<ULevelStreamingDynamic>* Existing = ActiveCache.Sublevels.Find(Lvl);
			ULevelStreamingDynamic* Stream = Existing ? Existing->Get() : nullptr;
			if (!Stream)
			{
				const FString PkgName = (ActiveGameId == EJakGameId::Jak2)
					? FString::Printf(TEXT("/Game/Jak2/Maps/Levels/L_%s"), *Lvl)
					: ((ActiveGameId == EJakGameId::Jak3)
						? FString::Printf(TEXT("/Game/Jak3/Maps/Levels/L_%s"), *Lvl)
						: ((ActiveGameId == EJakGameId::JakX)
							? FString::Printf(TEXT("/Game/JakX/Maps/Levels/L_%s"), *Lvl)
							: FString::Printf(TEXT("/Game/Maps/Levels/L_%s"), *Lvl)));
				if (FPackageName::DoesPackageExist(PkgName))
				{
					bool bOutSuccess = false;
					Stream = ULevelStreamingDynamic::LoadLevelInstance(
						World, PkgName, FVector::ZeroVector, FRotator::ZeroRotator, bOutSuccess);
					if (bOutSuccess && Stream)
					{
						Stream->bShouldBlockOnLoad = true;
						ActiveCache.Sublevels.Add(Lvl, Stream);
						ActiveCache.SublevelPostProcessed.Add(Lvl, false);
						bNeedFlush = true;
						UE_LOG(LogJakBridge, Log, TEXT("[LobbyStream] Loaded sublevel: %s"), *PkgName);
					}
				}
			}
			if (Stream)
			{
				if (!Stream->IsLevelLoaded())
				{
					Stream->bShouldBlockOnLoad = true;
					bNeedFlush = true;
				}
				if (!Stream->GetShouldBeVisibleFlag() || !Stream->IsLevelVisible())
				{
					HideOrShowCachedSublevel(Stream, true);
					if (!Stream->IsLevelVisible())
					{
						bNeedFlush = true;
					}
				}
				StreamedLevels.Add(Lvl, Stream);
			}
		}

		// Hide other games' cached lobby sublevels without unloading them
		for (int32 g = 0; g < 4; ++g)
		{
			if (g == ActiveIdx)
			{
				continue;
			}
			for (const auto& Pair : LobbyGameCaches[g].Sublevels)
			{
				if (Pair.Value && (Pair.Value->GetShouldBeVisibleFlag() || Pair.Value->IsLevelVisible()))
				{
					HideOrShowCachedSublevel(Pair.Value.Get(), false);
				}
			}
		}

		if (bNeedFlush)
		{
			World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
#if WITH_EDITOR
			if (FTextureCompilingManager::Get().GetNumRemainingTextures() > 0)
			{
				FTextureCompilingManager::Get().FinishAllCompilation();
			}
#endif
		}

		for (const auto& Pair : ActiveCache.Sublevels)
		{
			ULevelStreamingDynamic* Stream = Pair.Value.Get();
			if (Stream && Stream->IsLevelVisible() && !ActiveCache.SublevelPostProcessed.FindRef(Pair.Key))
			{
				ActiveCache.SublevelPostProcessed.Add(Pair.Key, true);
#if WITH_EDITOR
				if (FTextureCompilingManager::Get().GetNumRemainingTextures() > 0)
				{
					FTextureCompilingManager::Get().FinishAllCompilation();
				}
#endif
				UE_LOG(LogJakBridge, Log, TEXT("[LobbyStream] Sublevel visible: L_%s (game=%d)"), *Pair.Key, ActiveIdx + 1);
				if (ActiveGameId == EJakGameId::JakX)
				{
					HideInvisibleCollisionMeshesInLevel(Stream->GetLoadedLevel(), Pair.Key);
					LastSkyRecaptureHour = -100.0f;
				}
				SetFoliageDensityMode(FoliageDensityMode);
			}
		}

		if (!PrimaryLvl.IsEmpty())
		{
			LastPrimaryStreamLevel = PrimaryLvl;
		}
		if (!bLobbyPreloadScheduled && AreActiveSublevelsVisible())
		{
			PreloadOtherLobbySublevels(World, ActiveGameId);
		}
		return;
	}

	const bool bHadNoneYet = StreamedLevels.IsEmpty();
	bool bNeedFlush = false;
	FString PrimaryLvl;
	TArray<FString> ActiveOrder;
	const uint8 Cnt = FMath::Min(Frame.world.active_level_count, static_cast<uint8>(JAK_BRIDGE_MAX_LEVELS));
	for (uint8 i = 0; i < Cnt; ++i)
	{
		FString Lvl = UTF8_TO_TCHAR(Frame.world.active_levels[i]);
		Lvl = Lvl.ToLower().TrimStartAndEnd();
		Lvl.ReplaceInline(TEXT("-vis"), TEXT(""));
		if (ActiveGameId == EJakGameId::Jak3 && Lvl == TEXT("dst"))
		{
			Lvl = TEXT("desert");
		}
		if (Lvl.IsEmpty() || Lvl == TEXT("none") || Lvl == TEXT("#f") || Lvl == TEXT("title"))
		{
			continue;
		}
		if (PrimaryLvl.IsEmpty())
		{
			PrimaryLvl = Lvl;
		}
		ActiveOrder.AddUnique(Lvl);
		LevelLastSeenFrame.Add(Lvl, Frame.frame_seq);
	}
	ActivePrimaryLevels = ActiveOrder;

	TArray<FString> HorizonNeighbors;
	if (!PrimaryLvl.IsEmpty())
	{
		GatherHubHorizonNeighbors(ActiveGameId, PrimaryLvl, HorizonNeighbors);
	}
	for (const FString& Nbr : HorizonNeighbors)
	{
		LevelLastSeenFrame.Add(Nbr, Frame.frame_seq);
	}

	const bool bPrimarySwitched = (!PrimaryLvl.IsEmpty() && PrimaryLvl != LastPrimaryStreamLevel);
	const bool bHubJump = bPrimarySwitched && !LastPrimaryStreamLevel.IsEmpty() &&
		!ActiveOrder.Contains(LastPrimaryStreamLevel) && !HorizonNeighbors.Contains(LastPrimaryStreamLevel);
	auto RequestSublevel = [&](const FString& Lvl, bool bBlockingEligible)
	{
		const bool bIsPrimary = (Lvl == PrimaryLvl);
		if (!StreamedLevels.Contains(Lvl))
		{
			const FString PkgName = (ActiveGameId == EJakGameId::Jak2)
				? FString::Printf(TEXT("/Game/Jak2/Maps/Levels/L_%s"), *Lvl)
				: ((ActiveGameId == EJakGameId::Jak3)
					? FString::Printf(TEXT("/Game/Jak3/Maps/Levels/L_%s"), *Lvl)
					: ((ActiveGameId == EJakGameId::JakX)
						? FString::Printf(TEXT("/Game/JakX/Maps/Levels/L_%s"), *Lvl)
						: FString::Printf(TEXT("/Game/Maps/Levels/L_%s"), *Lvl)));
			if (FPackageName::DoesPackageExist(PkgName))
			{
				bool bOutSuccess = false;
				ULevelStreamingDynamic* Stream = ULevelStreamingDynamic::LoadLevelInstance(
					World, PkgName, FVector::ZeroVector, FRotator::ZeroRotator, bOutSuccess);
				if (bOutSuccess && Stream)
				{
					if (bBlockingEligible && (bHadNoneYet || bIsPrimary || bPrimarySwitched || Frame.camera.pmode_alp < 0.85f))
					{
						Stream->bShouldBlockOnLoad = true;
						bNeedFlush = true;
					}
					StreamedLevels.Add(Lvl, Stream);
					LevelFoliageApplied.Add(Lvl, false);
					UE_LOG(LogJakBridge, Log, TEXT("Streaming in sublevel: %s (blocking=%d)"), *PkgName, bBlockingEligible ? 1 : 0);
				}
			}
		}
		else if (bBlockingEligible && bPrimarySwitched && bIsPrimary)
		{
			if (TObjectPtr<ULevelStreamingDynamic>* Existing = StreamedLevels.Find(Lvl))
			{
				if ((*Existing) && !(*Existing)->IsLevelVisible())
				{
					(*Existing)->bShouldBlockOnLoad = true;
					bNeedFlush = true;
				}
			}
		}
	};

	for (const FString& Lvl : ActiveOrder)
	{
		RequestSublevel(Lvl, true);
	}
	for (const FString& Nbr : HorizonNeighbors)
	{
		if (!ActiveOrder.Contains(Nbr))
		{
			RequestSublevel(Nbr, false);
		}
	}

	if (!PrimaryLvl.IsEmpty())
	{
		LastPrimaryStreamLevel = PrimaryLvl;
	}

	if (bNeedFlush)
	{
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
#if WITH_EDITOR
		if (FTextureCompilingManager::Get().GetNumRemainingTextures() > 0)
		{
			FTextureCompilingManager::Get().FinishAllCompilation();
		}
#endif
	}

	// Re-apply foliage density setting and ensure async textures finish DDC compilation once a newly streamed sublevel becomes visible
	for (const auto& Pair : StreamedLevels)
	{
		ULevelStreamingDynamic* Stream = Pair.Value.Get();
		if (Stream && Stream->IsLevelVisible() && !LevelFoliageApplied.FindRef(Pair.Key))
		{
			LevelFoliageApplied.Add(Pair.Key, true);
#if WITH_EDITOR
			if (FTextureCompilingManager::Get().GetNumRemainingTextures() > 0)
			{
				FTextureCompilingManager::Get().FinishAllCompilation();
			}
#endif
			UE_LOG(LogJakBridge, Log, TEXT("Sublevel visible: L_%s"), *Pair.Key);
			if (ActiveGameId == EJakGameId::JakX)
			{
				HideInvisibleCollisionMeshesInLevel(Stream->GetLoadedLevel(), Pair.Key);
				LastSkyRecaptureHour = -100.0f;
			}
			SetFoliageDensityMode(FoliageDensityMode);
		}
	}

	// Unload levels no longer active or in hub horizon immediately on hub warp, or after 600 frames (~10s)
	TArray<FString> ToUnload;
	for (const auto& Pair : StreamedLevels)
	{
		const bool bKeep = ActiveOrder.Contains(Pair.Key) || HorizonNeighbors.Contains(Pair.Key);
		if (bHubJump && !bKeep)
		{
			ToUnload.Add(Pair.Key);
		}
		else
		{
			const uint64 LastSeen = LevelLastSeenFrame.FindRef(Pair.Key);
			if (Frame.frame_seq > LastSeen + 600)
			{
				ToUnload.Add(Pair.Key);
			}
		}
	}
	for (const FString& Key : ToUnload)
	{
		if (TObjectPtr<ULevelStreamingDynamic> Removed = StreamedLevels.FindAndRemoveChecked(Key))
		{
			Removed->SetIsRequestingUnloadAndRemoval(true);
			LevelFoliageApplied.Remove(Key);
			UE_LOG(LogJakBridge, Log, TEXT("Unloading inactive sublevel: L_%s"), *Key);
		}
	}
	if (bHubJump && !ToUnload.IsEmpty())
	{
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
	}
}

bool AJakBridgeWorldManager::AreActiveSublevelsVisible() const
{
	if (ActivePrimaryLevels.IsEmpty())
	{
		return false;
	}
	for (const FString& Req : ActivePrimaryLevels)
	{
		const TObjectPtr<ULevelStreamingDynamic>* Found = StreamedLevels.Find(Req);
		if (!Found || !(*Found) || !(*Found)->IsLevelVisible())
		{
			return false;
		}
	}
	return true;
}

bool AJakBridgeWorldManager::IsLevelStreamedAndVisible(const FString& LevelName) const
{
	UWorld* World = GetWorld();
	if (World && World->GetMapName().Contains(TEXT("L_Sandover_Hybrid")))
	{
		return true;
	}
	FString Norm = LevelName.ToLower().TrimStartAndEnd();
	Norm.ReplaceInline(TEXT("-vis"), TEXT(""));
	if (const TObjectPtr<ULevelStreamingDynamic>* Found = StreamedLevels.Find(Norm))
	{
		return (*Found) && (*Found)->IsLevelVisible();
	}
	return false;
}

void AJakBridgeWorldManager::UpdateBiomeAtmosphere(const JakBridgeFrameSlot& Frame)
{
	FString Primary = (ActiveGameId == EJakGameId::Jak2)
		? TEXT("prison")
		: ((ActiveGameId == EJakGameId::Jak3)
			? TEXT("wascitya")
			: ((ActiveGameId == EJakGameId::JakX) ? TEXT("menu2") : TEXT("village1")));
	TArray<FString> ActiveLvls = ActivePrimaryLevels;
	const uint8 Cnt = FMath::Min(Frame.world.active_level_count, static_cast<uint8>(JAK_BRIDGE_MAX_LEVELS));
	for (uint8 i = 0; i < Cnt; ++i)
	{
		FString Lvl = UTF8_TO_TCHAR(Frame.world.active_levels[i]);
		Lvl = Lvl.ToLower().TrimStartAndEnd();
		Lvl.ReplaceInline(TEXT("-vis"), TEXT(""));
		if (ActiveGameId == EJakGameId::Jak3 && Lvl == TEXT("dst"))
		{
			Lvl = TEXT("desert");
		}
		if (Lvl.IsEmpty() || Lvl == TEXT("none") || Lvl == TEXT("#f"))
		{
			continue;
		}
		ActiveLvls.AddUnique(Lvl);
	}
	if (ActiveLvls.Num() > 0)
	{
		Primary = ActiveLvls[0];
	}

	auto HasAnyLevel = [&ActiveLvls](std::initializer_list<const TCHAR*> Names) -> bool
	{
		for (const TCHAR* Name : Names)
		{
			if (ActiveLvls.Contains(Name))
			{
				return true;
			}
		}
		return false;
	};

	bool bHasCoastalLevel = false;
	double OceanZ = -10.0;
	if (ActiveGameId == EJakGameId::Jak1)
	{
		bHasCoastalLevel = HasAnyLevel({
			TEXT("training"), TEXT("village1"), TEXT("beach"),
			TEXT("jungle"), TEXT("misty"), TEXT("village2")
		});
		OceanZ = -10.0;
	}
	else if (ActiveGameId == EJakGameId::Jak2)
	{
		bHasCoastalLevel = HasAnyLevel({
			TEXT("ctyport"), TEXT("ctypal"), TEXT("ctygena"), TEXT("ctygenb"), TEXT("ctygenc"),
			TEXT("ctyslumc"), TEXT("atoll"), TEXT("atollext"), TEXT("forest"), TEXT("forestb"),
			TEXT("village1"), TEXT("ruins"), TEXT("strip"), TEXT("mountain"),
			TEXT("casboss"), TEXT("palcab"), TEXT("palboss"), TEXT("palroof")
		});
		OceanZ = -10.0;
	}
	else if (ActiveGameId == EJakGameId::Jak3)
	{
		const bool bHasWascityOrDesertOcean = HasAnyLevel({
			TEXT("wascityb"), TEXT("waspala"), TEXT("desert"), TEXT("deserta"), TEXT("desertb"),
			TEXT("desertc"), TEXT("desertd"), TEXT("deserte"), TEXT("desertf"), TEXT("desertg"),
			TEXT("deserth"), TEXT("oasis"), TEXT("wasintro"), TEXT("templex"), TEXT("hanga")
		});
		const bool bHasCityOcean = HasAnyLevel({
			TEXT("ctyport"), TEXT("ctygenb"), TEXT("ctyslumb"), TEXT("ctyslumc"), TEXT("slumbset"),
			TEXT("ltowcity"), TEXT("lcitysml"), TEXT("intpfall"), TEXT("lfaccity"), TEXT("lfacctyb")
		});
		if (bHasWascityOrDesertOcean)
		{
			bHasCoastalLevel = true;
			OceanZ = 890.0; // +8.90m matching OpenGOAL *ocean-map-wascity*/*ocean-map-desert* (+9.00m without shoreline Z-fight)
			if (ActivePrimaryLevels.Contains(TEXT("wascitya")) &&
				!ActivePrimaryLevels.Contains(TEXT("wascityb")) &&
				!ActivePrimaryLevels.Contains(TEXT("desert")))
			{
				bHasCoastalLevel = false;
			}
		}
		else if (bHasCityOcean)
		{
			bHasCoastalLevel = true;
			OceanZ = -10.0;
		}
	}

	if (AActor* Ocean = CachedOceanActor.Get())
	{
		Ocean->SetActorHiddenInGame(!bHasCoastalLevel);
		if (bHasCoastalLevel)
		{
			// Track active camera XY so sailing (fishermans-boat clone-anim) never leaves the ocean grid behind
			const FVector CamUE = FJakCoordMath::GoalPosToUE(Frame.camera.pos);
			const double SnapX = FMath::GridSnap(static_cast<double>(CamUE.X), 10000.0);
			const double SnapY = FMath::GridSnap(static_cast<double>(CamUE.Y), 10000.0);
			Ocean->SetActorLocation(FVector(SnapX, SnapY, OceanZ));
		}
	}

	if (Primary == CurrentPrimaryBiome)
	{
		return;
	}
	CurrentPrimaryBiome = Primary;

	float SunInt = 7.2f;
	FLinearColor SunCol(1.0f, 0.94f, 0.82f);
	float SkyInt = 1.65f;
	float FogDen = 0.00078f;
	float FogFalloff = 0.14f;
	float FogStartDist = 4800.0f;
	FLinearColor FogCol(0.54f, 0.74f, 0.94f);
	FLinearColor DirInscatterCol(1.0f, 0.88f, 0.66f);
	float ExpBias = 0.20f;

	if (Primary == TEXT("maincave") || Primary == TEXT("darkcave") || Primary == TEXT("robocave") || Primary == TEXT("jungleb"))
	{
		SunInt = 1.6f; SunCol = FLinearColor(0.72f, 0.82f, 1.0f); SkyInt = 1.10f;
		FogDen = 0.0028f; FogFalloff = 0.22f; FogStartDist = 800.0f;
		FogCol = FLinearColor(0.05f, 0.09f, 0.16f); DirInscatterCol = FLinearColor(0.15f, 0.25f, 0.40f);
		ExpBias = 0.65f;
	}
	else if (Primary == TEXT("sunken") || Primary == TEXT("sunkenb"))
	{
		SunInt = 2.2f; SunCol = FLinearColor(0.45f, 0.88f, 1.0f); SkyInt = 1.15f;
		FogDen = 0.0032f; FogFalloff = 0.22f; FogStartDist = 600.0f;
		FogCol = FLinearColor(0.02f, 0.22f, 0.34f); DirInscatterCol = FLinearColor(0.18f, 0.62f, 0.75f);
		ExpBias = 0.45f;
	}
	else if (Primary == TEXT("jungle"))
	{
		SunInt = 6.8f; SunCol = FLinearColor(0.94f, 1.0f, 0.84f); SkyInt = 1.70f;
		FogDen = 0.00105f; FogFalloff = 0.16f; FogStartDist = 2600.0f;
		FogCol = FLinearColor(0.32f, 0.58f, 0.44f); DirInscatterCol = FLinearColor(0.88f, 1.0f, 0.72f);
		ExpBias = 0.24f;
	}
	else if (Primary == TEXT("beach"))
	{
		SunInt = 7.6f; SunCol = FLinearColor(1.0f, 0.96f, 0.86f); SkyInt = 1.72f;
		FogDen = 0.00068f; FogFalloff = 0.12f; FogStartDist = 5200.0f;
		FogCol = FLinearColor(0.48f, 0.78f, 0.98f); DirInscatterCol = FLinearColor(1.0f, 0.92f, 0.74f);
		ExpBias = 0.20f;
	}
	else if (Primary == TEXT("firecanyon") || Primary == TEXT("lavatube") || Primary == TEXT("village3"))
	{
		SunInt = 4.6f; SunCol = FLinearColor(1.0f, 0.74f, 0.46f); SkyInt = 1.28f;
		FogDen = 0.00145f; FogFalloff = 0.17f; FogStartDist = 2100.0f;
		FogCol = FLinearColor(0.46f, 0.19f, 0.09f); DirInscatterCol = FLinearColor(1.0f, 0.58f, 0.24f);
		ExpBias = 0.26f;
	}
	else if (Primary == TEXT("snow"))
	{
		SunInt = 6.0f; SunCol = FLinearColor(0.92f, 0.96f, 1.0f); SkyInt = 1.55f;
		FogDen = 0.00072f; FogFalloff = 0.14f; FogStartDist = 3200.0f;
		FogCol = FLinearColor(0.68f, 0.82f, 0.98f); DirInscatterCol = FLinearColor(0.94f, 0.97f, 1.0f);
		ExpBias = 0.18f;
	}
	else if (Primary == TEXT("misty"))
	{
		SunInt = 3.6f; SunCol = FLinearColor(0.84f, 0.80f, 0.92f); SkyInt = 1.26f;
		FogDen = 0.00185f; FogFalloff = 0.19f; FogStartDist = 1500.0f;
		FogCol = FLinearColor(0.22f, 0.20f, 0.30f); DirInscatterCol = FLinearColor(0.70f, 0.64f, 0.86f);
		ExpBias = 0.34f;
	}
	else if (Primary == TEXT("swamp"))
	{
		SunInt = 3.5f; SunCol = FLinearColor(0.80f, 0.86f, 0.74f); SkyInt = 1.25f;
		FogDen = 0.0020f; FogFalloff = 0.20f; FogStartDist = 1400.0f;
		FogCol = FLinearColor(0.18f, 0.24f, 0.16f); DirInscatterCol = FLinearColor(0.60f, 0.72f, 0.52f);
		ExpBias = 0.35f;
	}
	else if (Primary == TEXT("citadel") || Primary == TEXT("finalboss"))
	{
		SunInt = 4.8f; SunCol = FLinearColor(0.95f, 0.86f, 1.0f); SkyInt = 1.30f;
		FogDen = 0.0010f; FogFalloff = 0.18f; FogStartDist = 2200.0f;
		FogCol = FLinearColor(0.16f, 0.12f, 0.28f); DirInscatterCol = FLinearColor(0.75f, 0.52f, 0.95f);
		ExpBias = 0.30f;
	}
	else if (ActiveGameId == EJakGameId::Jak2)
	{
		if (Primary == TEXT("prison") || Primary.StartsWith(TEXT("forexit")) || Primary.StartsWith(TEXT("fordump")) ||
		    Primary.StartsWith(TEXT("strip")) || Primary.StartsWith(TEXT("drill")))
		{
			SunInt = 5.4f; SunCol = FLinearColor(0.96f, 0.84f, 0.72f); SkyInt = 1.45f;
			FogDen = 0.00095f; FogFalloff = 0.16f; FogStartDist = 2400.0f;
			FogCol = FLinearColor(0.84f, 0.48f, 0.30f); DirInscatterCol = FLinearColor(1.00f, 0.58f, 0.22f);
			ExpBias = 0.35f;
		}
		else if (Primary.StartsWith(TEXT("forest")) || Primary.StartsWith(TEXT("mountain")) || Primary.StartsWith(TEXT("ruins")))
		{
			SunInt = 6.6f; SunCol = FLinearColor(0.95f, 1.0f, 0.86f); SkyInt = 1.65f;
			FogDen = 0.00088f; FogFalloff = 0.15f; FogStartDist = 2800.0f;
			FogCol = FLinearColor(0.38f, 0.62f, 0.46f); DirInscatterCol = FLinearColor(0.76f, 1.00f, 0.58f);
			ExpBias = 0.24f;
		}
		else if (Primary == TEXT("ctyport") || Primary.StartsWith(TEXT("atoll")))
		{
			SunInt = 7.0f; SunCol = FLinearColor(1.0f, 0.95f, 0.86f); SkyInt = 1.68f;
			FogDen = 0.00068f; FogFalloff = 0.14f; FogStartDist = 4200.0f;
			FogCol = FLinearColor(0.36f, 0.56f, 0.78f); DirInscatterCol = FLinearColor(0.86f, 0.94f, 1.00f);
			ExpBias = 0.20f;
		}
		else if (Primary.StartsWith(TEXT("sew")) || Primary.StartsWith(TEXT("tomb")) || Primary.StartsWith(TEXT("under")) ||
		         Primary.StartsWith(TEXT("nest")) || Primary.StartsWith(TEXT("dig")))
		{
			SunInt = 2.2f; SunCol = FLinearColor(0.68f, 0.88f, 0.74f); SkyInt = 1.15f;
			FogDen = 0.0022f; FogFalloff = 0.22f; FogStartDist = 900.0f;
			FogCol = FLinearColor(0.32f, 0.44f, 0.48f); DirInscatterCol = FLinearColor(0.55f, 0.92f, 0.75f);
			ExpBias = 0.45f;
		}
		else
		{
			SunInt = 6.4f; SunCol = FLinearColor(1.0f, 0.92f, 0.78f); SkyInt = 1.55f;
			FogDen = 0.00078f; FogFalloff = 0.15f; FogStartDist = 3400.0f;
			FogCol = FLinearColor(0.46f, 0.56f, 0.72f); DirInscatterCol = FLinearColor(0.86f, 0.90f, 1.00f);
			ExpBias = 0.24f;
		}
	}
	else if (ActiveGameId == EJakGameId::Jak3)
	{
		if (Primary.StartsWith(TEXT("desert")) || Primary.StartsWith(TEXT("des")) || Primary == TEXT("oasis"))
		{
			SunInt = 7.6f; SunCol = FLinearColor(1.0f, 0.94f, 0.78f); SkyInt = 1.70f;
			FogDen = 0.00052f; FogFalloff = 0.13f; FogStartDist = 4600.0f;
			FogCol = FLinearColor(0.78f, 0.62f, 0.42f); DirInscatterCol = FLinearColor(1.00f, 0.85f, 0.58f);
			ExpBias = 0.18f;
		}
		else if (Primary.StartsWith(TEXT("forest")))
		{
			SunInt = 6.8f; SunCol = FLinearColor(0.95f, 1.0f, 0.86f); SkyInt = 1.65f;
			FogDen = 0.00085f; FogFalloff = 0.15f; FogStartDist = 3000.0f;
			FogCol = FLinearColor(0.38f, 0.62f, 0.46f); DirInscatterCol = FLinearColor(0.76f, 1.00f, 0.58f);
			ExpBias = 0.22f;
		}
		else if (Primary.StartsWith(TEXT("sew")) || Primary.StartsWith(TEXT("precur")) || Primary.StartsWith(TEXT("comb")) ||
		         Primary.StartsWith(TEXT("mine")) || Primary.StartsWith(TEXT("temple")) || Primary.StartsWith(TEXT("nest")))
		{
			SunInt = 2.6f; SunCol = FLinearColor(0.72f, 0.92f, 0.86f); SkyInt = 1.20f;
			FogDen = 0.0018f; FogFalloff = 0.20f; FogStartDist = 1100.0f;
			FogCol = FLinearColor(0.32f, 0.44f, 0.48f); DirInscatterCol = FLinearColor(0.55f, 0.92f, 0.75f);
			ExpBias = 0.40f;
		}
		else if (Primary.StartsWith(TEXT("volcano")) || Primary.StartsWith(TEXT("fac")) || Primary.StartsWith(TEXT("mhcity")))
		{
			SunInt = 5.4f; SunCol = FLinearColor(1.0f, 0.78f, 0.54f); SkyInt = 1.38f;
			FogDen = 0.00115f; FogFalloff = 0.16f; FogStartDist = 2400.0f;
			FogCol = FLinearColor(0.84f, 0.48f, 0.30f); DirInscatterCol = FLinearColor(1.00f, 0.58f, 0.22f);
			ExpBias = 0.28f;
		}
		else
		{
			SunInt = 7.2f; SunCol = FLinearColor(1.0f, 0.95f, 0.84f); SkyInt = 1.65f;
			FogDen = 0.00058f; FogFalloff = 0.14f; FogStartDist = 4800.0f;
			FogCol = FLinearColor(0.72f, 0.68f, 0.56f); DirInscatterCol = FLinearColor(1.00f, 0.88f, 0.66f);
			ExpBias = 0.22f;
		}
	}
	else if (ActiveGameId == EJakGameId::JakX)
	{
		if (Primary.StartsWith(TEXT("snow")) || Primary.StartsWith(TEXT("snobowl")) || Primary.StartsWith(TEXT("ice")))
		{
			SunInt = 7.4f; SunCol = FLinearColor(0.94f, 0.97f, 1.0f); SkyInt = 2.15f;
			FogDen = 0.00052f; FogFalloff = 0.14f; FogStartDist = 4200.0f;
			FogCol = FLinearColor(0.72f, 0.82f, 0.96f); DirInscatterCol = FLinearColor(0.88f, 0.94f, 1.00f);
			ExpBias = 0.55f;
		}
		else if (Primary.StartsWith(TEXT("des")) || Primary.StartsWith(TEXT("spargus")) || Primary.StartsWith(TEXT("canyon")))
		{
			SunInt = 8.0f; SunCol = FLinearColor(1.0f, 0.91f, 0.76f); SkyInt = 2.00f;
			FogDen = 0.00048f; FogFalloff = 0.13f; FogStartDist = 4600.0f;
			FogCol = FLinearColor(0.82f, 0.64f, 0.42f); DirInscatterCol = FLinearColor(1.00f, 0.84f, 0.56f);
			ExpBias = 0.48f;
		}
		else
		{
			// Kras City / Garage / Neon combat circuits (lifted to compensate for dark PS2 COLOR_0 vertex colors)
			SunInt = 6.8f; SunCol = FLinearColor(1.0f, 0.90f, 0.80f); SkyInt = 2.10f;
			FogDen = 0.00055f; FogFalloff = 0.15f; FogStartDist = 3800.0f;
			FogCol = FLinearColor(0.46f, 0.50f, 0.62f); DirInscatterCol = FLinearColor(1.00f, 0.64f, 0.44f);
			ExpBias = 0.68f;
		}
	}

	BiomeSunInt = SunInt;
	BiomeSunCol = SunCol;
	BiomeSkyInt = SkyInt;
	BiomeFogDen = FogDen;
	BiomeFogCol = FogCol;
	BiomeDirInscatterCol = DirInscatterCol;
	BiomeExpBias = ExpBias;
	LastAppliedTodHour = -100.0f;
	LastSkyRecaptureHour = -100.0f;

	if (AExponentialHeightFog* Fog = CachedHeightFog.Get())
	{
		if (UExponentialHeightFogComponent* FC = Fog->GetComponent())
		{
			FC->SetFogDensity(FogDen);
			FC->SetFogHeightFalloff(FogFalloff);
			FC->SetStartDistance(FogStartDist);
			FC->SetFogInscatteringColor(FogCol);
			FC->SetDirectionalInscatteringColor(DirInscatterCol);
		}
	}
	if (ActiveGameId == EJakGameId::JakX)
	{
		UE_LOG(LogJakBridge, Log, TEXT("[Biome] Switched atmosphere for primary level '%s' (Ocean=%d, ToD=%.2f)"), *Primary, bHasCoastalLevel ? 1 : 0, Frame.world.time_of_day);
	}
	else
	{
		UE_LOG(LogJakBridge, Log, TEXT("[Biome] Switched atmosphere for primary level '%s' (Ocean=%d)"), *Primary, bHasCoastalLevel ? 1 : 0);
	}
}

void AJakBridgeWorldManager::UpdateSunFromTimeOfDay(float TimeOfDayHours)
{
	if (!CachedSunLight.IsValid())
	{
		return;
	}
	UDirectionalLightComponent* LightComp = Cast<UDirectionalLightComponent>(CachedSunLight->GetLightComponent());
	if (!LightComp)
	{
		return;
	}

	// OpenGOAL ToD is 0..24 hours. Smoothly transition between Dawn, Daylight, Golden Sunset, and Starry Moonlit Night.
	const float Hour = FMath::Fmod(FMath::Max(0.0f, TimeOfDayHours), 24.0f);
	if (FMath::Abs(Hour - LastAppliedTodHour) < 0.01f)
	{
		return;
	}
	LastAppliedTodHour = Hour;

	// Daylight weight: 0.0 during full night (20:15..05:00), 1.0 during day (07:15..17:45)
	float DayW = 0.0f;
	if (Hour >= 7.25f && Hour <= 17.75f)
	{
		DayW = 1.0f;
	}
	else if (Hour > 5.0f && Hour < 7.25f)
	{
		DayW = FMath::SmoothStep(5.0f, 7.25f, Hour);
	}
	else if (Hour > 17.75f && Hour < 20.25f)
	{
		DayW = 1.0f - FMath::SmoothStep(17.75f, 20.25f, Hour);
	}

	// Golden Dawn / Dusk weight peaking around 06:00 and 19:00
	float GoldenW = 0.0f;
	if (Hour >= 5.25f && Hour <= 8.0f)
	{
		GoldenW = FMath::Sin(FMath::Clamp((Hour - 5.25f) / 2.75f, 0.0f, 1.0f) * PI);
	}
	else if (Hour >= 17.0f && Hour <= 19.75f)
	{
		GoldenW = FMath::Sin(FMath::Clamp((Hour - 17.0f) / 2.75f, 0.0f, 1.0f) * PI);
	}

	// Jak X: never let the sun drop below the horizon into a pitch-black sky void or crush
	// the dark PS2 vertex colors into muddy darkness (keep Jak 1–3 behavior unchanged).
	const bool bIsJakX = (ActiveGameId == EJakGameId::JakX);
	const float EffDayW = bIsJakX ? FMath::Max(DayW, 0.52f) : DayW;
	const float EffGoldenW = bIsJakX ? FMath::Max(GoldenW, (1.0f - DayW) * 0.65f) : GoldenW;

	// Cross horizon cleanly: at night SunPitch goes positive (+18 deg) so SkyAtmosphere renders dark night sky!
	const float DayArcFrac = FMath::Clamp((Hour - 5.5f) / 14.0f, 0.0f, 1.0f);
	const float HighDayPitch = -(20.0f + FMath::Sin(DayArcFrac * PI) * 38.0f);
	const float SunPitch = bIsJakX
		? FMath::Lerp(-10.0f, HighDayPitch, EffDayW)
		: FMath::Lerp(18.0f, HighDayPitch, DayW);
	const float SunYaw = (Hour / 24.0f) * 360.0f - 135.0f;
	CachedSunLight->SetActorRotation(FRotator(SunPitch, SunYaw, 0.0f));

	const FLinearColor DuskCol(1.0f, 0.56f, 0.28f);
	const FLinearColor DayWarmCol = FMath::Lerp(BiomeSunCol, DuskCol, EffGoldenW * 0.72f);
	LightComp->SetIntensity(BiomeSunInt * EffDayW);
	LightComp->SetLightColor(DayWarmCol);

	const float NightW = 1.0f - DayW;
	if (ADirectionalLight* Moon = CachedMoonLight.Get())
	{
		if (UDirectionalLightComponent* MC = Cast<UDirectionalLightComponent>(Moon->GetLightComponent()))
		{
			MC->SetIntensity((bIsJakX ? 1.60f : 1.45f) * NightW);
			Moon->SetActorRotation(FRotator(-42.0f, SunYaw + 170.0f, 0.0f));
		}
	}

	if (ASkyLight* Sky = CachedSkyLight.Get())
	{
		if (USkyLightComponent* SLC = Sky->GetLightComponent())
		{
			const float TargetSkyInt = bIsJakX
				? FMath::Lerp(FMath::Max(1.20f, BiomeSkyInt * 0.62f), BiomeSkyInt, EffDayW)
				: FMath::Lerp(FMath::Max(0.26f, BiomeSkyInt * 0.22f), BiomeSkyInt, DayW);
			SLC->SetIntensity(TargetSkyInt);
			if (FMath::Abs(Hour - LastSkyRecaptureHour) > 0.35f)
			{
				LastSkyRecaptureHour = Hour;
				SLC->RecaptureSky();
			}
		}
	}

	if (AExponentialHeightFog* Fog = CachedHeightFog.Get())
	{
		if (UExponentialHeightFogComponent* FC = Fog->GetComponent())
		{
			const FLinearColor NightFog(0.015f, 0.028f, 0.075f);
			const FLinearColor NightDir(0.10f, 0.18f, 0.42f);
			FLinearColor OutFog = FMath::Lerp(NightFog, FMath::Lerp(BiomeFogCol, FLinearColor(0.86f, 0.54f, 0.36f), EffGoldenW * 0.55f), EffDayW);
			FLinearColor OutDir = FMath::Lerp(NightDir, FMath::Lerp(BiomeDirInscatterCol, DuskCol, EffGoldenW * 0.65f), EffDayW);
			FC->SetFogInscatteringColor(OutFog);
			FC->SetDirectionalInscatteringColor(OutDir);
		}
	}

	if (APostProcessVolume* PPV = CachedPostProcess.Get())
	{
		PPV->Settings.bOverride_AutoExposureBias = true;
		const float UserDelta = bHasUserPostOverrides ? (UserExposureBias - 0.25f) : 0.0f;
		const float TargetExp = (bIsJakX
			? FMath::Lerp(BiomeExpBias - 0.05f, BiomeExpBias, EffDayW)
			: FMath::Lerp(BiomeExpBias - 0.35f, BiomeExpBias, DayW)) + UserDelta;
		PPV->Settings.AutoExposureBias = TargetExp;
		if (VisualGradePreset != 0)
		{
			SetVisualGradePreset(VisualGradePreset);
			PPV->Settings.AutoExposureBias = TargetExp;
		}
		else if (bHasUserPostOverrides)
		{
			PPV->Settings.bOverride_ColorSaturation = true;
			PPV->Settings.ColorSaturation = FVector4(UserColorVibrance, UserColorVibrance, UserColorVibrance, 1.0);
			PPV->Settings.bOverride_BloomIntensity = true;
			PPV->Settings.BloomIntensity = UserBloomIntensity;
		}
	}
}

void AJakBridgeWorldManager::UpdateEcoSprites(const JakBridgeFrameSlot& Frame)
{
	if (SpriteAdditiveISM)
	{
		SpriteAdditiveISM->ClearInstances();
	}
	if (SpriteAlphaISM)
	{
		SpriteAlphaISM->ClearInstances();
	}
	const uint32 Count = FMath::Min(Frame.sprite_count, JAK_BRIDGE_MAX_SPRITES);
	if (Count > 0)
	{
		const FVector CamLoc = FJakCoordMath::GoalPosToUE(Frame.camera.pos);
		for (uint32 i = 0; i < Count; ++i)
		{
			const JakBridgeSprite& Sp = Frame.sprites[i];
			if (Sp.rgba[3] < 2)
			{
				continue;
			}
			const FVector Pos = FJakCoordMath::GoalPosToUE(Sp.pos);
			const FVector Delta = CamLoc - Pos;
			const float DistSq = Delta.SizeSquared();
			if (DistSq < (65.0f * 65.0f))
			{
				continue;
			}

			FQuat RotQ = FQuat::Identity;
			if (Sp.is_3d != 0)
			{
				const float qx = Sp.quat[0];
				const float qy = Sp.quat[1];
				const float qz = Sp.quat[2];
				const float qw = FMath::Sqrt(FMath::Max(0.0f, 1.0f - (qx * qx + qy * qy + qz * qz)));
				FQuat Qog(qx, qy, qz, qw);
				Qog.Normalize();
				const FVector RightOG = Qog.RotateVector(FVector(1.0f, 0.0f, 0.0f));
				const FVector UpOG = Qog.RotateVector(FVector(0.0f, 0.0f, 1.0f));
				const FVector RightUE(RightOG.X, RightOG.Z, RightOG.Y);
				const FVector FwdUE(UpOG.X, UpOG.Z, UpOG.Y);
				RotQ = FRotationMatrix::MakeFromXY(RightUE, FwdUE).ToQuat();
			}
			else
			{
				const FVector ToCam = Delta / FMath::Sqrt(FMath::Max(DistSq, 1.0f));
				const FVector UpHint = (FMath::Abs(ToCam.Z) > 0.96f) ? FVector::ForwardVector : FVector::UpVector;
				const FQuat FaceQ = FRotationMatrix::MakeFromZY(ToCam, UpHint).ToQuat();
				const FQuat SpinQ(ToCam, Sp.rot_rad);
				RotQ = SpinQ * FaceQ;
			}

			const float RawSx = FMath::Max(Sp.pos[3] / 4096.0f, 0.08f);
			const float RawSy = FMath::Max(Sp.size_y / 4096.0f, 0.08f);
			const bool bSoftPuffAdditive =
				(Sp.is_3d == 0 && Sp.blend_mode == 0 && Sp.tex_id <= 2); // bigpuff, bigpuff-half, bigpuff2 (e.g. Zoomer/Flut trans-pad beams)
			const float MaxScale = (Sp.is_3d != 0 || bSoftPuffAdditive) ? 12.0f : 3.8f;
			const float ShrinkFactor = (Sp.is_3d != 0) ? 1.0f : (bSoftPuffAdditive ? 0.85f : 0.72f);
			const float RawMax = FMath::Max(RawSx, RawSy);
			const float ClampRatio = (RawMax > MaxScale) ? (MaxScale / RawMax) : 1.0f;
			const float Sx = FMath::Max(RawSx * ClampRatio, 0.08f) * ShrinkFactor;
			const float Sy = FMath::Max(RawSy * ClampRatio, 0.08f) * ShrinkFactor;
			FVector RenderPos = Pos;
			// Honor OpenGOAL (:rot-x 4) / cdata[4..7] left-edge pivot (pins U=0 apex of flare rays to Pos)
			if (Sp.is_3d == 0 && (Sp.sprite_flags & 4u) != 0)
			{
				RenderPos += RotQ.RotateVector(FVector(50.0f * Sx, 0.0f, 0.0f));
			}
			const FTransform Xf(RotQ, RenderPos, FVector(Sx, Sy, 1.0f));

			UInstancedStaticMeshComponent* TargetISM = (Sp.blend_mode != 0 && SpriteAlphaISM)
				? SpriteAlphaISM.Get()
				: SpriteAdditiveISM.Get();
			if (!TargetISM)
			{
				continue;
			}
			// Never allow unmapped alpha sprites to fall back to bigpuff cell 0 (phantom smoke)
			if (Sp.tex_id >= 48 && Sp.blend_mode != 0)
			{
				continue;
			}
			const int32 Idx = TargetISM->AddInstance(Xf, true);
			const float CellIdx = (Sp.tex_id < 48)
				? static_cast<float>(Sp.tex_id)
				: 20.0f; // hotdot soft circular glow (never flare=17 triangle cone!)
			float R = FMath::Clamp(static_cast<float>(Sp.rgba[0]) / 128.0f, 0.0f, 1.35f);
			float G = FMath::Clamp(static_cast<float>(Sp.rgba[1]) / 128.0f, 0.0f, 1.35f);
			float B = FMath::Clamp(static_cast<float>(Sp.rgba[2]) / 128.0f, 0.0f, 1.35f);
			if (Sp.blend_mode != 0)
			{
				R = FMath::Clamp(FMath::Max(R * 1.35f, 0.18f), 0.18f, 1.35f);
				G = FMath::Clamp(FMath::Max(G * 1.35f, 0.18f), 0.18f, 1.35f);
				B = FMath::Clamp(FMath::Max(B * 1.35f, 0.18f), 0.18f, 1.35f);
			}
			const float A = FMath::Clamp(static_cast<float>(Sp.rgba[3]) / 128.0f, 0.0f, 1.0f) *
				((Sp.blend_mode == 0) ? 0.65f : 0.34f);

			TargetISM->SetCustomDataValue(Idx, 0, R, false);
			TargetISM->SetCustomDataValue(Idx, 1, G, false);
			TargetISM->SetCustomDataValue(Idx, 2, B, false);
			TargetISM->SetCustomDataValue(Idx, 3, A, false);
			TargetISM->SetCustomDataValue(Idx, 4, CellIdx, false);
		}
	}
	if (SpriteAdditiveISM)
	{
		SpriteAdditiveISM->MarkRenderStateDirty();
	}
	if (SpriteAlphaISM)
	{
		SpriteAlphaISM->MarkRenderStateDirty();
	}
}

void AJakBridgeWorldManager::SpawnAndTriggerZoomerExplosion(int32 InSkinIdx, const FTransform& BikeRootXf, const FVector& VelCmS)
{
	UWorld* World = GetWorld();
	if (!World || InSkinIdx < 0)
	{
		return;
	}
	if (ExplodingZoomerVisual)
	{
		ExplodingZoomerVisual->Destroy();
		ExplodingZoomerVisual = nullptr;
	}
	const int32 SavedSkin = ZoomerSkinIdx;
	ZoomerSkinIdx = InSkinIdx;
	USkeletalMesh* Skel = nullptr;
	UStaticMesh* Stat = nullptr;
	ResolveModelMeshes(TEXT("racer"), Skel, Stat);
	ZoomerSkinIdx = SavedSkin;
	if (!Skel && InSkinIdx == 0)
	{
		Skel = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/MercActors/racer/racer/SkeletalMeshes/racer.racer"));
	}
	if (!Skel)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ExplodingZoomerVisual = World->SpawnActor<AJakBridgeActorVisual>(AJakBridgeActorVisual::StaticClass(), BikeRootXf.GetLocation(), FRotator::ZeroRotator, Params);
	if (ExplodingZoomerVisual)
	{
		ExplodingZoomerVisual->ConfigureModel(TEXT("racer_explode"), Skel, nullptr);
		ExplodingZoomerVisual->TriggerZoomerExplosion(InSkinIdx, BikeRootXf, VelCmS);
		for (TActorIterator<AJakBridgeCameraActor> It(World); It; ++It)
		{
			if (AJakBridgeCameraActor* Cam = *It)
			{
				Cam->TriggerCameraShake(26.0f, 0.65f);
				break;
			}
		}
	}
}

void AJakBridgeWorldManager::TriggerMarketingZoomerExplosion(int32 OverrideSkinIdx)
{
	const int32 Skin = (OverrideSkinIdx > 0) ? OverrideSkinIdx : ((ZoomerSkinIdx > 0) ? ZoomerSkinIdx : 4);
	const FTransform BaseXf = bHasLiveRacer ? LastRacerRootXf : LastLiveRacerWorldXf;
	// Hide live racer during proof shot so the shattered flying pieces are crystal clear!
	for (const auto& Pair : ActiveActors)
	{
		if (Pair.Value && Pair.Value->GetModelName().StartsWith(TEXT("racer"), ESearchCase::IgnoreCase))
		{
			Pair.Value->SetActorHiddenInGame(true);
		}
	}
	SpawnAndTriggerZoomerExplosion(Skin, BaseXf, FVector::ZeroVector);
}

void AJakBridgeWorldManager::ResetForGameSwitch(EJakGameId NewGameId)
{
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	const bool bLobbyMode = (Bridge && Bridge->IsAmbientLauncherMode());

	if (bLobbyMode)
	{
		const int32 OldIdx = FMath::Clamp(static_cast<int32>(ActiveGameId) - 1, 0, 3);
		const int32 NewIdx = FMath::Clamp(static_cast<int32>(NewGameId) - 1, 0, 3);
		const double SwitchStartSec = FPlatformTime::Seconds();

		// Pool & hide old game's actors instead of destroying
		FLobbyGameCache& OldCache = LobbyGameCaches[OldIdx];
		for (const auto& Pair : ActiveActors)
		{
			if (AJakBridgeActorVisual* Visual = Pair.Value.Get())
			{
				Visual->SetActorHiddenInGame(true);
				OldCache.ActorPool.Add(Pair.Key, Visual);
			}
		}
		ActiveActors.Empty();

		// Save old game's asset paths in cache and hide its sublevels (keep loaded in memory!)
		if (!OldCache.bAssetsIndexed && (SkelMeshPaths.Num() > 0 || StaticMeshPaths.Num() > 0))
		{
			OldCache.SkelMeshPaths = SkelMeshPaths;
			OldCache.AuthenticSkelMeshPaths = AuthenticSkelMeshPaths;
			OldCache.StaticMeshPaths = StaticMeshPaths;
			OldCache.CuratedStaticOverridePaths = CuratedStaticOverridePaths;
			OldCache.bAssetsIndexed = true;
		}
		for (const auto& Pair : OldCache.Sublevels)
		{
			HideOrShowCachedSublevel(Pair.Value.Get(), false);
		}

		if (SpriteAdditiveISM)
		{
			SpriteAdditiveISM->ClearInstances();
			SpriteAdditiveISM->MarkRenderStateDirty();
		}
		if (SpriteAlphaISM)
		{
			SpriteAlphaISM->ClearInstances();
			SpriteAlphaISM->MarkRenderStateDirty();
		}
		if (ZoomerBoatActor.IsValid())
		{
			ZoomerBoatActor->SetActorHiddenInGame(true);
		}
		if (ExplodingZoomerVisual)
		{
			ExplodingZoomerVisual->Destroy();
			ExplodingZoomerVisual = nullptr;
		}
		bHasLastLiveRacerXf = false;
		bHasLiveRacer = false;
		bWasRidingZoomerPrevFrame = false;
		LastRidingZoomerTime = -100.0;
		PrevFrameHealth = 3.0f;
		LastStudioZoomerTestIdx = 0;
		LastStudioExplodeSkinIdx = -1;
		StudioExplodeCooldownSec = 0.0f;

		// Restore new game's pooled actors & sublevel view immediately
		ActiveGameId = NewGameId;
		FLobbyGameCache& NewCache = LobbyGameCaches[NewIdx];
		for (const auto& Pair : NewCache.ActorPool)
		{
			if (AJakBridgeActorVisual* Visual = Pair.Value.Get())
			{
				Visual->SetActorHiddenInGame(false);
				ActiveActors.Add(Pair.Key, Visual);
			}
		}
		NewCache.ActorPool.Empty();

		StreamedLevels = NewCache.Sublevels;
		for (const auto& Pair : NewCache.Sublevels)
		{
			HideOrShowCachedSublevel(Pair.Value.Get(), true);
		}
		ActivePrimaryLevels.Empty();
		LastPrimaryStreamLevel.Empty();
		CurrentPrimaryBiome.Empty();
		LastAppliedTodHour = -100.0f;
		LastSkyRecaptureHour = -100.0f;

		if (NewCache.bAssetsIndexed)
		{
			SkelMeshPaths = NewCache.SkelMeshPaths;
			AuthenticSkelMeshPaths = NewCache.AuthenticSkelMeshPaths;
			StaticMeshPaths = NewCache.StaticMeshPaths;
			CuratedStaticOverridePaths = NewCache.CuratedStaticOverridePaths;
		}
		else
		{
			SkelMeshCache.Empty();
			AuthenticSkelMeshCache.Empty();
			StaticMeshCache.Empty();
			SkelMeshPaths.Empty();
			AuthenticSkelMeshPaths.Empty();
			StaticMeshPaths.Empty();
			CuratedStaticOverridePaths.Empty();
			ResolveDefaultAssets();
			NewCache.SkelMeshPaths = SkelMeshPaths;
			NewCache.AuthenticSkelMeshPaths = AuthenticSkelMeshPaths;
			NewCache.StaticMeshPaths = StaticMeshPaths;
			NewCache.CuratedStaticOverridePaths = CuratedStaticOverridePaths;
			NewCache.bAssetsIndexed = true;
		}
		bUseAuthenticCharacters = (CharacterSkinIdx[NewIdx] == GetCharacterSkinCount(NewGameId) - 1);
		CurrentEcoForm = 0;
		ApplyCharacterSkinToActiveAndPooledActors(NewGameId);

		UE_LOG(LogJakBridge, Log, TEXT("[WorldManager] Instant lobby swap %d -> %d in %.1f ms (pooled_actors=%d, cached_sublevels=%d)"),
			OldIdx + 1, NewIdx + 1, (FPlatformTime::Seconds() - SwitchStartSec) * 1000.0,
			ActiveActors.Num(), NewCache.Sublevels.Num());
		return;
	}

	UE_LOG(LogJakBridge, Log, TEXT("[WorldManager] Resetting world state for live game switch: %d -> %d"),
		static_cast<int32>(ActiveGameId), static_cast<int32>(NewGameId));

	for (const auto& Pair : ActiveActors)
	{
		if (AJakBridgeActorVisual* Visual = Pair.Value.Get())
		{
			Visual->Destroy();
		}
	}
	ActiveActors.Empty();

	if (SpriteAdditiveISM)
	{
		SpriteAdditiveISM->ClearInstances();
		SpriteAdditiveISM->MarkRenderStateDirty();
	}
	if (SpriteAlphaISM)
	{
		SpriteAlphaISM->ClearInstances();
		SpriteAlphaISM->MarkRenderStateDirty();
	}
	if (ZoomerBoatActor.IsValid())
	{
		ZoomerBoatActor->SetActorHiddenInGame(true);
	}
	if (LobbyPreviewZoomer)
	{
		LobbyPreviewZoomer->SetActorHiddenInGame(true);
	}
	if (ExplodingZoomerVisual)
	{
		ExplodingZoomerVisual->Destroy();
		ExplodingZoomerVisual = nullptr;
	}
	bHasLastLiveRacerXf = false;
	bHasLiveRacer = false;
	bWasRidingZoomerPrevFrame = false;
	LastRidingZoomerTime = -100.0;
	PrevFrameHealth = 3.0f;
	LastStudioZoomerTestIdx = 0;
	LastStudioExplodeSkinIdx = -1;
	StudioExplodeCooldownSec = 0.0f;

	UWorld* World = GetWorld();
	for (const auto& Pair : StreamedLevels)
	{
		if (ULevelStreamingDynamic* Stream = Pair.Value.Get())
		{
			Stream->SetIsRequestingUnloadAndRemoval(true);
		}
	}
	StreamedLevels.Empty();
	LevelLastSeenFrame.Empty();
	LevelFoliageApplied.Empty();
	ActivePrimaryLevels.Empty();
	LastPrimaryStreamLevel.Empty();
	CurrentPrimaryBiome.Empty();
	if (World)
	{
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
	}

	SkelMeshCache.Empty();
	AuthenticSkelMeshCache.Empty();
	StaticMeshCache.Empty();
	SkelMeshPaths.Empty();
	AuthenticSkelMeshPaths.Empty();
	StaticMeshPaths.Empty();
	CuratedStaticOverridePaths.Empty();

	LastAppliedTodHour = -100.0f;
	LastSkyRecaptureHour = -100.0f;

	ActiveGameId = NewGameId;
	ResolveDefaultAssets();
}

void AJakBridgeWorldManager::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	UWorld* World = GetWorld();
	if (!Bridge || !World)
	{
		return;
	}

	if (Bridge->GetActiveGameId() != ActiveGameId && Bridge->GetActiveGameId() != EJakGameId::None)
	{
		ResetForGameSwitch(Bridge->GetActiveGameId());
	}

	if (!Bridge->HasValidFrame())
	{
		return;
	}

	const JakBridgeFrameSlot& Frame = Bridge->GetCurrentFrame();
	SyncStreamingLevels(Frame);
	UpdateLobbyMusic(Bridge, DeltaTime);
	UpdateBiomeAtmosphere(Frame);
	float EffectiveTodHour = Frame.world.time_of_day;
	if (Bridge->IsAmbientLauncherMode() && bLobbyStudioMode && LobbyStudioTimeOfDayIdx > 0)
	{
		static const float kStudioTodHours[5] = { 10.5f, 6.5f, 12.5f, 17.8f, 22.5f };
		EffectiveTodHour = kStudioTodHours[FMath::Clamp(LobbyStudioTimeOfDayIdx, 0, 4)];
	}
	UpdateSunFromTimeOfDay(EffectiveTodHour);

	const bool bDebugBones = (CVarJakDebugBones.GetValueOnGameThread() != 0);
	const uint32 ActorCount = FMath::Min(Frame.actor_count, JAK_BRIDGE_MAX_ACTORS);
	const uint32 BonePoolUsed = FMath::Min(Frame.bone_pool_used, JAK_BRIDGE_MAX_BONES);

	const bool bHasPrevValid = Bridge->HasPreviousFrame() &&
		(Bridge->GetPreviousFrame().frame_seq + 1 == Frame.frame_seq);
	const JakBridgeFrameSlot& PrevFrame = Bridge->GetPreviousFrame();
	const uint32 PrevActorCount = bHasPrevValid ? FMath::Min(PrevFrame.actor_count, JAK_BRIDGE_MAX_ACTORS) : 0;
	const uint32 PrevBonePoolUsed = bHasPrevValid ? FMath::Min(PrevFrame.bone_pool_used, JAK_BRIDGE_MAX_BONES) : 0;
	const float Alpha = Bridge->GetInterpolationAlpha();

	TMap<uint32, uint32> PrevActorById;
	if (bHasPrevValid)
	{
		PrevActorById.Reserve(PrevActorCount);
		for (uint32 k = 0; k < PrevActorCount; ++k)
		{
			PrevActorById.Add(PrevFrame.actors[k].actor_id, k);
		}
	}

	UTexture2D* LiveEyeAtlas = Bridge->GetLiveEyeAtlasTexture();
	const uint64 ValidEyesMask = Bridge->GetValidEyesMask();
	const JakBridgeEyeSlotAnim* LiveEyeAnims = Bridge->GetLiveEyeSlotAnims();

	// Optional CLI test override (-JakForceEcoForm=dark|light) for automated Dark/Light Jak QA
	uint32 EffTrilogyFlags = Frame.world.active_trilogy_flags;
	float EffDarkMorph = static_cast<float>(Frame.world.dark_jak_morph_u8) / 255.0f;
	float EffLightMorph = static_cast<float>(Frame.world.light_jak_morph_u8) / 255.0f;
	static bool bParsedEcoForce = false;
	static uint8 ForcedEcoForm = 0;
	if (!bParsedEcoForce)
	{
		bParsedEcoForce = true;
		FString EcoArg;
		if (FParse::Value(FCommandLine::Get(), TEXT("JakForceEcoForm="), EcoArg))
		{
			EcoArg = EcoArg.ToLower().TrimStartAndEnd();
			if (EcoArg == TEXT("dark")) ForcedEcoForm = 1;
			else if (EcoArg == TEXT("light")) ForcedEcoForm = 2;
		}
	}
	if (ForcedEcoForm == 1)
	{
		EffTrilogyFlags |= JAK_TRILOGY_FLAG_DARK_JAK;
		EffDarkMorph = 1.0f;
	}
	else if (ForcedEcoForm == 2)
	{
		EffTrilogyFlags |= JAK_TRILOGY_FLAG_LIGHT_JAK;
		EffLightMorph = 1.0f;
	}
	if (Bridge->IsAmbientLauncherMode() && bLobbyStudioMode)
	{
		if (LobbyStudioEcoTestIdx == 1)
		{
			EffTrilogyFlags |= JAK_TRILOGY_FLAG_DARK_JAK;
			EffDarkMorph = 1.0f;
			EffLightMorph = 0.0f;
		}
		else if (LobbyStudioEcoTestIdx == 2)
		{
			EffTrilogyFlags |= JAK_TRILOGY_FLAG_LIGHT_JAK;
			EffLightMorph = 1.0f;
			EffDarkMorph = 0.0f;
		}
	}
	const bool bDarkNow = ((EffTrilogyFlags & (JAK_TRILOGY_FLAG_DARK_JAK | JAK_TRILOGY_FLAG_DARK_SURGE)) != 0) || (EffDarkMorph >= 0.5f);
	const bool bLightNow = !bDarkNow && (((EffTrilogyFlags & (JAK_TRILOGY_FLAG_LIGHT_JAK | JAK_TRILOGY_FLAG_LIGHT_GLIDE | JAK_TRILOGY_FLAG_LIGHT_FREEZE)) != 0) || (EffLightMorph >= 0.5f));
	const uint8 DesiredEcoForm = bDarkNow ? 1 : (bLightNow ? 2 : 0);
	if (DesiredEcoForm != CurrentEcoForm)
	{
		CurrentEcoForm = DesiredEcoForm;
		UE_LOG(LogJakBridge, Log, TEXT("[EcoForm] Switched game=%d eco_form=%d (dark=%.2f light=%.2f flags=0x%x)"),
			static_cast<int32>(ActiveGameId), static_cast<int32>(CurrentEcoForm), EffDarkMorph, EffLightMorph, EffTrilogyFlags);
		ApplyCharacterSkinToActiveAndPooledActors(ActiveGameId);
	}

	bHasLiveRacer = false;
	bIsRidingZoomerLive = false;
	FVector ZoomerRiderWorldDelta = FVector::ZeroVector;
	if (ActiveGameId == EJakGameId::Jak1 && !Bridge->IsAmbientLauncherMode())
	{
		const float Dt = World ? FMath::Clamp(World->GetDeltaSeconds(), 0.001f, 0.1f) : (1.0f / 60.0f);
		const JakBridgeActor* RacerActor = nullptr;
		const JakBridgeActor* JakActor = nullptr;
		for (uint32 j = 0; j < ActorCount; ++j)
		{
			const JakBridgeActor& A = Frame.actors[j];
			if ((A.flags & JAK_ACTOR_HUD_SPACE) != 0 || (A.flags & JAK_ACTOR_WORLD_BONES) == 0 || A.bone_count <= 3)
			{
				continue;
			}
			const FString K = NormalizeModelKey(UTF8_TO_TCHAR(A.model_name));
			if (!RacerActor && K == TEXT("racer"))
			{
				RacerActor = &A;
			}
			else if (!JakActor && K == TEXT("eichar"))
			{
				JakActor = &A;
			}
			if (RacerActor && JakActor)
			{
				break;
			}
		}

		bool bRidingZoomer = false;
		FTransform RacerRootXf = FTransform::Identity;
		if (RacerActor && static_cast<uint32>(RacerActor->bone_offset) + 3u < BonePoolUsed)
		{
			auto BlendActorRoot = [&](const JakBridgeActor* A) -> FTransform
			{
				const FTransform CurrXf = FJakCoordMath::GoalMat4ToUETransform(Frame.bone_pool[A->bone_offset + 3]);
				if (bHasPrevValid && Alpha < 0.999f)
				{
					if (const uint32* PrevIdx = PrevActorById.Find(A->actor_id))
					{
						const JakBridgeActor& PA = PrevFrame.actors[*PrevIdx];
						if (PA.bone_count == A->bone_count && (PA.flags & JAK_ACTOR_WORLD_BONES) != 0 &&
							static_cast<uint32>(PA.bone_offset) + 3u < PrevBonePoolUsed)
						{
							const FTransform PrevXf = FJakCoordMath::GoalMat4ToUETransform(PrevFrame.bone_pool[PA.bone_offset + 3]);
							if (FVector::DistSquared(PrevXf.GetLocation(), CurrXf.GetLocation()) < (250.0 * 250.0))
							{
								FQuat Q = FQuat::Slerp(PrevXf.GetRotation(), CurrXf.GetRotation(), Alpha);
								Q.Normalize();
								return FTransform(Q, FMath::Lerp(PrevXf.GetLocation(), CurrXf.GetLocation(), Alpha), FVector::OneVector);
							}
						}
					}
				}
				return CurrXf;
			};

			RacerRootXf = FJakCoordMath::RacerBone3ToUprightBikeXf(BlendActorRoot(RacerActor));
			LastRacerRootXf = RacerRootXf;
			const float* RT = Frame.bone_pool[RacerActor->bone_offset + 3].m[3];
			LastRacerGoalMeters = FVector(RT[0] / 4096.0f, RT[1] / 4096.0f, RT[2] / 4096.0f);
			bHasLiveRacer = true;

			if (JakActor && static_cast<uint32>(JakActor->bone_offset) + 3u < BonePoolUsed)
			{
				const FTransform JakRootXf = BlendActorRoot(JakActor);
				const FVector LocalJak = RacerRootXf.InverseTransformPosition(JakRootXf.GetLocation());
				const FVector RacerFwd = RacerRootXf.GetRotation().GetAxisY().GetSafeNormal2D();
				const FVector JakFwd = JakRootXf.GetRotation().GetAxisY().GetSafeNormal2D();
				const float FwdDot = FVector::DotProduct(RacerFwd, JakFwd);
				bRidingZoomer = (FMath::Abs(LocalJak.X) < 85.0f && LocalJak.Y >= -160.0f && LocalJak.Y <= 40.0f &&
					LocalJak.Z >= -80.0f && LocalJak.Z <= 95.0f && FwdDot > 0.55f);
				LastRidingDebug = FString::Printf(
					TEXT("LocalJak=(%.1f,%.1f,%.1f) Dot=%.2f RPos=(%.0f,%.0f,%.0f) JPos=(%.0f,%.0f,%.0f) riding=%d"),
					LocalJak.X, LocalJak.Y, LocalJak.Z, FwdDot,
					RacerRootXf.GetLocation().X, RacerRootXf.GetLocation().Y, RacerRootXf.GetLocation().Z,
					JakRootXf.GetLocation().X, JakRootXf.GetLocation().Y, JakRootXf.GetLocation().Z,
					bRidingZoomer ? 1 : 0);
			}
			else
			{
				LastRidingDebug = TEXT("NoJakActor");
			}
		}

		bIsRidingZoomerLive = bRidingZoomer;
		const double NowWall = FPlatformTime::Seconds();
		const float LiveHealth = Frame.world.health;
		const float ZoomerDamageAlpha = (LiveHealth <= 1.0f) ? 0.85f : ((LiveHealth <= 2.0f) ? 0.40f : 0.0f);

		if (RacerActor)
		{
			if (bHasLastLiveRacerXf)
			{
				const float MoveDist = static_cast<float>(FVector::Dist(LastLiveRacerWorldXf.GetLocation(), RacerRootXf.GetLocation()));
				const bool bHealthDamagedOrZero = (LiveHealth <= 0.01f || LiveHealth < PrevFrameHealth - 0.1f || PrevFrameHealth <= 0.01f);
				if (MoveDist > 1200.0f && bHealthDamagedOrZero && (bWasRidingZoomerPrevFrame || (NowWall - LastRidingZoomerTime) < 0.45) && ZoomerSkinIdx > 0)
				{
					SpawnAndTriggerZoomerExplosion(ZoomerSkinIdx, LastLiveRacerWorldXf, LastLiveRacerVelCmS);
				}
				else if (MoveDist < 1200.0f && Dt > 0.001f)
				{
					LastLiveRacerVelCmS = (RacerRootXf.GetLocation() - LastLiveRacerWorldXf.GetLocation()) / Dt;
				}
			}
			LastLiveRacerWorldXf = RacerRootXf;
			bHasLastLiveRacerXf = true;
			LastLiveRacerSeenTime = NowWall;
		}
		if (bRidingZoomer)
		{
			LastRidingZoomerTime = NowWall;
		}

		// Trigger flying-pieces explosion if Jak died while riding (health hits 0) or racer vanished on hit
		if (ZoomerSkinIdx > 0 && bHasLastLiveRacerXf &&
			(bWasRidingZoomerPrevFrame || (NowWall - LastRidingZoomerTime) < 0.45) &&
			(!ExplodingZoomerVisual || !ExplodingZoomerVisual->IsZoomerExploding()))
		{
			const bool bDiedOnBike = (PrevFrameHealth > 0.01f && LiveHealth <= 0.01f);
			const bool bVanishedOnHit = (!RacerActor && LiveHealth < PrevFrameHealth - 0.1f);
			if (bDiedOnBike || bVanishedOnHit)
			{
				SpawnAndTriggerZoomerExplosion(ZoomerSkinIdx, LastLiveRacerWorldXf, LastLiveRacerVelCmS);
			}
		}

		bWasRidingZoomerPrevFrame = bRidingZoomer;
		PrevFrameHealth = LiveHealth;

		for (const auto& Pair : ActiveActors)
		{
			if (Pair.Value && Pair.Value->GetModelName().StartsWith(TEXT("racer"), ESearchCase::IgnoreCase))
			{
				Pair.Value->SetZoomerDamageAlpha(ZoomerDamageAlpha);
			}
		}

		if (ZoomerSkinIdx > 0)
		{
			ZoomerRiderBlendAlpha = FMath::FInterpTo(ZoomerRiderBlendAlpha, bRidingZoomer ? 1.0f : 0.0f, Dt, 14.0f);
			if (RacerActor && ZoomerRiderBlendAlpha > 0.001f)
			{
				const FVector LocalRiderOff = AJakBridgeActorVisual::GetZoomerRiderOffsetUE(ZoomerSkinIdx) * ZoomerRiderBlendAlpha;
				ZoomerRiderWorldDelta = RacerRootXf.GetRotation().RotateVector(LocalRiderOff);
			}
		}
		else
		{
			ZoomerRiderBlendAlpha = 0.0f;
		}
	}
	else
	{
		ZoomerRiderBlendAlpha = 0.0f;
	}

	const bool bUseJak2PilotPose = (ActiveGameId == EJakGameId::Jak1 && !Bridge->IsAmbientLauncherMode() &&
		ZoomerSkinIdx > 0 && ZoomerRiderBlendAlpha > 0.001f && bHasLiveRacer &&
		AJakBridgeActorVisual::HasZoomerPilotPose(ZoomerSkinIdx));
	float LiveZoomerSteering = 0.0f;
	if (bUseJak2PilotPose)
	{
		for (const auto& Pair : ActiveActors)
		{
			if (Pair.Value && Pair.Value->GetZoomerSkinIndex() == ZoomerSkinIdx &&
				Pair.Value->GetModelName().StartsWith(TEXT("racer"), ESearchCase::IgnoreCase))
			{
				LiveZoomerSteering = Pair.Value->GetLastZoomerSteering();
				break;
			}
		}
	}
	bool bHasPilotChestDelta = false;
	FTransform OldJakChestWorldXf = FTransform::Identity;
	FTransform NewJakChestWorldXf = FTransform::Identity;
	AJakBridgeActorVisual* SidekickVisualThisFrame = nullptr;

	for (uint32 i = 0; i < ActorCount; ++i)
	{
		const JakBridgeActor& ActorData = Frame.actors[i];
		if ((ActorData.flags & JAK_ACTOR_HUD_SPACE) != 0)
		{
			continue;
		}

		const FString ModelName = UTF8_TO_TCHAR(ActorData.model_name);
		// Skip background LOD proxies rendered by Sandover/Beach static meshes already
		if (ModelName.StartsWith(TEXT("medres-")))
		{
			continue;
		}

		const FString NormKey = NormalizeModelKey(ModelName);
		TObjectPtr<AJakBridgeActorVisual>* Found = ActiveActors.Find(ActorData.actor_id);
		AJakBridgeActorVisual* Visual = Found ? Found->Get() : nullptr;

		if ((Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) != 0 &&
			NormKey.Contains(TEXT("fishermans-boat")))
		{
			if (Visual && !Visual->IsHidden())
			{
				Visual->SetActorHiddenInGame(true);
			}
			continue;
		}

		if (!Visual)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Visual = World->SpawnActor<AJakBridgeActorVisual>(AJakBridgeActorVisual::StaticClass(), FTransform::Identity, Params);
			if (!Visual)
			{
				continue;
			}

			USkeletalMesh* Skel = nullptr;
			UStaticMesh* Stat = nullptr;
			ResolveModelMeshes(NormKey, Skel, Stat);
			Visual->ConfigureModel(ModelName, Skel, Stat);
			if (ActiveGameId == EJakGameId::Jak1 && NormKey == TEXT("racer"))
			{
				Visual->SetZoomerSkinIndex(ZoomerSkinIdx);
			}
			ActiveActors.Add(ActorData.actor_id, Visual);
		}
		else
		{
			if (NormalizeModelKey(Visual->GetModelName()) != NormKey)
			{
				USkeletalMesh* Skel = nullptr;
				UStaticMesh* Stat = nullptr;
				ResolveModelMeshes(NormKey, Skel, Stat);
				UE_LOG(LogJakBridge, Log, TEXT("[World] Live model swap actor_id=0x%x '%s' -> '%s'"),
					ActorData.actor_id, *Visual->GetModelName(), *ModelName);
				Visual->ConfigureModel(ModelName, Skel, Stat);
				if (ActiveGameId == EJakGameId::Jak1 && NormKey == TEXT("racer"))
				{
					Visual->SetZoomerSkinIndex(ZoomerSkinIdx);
				}
			}
			if (Visual->IsHidden())
			{
				Visual->SetActorHiddenInGame(false);
			}
		}

		const JakBridgeActor* PrevActorPtr = nullptr;
		if (bHasPrevValid)
		{
			if (const uint32* PrevIdx = PrevActorById.Find(ActorData.actor_id))
			{
				PrevActorPtr = &PrevFrame.actors[*PrevIdx];
			}
		}

		Visual->ApplyFrameActor(
			ActorData,
			Frame.bone_pool,
			Frame.skin_pool,
			BonePoolUsed,
			PrevActorPtr,
			bHasPrevValid ? PrevFrame.bone_pool : nullptr,
			bHasPrevValid ? PrevFrame.skin_pool : nullptr,
			PrevBonePoolUsed,
			Alpha,
			Frame.frame_seq,
			bDebugBones,
			LiveEyeAtlas,
			ValidEyesMask,
			bUseHighResEyes,
			LiveEyeAnims);
		if (bUseJak2PilotPose && NormKey == TEXT("eichar"))
		{
			bHasPilotChestDelta = Visual->ApplyZoomerPilotPoseOverride(
				ZoomerSkinIdx,
				LastRacerRootXf,
				LiveZoomerSteering,
				ZoomerRiderBlendAlpha,
				&OldJakChestWorldXf,
				&NewJakChestWorldXf);
		}
		else if (bUseJak2PilotPose && NormKey == TEXT("sidekick"))
		{
			SidekickVisualThisFrame = Visual;
		}
		else if (!ZoomerRiderWorldDelta.IsNearlyZero() && (NormKey == TEXT("eichar") || NormKey == TEXT("sidekick")))
		{
			Visual->AddActorWorldOffset(ZoomerRiderWorldDelta);
		}
		Visual->ApplyLiveCarTextures(Bridge, UTF8_TO_TCHAR(ActorData.level_name));

		if (NormKey == TEXT("eichar") || NormKey == TEXT("jakb") || NormKey == TEXT("jakb-c") ||
			NormKey == TEXT("jakb-normal") || NormKey == TEXT("jak-highres") ||
			NormKey == TEXT("jakc-highres") || NormKey == TEXT("jakd") || NormKey == TEXT("jakd-hr-cred") ||
			NormKey == TEXT("darkjak-highres"))
		{
			if (Bridge->IsAmbientLauncherMode() && bLobbyStudioMode)
			{
				uint8 StudioEcoType = JAK_ECO_NONE;
				float StudioEcoLvl = 0.0f;
				float StudioDark = 0.0f;
				float StudioLight = 0.0f;
				switch (LobbyStudioEcoTestIdx)
				{
					case 1: StudioEcoType = JAK_ECO_DARK;   StudioEcoLvl = 1.0f; StudioDark = 1.0f; break;
					case 2: StudioEcoType = JAK_ECO_NONE;   StudioEcoLvl = 0.0f; StudioLight = 1.0f; break;
					case 3: StudioEcoType = JAK_ECO_BLUE;   StudioEcoLvl = 1.0f; break;
					case 4: StudioEcoType = JAK_ECO_RED;    StudioEcoLvl = 1.0f; break;
					case 5: StudioEcoType = JAK_ECO_YELLOW; StudioEcoLvl = 1.0f; break;
					case 6: StudioEcoType = JAK_ECO_GREEN;  StudioEcoLvl = 1.0f; break;
					default: break;
				}
				Visual->UpdateEcoGlow(StudioEcoType, StudioEcoLvl, StudioDark, StudioLight, 0);
				Visual->UpdateTrilogyPowerGlow(EffTrilogyFlags);
				Visual->UpdateEcoTransformVisuals(EffDarkMorph, EffLightMorph, EffTrilogyFlags);
			}
			else
			{
				Visual->UpdateEcoGlow(Frame.world.eco_type, Frame.world.eco_level, Frame.world.dark_eco, Frame.world.light_eco, Frame.world.gun_type);
				Visual->UpdateTrilogyPowerGlow(EffTrilogyFlags);
				Visual->UpdateEcoTransformVisuals(EffDarkMorph, EffLightMorph, EffTrilogyFlags);
			}
		}
	}

	if (bHasPilotChestDelta && SidekickVisualThisFrame)
	{
		const FVector ChestDelta = NewJakChestWorldXf.GetLocation() - OldJakChestWorldXf.GetLocation();
		if (!ChestDelta.IsNearlyZero())
		{
			SidekickVisualThisFrame->AddActorWorldOffset(ChestDelta);
		}
	}

	// Hide briefly unseen actors instead of thrash-destroying; reap only after 300 frames (5s) outside lobby mode
	if (!Bridge->IsAmbientLauncherMode())
	{
		TArray<uint32> StaleIds;
		for (const auto& Pair : ActiveActors)
		{
			if (!Pair.Value || (Frame.frame_seq > Pair.Value->GetLastSeenFrameSeq() + 300))
			{
				StaleIds.Add(Pair.Key);
			}
			else if (Frame.frame_seq > Pair.Value->GetLastSeenFrameSeq() + 2)
			{
				if (!Pair.Value->IsHidden())
				{
					Pair.Value->SetActorHiddenInGame(true);
				}
			}
		}
		for (uint32 Id : StaleIds)
		{
			if (TObjectPtr<AJakBridgeActorVisual> Removed = ActiveActors.FindAndRemoveChecked(Id))
			{
				Removed->Destroy();
			}
		}
	}
	else
	{
		for (const auto& Pair : ActiveActors)
		{
			if (Pair.Value && Frame.frame_seq > Pair.Value->GetLastSeenFrameSeq() + 2 && !Pair.Value->IsHidden())
			{
				Pair.Value->SetActorHiddenInGame(true);
			}
		}
	}

	UpdateEcoSprites(Frame);
	UpdateRiftGate(Frame, DeltaTime);
	UpdateZoomerBoatVisual(Frame);
	UpdateLobbyStudioPreview(Frame, DeltaTime);

	if (ExplodingZoomerVisual)
	{
		if (!ExplodingZoomerVisual->TickZoomerExplosion(DeltaTime))
		{
			ExplodingZoomerVisual->Destroy();
			ExplodingZoomerVisual = nullptr;
		}
	}

	if (AutoVerifyBoatMode > 0)
	{
		if (ActiveGameId == EJakGameId::Jak1 && AreActiveSublevelsVisible() && Frame.frame_seq >= 120)
		{
			BridgeTickCounter++;
			if (BridgeTickCounter == 1)
			{
				float BoatX = -21.6f;
				float BoatZ = 104.0f;
				const uint32 ActCount = FMath::Min(Frame.actor_count, JAK_BRIDGE_MAX_ACTORS);
				for (uint32 i = 0; i < ActCount; ++i)
				{
					const JakBridgeActor& A = Frame.actors[i];
					if ((A.flags & JAK_ACTOR_WORLD_BONES) != 0 && A.bone_count > 3 &&
						static_cast<uint32>(A.bone_offset) + 3u < Frame.bone_pool_used &&
						FString(UTF8_TO_TCHAR(A.model_name)).ToLower().Contains(TEXT("fishermans-boat")))
					{
						const JakMat4f& BMat = Frame.bone_pool[A.bone_offset + 3];
						if (FJakCoordMath::IsNonZeroGoalMat(BMat))
						{
							BoatX = BMat.m[3][0] / 4096.0f;
							BoatZ = BMat.m[3][2] / 4096.0f;
							break;
						}
					}
				}
				Bridge->SendTeleportMeters(BoatX, 2.0f, BoatZ + 6.0f);
			}
			else if (BridgeTickCounter == 35 && !bBoatVerifyBoarded)
			{
				bBoatVerifyBoarded = true;
				Bridge->SendBoatZoomerMode(1);
				BoatStartPosGoal = FVector(Frame.world.jak_pos[0], Frame.world.jak_pos[1], Frame.world.jak_pos[2]);
			}
			else if (BridgeTickCounter >= 45 && BridgeTickCounter <= 185)
			{
				Bridge->SetSyntheticInputOverride(true, JAK_BTN_R1, 155, 0, 127, 127);
				const float YM = Frame.world.jak_pos[1] / 4096.0f;
				BoatMinYM = FMath::Min(BoatMinYM, YM);
				BoatMaxYM = FMath::Max(BoatMaxYM, YM);
				BoatMaxSpeedMps = FMath::Max(BoatMaxSpeedMps, FMath::Abs(Frame.world.boat_speed_mps));
				if (BridgeTickCounter == 155 && !bBoatVerifyShot)
				{
					bBoatVerifyShot = true;
					const float DX = (Frame.world.jak_pos[0] - BoatStartPosGoal.X) / 4096.0f;
					const float DZ = (Frame.world.jak_pos[2] - BoatStartPosGoal.Z) / 4096.0f;
					const float DistM = FMath::Sqrt(DX * DX + DZ * DZ);
					const int32 BoatFlag = ((Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) != 0) ? 1 : 0;
					UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyBoat] Driving: DistM=%.2f SpeedMps=%.2f MaxSpd=%.2f Y_m=%.2f YRange=[%.2f,%.2f] BoatFlag=%d Yaw=%.2f"),
						DistM, Frame.world.boat_speed_mps, BoatMaxSpeedMps, YM, BoatMinYM, BoatMaxYM, BoatFlag, Frame.world.boat_yaw_rad);
					const FString TargetShot = !AutoShotPath.IsEmpty()
						? AutoShotPath
						: FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../tools/verify_boat_driving.png")));
					FScreenshotRequest::RequestScreenshot(TargetShot, true, false);
				}
			}
			else if (BridgeTickCounter == 190 && !bBoatVerifyDismounted)
			{
				bBoatVerifyDismounted = true;
				Bridge->SetSyntheticInputOverride(false);
				Bridge->SendBoatZoomerMode(0);
			}
			else if (BridgeTickCounter >= 235)
			{
				const int32 BoatFlag = ((Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) != 0) ? 1 : 0;
				UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyBoat] Dismount: BoatFlag=%d PosM=(%.2f,%.2f,%.2f)"),
					BoatFlag, Frame.world.jak_pos[0] / 4096.0f, Frame.world.jak_pos[1] / 4096.0f, Frame.world.jak_pos[2] / 4096.0f);
				Bridge->StopBridge();
				FGenericPlatformMisc::RequestExit(false);
			}
		}
	}
	else if (AutoVerifyActionMode > 0)
	{
		BridgeTickCounter++;
		if (BridgeTickCounter == 150 && !bCapturedActionIdleShot)
		{
			bCapturedActionIdleShot = true;
			StartActionPosGoal = FVector(Frame.world.jak_pos[0], Frame.world.jak_pos[1], Frame.world.jak_pos[2]);
			MaxActionJumpGoal = Frame.world.jak_pos[1];
			FScreenshotRequest::RequestScreenshot(
				FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../tools/verify_sandover_idle.png"))),
				false,
				false);
		}
		else if (BridgeTickCounter >= 155 && BridgeTickCounter <= 240)
		{
			uint16 Buttons = 0;
			if (BridgeTickCounter >= 170 && BridgeTickCounter <= 190)
			{
				Buttons |= JAK_BTN_CROSS;
			}
			if (BridgeTickCounter >= 205 && BridgeTickCounter <= 230)
			{
				Buttons |= JAK_BTN_CIRCLE;
			}
			Bridge->SetSyntheticInputOverride(true, Buttons, 127, 0, 127, 127);

			if (Frame.world.jak_pos[1] > MaxActionJumpGoal)
			{
				MaxActionJumpGoal = Frame.world.jak_pos[1];
			}

			if (BridgeTickCounter == 225 && !bCapturedActionMoveShot)
			{
				bCapturedActionMoveShot = true;
				const float DX = Frame.world.jak_pos[0] - StartActionPosGoal.X;
				const float DZ = Frame.world.jak_pos[2] - StartActionPosGoal.Z;
				const float HorizDistM = FMath::Sqrt(DX * DX + DZ * DZ) / 4096.0f;
				const float MaxJumpM = (MaxActionJumpGoal - StartActionPosGoal.Y) / 4096.0f;
				const float UEFps = (DeltaTime > 1e-5f) ? (1.0f / DeltaTime) : 0.0f;
				UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyAction] HorizDist_m=%.2f MaxJump_m=%.2f UE_FPS=%.1f OpenGOAL_Hz=%.2f ActiveActors=%u"),
					HorizDistM, MaxJumpM, UEFps, Bridge->GetOpenGoalHz(), Frame.actor_count);
				FScreenshotRequest::RequestScreenshot(
					FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../tools/verify_sandover_action.png"))),
					false,
					false);
			}
		}
		else if (BridgeTickCounter >= 255)
		{
			Bridge->SetSyntheticInputOverride(false);
			UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyAction] Exiting cleanly after action verification."));
			Bridge->StopBridge();
			FGenericPlatformMisc::RequestExit(false);
		}
	}
	else if (AutoVerifyShotFrame > 0)
	{
		BridgeTickCounter++;
		if (!bRequestedAutoShot && BridgeTickCounter >= AutoVerifyShotFrame)
		{
			bRequestedAutoShot = true;
			UE_LOG(LogJakBridge, Log, TEXT("[AutoVerify] Frame=%llu OpenGOAL_Hz=%.2f Actors=%u Jak=(%.1f, %.1f, %.1f)"),
				static_cast<unsigned long long>(Frame.frame_seq),
				Bridge->GetOpenGoalHz(),
				Frame.actor_count,
				Frame.world.jak_pos[0], Frame.world.jak_pos[1], Frame.world.jak_pos[2]);
			FScreenshotRequest::RequestScreenshot(
				FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../tools/verify_sandover.png"))),
				false,
				false);
		}
		else if (bRequestedAutoShot && BridgeTickCounter >= AutoVerifyShotFrame + 30)
		{
			UE_LOG(LogJakBridge, Log, TEXT("[AutoVerify] Exiting cleanly after screenshot."));
			Bridge->StopBridge();
			FGenericPlatformMisc::RequestExit(false);
		}
	}
	else if (!AutoShotPath.IsEmpty() && !FParse::Param(FCommandLine::Get(), TEXT("JakNewGame")) &&
		FCString::Stristr(FCommandLine::Get(), TEXT("JakAutoShotSec=")) == nullptr)
	{
		const double ElapsedWall = FPlatformTime::Seconds() - AutoShotStartWallTime;
		if (Bridge->HasValidFrame() && Frame.frame_seq >= 60 && Frame.camera.pmode_alp <= 0.15f && AreActiveSublevelsVisible())
		{
			AutoShotVisibleTicks++;
		}
		if (!bRequestedAutoShot && ((AutoShotVisibleTicks >= 90 && Frame.frame_seq >= 120) || ElapsedWall > 60.0))
		{
			bRequestedAutoShot = true;
			AutoShotCapturedWallTime = FPlatformTime::Seconds();
			const FVector CamUE = FJakCoordMath::GoalPosToUE(Frame.camera.pos);
			const FVector JakUE = FJakCoordMath::GoalPosToUE(Frame.world.jak_pos);
			UE_LOG(LogJakBridge, Log, TEXT("[AutoShot] Captured %s Game=%d Level=%s Hz=%.2f Actors=%u CamUE=(%.1f,%.1f,%.1f) JakUE=(%.1f,%.1f,%.1f)"),
				*AutoShotPath,
				static_cast<int32>(ActiveGameId),
				ActivePrimaryLevels.Num() > 0 ? *ActivePrimaryLevels[0] : TEXT("none"),
				Bridge->GetOpenGoalHz(),
				Frame.actor_count,
				CamUE.X, CamUE.Y, CamUE.Z,
				JakUE.X, JakUE.Y, JakUE.Z);
			FScreenshotRequest::RequestScreenshot(AutoShotPath, true, false);
		}
		else if (bRequestedAutoShot && (FPlatformTime::Seconds() - AutoShotCapturedWallTime) >= 1.5)
		{
			Bridge->StopBridge();
			FGenericPlatformMisc::RequestExit(false);
		}
	}
}

void AJakBridgeWorldManager::UpdateRiftGate(const JakBridgeFrameSlot& Frame, float DeltaTime)
{
	(void)DeltaTime;
	bPlayerNearRiftGate = false;
	bHasRiftGatePos = false;

	UWorld* World = GetWorld();
	if (!World || World->GetMapName().Contains(TEXT("L_JakTrilogy_Launcher")))
	{
		return;
	}
	if (!FJakCoordMath::IsValidGoalPos(Frame.world.jak_pos))
	{
		return;
	}

	const FVector JakUE = FJakCoordMath::GoalPosToUE(Frame.world.jak_pos);
	const uint32 ActCount = FMath::Min(Frame.actor_count, JAK_BRIDGE_MAX_ACTORS);
	float BestDistCm = 550.0f;
	FVector BestGateUE = FVector::ZeroVector;

	for (uint32 i = 0; i < ActCount; ++i)
	{
		const JakBridgeActor& A = Frame.actors[i];
		if ((A.flags & JAK_ACTOR_WORLD_BONES) == 0 || A.bone_count == 0)
		{
			continue;
		}
		const FString ModelLower = FString(UTF8_TO_TCHAR(A.model_name)).ToLower();
		const bool bIsRealGate =
			ModelLower.Contains(TEXT("warp-gate")) ||
			ModelLower.Contains(TEXT("warpgate")) ||
			ModelLower.Contains(TEXT("rift-ring")) ||
			ModelLower.Contains(TEXT("under-warp"));
		if (!bIsRealGate)
		{
			continue;
		}

		if (static_cast<uint32>(A.bone_offset) + static_cast<uint32>(A.bone_count) > Frame.bone_pool_used)
		{
			continue;
		}
		const JakMat4f* Bones = Frame.bone_pool + A.bone_offset;
		uint16 RootIdx = (A.bone_count > 3) ? 3 : 0;
		if (!FJakCoordMath::IsNonZeroGoalMat(Bones[RootIdx]))
		{
			RootIdx = 0;
			for (uint16 b = 0; b < A.bone_count; ++b)
			{
				if (FJakCoordMath::IsNonZeroGoalMat(Bones[b]))
				{
					RootIdx = b;
					break;
				}
			}
		}
		if (!FJakCoordMath::IsNonZeroGoalMat(Bones[RootIdx]))
		{
			continue;
		}

		const FVector GateUE = FJakCoordMath::GoalPosToUE(Bones[RootIdx].m[3]);
		const float Dist2D = FVector::Dist2D(JakUE, GateUE);
		if (Dist2D <= BestDistCm && FMath::Abs(JakUE.Z - GateUE.Z) <= 450.0f)
		{
			BestDistCm = Dist2D;
			BestGateUE = GateUE;
			bHasRiftGatePos = true;
		}
	}

	if (bHasRiftGatePos)
	{
		bPlayerNearRiftGate = true;
		RiftGateLocationUE = BestGateUE;
		RiftGateTargetGame = (ActiveGameId == EJakGameId::Jak1)
			? EJakGameId::Jak2
			: ((ActiveGameId == EJakGameId::Jak2)
				? EJakGameId::Jak3
				: ((ActiveGameId == EJakGameId::Jak3) ? EJakGameId::JakX : EJakGameId::Jak1));
		RiftGateLabel = TEXT("Warp Gate  —  Travel to Unlocked Destinations");
	}

	bAtStoryProgressionSpot = false;
	bStoryProgressionDevOnly = false;
	StoryProgressionLabel.Empty();

	const bool bStoryComplete = (Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_STORY_COMPLETE) != 0;
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	const bool bDevMode = Bridge && Bridge->IsDevModeEnabled();
	if ((bStoryComplete || bDevMode) && Frame.camera.is_cutscene == 0)
	{
		if (ActiveGameId == EJakGameId::Jak1 && ActivePrimaryLevels.Contains(TEXT("village1")))
		{
			const float HutGoal[3] = { -638860.06f, 139319.7f, 769990.6f };
			const FVector HutUE = FJakCoordMath::GoalPosToUE(HutGoal);
			if (bPlayerNearRiftGate || (FVector::Dist2D(JakUE, HutUE) <= 1400.0f && FMath::Abs(JakUE.Z - HutUE.Z) <= 650.0f))
			{
				bAtStoryProgressionSpot = true;
				bStoryProgressionDevOnly = !bStoryComplete;
				StoryProgressionTargetGame = EJakGameId::Jak2;
				StoryProgressionLabel = TEXT("Progress to Jak II  (Opening Cutscene)");
			}
		}
		else if (ActiveGameId == EJakGameId::Jak2 &&
			(ActivePrimaryLevels.Contains(TEXT("ctyport")) ||
			 ActivePrimaryLevels.Contains(TEXT("ctypal")) ||
			 ActivePrimaryLevels.Contains(TEXT("ctywide"))))
		{
			const float PortGoal[3] = { 790611.94f, 70801.82f, 7184308.0f };
			const FVector PortUE = FJakCoordMath::GoalPosToUE(PortGoal);
			if (FVector::Dist2D(JakUE, PortUE) <= 1600.0f && FMath::Abs(JakUE.Z - PortUE.Z) <= 650.0f)
			{
				bAtStoryProgressionSpot = true;
				bStoryProgressionDevOnly = !bStoryComplete;
				StoryProgressionTargetGame = EJakGameId::Jak3;
				StoryProgressionLabel = TEXT("Progress to Jak 3  (Opening Cutscene)");
			}
		}
	}
}

bool AJakBridgeWorldManager::IsAtStoryProgressionSpot(FString& OutLabel, EJakGameId& OutNextGame, bool& OutUnlockedByDevOnly) const
{
	OutLabel = StoryProgressionLabel;
	OutNextGame = StoryProgressionTargetGame;
	OutUnlockedByDevOnly = bStoryProgressionDevOnly;
	return bAtStoryProgressionSpot;
}

void AJakBridgeWorldManager::UpdateZoomerBoatVisual(const JakBridgeFrameSlot& Frame)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const bool bBoatActive = (Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) != 0;
	if (!bBoatActive)
	{
		if (ZoomerBoatActor.IsValid())
		{
			ZoomerBoatActor->SetActorHiddenInGame(true);
		}
		return;
	}

	if (!ZoomerBoatActor.IsValid())
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* BoatActor = World->SpawnActor<AActor>(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
		if (BoatActor)
		{
			USceneComponent* Root = NewObject<USceneComponent>(BoatActor, TEXT("BoatRoot"));
			BoatActor->SetRootComponent(Root);
			Root->RegisterComponent();

			USkeletalMesh* BoatSkel = nullptr;
			UStaticMesh* BoatStat = nullptr;
			ResolveModelMeshes(TEXT("fishermans-boat"), BoatSkel, BoatStat);
			if (BoatSkel)
			{
				USkeletalMeshComponent* SkelComp = NewObject<USkeletalMeshComponent>(BoatActor, TEXT("BoatHullSkelMesh"));
				SkelComp->SetupAttachment(Root);
				SkelComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				SkelComp->SetSkinnedAssetAndUpdate(BoatSkel, true);
				SkelComp->SetRelativeLocation(FVector(0.0f, 0.0f, -35.0f));
				SkelComp->SetRelativeScale3D(FVector(1.0f));
				SkelComp->RegisterComponent();
				ZoomerBoatSkelMesh = SkelComp;
			}
			else if (BoatStat)
			{
				UStaticMeshComponent* MeshComp = NewObject<UStaticMeshComponent>(BoatActor, TEXT("BoatHullMesh"));
				MeshComp->SetupAttachment(Root);
				MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				MeshComp->SetStaticMesh(BoatStat);
				MeshComp->SetRelativeLocation(FVector(0.0f, 0.0f, -35.0f));
				MeshComp->SetRelativeScale3D(FVector(1.0f));
				MeshComp->RegisterComponent();
				ZoomerBoatMesh = MeshComp;
			}
			else
			{
				UStaticMeshComponent* MeshComp = NewObject<UStaticMeshComponent>(BoatActor, TEXT("BoatHullMesh"));
				MeshComp->SetupAttachment(Root);
				MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				UStaticMesh* FallbackCube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				if (FallbackCube)
				{
					MeshComp->SetStaticMesh(FallbackCube);
				}
				MeshComp->SetRelativeLocation(FVector(0.0f, 0.0f, -28.0f));
				MeshComp->SetRelativeScale3D(FVector(3.4f, 1.55f, 0.42f));
				MeshComp->RegisterComponent();
				ZoomerBoatMesh = MeshComp;
			}

			ZoomerBoatActor = BoatActor;
		}
	}

	if (ZoomerBoatActor.IsValid())
	{
		ZoomerBoatActor->SetActorHiddenInGame(false);
		const FVector JakUE = FJakCoordMath::GoalPosToUE(Frame.world.jak_pos);
		const float Yaw = Frame.world.boat_yaw_rad;
		const float Roll = Frame.world.boat_roll_rad;
		const FVector Fwd(FMath::Sin(Yaw), FMath::Cos(Yaw), 0.0f);
		const FVector Right(FMath::Cos(Yaw), -FMath::Sin(Yaw), 0.0f);
		const FVector UpTilted = (FVector::UpVector + Right * FMath::Tan(Roll)).GetSafeNormal();
		const FVector OrthoRight = FVector::CrossProduct(Fwd, UpTilted).GetSafeNormal();
		const FRotator BoatRot = FMatrix(OrthoRight, Fwd, UpTilted, FVector::ZeroVector).Rotator();
		ZoomerBoatActor->SetActorLocationAndRotation(JakUE + FVector(0.0f, 0.0f, -65.0f), BoatRot);
	}
}

void AJakBridgeWorldManager::UpdateLobbyStudioPreview(const JakBridgeFrameSlot& Frame, float DeltaTime)
{
	UWorld* World = GetWorld();
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	if (!World || !Bridge)
	{
		return;
	}

	const bool bActive = Bridge->IsAmbientLauncherMode() && bLobbyStudioMode;
	if (!bActive)
	{
		if (LobbyPreviewZoomer)
		{
			LobbyPreviewZoomer->SetActorHiddenInGame(true);
		}
		if (bLobbyStudioWasActive)
		{
			bLobbyStudioWasActive = false;
			if (ExplodingZoomerVisual)
			{
				ExplodingZoomerVisual->Destroy();
				ExplodingZoomerVisual = nullptr;
			}
			LastStudioZoomerTestIdx = 0;
			LastStudioExplodeSkinIdx = -1;
			StudioExplodeCooldownSec = 0.0f;
			LastAppliedTodHour = -100.0f;
			if (CurrentEcoForm != 0)
			{
				CurrentEcoForm = 0;
				ApplyCharacterSkinToActiveAndPooledActors(ActiveGameId);
			}
		}
		return;
	}

	bLobbyStudioWasActive = true;
	LobbyStudioTimeSec += FMath::Clamp(DeltaTime, 0.0f, 0.1f);

	if (!LobbyPreviewZoomer)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		LobbyPreviewZoomer = World->SpawnActor<AJakBridgeActorVisual>(AJakBridgeActorVisual::StaticClass(), FTransform::Identity, SpawnParams);
		LastPreviewZoomerSkinConfigured = -1;
	}
	if (!LobbyPreviewZoomer)
	{
		return;
	}

	if (LastPreviewZoomerSkinConfigured != ZoomerSkinIdx)
	{
		ScanCharacterSkinAssets();
		USkeletalMesh* ZoomerSkel = nullptr;
		if (ZoomerSkinIdx > 0)
		{
			static const TCHAR* kZoomerRoots[8] = {
				nullptr,
				TEXT("/game/vehicles/zoomerskins/jak2_bikea"),
				TEXT("/game/vehicles/zoomerskins/jak2_bikeb"),
				TEXT("/game/vehicles/zoomerskins/jak2_bikec"),
				TEXT("/game/vehicles/zoomerskins/jak2_crimsonbike"),
				TEXT("/game/vehicles/zoomerskins/jak2_racebikea"),
				TEXT("/game/vehicles/zoomerskins/jak2_racebikeb"),
				TEXT("/game/vehicles/zoomerskins/jak2_racebikec"),
			};
			const FString RootKey(kZoomerRoots[FMath::Clamp(ZoomerSkinIdx, 0, 7)]);
			if (TObjectPtr<USkeletalMesh>* Cached = SkinOverrideSkelCache.Find(RootKey))
			{
				ZoomerSkel = Cached->Get();
			}
			else if (const FSoftObjectPath* FoundPath = SkinFolderToSkelPath.Find(RootKey))
			{
				ZoomerSkel = Cast<USkeletalMesh>(FoundPath->TryLoad());
				if (ZoomerSkel)
				{
					SkinOverrideSkelCache.Add(RootKey, ZoomerSkel);
				}
			}
		}
		else
		{
			if (const FSoftObjectPath* RacerPath = LobbyGameCaches[0].SkelMeshPaths.Find(TEXT("racer")))
			{
				ZoomerSkel = Cast<USkeletalMesh>(RacerPath->TryLoad());
			}
			if (!ZoomerSkel)
			{
				ZoomerSkel = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/MercActors/racer/racer/SkeletalMeshes/racer.racer"));
			}
			if (!ZoomerSkel)
			{
				FAssetRegistryModule& ARM = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
				TArray<FString> ScanP = { TEXT("/Game/MercActors/racer") };
				ARM.Get().ScanPathsSynchronous(ScanP, true);
				FARFilter Flt;
				Flt.PackagePaths.Add(FName(TEXT("/Game/MercActors/racer")));
				Flt.bRecursivePaths = true;
				Flt.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());
				TArray<FAssetData> Found;
				ARM.Get().GetAssets(Flt, Found);
				if (Found.Num() > 0)
				{
					ZoomerSkel = Cast<USkeletalMesh>(Found[0].GetSoftObjectPath().TryLoad());
				}
			}
		}

		if (ZoomerSkel)
		{
			LobbyPreviewZoomer->ConfigureModel(TEXT("racer"), ZoomerSkel, nullptr);
			LobbyPreviewZoomer->SetZoomerSkinIndex(ZoomerSkinIdx);
			LastPreviewZoomerSkinConfigured = ZoomerSkinIdx;
			UE_LOG(LogJakBridge, Log, TEXT("[LobbyStudio] Preview Zoomer ready (skin=%d '%s') -> %s"),
				ZoomerSkinIdx, *GetZoomerSkinLabel(ZoomerSkinIdx), *ZoomerSkel->GetPathName());
		}
	}

	LobbyPreviewZoomer->SetActorHiddenInGame(false);

	const FVector JakLoc = FJakCoordMath::GoalPosToUE(Frame.world.jak_pos);
	FVector CamDir = FJakCoordMath::GoalDirToUE(Frame.camera.inv_camera_rot[2]).GetSafeNormal2D();
	if (CamDir.IsNearlyZero())
	{
		CamDir = FVector::ForwardVector;
	}
	const FVector ToJak2D = -CamDir;
	const FVector CamRight = FVector::CrossProduct(FVector::UpVector, ToJak2D).GetSafeNormal();
	const FVector TargetXY = JakLoc + CamRight * 300.0f - CamDir * 25.0f;

	float GroundZ = static_cast<float>(JakLoc.Z);
	FHitResult Hit;
	FCollisionQueryParams QParams(TEXT("LobbyStudioGroundTrace"), false);
	QParams.AddIgnoredActor(LobbyPreviewZoomer);
	for (const auto& Pair : ActiveActors)
	{
		if (Pair.Value) QParams.AddIgnoredActor(Pair.Value.Get());
	}
	if (World->LineTraceSingleByChannel(Hit, FVector(TargetXY.X, TargetXY.Y, JakLoc.Z + 220.0f), FVector(TargetXY.X, TargetXY.Y, JakLoc.Z - 320.0f), ECC_WorldStatic, QParams))
	{
		GroundZ = Hit.ImpactPoint.Z;
	}

	static const float kHoverClearanceCm[8] = { 108.0f, 154.0f, 174.0f, 108.0f, 215.0f, 166.0f, 84.0f, 104.0f };
	const float HoverBase = kHoverClearanceCm[FMath::Clamp(ZoomerSkinIdx, 0, 7)];
	const float BobZ = FMath::Sin(static_cast<float>(LobbyStudioTimeSec) * 2.4f) * 6.5f;
	LobbyPreviewZoomerLocUE = FVector(TargetXY.X, TargetXY.Y, GroundZ + HoverBase + BobZ);

	float Steer = 0.0f;
	float Throttle = 0.25f;
	float Brake = 0.0f;
	float BankRollDeg = 0.0f;
	float PitchDeg = 0.0f;
	bool bParkedIdle = true;
	float StudioDamageAlpha = 0.0f;

	switch (LobbyStudioZoomerTestIdx)
	{
		case 1: // Full Boost
			Throttle = 1.0f;
			PitchDeg = 4.5f;
			bParkedIdle = false;
			break;
		case 2: // Steer Left
			Steer = -1.0f;
			Throttle = 0.65f;
			BankRollDeg = -14.0f;
			bParkedIdle = false;
			break;
		case 3: // Steer Right
			Steer = 1.0f;
			Throttle = 0.65f;
			BankRollDeg = 14.0f;
			bParkedIdle = false;
			break;
		case 4: // Airbrake
			Throttle = 0.14f;
			Brake = 1.0f;
			PitchDeg = -6.0f;
			bParkedIdle = false;
			break;
		case 5: // Overheat Smoke
			Throttle = 0.45f;
			bParkedIdle = false;
			StudioDamageAlpha = 0.92f;
			break;
		case 6: // Explode!
			Throttle = 0.85f;
			bParkedIdle = false;
			break;
		default: // Idle Hover
			break;
	}

	LobbyPreviewZoomer->SetZoomerDamageAlpha(StudioDamageAlpha);

	// Face away from Jak (+CamRight) at a 3/4 angle so long front forks never brush Daxter AND rear thruster flame cones shine clearly!
	const FVector FaceDir = (CamRight * 0.78f + CamDir * 0.62f).GetSafeNormal2D();
	const float BaseYaw = FMath::RadiansToDegrees(FMath::Atan2(-FaceDir.X, FaceDir.Y));
	const FQuat BaseRot = FRotator(0.0f, BaseYaw, 0.0f).Quaternion();
	const FQuat TiltRot = (FQuat(FVector::YAxisVector, FMath::DegreesToRadians(BankRollDeg)) *
		FQuat(FVector::XAxisVector, FMath::DegreesToRadians(PitchDeg))).GetNormalized();
	// All 8 zoomers now have their visual hull centered at local Y ~= -118 cm behind bone 3 (+Y = FaceDir).
	const FVector PreviewRootLoc = LobbyPreviewZoomerLocUE + FaceDir * 118.0f;
	const FTransform PreviewXf((BaseRot * TiltRot).GetNormalized(), PreviewRootLoc, FVector::OneVector);

	if (LobbyStudioZoomerTestIdx == 6)
	{
		const bool bJustEntered = (LastStudioZoomerTestIdx != 6) || (LastStudioExplodeSkinIdx != ZoomerSkinIdx);
		const bool bExplodingNow = (ExplodingZoomerVisual && ExplodingZoomerVisual->IsZoomerExploding());
		if (bJustEntered || (!bExplodingNow && StudioExplodeCooldownSec <= 0.0f))
		{
			SpawnAndTriggerZoomerExplosion(ZoomerSkinIdx, PreviewXf, FVector::ZeroVector);
			LastStudioExplodeSkinIdx = ZoomerSkinIdx;
			StudioExplodeCooldownSec = 1.15f;
		}
		if (ExplodingZoomerVisual && ExplodingZoomerVisual->IsZoomerExploding())
		{
			LobbyPreviewZoomer->SetActorHiddenInGame(true);
		}
		else
		{
			StudioExplodeCooldownSec -= FMath::Clamp(DeltaTime, 0.0f, 0.1f);
			LobbyPreviewZoomer->SetActorHiddenInGame(false);
			LobbyPreviewZoomer->ApplyZoomerProceduralPoseAndVfx(
				PreviewXf, Steer, BankRollDeg / 20.0f, Throttle, Brake, static_cast<float>(LobbyStudioTimeSec), bParkedIdle);
		}
	}
	else
	{
		if (ExplodingZoomerVisual)
		{
			ExplodingZoomerVisual->Destroy();
			ExplodingZoomerVisual = nullptr;
		}
		LastStudioExplodeSkinIdx = -1;
		StudioExplodeCooldownSec = 0.0f;
		LobbyPreviewZoomer->SetActorHiddenInGame(false);
		LobbyPreviewZoomer->ApplyZoomerProceduralPoseAndVfx(
			PreviewXf,
			Steer,
			BankRollDeg / 20.0f,
			Throttle,
			Brake,
			static_cast<float>(LobbyStudioTimeSec),
			bParkedIdle);
	}
	LastStudioZoomerTestIdx = LobbyStudioZoomerTestIdx;
}
