#include "JakBridgeGameMode.h"
#include "JakBridgeCameraActor.h"
#include "JakBridgeHUD.h"
#include "JakBridgeModule.h"
#include "JakBridgeSubsystem.h"
#include "JakBridgeWorldManager.h"
#include "JakCoordMath.h"
#include "SJakTrilogyLauncher.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#include "Widgets/SWeakWidget.h"

AJakBridgeGameMode::AJakBridgeGameMode()
{
	DefaultPawnClass = nullptr;
	HUDClass = AJakBridgeHUD::StaticClass();
}

void AJakBridgeGameMode::BeginPlay()
{
	Super::BeginPlay();

	UWorld* World = GetWorld();
	const FString MapName = World ? World->GetMapName() : FString();

	if (MapName.Contains(TEXT("L_JakTrilogy_Launcher")))
	{
		auto ParseLobbyGameArg = [](const FString& Arg) -> EJakGameId
		{
			const FString Lower = Arg.ToLower().TrimStartAndEnd();
			if (Lower == TEXT("jak2") || Lower == TEXT("2")) return EJakGameId::Jak2;
			if (Lower == TEXT("jak3") || Lower == TEXT("3")) return EJakGameId::Jak3;
			if (Lower == TEXT("jakx") || Lower == TEXT("4")) return EJakGameId::JakX;
			return EJakGameId::Jak1;
		};

		EJakGameId InitialLobbyGame = EJakGameId::Jak1;
		FString LobbyGameArg;
		bool bHasExplicitLobbyGame = false;
		if (FParse::Value(FCommandLine::Get(), TEXT("JakLobbyGame="), LobbyGameArg) && !LobbyGameArg.IsEmpty())
		{
			InitialLobbyGame = ParseLobbyGameArg(LobbyGameArg);
			bHasExplicitLobbyGame = true;
		}
		else if (UGameInstance* GI = GetGameInstance())
		{
			if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
			{
				const FJakTrilogyCampaignState Campaign = Bridge->LoadTrilogyCampaign();
				if (Campaign.bHasSavedProgress && Bridge->IsGameReady(Campaign.LastGame))
				{
					InitialLobbyGame = Campaign.LastGame;
				}
			}
		}

		if (FParse::Param(FCommandLine::Get(), TEXT("JakCaptureLobbyScenes")))
		{
			CaptureQueue.Empty();
			CaptureQueueIdx = 0;
			FString SingleGameArg;
			if (FParse::Value(FCommandLine::Get(), TEXT("JakCaptureLobbyGame="), SingleGameArg) && !SingleGameArg.IsEmpty())
			{
				CaptureQueue.Add(ParseLobbyGameArg(SingleGameArg));
			}
			else
			{
				CaptureQueue = { EJakGameId::Jak1, EJakGameId::Jak2, EJakGameId::Jak3, EJakGameId::JakX };
			}
			if (UGameInstance* GI = GetGameInstance())
			{
				if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
				{
					Bridge->SetAmbientLauncherMode(true);
				}
			}
			if (World)
			{
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				World->SpawnActor<AJakBridgeCameraActor>(AJakBridgeCameraActor::StaticClass(), FTransform::Identity, Params);
				World->SpawnActor<AJakBridgeWorldManager>(AJakBridgeWorldManager::StaticClass(), FTransform::Identity, Params);
			}
			AdvanceLobbyCaptureQueue();
			if (World)
			{
				World->GetTimerManager().SetTimer(
					LobbyCapturePollHandle,
					this,
					&AJakBridgeGameMode::PollLobbyCaptureQueue,
					0.5f,
					true);
			}
			return;
		}

		if (UGameInstance* GI = GetGameInstance())
		{
			if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
			{
				Bridge->SetAmbientLauncherMode(true);
				if (!Bridge->SwitchAmbientLobbyGame(InitialLobbyGame))
				{
					Bridge->SwitchAmbientLobbyGame(EJakGameId::Jak1);
				}
			}
		}

		if (World)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			World->SpawnActor<AJakBridgeCameraActor>(AJakBridgeCameraActor::StaticClass(), FTransform::Identity, Params);
			World->SpawnActor<AJakBridgeWorldManager>(AJakBridgeWorldManager::StaticClass(), FTransform::Identity, Params);
		}

		MountTrilogyLauncher();

		FString SwitchToArg;
		const bool bHasSwitchTo = World && FParse::Value(FCommandLine::Get(), TEXT("JakLobbySwitchTo="), SwitchToArg) && !SwitchToArg.IsEmpty();
		if (bHasSwitchTo)
		{
			const EJakGameId SwitchTarget = ParseLobbyGameArg(SwitchToArg);
			World->GetTimerManager().SetTimer(
				LobbySwitchTimerHandle,
				[this, SwitchTarget]()
				{
					if (SwitchLobbyBackdropGame(SwitchTarget) && LauncherWidget.IsValid())
					{
						LauncherWidget->SyncExternalBackdropGame(SwitchTarget);
					}
				},
				6.0f,
				false);
		}

		FString ShotPath;
		if (World && FParse::Value(FCommandLine::Get(), TEXT("JakAutoShot="), ShotPath) && !ShotPath.IsEmpty())
		{
			float ShotDelaySec = bHasSwitchTo ? 20.0f : ((InitialLobbyGame != EJakGameId::Jak1 || bHasExplicitLobbyGame) ? 12.0f : 8.0f);
			FParse::Value(FCommandLine::Get(), TEXT("JakAutoShotSec="), ShotDelaySec);
			ShotDelaySec = FMath::Max(2.0f, ShotDelaySec);
			World->GetTimerManager().SetTimer(
				AutoShotTimerHandle,
				[ShotPath]()
				{
					UE_LOG(LogJakBridge, Log, TEXT("[AutoShot] Capturing Live Ambient Trilogy Hub (%s)"), *ShotPath);
					FScreenshotRequest::RequestScreenshot(ShotPath, true, false);
				},
				ShotDelaySec,
				false);
			World->GetTimerManager().SetTimer(
				AutoExitTimerHandle,
				[this]()
				{
					if (UGameInstance* GI = GetGameInstance())
					{
						if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
						{
							Bridge->SetAmbientLauncherMode(false);
							Bridge->StopBridge();
						}
					}
					FGenericPlatformMisc::RequestExit(false);
				},
				ShotDelaySec + 1.5f,
				false);
		}
		return;
	}

	EJakGameId TargetGame = EJakGameId::Jak1;
	FString GameArg;
	if (FParse::Value(FCommandLine::Get(), TEXT("JakGame="), GameArg))
	{
		GameArg = GameArg.ToLower().TrimStartAndEnd();
		if (GameArg == TEXT("jak2") || GameArg == TEXT("2")) TargetGame = EJakGameId::Jak2;
		else if (GameArg == TEXT("jak3") || GameArg == TEXT("3")) TargetGame = EJakGameId::Jak3;
		else if (GameArg == TEXT("jakx") || GameArg == TEXT("4")) TargetGame = EJakGameId::JakX;
		else TargetGame = EJakGameId::Jak1;
	}
	else if (MapName.Contains(TEXT("Jak2")))
	{
		TargetGame = EJakGameId::Jak2;
	}
	else if (MapName.Contains(TEXT("Jak3")))
	{
		TargetGame = EJakGameId::Jak3;
	}
	else if (MapName.Contains(TEXT("JakX")))
	{
		TargetGame = EJakGameId::JakX;
	}

	FString StartLevel = (TargetGame == EJakGameId::Jak1) ? TEXT("village1") : TEXT("");
	FParse::Value(FCommandLine::Get(), TEXT("JakStartLevel="), StartLevel);
	if (UGameInstance* GI = GetGameInstance())
	{
		if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
		{
			if (Bridge->GetNextLaunchStoryIntro() || Bridge->GetNextLaunchMode() == EJakLaunchMode::OriginalTitle)
			{
				StartLevel.Empty();
			}
			Bridge->SetAmbientLauncherMode(false);
			Bridge->StartBridgeForGame(TargetGame, StartLevel);
			if (FParse::Value(FCommandLine::Get(), TEXT("JakAutoZoomerMarketing="), MarketingOutDir) && !MarketingOutDir.IsEmpty())
			{
				MarketingWarpName = TEXT("firecanyon-start");
				FParse::Value(FCommandLine::Get(), TEXT("JakMarketingWarp="), MarketingWarpName);
				bMarketingWarpSent = false;
			}
		}
	}

	if (World)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		World->SpawnActor<AJakBridgeCameraActor>(AJakBridgeCameraActor::StaticClass(), FTransform::Identity, Params);
		World->SpawnActor<AJakBridgeWorldManager>(AJakBridgeWorldManager::StaticClass(), FTransform::Identity, Params);

		if (!MarketingOutDir.IsEmpty())
		{
			GAreScreenMessagesEnabled = false;
			MarketingPhase = 0;
			MarketingShotIdx = 0;
			MarketingTickCount = 0;
			bMarketingTeleported = false;
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Started capture -> %s"), *MarketingOutDir);
			World->GetTimerManager().SetTimer(
				MarketingCaptureTimerHandle,
				this,
				&AJakBridgeGameMode::TickZoomerMarketingCapture,
				0.25f,
				true);
			return;
		}

		FString ShotPath;
		if (FParse::Value(FCommandLine::Get(), TEXT("JakAutoShot="), ShotPath) && !ShotPath.IsEmpty() &&
			!FParse::Param(FCommandLine::Get(), TEXT("JakAutoPulseStart")) &&
			FCString::Stristr(FCommandLine::Get(), TEXT("JakAutoVerifyBoat=")) == nullptr)
		{
			const bool bIncludeHud = FParse::Param(FCommandLine::Get(), TEXT("JakDevMode")) ||
				FParse::Param(FCommandLine::Get(), TEXT("JakAutoShotWithUI")) ||
				FParse::Param(FCommandLine::Get(), TEXT("JakNewGame"));
			float AutoShotDelaySec = 10.0f;
			FParse::Value(FCommandLine::Get(), TEXT("JakAutoShotSec="), AutoShotDelaySec);
			AutoShotDelaySec = FMath::Max(2.0f, AutoShotDelaySec);
			World->GetTimerManager().SetTimer(
				AutoShotTimerHandle,
				[ShotPath, bIncludeHud]()
				{
					UE_LOG(LogJakBridge, Log, TEXT("[AutoShot] Capturing World (%s)"), *ShotPath);
					FScreenshotRequest::RequestScreenshot(ShotPath, bIncludeHud, false);
				},
				AutoShotDelaySec,
				false);
			World->GetTimerManager().SetTimer(
				AutoExitTimerHandle,
				[this]()
				{
					if (UGameInstance* GI = GetGameInstance())
					{
						if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
						{
							Bridge->StopBridge();
						}
					}
					FGenericPlatformMisc::RequestExit(false);
				},
				AutoShotDelaySec + 1.5f,
				false);
		}
	}
}

void AJakBridgeGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(LobbySwitchTimerHandle);
		World->GetTimerManager().ClearTimer(LobbyCapturePollHandle);
		World->GetTimerManager().ClearTimer(AutoShotTimerHandle);
		World->GetTimerManager().ClearTimer(AutoExitTimerHandle);
		World->GetTimerManager().ClearTimer(MarketingCaptureTimerHandle);
	}
	UnmountTrilogyLauncher();
	Super::EndPlay(EndPlayReason);
}

void AJakBridgeGameMode::AdvanceLobbyCaptureQueue()
{
	UJakBridgeSubsystem* Bridge = nullptr;
	if (UGameInstance* GI = GetGameInstance())
	{
		Bridge = GI->GetSubsystem<UJakBridgeSubsystem>();
	}
	if (!Bridge)
	{
		FGenericPlatformMisc::RequestExit(false);
		return;
	}

	while (CaptureQueueIdx < CaptureQueue.Num())
	{
		const EJakGameId Game = CaptureQueue[CaptureQueueIdx++];
		if (Bridge->BeginLobbySceneCapture(Game))
		{
			CaptureGameStartSec = FPlatformTime::Seconds();
			UE_LOG(LogJakBridge, Log, TEXT("[LobbyCapture] Queue %d/%d started: %s"),
				CaptureQueueIdx, CaptureQueue.Num(), *UJakBridgeSubsystem::GetGameCliName(Game));
			return;
		}
		UE_LOG(LogJakBridge, Warning, TEXT("[LobbyCapture] Queue %d/%d skipped: %s"),
			CaptureQueueIdx, CaptureQueue.Num(), *UJakBridgeSubsystem::GetGameCliName(Game));
	}

	UE_LOG(LogJakBridge, Log, TEXT("[LobbyCapture] All queued lobby scenes complete! Exiting."));
	Bridge->SetAmbientLauncherMode(false);
	Bridge->StopBridge();
	FGenericPlatformMisc::RequestExit(false);
}

