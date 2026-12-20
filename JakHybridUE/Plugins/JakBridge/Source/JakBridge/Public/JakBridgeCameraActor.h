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

	void SetLobbyStudioCamera(bool bActive, float OrbitOffsetDeg, int32 FocusTarget);
	void SetMarketingZoomerCam(bool bActive, float YawOffsetDeg = 35.0f, float DistCm = 460.0f, float HeightCm = 115.0f);
	void TriggerCameraShake(float IntensityCm = 26.0f, float DurationSec = 0.65f);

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

	bool bLobbyStudioCamera = false;
	float StudioOrbitOffsetDeg = 0.0f;
	int32 StudioFocusTarget = 0; // 0=All Three, 1=Jak & Daxter, 2=Zoomer
	bool bMarketingZoomerCam = false;
	float MarketingCamYawDeg = 35.0f;
	float MarketingCamDistCm = 460.0f;
	float MarketingCamHeightCm = 115.0f;
	float ShakeTimeRemaining = 0.0f;
	float ShakeDuration = 0.65f;
	float ShakeIntensityCm = 0.0f;
	float ShakePhase = 0.0f;
	TWeakObjectPtr<class AJakBridgeWorldManager> CachedWorldManager;
};
