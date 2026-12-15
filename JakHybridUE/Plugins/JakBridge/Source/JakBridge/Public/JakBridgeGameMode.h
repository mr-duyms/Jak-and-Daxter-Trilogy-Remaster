#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Engine/EngineTypes.h"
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

	TSharedPtr<SJakTrilogyLauncher> LauncherWidget;
	TSharedPtr<SWidget> LauncherViewportHost;
	FTimerHandle AutoShotTimerHandle;
	FTimerHandle AutoExitTimerHandle;
};
