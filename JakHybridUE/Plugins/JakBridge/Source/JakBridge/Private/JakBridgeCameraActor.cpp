#include "JakBridgeCameraActor.h"
#include "JakBridgeModule.h"
#include "JakBridgeSubsystem.h"
#include "JakBridgeWorldManager.h"
#include "JakCoordMath.h"

#include "Camera/CameraComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"

void AJakBridgeCameraActor::SetLobbyStudioCamera(bool bActive, float OrbitOffsetDeg, int32 FocusTarget)
{
	bLobbyStudioCamera = bActive;
	StudioOrbitOffsetDeg = OrbitOffsetDeg;
	StudioFocusTarget = FMath::Clamp(FocusTarget, 0, 2);
}

void AJakBridgeCameraActor::SetMarketingZoomerCam(bool bActive, float YawOffsetDeg, float DistCm, float HeightCm)
{
	bMarketingZoomerCam = bActive;
	MarketingCamYawDeg = YawOffsetDeg;
	MarketingCamDistCm = DistCm;
	MarketingCamHeightCm = HeightCm;
}

void AJakBridgeCameraActor::TriggerCameraShake(float IntensityCm, float DurationSec)
{
	ShakeIntensityCm = FMath::Max(ShakeIntensityCm, FMath::Max(IntensityCm, 0.0f));
	ShakeDuration = FMath::Max(DurationSec, 0.05f);
	ShakeTimeRemaining = ShakeDuration;
}

AJakBridgeCameraActor::AJakBridgeCameraActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	CameraComponent = CreateDefaultSubobject<UCameraComponent>(TEXT("JakBridgeCamera"));
	RootComponent = CameraComponent;
	CameraComponent->bConstrainAspectRatio = false;
}

void AJakBridgeCameraActor::BeginPlay()
{
	Super::BeginPlay();

	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			PC->SetViewTarget(this);
		}
	}
}

void AJakBridgeCameraActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	if (!Bridge || !Bridge->HasValidFrame())
	{
		return;
	}

	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (PC->GetViewTarget() != this)
			{
				PC->SetViewTarget(this);
			}
		}
	}

	const JakBridgeFrameSlot& Curr = Bridge->GetCurrentFrame();
	const JakBridgeFrameSlot& Prev = Bridge->GetPreviousFrame();
	const float Alpha = Bridge->GetInterpolationAlpha();

	FVector ShakeLocOffset = FVector::ZeroVector;
	FRotator ShakeRotOffset = FRotator::ZeroRotator;
	if (ShakeTimeRemaining > 0.0f)
	{
		ShakePhase += DeltaTime * 42.0f;
		ShakeTimeRemaining = FMath::Max(0.0f, ShakeTimeRemaining - DeltaTime);
		if (ShakeTimeRemaining > 0.0f)
		{
			const float Decay = FMath::Square(ShakeTimeRemaining / FMath::Max(ShakeDuration, 0.05f));
			const float Amp = ShakeIntensityCm * Decay;
			ShakeLocOffset = FVector(
				FMath::Sin(ShakePhase * 1.13f) * Amp,
				FMath::Cos(ShakePhase * 1.47f) * Amp,
				FMath::Sin(ShakePhase * 1.91f) * Amp * 0.85f);
			ShakeRotOffset = FRotator(
				FMath::Sin(ShakePhase * 1.7f) * Amp * 0.09f,
				FMath::Cos(ShakePhase * 1.3f) * Amp * 0.07f,
				FMath::Sin(ShakePhase * 2.1f) * Amp * 0.14f);
		}
		else
		{
			ShakeIntensityCm = 0.0f;
		}
	}

	FVector CurrLoc;
	FRotator CurrRot;
	float CurrFov = 64.0f;
	FJakCoordMath::GoalCameraToUE(Curr.camera, CurrLoc, CurrRot, CurrFov);

	FVector OutLoc = CurrLoc;
	FRotator OutRot = CurrRot;
	float OutFov = CurrFov;

	if (Bridge->IsAmbientLauncherMode())
	{
		constexpr float OrbitBaseDeg = -22.0f;
		constexpr float DistCm = 540.0f;
		constexpr float CamHeightCm = 195.0f;
		constexpr float LookHeightCm = 165.0f;
		constexpr float RightThirdShiftCm = 95.0f;
		constexpr float LauncherFov = 62.0f;

		const FVector JakLoc = FJakCoordMath::GoalPosToUE(Curr.world.jak_pos);
		const double Now = FPlatformTime::Seconds();
		const double CamJakDist2D = FVector::Dist2D(CurrLoc, JakLoc);
		const bool bGameChanged = (Bridge->GetActiveGameId() != LastAmbientGameId);
		if (bGameChanged ||
			Curr.frame_seq < LastAmbientFrameSeq ||
			(bHasAmbientLock && FVector::Dist(JakLoc, LastAmbientJakLoc) > 2000.0))
		{
			bHasAmbientLock = false;
			bHasPrevCam = false;
		}
		LastAmbientGameId = Bridge->GetActiveGameId();
		LastAmbientFrameSeq = Curr.frame_seq;
		LastAmbientJakLoc = JakLoc;

		if (!Bridge->HasPendingContinueWarp() && Curr.frame_seq >= 45 && !JakLoc.IsNearlyZero(1.0) && CamJakDist2D > 50.0 && CamJakDist2D < 3000.0)
		{
			const bool bFirstLock = !bHasAmbientLock || bGameChanged;
			if (bFirstLock)
			{
				bHasAmbientLock = true;
				AmbientBaseFront = FJakCoordMath::GoalDirToUE(Curr.camera.inv_camera_rot[2]).GetSafeNormal2D();
				if (AmbientBaseFront.IsNearlyZero())
				{
					AmbientBaseFront = (JakLoc - CurrLoc).GetSafeNormal2D();
				}
				if (AmbientBaseFront.IsNearlyZero())
				{
					AmbientBaseFront = FVector::ForwardVector;
				}
				AmbientStartTime = Now;
			}

			if (bLobbyStudioCamera)
			{
				FVector ZoomerLoc = JakLoc;
				if (!CachedWorldManager.IsValid())
				{
					if (UWorld* World = GetWorld())
					{
						for (TActorIterator<AJakBridgeWorldManager> It(World); It; ++It)
						{
							CachedWorldManager = *It;
							break;
						}
					}
				}
				if (CachedWorldManager.IsValid())
				{
					const FVector ZLoc = CachedWorldManager->GetLobbyPreviewZoomerLocationUE();
					if (!ZLoc.IsNearlyZero(1.0))
					{
						ZoomerLoc = ZLoc;
					}
				}

				FVector Pivot = (JakLoc + ZoomerLoc) * 0.5f;
				float StudioDist = 1080.0f;
				float StudioCamH = 140.0f;
				float StudioLookH = 104.0f;
				float StudioLeftShift = 160.0f;
				if (StudioFocusTarget == 1) // Jak & Daxter Close-Up
				{
					Pivot = JakLoc;
					StudioDist = 335.0f;
					StudioCamH = 142.0f;
					StudioLookH = 126.0f;
					StudioLeftShift = 68.0f;
				}
				else if (StudioFocusTarget == 2) // Zoomer Close-Up
				{
					Pivot = ZoomerLoc;
					StudioDist = 700.0f;
					StudioCamH = 98.0f;
					StudioLookH = 0.0f;
					StudioLeftShift = 135.0f;
				}

				const FVector CamDir = AmbientBaseFront.RotateAngleAxis(-14.0f + StudioOrbitOffsetDeg, FVector::UpVector);
				const FVector DesiredLoc = Pivot + CamDir * StudioDist + FVector(0.0f, 0.0f, StudioCamH);
				const FVector ToPivot2D = (Pivot - DesiredLoc).GetSafeNormal2D();
				const FVector CamRight = FVector::CrossProduct(FVector::UpVector, ToPivot2D).GetSafeNormal();
				const FVector LookTarget = Pivot + FVector(0.0f, 0.0f, StudioLookH) - CamRight * StudioLeftShift;
				const FRotator DesiredRot = (LookTarget - DesiredLoc).Rotation();

				if (bFirstLock)
				{
					SetActorLocationAndRotation(DesiredLoc + ShakeLocOffset, DesiredRot + ShakeRotOffset);
				}
				else
				{
					const FVector SmoothLoc = FMath::VInterpTo(GetActorLocation(), DesiredLoc, DeltaTime, 6.0f);
					const FRotator SmoothRot = FMath::RInterpTo(GetActorRotation(), DesiredRot, DeltaTime, 6.0f);
					SetActorLocationAndRotation(SmoothLoc + ShakeLocOffset, SmoothRot + ShakeRotOffset);
				}
				CameraComponent->SetFieldOfView(LauncherFov);
				CameraComponent->bConstrainAspectRatio = false;
				return;
			}

			const float OrbitDeg = OrbitBaseDeg + FMath::Sin(static_cast<float>(Now - AmbientStartTime) * 0.20f) * 14.0f;
			const FVector CamDir = AmbientBaseFront.RotateAngleAxis(OrbitDeg, FVector::UpVector);
			const FVector DesiredLoc = JakLoc + CamDir * DistCm + FVector(0.0f, 0.0f, CamHeightCm);
			const FVector ToJak2D = (JakLoc - DesiredLoc).GetSafeNormal2D();
			const FVector CamRight = FVector::CrossProduct(FVector::UpVector, ToJak2D).GetSafeNormal();
			const FVector LookTarget = JakLoc + FVector(0.0f, 0.0f, LookHeightCm) - CamRight * RightThirdShiftCm;
			const FRotator DesiredRot = (LookTarget - DesiredLoc).Rotation();

			if (bFirstLock)
			{
				SetActorLocationAndRotation(DesiredLoc, DesiredRot);
			}
			else
			{
				const FVector SmoothLoc = FMath::VInterpTo(GetActorLocation(), DesiredLoc, DeltaTime, 3.0f);
				const FRotator SmoothRot = FMath::RInterpTo(GetActorRotation(), DesiredRot, DeltaTime, 3.0f);
				SetActorLocationAndRotation(SmoothLoc, SmoothRot);
			}
		}
		else
		{
			SetActorLocationAndRotation(CurrLoc, CurrRot);
		}
		CameraComponent->SetFieldOfView(LauncherFov);
		CameraComponent->bConstrainAspectRatio = false;
	}
	else
	{
		bHasAmbientLock = false;
		if (Alpha < 0.999f && bHasPrevCam && Prev.frame_seq + 1 == Curr.frame_seq &&
			Curr.camera.is_cutscene == Prev.camera.is_cutscene)
		{
			FVector PrevLoc;
			FRotator PrevRot;
			float PrevFov = 64.0f;
			FJakCoordMath::GoalCameraToUE(Prev.camera, PrevLoc, PrevRot, PrevFov);

			// Snap cleanly on camera cuts (> 120 cm jump, > 15 deg turn, or > 3 deg FOV snap)
			const FQuat PrevQ = PrevRot.Quaternion();
			const FQuat CurrQ = CurrRot.Quaternion();
			const float AngDiffDeg = FMath::RadiansToDegrees(PrevQ.AngularDistance(CurrQ));
			const float FovDiff = FMath::Abs(CurrFov - PrevFov);
			if (FVector::DistSquared(PrevLoc, CurrLoc) < (120.0 * 120.0) &&
				AngDiffDeg < 15.0f &&
				FovDiff < 3.0f)
			{
				OutLoc = FMath::Lerp(PrevLoc, CurrLoc, Alpha);
				OutRot = FQuat::Slerp(PrevQ, CurrQ, Alpha).Rotator();
				OutFov = FMath::Lerp(PrevFov, CurrFov, Alpha);
			}
		}

		if (bMarketingZoomerCam)
		{
			if (!CachedWorldManager.IsValid())
			{
				for (TActorIterator<AJakBridgeWorldManager> It(GetWorld()); It; ++It)
				{
					CachedWorldManager = *It;
					break;
				}
			}
			if (CachedWorldManager.IsValid() && (CachedWorldManager->HasLiveRacer() || CachedWorldManager->HasLastRacerOrExplosionXf()))
			{
				const FTransform RXf = CachedWorldManager->HasLiveRacer()
					? CachedWorldManager->GetLastRacerRootXf()
					: CachedWorldManager->GetLastExplosionOrRacerXf();
				const FVector RFwd = RXf.GetRotation().GetAxisY().GetSafeNormal2D();
				const FVector SafeFwd = RFwd.IsNearlyZero() ? FVector::ForwardVector : RFwd;
				const FVector BikeCenter = RXf.GetLocation() - SafeFwd * 118.0f + FVector(0.0f, 0.0f, 55.0f);
				const FVector CamDir = SafeFwd.RotateAngleAxis(MarketingCamYawDeg, FVector::UpVector);
				OutLoc = BikeCenter + CamDir * MarketingCamDistCm + FVector(0.0f, 0.0f, MarketingCamHeightCm);
				OutRot = (BikeCenter + FVector(0.0f, 0.0f, 35.0f) - OutLoc).Rotation();
				OutFov = 54.0f;
				SetActorLocationAndRotation(OutLoc, OutRot);
				CameraComponent->SetFieldOfView(OutFov);
			}
			else
			{
				SetActorLocationAndRotation(OutLoc, OutRot);
				CameraComponent->SetFieldOfView(FMath::Clamp(OutFov + Bridge->GetFovOffsetDeg(), 45.0f, 110.0f));
			}
		}
		else
		{
			SetActorLocationAndRotation(OutLoc + ShakeLocOffset, OutRot + ShakeRotOffset);
			CameraComponent->SetFieldOfView(FMath::Clamp(OutFov + Bridge->GetFovOffsetDeg(), 45.0f, 110.0f));
		}
	}
	if (!bLoggedFirstCameraLock)
	{
		bLoggedFirstCameraLock = true;
		UE_LOG(LogJakBridge, Log,
			TEXT("[Camera] Locked ViewTarget to OpenGOAL cam UE=(%.1f, %.1f, %.1f) Rot=(%.1f, %.1f, %.1f) FOV=%.1f"),
			OutLoc.X, OutLoc.Y, OutLoc.Z, OutRot.Pitch, OutRot.Yaw, OutRot.Roll, OutFov);
	}
	PrevCamLoc = OutLoc;
	bHasPrevCam = true;

	// Keep auto-exposure within Lumen's safe EV100 range even across dark fades
	CameraComponent->PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
	CameraComponent->PostProcessSettings.AutoExposureMinBrightness = -1.0f;
	CameraComponent->PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
	CameraComponent->PostProcessSettings.AutoExposureMaxBrightness = 2.0f;

	// Drive screen blackout/fade from OpenGOAL pmode_alp only while sim is actively advancing
	const float Alp = FMath::Clamp(Curr.camera.pmode_alp, 0.0f, 1.0f);
	const bool bFadeActive = Bridge->IsSimAdvancing() && (Alp < 0.995f);
	CameraComponent->PostProcessSettings.bOverride_SceneColorTint = bFadeActive;
	CameraComponent->PostProcessSettings.SceneColorTint = bFadeActive
		? FLinearColor(Alp, Alp, Alp, 1.0f)
		: FLinearColor::White;

	// Cutscene 16:9 letterbox feel if desired (keep aspect unconstrained in launcher or gameplay)
	if (!Bridge->IsAmbientLauncherMode() && Curr.camera.is_cutscene != 0)
	{
		CameraComponent->bConstrainAspectRatio = true;
		CameraComponent->AspectRatio = 16.0f / 9.0f;
	}
	else
	{
		CameraComponent->bConstrainAspectRatio = false;
	}
}