void AJakBridgeGameMode::PollLobbyCaptureQueue()
{
	UJakBridgeSubsystem* Bridge = nullptr;
	if (UGameInstance* GI = GetGameInstance())
	{
		Bridge = GI->GetSubsystem<UJakBridgeSubsystem>();
	}
	if (!Bridge)
	{
		return;
	}
	const double Elapsed = FPlatformTime::Seconds() - CaptureGameStartSec;
	const bool bDone = Bridge->IsLobbySceneCaptureComplete();
	if (bDone || Elapsed >= 55.0)
	{
		UE_LOG(LogJakBridge, Log, TEXT("[LobbyCapture] Finishing %s (done=%d, elapsed=%.1fs, has_scene=%d, has_music=%d)"),
			*UJakBridgeSubsystem::GetGameCliName(Bridge->GetActiveGameId()),
			bDone ? 1 : 0, Elapsed,
			Bridge->HasIsolatedLobbyScene(Bridge->GetActiveGameId()) ? 1 : 0,
			Bridge->HasLobbyMusicFile(Bridge->GetActiveGameId()) ? 1 : 0);
		Bridge->StopBridge();
		AdvanceLobbyCaptureQueue();
	}
}

bool AJakBridgeGameMode::SwitchLobbyBackdropGame(EJakGameId TargetGame)
{
	if (UGameInstance* GameInst = GetGameInstance())
	{
		if (UJakBridgeSubsystem* Bridge = GameInst->GetSubsystem<UJakBridgeSubsystem>())
		{
			return Bridge->SwitchAmbientLobbyGame(TargetGame);
		}
	}
	return false;
}

