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
		if (UGameInstance* GI = GetGameInstance())
		{
			if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
			{
				Bridge->SetAmbientLauncherMode(true);
				Bridge->StartBridgeForGame(EJakGameId::Jak1, TEXT("village1"));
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

		FString ShotPath;
		if (World && FParse::Value(FCommandLine::Get(), TEXT("JakAutoShot="), ShotPath) && !ShotPath.IsEmpty())
		{
			World->GetTimerManager().SetTimer(
				AutoShotTimerHandle,
				[ShotPath]()
				{
					UE_LOG(LogJakBridge, Log, TEXT("[AutoShot] Capturing Live Ambient Trilogy Hub (%s)"), *ShotPath);
					FScreenshotRequest::RequestScreenshot(ShotPath, true, false);
				},
				8.0f,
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
				9.5f,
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
	UnmountTrilogyLauncher();
	Super::EndPlay(EndPlayReason);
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

	SAssignNew(LauncherWidget, SJakTrilogyLauncher)
		.bInitialDevMode(bInitialDevMode)
		.BridgeSubsystem(InitBridge)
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
