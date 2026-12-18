#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JakBridgeSubsystem.h"
#include "JakBridgeCameraActor.generated.h"

class UCameraComponent;

UCLASS()
class JAKBRIDGE_API AJakBridgeCameraActor : public AActor
{
	GENERATED_BODY()

public:
	AJakBridgeCameraActor();

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

private:
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> CameraComponent;

	bool bHasPrevCam = false;
	bool bLoggedFirstCameraLock = false;
	FVector PrevCamLoc = FVector::ZeroVector;

	bool bHasAmbientLock = false;
	FVector AmbientBaseFront = FVector::ForwardVector;
	double AmbientStartTime = 0.0;
	EJakGameId LastAmbientGameId = EJakGameId::None;
	uint64 LastAmbientFrameSeq = 0;
	FVector LastAmbientJakLoc = FVector::ZeroVector;
};