void AJakBridgeGameMode::MountTrilogyLauncher()
{
	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport || LauncherWidget.IsValid())
	{
		return;
	}

	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* InitBridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	const bool bInitialDevMode = InitBridge ? InitBridge->IsDevModeEnabled() : FParse::Param(FCommandLine::Get(), TEXT("JakDevMode"));
	const EJakGameId InitialBackdrop = InitBridge ? InitBridge->GetActiveGameId() : EJakGameId::Jak1;

	SAssignNew(LauncherWidget, SJakTrilogyLauncher)
		.bInitialDevMode(bInitialDevMode)
		.BridgeSubsystem(InitBridge)
		.InitialBackdropGame(InitialBackdrop)
		.OnSwitchBackdrop_Lambda([this](EJakGameId TargetGame)
		{
			return SwitchLobbyBackdropGame(TargetGame);
		})
		.OnToggleDevMode_Lambda([this](bool bNewDevMode)
		{
			if (UGameInstance* GameInst = GetGameInstance())
			{
				if (UJakBridgeSubsystem* Bridge = GameInst->GetSubsystem<UJakBridgeSubsystem>())
				{
					Bridge->SetDevModeEnabled(bNewDevMode);
				}
			}
		})
		.OnCharacterSkinChanged_Lambda([this](EJakGameId TargetGame, int32 SkinIdx)
		{
			if (UWorld* W = GetWorld())
			{
				for (TActorIterator<AJakBridgeWorldManager> It(W); It; ++It)
				{
					It->SetCharacterSkinForGame(TargetGame, SkinIdx);
					break;
				}
			}
		})
		.OnDaxterSkinChanged_Lambda([this](EJakGameId TargetGame, int32 SkinIdx)
		{
			if (UWorld* W = GetWorld())
			{
				for (TActorIterator<AJakBridgeWorldManager> It(W); It; ++It)
				{
					It->SetDaxterSkinForGame(TargetGame, SkinIdx);
					break;
				}
			}
		})
		.OnZoomerSkinChanged_Lambda([this](int32 SkinIdx)
		{
			if (UWorld* W = GetWorld())
			{
				for (TActorIterator<AJakBridgeWorldManager> It(W); It; ++It)
				{
					It->SetZoomerSkin(SkinIdx);
					break;
				}
			}
		})
		.OnStudioStateChanged_Lambda([this](bool bActive, int32 EcoTestIdx, int32 ZoomerTestIdx, int32 TodIdx)
		{
			if (UWorld* W = GetWorld())
			{
				for (TActorIterator<AJakBridgeWorldManager> It(W); It; ++It)
				{
					It->SetLobbyStudioMode(bActive);
					It->SetLobbyStudioEcoTest(EcoTestIdx);
					It->SetLobbyStudioZoomerTest(ZoomerTestIdx);
					It->SetLobbyStudioTimeOfDay(TodIdx);
					break;
				}
			}
		})
		.OnStudioCameraChanged_Lambda([this](bool bActive, float OrbitDeg, int32 FocusTarget)
		{
			if (UWorld* W = GetWorld())
			{
				for (TActorIterator<AJakBridgeCameraActor> It(W); It; ++It)
				{
					It->SetLobbyStudioCamera(bActive, OrbitDeg, FocusTarget);
					break;
				}
			}
		})
		.OnEyeModeChanged_Lambda([this](bool bHighResEyes)
		{
			if (UWorld* W = GetWorld())
			{
				for (TActorIterator<AJakBridgeWorldManager> It(W); It; ++It)
				{
					It->SetUseHighResEyes(bHighResEyes);
					break;
				}
			}
		})
		.OnSelectGame_Lambda([this](EJakGameId ChosenGame, EJakLaunchMode LaunchMode, FString OptionalCheckpoint)
		{
			UWorld* W = GetWorld();
			UnmountTrilogyLauncher();
			if (W)
			{
				if (APlayerController* PC = W->GetFirstPlayerController())
				{
					FInputModeGameOnly Mode;
					PC->SetInputMode(Mode);
					PC->bShowMouseCursor = false;
				}
				if (UGameInstance* GameInst = GetGameInstance())
				{
					if (UJakBridgeSubsystem* Bridge = GameInst->GetSubsystem<UJakBridgeSubsystem>())
					{
						Bridge->TransitionToTrilogyChapterWithMode(W, ChosenGame, LaunchMode, OptionalCheckpoint);
						return;
					}
				}
				const TCHAR* TargetMap = TEXT("/Game/Maps/L_JakWorld_Hybrid");
				if (ChosenGame == EJakGameId::Jak2) TargetMap = TEXT("/Game/Jak2/Maps/L_Jak2World_Hybrid");
				else if (ChosenGame == EJakGameId::Jak3) TargetMap = TEXT("/Game/Jak3/Maps/L_Jak3World_Hybrid");
				else if (ChosenGame == EJakGameId::JakX) TargetMap = TEXT("/Game/JakX/Maps/L_JakXWorld_Hybrid");
				UGameplayStatics::OpenLevel(W, FName(TargetMap));
			}
		})
		.OnQuit_Lambda([this]()
		{
			if (UGameInstance* GameInst = GetGameInstance())
			{
				if (UJakBridgeSubsystem* Bridge = GameInst->GetSubsystem<UJakBridgeSubsystem>())
				{
					Bridge->SetAmbientLauncherMode(false);
					Bridge->StopBridge();
				}
			}
			FGenericPlatformMisc::RequestExit(false);
		});

	LauncherViewportHost = SNew(SWeakWidget).PossiblyNullContent(LauncherWidget);
	Viewport->AddViewportWidgetContent(LauncherViewportHost.ToSharedRef(), 100);

	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		FInputModeUIOnly Mode;
		Mode.SetWidgetToFocus(LauncherWidget);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		PC->SetInputMode(Mode);
		PC->bShowMouseCursor = true;
	}
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(LauncherWidget);
	}

	FString StudioShotPath;
	if (FParse::Value(FCommandLine::Get(), TEXT("JakAutoStudioShot="), StudioShotPath) && !StudioShotPath.IsEmpty())
	{
		int32 ZSkin = 0, ZTest = 0, EcoTest = 0, TodIdx = 0, FocusIdx = 0;
		float OrbitDeg = 0.0f;
		float ShotSec = 8.5f;
		FParse::Value(FCommandLine::Get(), TEXT("JakAutoStudioZoomer="), ZSkin);
		FParse::Value(FCommandLine::Get(), TEXT("JakAutoStudioZoomerTest="), ZTest);
		FParse::Value(FCommandLine::Get(), TEXT("JakAutoStudioEco="), EcoTest);
		FParse::Value(FCommandLine::Get(), TEXT("JakAutoStudioTod="), TodIdx);
		FParse::Value(FCommandLine::Get(), TEXT("JakAutoStudioFocus="), FocusIdx);
		FParse::Value(FCommandLine::Get(), TEXT("JakAutoStudioOrbit="), OrbitDeg);
		FParse::Value(FCommandLine::Get(), TEXT("JakAutoShotSec="), ShotSec);
		ShotSec = FMath::Max(3.5f, ShotSec);

		FTimerHandle OpenHandle;
		World->GetTimerManager().SetTimer(
			OpenHandle,
			[this, ZSkin, ZTest, EcoTest, TodIdx, FocusIdx, OrbitDeg]()
			{
				if (LauncherWidget.IsValid())
				{
					LauncherWidget->OpenStudioFromCLI(ZSkin, ZTest, EcoTest, TodIdx, FocusIdx, OrbitDeg);
				}
			},
			1.2f,
			false);

		World->GetTimerManager().SetTimer(
			AutoShotTimerHandle,
			[StudioShotPath]()
			{
				UE_LOG(LogJakBridge, Log, TEXT("[AutoStudioShot] Capturing %s"), *StudioShotPath);
				FScreenshotRequest::RequestScreenshot(StudioShotPath, true, false);
			},
			ShotSec,
			false);

		World->GetTimerManager().SetTimer(
			AutoExitTimerHandle,
			[this]()
			{
				if (UGameInstance* GameInst = GetGameInstance())
				{
					if (UJakBridgeSubsystem* Bridge = GameInst->GetSubsystem<UJakBridgeSubsystem>())
					{
						Bridge->StopBridge();
					}
				}
				FGenericPlatformMisc::RequestExit(false);
			},
			ShotSec + 1.5f,
			false);
	}
}

