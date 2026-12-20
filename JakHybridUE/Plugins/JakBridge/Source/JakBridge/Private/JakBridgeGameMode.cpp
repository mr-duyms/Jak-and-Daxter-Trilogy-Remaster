#include "JakBridgeGameMode.h"
#include "JakBridgeCameraActor.h"
#include "JakBridgeHUD.h"
#include "JakBridgeModule.h"
#include "JakBridgeSubsystem.h"
#include "JakBridgeWorldManager.h"
#include "SJakTrilogyLauncher.h"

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
		}
	}

	if (World)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		World->SpawnActor<AJakBridgeCameraActor>(AJakBridgeCameraActor::StaticClass(), FTransform::Identity, Params);
		World->SpawnActor<AJakBridgeWorldManager>(AJakBridgeWorldManager::StaticClass(), FTransform::Identity, Params);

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
