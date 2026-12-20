#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Engine/EngineTypes.h"
#include "JakBridgeSubsystem.h"
#include "JakBridgeGameMode.generated.h"

class SJakTrilogyLauncher;
class SWidget;

UCLASS()
class JAKBRIDGE_API AJakBridgeGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AJakBridgeGameMode();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void MountTrilogyLauncher();
	void UnmountTrilogyLauncher();
	bool SwitchLobbyBackdropGame(EJakGameId TargetGame);
	void AdvanceLobbyCaptureQueue();
	void PollLobbyCaptureQueue();

	TSharedPtr<SJakTrilogyLauncher> LauncherWidget;
	TSharedPtr<SWidget> LauncherViewportHost;
	FTimerHandle LobbySwitchTimerHandle;
	FTimerHandle LobbyCapturePollHandle;
	FTimerHandle AutoShotTimerHandle;
	FTimerHandle AutoExitTimerHandle;
	TArray<EJakGameId> CaptureQueue;
	int32 CaptureQueueIdx = 0;
	double CaptureGameStartSec = 0.0;
};