void AJakBridgeGameMode::TickZoomerMarketingCapture()
{
	UWorld* World = GetWorld();
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	if (!World || !Bridge)
	{
		return;
	}

	AJakBridgeWorldManager* WorldMgr = nullptr;
	for (TActorIterator<AJakBridgeWorldManager> It(World); It; ++It)
	{
		WorldMgr = *It;
		break;
	}
	AJakBridgeCameraActor* CamActor = nullptr;
	for (TActorIterator<AJakBridgeCameraActor> It(World); It; ++It)
	{
		CamActor = *It;
		break;
	}
	if (!WorldMgr || !CamActor)
	{
		return;
	}

	struct FMarketingShotSpec
	{
		int32 SkinIdx;
		const TCHAR* Filename;
		float YawDeg;
		float DistCm;
		float HeightCm;
		bool bActionThrottle;
	};
	static const FMarketingShotSpec kShots[] = {
		{ 1, TEXT("01_bikea_front34.png"),              52.0f, 760.0f, 130.0f, false },
		{ 2, TEXT("02_bikeb_front34.png"),              52.0f, 760.0f, 130.0f, false },
		{ 3, TEXT("03_bikec_front34.png"),              52.0f, 780.0f, 130.0f, false },
		{ 4, TEXT("04_crimson_bike_front34.png"),       52.0f, 880.0f, 140.0f, false },
		{ 5, TEXT("05_race_bike_a_front34.png"),        52.0f, 780.0f, 130.0f, false },
		{ 6, TEXT("06_race_bike_b_front34.png"),        52.0f, 780.0f, 130.0f, false },
		{ 7, TEXT("07_race_bike_c_front34.png"),        52.0f, 840.0f, 135.0f, false },
		{ 4, TEXT("08_crimson_bike_action_rear34.png"), -132.0f, 820.0f, 175.0f, true },
		{ 7, TEXT("09_race_bike_c_action_rear34.png"),  -132.0f, 780.0f, 165.0f, true },
	};
	constexpr int32 kNumShots = static_cast<int32>(UE_ARRAY_COUNT(kShots));

	MarketingTickCount++;

	if (MarketingPhase == 0) // Wait for village1+beach boot, send delayed warp to firecanyon-start, hold L3 unlock, configure skins
	{
		if (!Bridge->HasValidFrame())
		{
			return;
		}
		if (!bMarketingWarpSent)
		{
			if (Bridge->GetCurrentFrame().frame_seq >= 160u && !MarketingWarpName.IsEmpty())
			{
				bMarketingWarpSent = true;
				Bridge->SendContinueWarp(MarketingWarpName);
				UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Sent delayed warp '%s' at seq=%llu"),
					*MarketingWarpName, Bridge->GetCurrentFrame().frame_seq);
			}
			return;
		}

		Bridge->SetSyntheticInputOverride(true, JAK_BTN_L3, 127, 127, 127, 127);
		if (WorldMgr->HasLiveRacer() && WorldMgr->GetLastRacerGoalMeters().SizeSquared() > 1.0f)
		{
			WorldMgr->SetCharacterSkinForGame(EJakGameId::Jak1, 1); // Jak 2 Cutscene High-Res
			WorldMgr->SetDaxterSkinForGame(EJakGameId::Jak1, 2);    // Jak 3 High-Res (Classic)
			WorldMgr->SetUseHighResEyes(true);
			WorldMgr->SetZoomerSkin(1);
			Bridge->SendSetTimeOfDay(10.5f, true);
			const FVector G = WorldMgr->GetLastRacerGoalMeters();
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Phase 0->1: Racer ready at OG=(%.2f, %.2f, %.2f) m (seq=%llu)"),
				G.X, G.Y, G.Z, Bridge->GetCurrentFrame().frame_seq);
			MarketingPhase = 1;
			MarketingTickCount = 0;
			bMarketingTeleported = false;
			return;
		}
		if (MarketingTickCount >= 180)
		{
			UE_LOG(LogJakBridge, Error, TEXT("[MarketingCapture] Timeout waiting for racer (HasFrame=%d, HasRacer=%d, seq=%llu)"),
				Bridge->HasValidFrame() ? 1 : 0, WorldMgr->HasLiveRacer() ? 1 : 0, Bridge->GetCurrentFrame().frame_seq);
			Bridge->SetSyntheticInputOverride(false);
			Bridge->StopBridge();
			FGenericPlatformMisc::RequestExit(false);
		}
		return;
	}

	if (MarketingPhase == 1) // Unlock pad (L3), walk directly to pad (NO teleport), pulse CIRCLE near pad to mount
	{
		if (WorldMgr->IsRidingZoomerLive())
		{
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Phase 1->2: Mounted zoomer at tick %d! (%s)"),
				MarketingTickCount, *WorldMgr->GetLastRidingDebug());
			Bridge->SetSyntheticInputOverride(false);
			MarketingPhase = 2;
			MarketingTickCount = 0;
			return;
		}

		const JakBridgeFrameSlot& Frame = Bridge->GetCurrentFrame();
		const FVector RacerPos = WorldMgr->GetLastRacerRootXf().GetLocation();
		const FVector JakPos = FJakCoordMath::GoalPosToUE(Frame.world.jak_pos);
		const float Dist2D = FVector::Dist2D(RacerPos, JakPos);
		const FVector ToRacer = (RacerPos - JakPos).GetSafeNormal2D();
		FVector CamLoc; FRotator CamRot; float CamFov = 64.0f;
		FJakCoordMath::GoalCameraToUE(Frame.camera, CamLoc, CamRot, CamFov);
		const FVector CamFwd = CamRot.Vector().GetSafeNormal2D();
		const FVector CamRight = FVector::CrossProduct(FVector::UpVector, CamFwd).GetSafeNormal2D();
		const float FwdAmt = FVector::DotProduct(ToRacer, CamFwd);
		const float RightAmt = FVector::DotProduct(ToRacer, CamRight);
		const uint8 LX = static_cast<uint8>(FMath::Clamp(127.0f + RightAmt * 118.0f, 0.0f, 255.0f));
		const uint8 LY = static_cast<uint8>(FMath::Clamp(127.0f - FwdAmt * 118.0f, 0.0f, 255.0f));

		if ((MarketingTickCount % 8) == 0)
		{
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Phase1 tick=%d seq=%llu dist=%.0f LX=%u LY=%u mode=%d cut=%u: %s"),
				MarketingTickCount, Frame.frame_seq, Dist2D, LX, LY,
				static_cast<int32>(Frame.world.master_mode), Frame.camera.is_cutscene, *WorldMgr->GetLastRidingDebug());
		}

		if (MarketingTickCount < 120)
		{
			const uint16 Btn = JAK_BTN_L3 | ((Dist2D < 550.0f && (MarketingTickCount % 2) == 0) ? JAK_BTN_CIRCLE : 0);
			Bridge->SetSyntheticInputOverride(true, Btn, LX, LY, 127, 127);
		}
		else
		{
			UE_LOG(LogJakBridge, Error, TEXT("[MarketingCapture] Failed to mount zoomer after 120 ticks!"));
			Bridge->SetSyntheticInputOverride(false);
			Bridge->StopBridge();
			FGenericPlatformMisc::RequestExit(false);
		}
		return;
	}

	if (MarketingPhase == 2) // Clear pad slightly (steer left away from dark eco crate), then brake to a clean hover
	{
		if (MarketingTickCount <= 2)
		{
			Bridge->SetSyntheticInputOverride(true, JAK_BTN_CROSS, 90, 127, 127, 127);
			const JakBridgeFrameSlot& F2 = Bridge->GetCurrentFrame();
			const FVector J2 = FJakCoordMath::GoalPosToUE(F2.world.jak_pos);
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Phase2 tick=%d throttle JPos=(%.0f,%.0f,%.0f)"), MarketingTickCount, J2.X, J2.Y, J2.Z);
			return;
		}
		if (MarketingTickCount <= 4)
		{
			Bridge->SetSyntheticInputOverride(true, JAK_BTN_SQUARE, 127, 127, 127, 127);
			const JakBridgeFrameSlot& F2 = Bridge->GetCurrentFrame();
			const FVector J2 = FJakCoordMath::GoalPosToUE(F2.world.jak_pos);
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Phase2 tick=%d brake JPos=(%.0f,%.0f,%.0f)"), MarketingTickCount, J2.X, J2.Y, J2.Z);
			return;
		}
		Bridge->SetSyntheticInputOverride(false);
		CamActor->SetMarketingZoomerCam(true, kShots[0].YawDeg, kShots[0].DistCm, kShots[0].HeightCm);
		UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Phase 2->3: Capturing %d marketing shots"), kNumShots);
		MarketingPhase = 3;
		MarketingShotIdx = 0;
		MarketingTickCount = 0;
		return;
	}

	if (MarketingPhase == 3)
	{
		if (MarketingShotIdx >= kNumShots)
		{
			// Bonus proof shot: authentic Jak II joint-exploder flying-pieces explosion!
			MarketingPhase = 4;
			MarketingTickCount = 0;
			WorldMgr->TriggerMarketingZoomerExplosion(4);
			CamActor->SetMarketingZoomerCam(true, 45.0f, 920.0f, 185.0f);
			Bridge->SetSyntheticInputOverride(false);
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Phase 3->4: Triggered crimson_bike explosion proof shot"));
			return;
		}
		const FMarketingShotSpec& Shot = kShots[MarketingShotIdx];
		const int32 CaptureTick = Shot.bActionThrottle ? 4 : 5;
		if (MarketingTickCount == 1)
		{
			WorldMgr->SetZoomerSkin(Shot.SkinIdx);
			CamActor->SetMarketingZoomerCam(true, Shot.YawDeg, Shot.DistCm, Shot.HeightCm);
			if (Shot.bActionThrottle)
			{
				Bridge->SetSyntheticInputOverride(true, JAK_BTN_CROSS, 105, 127, 127, 127);
			}
			else
			{
				Bridge->SetSyntheticInputOverride(false);
			}
		}
		else if (MarketingTickCount == CaptureTick)
		{
			const FString OutPath = FPaths::Combine(MarketingOutDir, Shot.Filename);
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Shot %d/%d -> %s (skin=%d, riding=%d, %s)"),
				MarketingShotIdx + 1, kNumShots, *OutPath, Shot.SkinIdx,
				WorldMgr->IsRidingZoomerLive() ? 1 : 0, *WorldMgr->GetLastRidingDebug());
			FScreenshotRequest::RequestScreenshot(OutPath, false, false);
		}
		else if (Shot.bActionThrottle && MarketingTickCount >= 5 && MarketingTickCount <= 7)
		{
			Bridge->SetSyntheticInputOverride(true, JAK_BTN_SQUARE, 127, 127, 127, 127);
		}
		else if (MarketingTickCount >= 8)
		{
			Bridge->SetSyntheticInputOverride(false);
			MarketingShotIdx++;
			MarketingTickCount = 0;
		}
	}
	else if (MarketingPhase == 4)
	{
		if (MarketingTickCount == 2)
		{
			const FString LogsDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(MarketingOutDir, TEXT("../../logs")));
			const FString ExpPath = FPaths::Combine(LogsDir, TEXT("10_zoomer_explosion_proof.png"));
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Explosion proof -> %s"), *ExpPath);
			FScreenshotRequest::RequestScreenshot(ExpPath, false, false);
		}
		else if (MarketingTickCount >= 5)
		{
			UE_LOG(LogJakBridge, Log, TEXT("[MarketingCapture] Complete! Exiting."));
			Bridge->SetSyntheticInputOverride(false);
			Bridge->StopBridge();
			FGenericPlatformMisc::RequestExit(false);
		}
	}
}

void AJakBridgeGameMode::UnmountTrilogyLauncher()
{
	if (UWorld* World = GetWorld())
	{
		if (UGameViewportClient* Viewport = World->GetGameViewport())
		{
			if (LauncherViewportHost.IsValid())
			{
				Viewport->RemoveViewportWidgetContent(LauncherViewportHost.ToSharedRef());
			}
		}
	}
	LauncherViewportHost.Reset();
	LauncherWidget.Reset();
}
