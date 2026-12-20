#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IHttpRequest.h"
#include "JakBridgeSubsystem.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class SBorder;
class SScrollBox;
class STextBlock;

DECLARE_DELEGATE_ThreeParams(FOnJakTrilogyGameSelected, EJakGameId, EJakLaunchMode /*LaunchMode*/, FString /*OptionalCheckpoint*/);
DECLARE_DELEGATE_RetVal_OneParam(bool, FOnJakTrilogyBackdropSwitch, EJakGameId);
DECLARE_DELEGATE_OneParam(FOnJakTrilogyDevModeToggled, bool);
DECLARE_DELEGATE_TwoParams(FOnJakTrilogyCharacterSkinChanged, EJakGameId, int32);
DECLARE_DELEGATE_TwoParams(FOnJakTrilogyDaxterSkinChanged, EJakGameId, int32);
DECLARE_DELEGATE_OneParam(FOnJakTrilogyZoomerSkinChanged, int32);
DECLARE_DELEGATE_FourParams(FOnJakTrilogyStudioStateChanged, bool /*bActive*/, int32 /*EcoTest*/, int32 /*ZoomerTest*/, int32 /*TodIdx*/);
DECLARE_DELEGATE_ThreeParams(FOnJakTrilogyStudioCameraChanged, bool /*bActive*/, float /*OrbitDeg*/, int32 /*FocusTarget*/);
DECLARE_DELEGATE_OneParam(FOnJakTrilogyEyeModeChanged, bool);
DECLARE_DELEGATE(FOnJakTrilogyQuit);

enum class EJakLobbyDrawer : uint8
{
	None = 0,
	LoadGame = 1,
	Options = 2,
	Setup = 3,
	Customize = 4,
};

/**
 * Full-featured Trilogy Lobby rendered cleanly in UE5 Slate over the live Sandover backdrop.
 * Uses the stylised Ottselesque display font throughout the Lobby rail, Chapter Selector,
 * and Load Game drawer, while keeping technical Settings/Options rows clean and legible.
 */
class SJakTrilogyLauncher : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SJakTrilogyLauncher)
		: _bInitialDevMode(false)
		, _BridgeSubsystem(nullptr)
		, _InitialBackdropGame(EJakGameId::Jak1)
	{}
		SLATE_ARGUMENT(bool, bInitialDevMode)
		SLATE_ARGUMENT(UJakBridgeSubsystem*, BridgeSubsystem)
		SLATE_ARGUMENT(EJakGameId, InitialBackdropGame)
		SLATE_EVENT(FOnJakTrilogyGameSelected, OnSelectGame)
		SLATE_EVENT(FOnJakTrilogyBackdropSwitch, OnSwitchBackdrop)
		SLATE_EVENT(FOnJakTrilogyDevModeToggled, OnToggleDevMode)
		SLATE_EVENT(FOnJakTrilogyCharacterSkinChanged, OnCharacterSkinChanged)
		SLATE_EVENT(FOnJakTrilogyDaxterSkinChanged, OnDaxterSkinChanged)
		SLATE_EVENT(FOnJakTrilogyZoomerSkinChanged, OnZoomerSkinChanged)
		SLATE_EVENT(FOnJakTrilogyStudioStateChanged, OnStudioStateChanged)
		SLATE_EVENT(FOnJakTrilogyStudioCameraChanged, OnStudioCameraChanged)
		SLATE_EVENT(FOnJakTrilogyEyeModeChanged, OnEyeModeChanged)
		SLATE_EVENT(FOnJakTrilogyQuit, OnQuit)
	SLATE_END_ARGS()

	virtual ~SJakTrilogyLauncher() override;

	void Construct(const FArguments& InArgs);
	void SyncExternalBackdropGame(EJakGameId NewGame);
	void OpenStudioFromCLI(int32 InZoomerSkin, int32 InZoomerTest, int32 InEcoTest, int32 InTod, int32 InFocus, float InOrbitDeg);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnAnalogValueChanged(const FGeometry& MyGeometry, const FAnalogInputEvent& InAnalogEvent) override;

