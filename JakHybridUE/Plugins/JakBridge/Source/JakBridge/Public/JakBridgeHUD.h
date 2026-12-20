#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "Interfaces/IHttpRequest.h"
#include "JakBridgeShared.h"
#include "JakBridgeSubsystem.h"
#include "JakBridgeHUD.generated.h"

class AJakBridgeWorldManager;
class APlayerController;
class SEditableTextBox;
class SMultiLineEditableTextBox;
class STextBlock;
class SWidget;
class UJakBridgeSubsystem;
class UTexture2D;

UCLASS()
class JAKBRIDGE_API AJakBridgeHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void DrawHUD() override;

private:
	void SetMenuOpen(APlayerController* PC, UJakBridgeSubsystem* Bridge, bool bOpen);
	void MountMenuWidget(APlayerController* PC);
	void UnmountMenuWidget();
	void RefreshMenuWidget(const JakBridgeFrameSlot& Frame, UJakBridgeSubsystem* Bridge, const FString& CtrlName);

	void HandleMenuTabSelected(int32 TabIdx);
	void HandleMenuRowHovered(int32 RowIdx);
	void HandleMenuRowStepped(int32 RowIdx, int32 StepDir);
	void HandleMenuRowConfirmed(int32 RowIdx);
	void HandleMenuCloseRequested();

	int32 GetTabRowCount(int32 TabIdx) const;
	bool IsValueRow(int32 TabIdx, int32 RowIdx) const;
	bool IsJak1Active() const;
	void HandleMenuAction(APlayerController* PC, UJakBridgeSubsystem* Bridge, int32 StepDir, bool bFromConfirm);
	void ApplyQualityPreset(APlayerController* PC, int32 PresetIdx);
	void ApplyRenderSettings(APlayerController* PC);
	void ApplyPerfOverlay(APlayerController* PC, int32 ModeIdx);
	void ApplyLumenEnabled(APlayerController* PC, bool bEnable);
	void SaveRemasterSettings() const;
	void LoadRemasterSettings(APlayerController* PC, UJakBridgeSubsystem* Bridge);
	void CaptureBugSnapshot(const JakBridgeFrameSlot& Frame, bool bIncludeHud);
	void SubmitLastBugReport(const JakBridgeFrameSlot* OptionalFrame);
	void OpenBugReportModal(APlayerController* PC, UJakBridgeSubsystem* Bridge, const JakBridgeFrameSlot* OptionalFrame);
	void CloseBugReportModal(APlayerController* PC, UJakBridgeSubsystem* Bridge);
	void SubmitBugReportViaWebhook();
	AJakBridgeWorldManager* FindWorldManager();

	void DrawInGameHUD(const JakBridgeFrameSlot& Frame, UJakBridgeSubsystem* Bridge, float UEFps, const FString& CtrlName, bool bForceRevealHud);
	void DrawAuthenticOGHud(const JakBridgeFrameSlot& Frame, float CanvasW, float CanvasH, float HudAlpha);
	void DrawTrilogyHud(const JakBridgeFrameSlot& Frame, EJakGameId GameId, float CanvasW, float CanvasH, float HudAlpha);
	void DrawProgressRingMenu(const JakBridgeFrameSlot& Frame);
	void UpdateAndDrawOgOverlay(UJakBridgeSubsystem* Bridge, const JakBridgeFrameSlot& Frame);
	void MountOgPillBar(APlayerController* PC, UJakBridgeSubsystem* Bridge);
	void UnmountOgPillBar();
	void HandleOriginalMenuOverlayUX(APlayerController* PC, UJakBridgeSubsystem* Bridge, const JakBridgeFrameSlot& Frame);
	void DrawTrilogyGameplayOverlays(const JakBridgeFrameSlot& Frame, UJakBridgeSubsystem* Bridge);
	void DrawWarpGateOverlay(UJakBridgeSubsystem* Bridge);
	void TickAutoVerifyPhase12(APlayerController* PC, UJakBridgeSubsystem* Bridge, const JakBridgeFrameSlot& Frame);

	bool bMenuOpen = false;
	bool bShowTelemetry = false;
	bool bDebugBones = false;
	bool bUseAuthenticChars = false;
	int32 CharacterSkinIdx[4] = { 0, 0, 0, 0 };
	int32 DaxterSkinIdx[4] = { 0, 0, 0, 0 };
	int32 ZoomerSkinIdx = 0;
	bool bUseHighResEyes = true;
	bool bUseAuthenticOGHud = true;
	bool bHideGameplayHud = false;
	bool bTempHidHudForMoneyShot = false;
	bool bLumenEnabled = true;
	bool bVolumetricClouds = true;
	bool bLoadedSavedSettings = false;
	bool bDevCoordsOverlay = false;
	FString BugToastText;
	double BugToastUntilWall = 0.0;
	FString LastBugImgPath;
	FString LastBugTitle;
	FString LastBugBody;
	FString LastBugGameCli;
	FString LastBugMetaSummary;
	FString LastBugDiscordMarkdown;
	FString CachedReporterHandle;
	bool bBugReportModalOpen = false;
	bool bBugReportSubmitting = false;
	TSharedPtr<SWidget> BugReportModalHost;
	TSharedPtr<SEditableTextBox> BugAuthorEditBox;
	TSharedPtr<SMultiLineEditableTextBox> BugDescEditBox;
	TSharedPtr<STextBlock> BugModalStatusText;
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> ActiveBugReportRequest;

	// Dynamic Auto-Hide HUD state (0=Auto-Hide OG, 1=Always On OG, 2=Remaster Minimal, 3=Hidden)
	int32 HudModeIdx = 0;
	int32 SavedHudModeIdx = 0;
	bool bHasTrackedHudState = false;
	uint32 PrevTrackedCells = 0;
	uint32 PrevTrackedOrbs = 0;
	uint32 PrevTrackedFlies = 0;
	float PrevTrackedHealth = 3.0f;
	uint8 PrevTrackedEcoType = 0;
	float PrevTrackedEcoLevel = 0.0f;
	float HudRevealTimer = 4.5f;
	float HudCurrentAlpha = 1.0f;
	double LastHudWallTime = 0.0;

	UPROPERTY()
	TObjectPtr<UTexture2D> HudTexPie;

	UPROPERTY()
	TObjectPtr<UTexture2D> HudTexHealth[3];

	UPROPERTY()
	TObjectPtr<UTexture2D> HudTexEcoMeter;

	UPROPERTY()
	TObjectPtr<UTexture2D> HudTexEgg;

	UPROPERTY()
	TObjectPtr<UTexture2D> HudTexOrbIcon;

	UPROPERTY()
	TObjectPtr<UTexture2D> HudTexBuzzer;

	UPROPERTY()
	TObjectPtr<UTexture2D> HudTexPowerCell;

	UPROPERTY()
	TObjectPtr<UTexture2D> HudTexPowerCellOrbit;

	UPROPERTY()
	TObjectPtr<UTexture2D> TrilogyTexJakHead;

	UPROPERTY()
	TObjectPtr<UTexture2D> TrilogyTexDarkJakHead;

	UPROPERTY()
	TObjectPtr<UTexture2D> TrilogyTexDarkSymbol;

	UPROPERTY()
	TObjectPtr<UTexture2D> TrilogyTexSkullGem;

	UPROPERTY()
	TObjectPtr<UTexture2D> TrilogyTexOrb;

	UPROPERTY()
	TObjectPtr<UTexture2D> TrilogyTexGun[4];

	UPROPERTY()
	TObjectPtr<UTexture2D> OverlayTexture;

	TArray<uint8> OverlayScratchRGBA;
	uint64 LastOverlaySeq = 0;
	uint32 OverlayTexW = 0;
	uint32 OverlayTexH = 0;
	bool bOverlayActive = false;
	int32 OgOverlayModeIdx = 0;      // 0=Auto (Menus & Cutscenes), 1=Always On, 2=Off
	int32 TrilogyJumpGameIdx = 0;    // 0=Jak 1, 1=Jak 2, 2=Jak 3
	float GlideSpaceHoldSec = 0.0f;
	bool bGlideSpaceActive = false;

	int32 ActiveMenuTab = 0;      // 0=Settings, 1=Dev Options, 2=Progress & Saves
	int32 SelectedIndex = 0;
	int32 TimeOfDayPresetIdx = 0; // 0=Auto, 1=Dawn(06:00)..6=Night(23:00)
	int32 QualityPresetIdx = 2;   // 0=Low, 1=Medium, 2=High, 3=Ultra, 4=Cinematic
	int32 ResScaleIdx = 2;        // 0=50%, 1=65%, 2=75%, 3=85%, 4=100%
	int32 LumenGiIdx = 2;         // 0=Off, 1=Medium, 2=High, 3=Epic
	int32 LumenReflIdx = 2;       // 0=Off, 1=Medium, 2=High, 3=Epic
	int32 ShadowQualIdx = 1;      // 0=Medium, 1=High, 2=Epic
	int32 FoliageModeIdx = 3;     // 0=Off, 1=Low, 2=Normal, 3=Lush, 4=Ultra Lush
	int32 ExposureIdx = 3;        // -0.30, -0.10, +0.10, +0.25, +0.45, +0.65
	int32 VibranceIdx = 2;        // 0.95, 1.05, 1.15, 1.25, 1.35
	int32 VisualGradeIdx = 0;     // 0=Auto Biome, 1=Tropical Vibrant, 2=Golden Sunset, 3=Crisp Classic HD
	int32 BloomIdx = 2;           // Off(0.00), Subtle(0.25), Balanced(0.42), Cinematic(0.65)
	int32 MaxFpsIdx = 0;          // 60, 90, 120, Unlimited
	int32 FovModeIdx = 0;         // 0=Authentic(0), 1=Wide(+10), 2=ExtraWide(+20), 3=Narrow(-5)
	int32 LevelWarpIdx = 1;       // 0..20 across all 21 zones (default Sandover Village)
	int32 WarpPresetIdx = 0;      // 0=Hut, 1=Plaza, 2=Bridge, 3=Pier, 4=Beach
	int32 PerfOverlayIdx = 0;     // 0=Off, 1=FPS, 2=Unit

	uint16 PrevSdlButtons = 0;
	int32 PrevStickYDir = 0;
	int32 PrevStickXDir = 0;
	double LastStickRepeatTime = 0.0;

	TSharedPtr<class SJakRemasterMenu> RemasterMenuWidget;
	TSharedPtr<class SWidget> RemasterMenuViewportHost;
	TSharedPtr<class SWidget> OgPillBarViewportHost;

	int32 AutoVerifyMenuMode = 0;
	int32 AutoVerifyPhase12Mode = 0;
	int32 AutoWarpIdx = -1;
	FString AutoContinueWarp;
	float AutoVerifyToDHour = -1.0f;
	bool bSentAutoToD = false;
	uint64 AutoToDReadySeq = 0;
	FVector AutoTeleportMeters = FVector::ZeroVector;
	bool bHasAutoTeleport = false;
	bool bSentAutoTeleport = false;
	bool bSentAutoContinue = false;
	uint64 AutoContinueReadySeq = 0;
	uint64 PausedVerifyStartSeq = 0;
	double AutoContinueStartWallTime = 0.0;
	int32 AutoMenuTick = 0;
	int32 Phase12Tick = 0;
	bool bCapturedCliffsShot = false;
	bool bCapturedMenuShot = false;
	bool bCapturedP1Idle = false;
	bool bCapturedMoneyShotClean = false;
	bool bCapturedP1Action = false;
	bool bCapturedP2Progress = false;
	bool bCapturedP2Remaster = false;
	bool bOgMenuCursorActive = false;
	bool bPlayerNearFishermansBoat = false;
	bool bWarpGateMenuOpen = false;
	int32 WarpGateSelectedIdx = 0;
	bool bAutoPulseStart = false;
	bool bSentAutoPulseStart = false;
	int32 AutoPulseWaitTicks = 0;
	int32 AutoPulseSettledTicks = 0;
	bool bCapturedOriginalMenuShot = false;
	FString AutoShotOverridePath;

	TWeakObjectPtr<AJakBridgeWorldManager> CachedWorldManager;
};