private:
	struct FChapterMeta
	{
		EJakGameId GameId = EJakGameId::Jak1;
		FString Title;
		FString Subtitle;
		FString ZoneBadge;
	};

	// 0:Continue, 1:New Game, 2:Load Game, 3:Original Title Menu, 4:Skin & VFX Studio, 5:Options, 6:Setup & Overrides, 7:Quit
	static constexpr int32 NumMenuRows = 8;

	void SetFocusedRow(int32 NewIdx);
	void StepFocusedRow(int32 StepDir);
	void CycleSelectedChapter(int32 StepDir);
	void SyncLobbySceneToSelection(EJakGameId TargetGame);
	void RequestBackdropSwitch(EJakGameId TargetGame, bool bImmediate);
	void ExecuteBackdropSwitch(EJakGameId TargetGame);
	void SetActiveDrawer(EJakLobbyDrawer Drawer);
	void RefreshSelectionVisuals();
	void RefreshGameBadgesAndOverrides();
	void RefreshLoadSlots();
	void StepOptionRow(int32 OptIdx, int32 StepDir);
	void StepStudioRow(int32 StudioIdx, int32 StepDir);
	void AdjustStudioOrbit(float DeltaDeg, bool bReset = false);
	void PushStudioDelegates() const;
	void ActivateRow(int32 RowIdx);
	void LaunchContinueTrilogy();
	void LoadRemasterSettings();
	void SaveRemasterSettings() const;

	FReply HandleBrowseIsoClicked();
	FReply HandleRunSetupClicked();
	FReply HandleCancelSetupClicked();
	FReply HandleReloadOverridesClicked();
	void AppendSetupLogLine(const FString& Line);
	void PollSetupProcessOutput();
	void CleanupSetupProcess(bool bTerminate);
	void StartUpdateCheck();
	FReply HandleOpenUpdateClicked();

	UJakBridgeSubsystem* BridgeSubsystem = nullptr;
	FOnJakTrilogyGameSelected OnSelectGameDelegate;
	FOnJakTrilogyBackdropSwitch OnSwitchBackdropDelegate;
	FOnJakTrilogyDevModeToggled OnToggleDevModeDelegate;
	FOnJakTrilogyCharacterSkinChanged OnCharacterSkinChangedDelegate;
	FOnJakTrilogyDaxterSkinChanged OnDaxterSkinChangedDelegate;
	FOnJakTrilogyZoomerSkinChanged OnZoomerSkinChangedDelegate;
	FOnJakTrilogyStudioStateChanged OnStudioStateChangedDelegate;
	FOnJakTrilogyStudioCameraChanged OnStudioCameraChangedDelegate;
	FOnJakTrilogyEyeModeChanged OnEyeModeChangedDelegate;
	FOnJakTrilogyQuit OnQuitDelegate;

	int32 FocusedRowIdx = 0;
	int32 SelectedGameIdx = 0; // 0=Jak1, 1=Jak2, 2=Jak3, 3=JakX
	EJakGameId ActiveBackdropGame = EJakGameId::Jak1;
	bool bPendingBackdropSwitch = false;
	EJakGameId PendingBackdropTarget = EJakGameId::Jak1;
	double PendingBackdropExecuteTime = 0.0;
	EJakLobbyDrawer ActiveDrawer = EJakLobbyDrawer::None;

	// Persisted settings shared with JakRemasterSettings.json
	int32 QualityPresetIdx = 2;   // High (Remaster)
	int32 ResScaleIdx = 2;        // 75%
	int32 VisualGradeIdx = 0;     // Auto Biome
	int32 CharacterSkinIdx[4] = { 0, 0, 0, 0 };
	int32 DaxterSkinIdx[4] = { 0, 0, 0, 0 };
	int32 ZoomerSkinIdx = 0;
	int32 StudioEcoTestIdx = 0;
	int32 StudioZoomerTestIdx = 0;
	int32 StudioTodIdx = 0;
	int32 StudioFocusIdx = 0;
	float StudioOrbitDeg = 0.0f;
	bool bUseHighResEyes = true;
	bool bUseAuthenticChars = false;
	int32 HudModeIdx = 0;         // Auto-Hide (OG)
	int32 OgOverlayModeIdx = 0;   // Auto (OG Menus & Cutscenes)
	bool bDevModeEnabled = false;
	bool bGameReady[4] = { false, false, false, false };
	bool bChapterCooked[4] = { true, true, true, true };

	FJakTrilogyCampaignState CampaignState;
	FChapterMeta Chapters[4];
	FLinearColor ChapterAccents[4];

	uint16 PrevSdlButtons = 0;
	int32 PrevStickYDir = 0;
	double LastStickRepeatTime = 0.0;
	double LastAnalogNavTime = 0.0;
	bool bAnalogNeedsReset = false;
	bool bSawXInputActivity = false;

	FString SelectedIsoPath;
	int32 CustomOverrideCount = 0;
	FString CustomOverrideStatus;
	bool bSetupRunning = false;
	FString SetupStatusMessage;
	FString SetupLogBuffer;
	FString PendingSetupLineRemainder;
	FProcHandle SetupProcHandle;
	void* SetupReadPipe = nullptr;
	void* SetupWritePipe = nullptr;

	const FSlateBrush* WhiteBrush = nullptr;
	FButtonStyle RowBtnStyle;
	FButtonStyle DrawerBtnStyle;

	TSharedPtr<SBorder> RowAccentBars[NumMenuRows];
	TSharedPtr<STextBlock> RowTitleTexts[NumMenuRows];
	TSharedPtr<STextBlock> ContinueValueText;
	TSharedPtr<STextBlock> LoadDrawerValueText;
	TSharedPtr<STextBlock> StudioDrawerValueText;
	TSharedPtr<STextBlock> OptionsDrawerValueText;
	TSharedPtr<STextBlock> SetupDrawerValueText;

	TSharedPtr<SBorder> ChapterStripBorder;
	TSharedPtr<STextBlock> ChapterSelectorTitleText;
	TSharedPtr<STextBlock> ChapterReadyBadgeText;
	TSharedPtr<STextBlock> ChapterSubtitleText;
	TSharedPtr<STextBlock> ChapterZoneCountText;
	TSharedPtr<STextBlock> ControllerBadgeText;

	TSharedPtr<SBorder> LoadDrawerBorder;
	TSharedPtr<STextBlock> LoadSlotTitleTexts[4];
	TSharedPtr<STextBlock> LoadSlotMetaTexts[4];

	TSharedPtr<SBorder> OptionsDrawerBorder;
	TSharedPtr<STextBlock> CharacterSkinRowLabel;
	TSharedPtr<STextBlock> DaxterSkinRowLabel;
	TSharedPtr<STextBlock> OptionValueTexts[10];

	TSharedPtr<SBorder> LeftRailBorder;
	TSharedPtr<SBorder> StudioDrawerBorder;
	TSharedPtr<STextBlock> StudioJakSkinLabel;
	TSharedPtr<STextBlock> StudioDaxSkinLabel;
	TSharedPtr<STextBlock> StudioValueTexts[9];
	TSharedPtr<STextBlock> StudioOrbitValueText;

	TSharedPtr<SBorder> SetupDrawerBorder;
	TSharedPtr<STextBlock> IsoPathText;
	TSharedPtr<STextBlock> SetupStatusText;
	TSharedPtr<STextBlock> SetupLogText;
	TSharedPtr<SScrollBox> SetupLogScrollBox;
	TSharedPtr<STextBlock> OverridesStatusText;

	bool bUpdateCheckStarted = false;
	bool bUpdateAvailable = false;
	FString InstalledVersionStr;
	FString AvailableUpdateVersion;
	FString AvailableUpdateZips;
	FString UpdatePageUrl = TEXT("https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/#updates");
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> ActiveUpdateRequest;
	FButtonStyle UpdateBannerBtnStyle;
	TSharedPtr<SBorder> UpdateBannerBorder;
	TSharedPtr<STextBlock> UpdateBannerTitleText;
	TSharedPtr<STextBlock> UpdateBannerSubText;
	TSharedPtr<STextBlock> VersionFooterText;
};
