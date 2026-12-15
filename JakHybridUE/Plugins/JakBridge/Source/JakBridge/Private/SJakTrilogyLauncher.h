#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "JakBridgeSubsystem.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class SBorder;
class SButton;
class SScrollBox;
class STextBlock;

DECLARE_DELEGATE_ThreeParams(FOnJakTrilogyGameSelected, EJakGameId, bool /*bStoryIntro*/, FString /*OptionalCheckpoint*/);
DECLARE_DELEGATE_OneParam(FOnJakTrilogyDevModeToggled, bool);
DECLARE_DELEGATE(FOnJakTrilogyQuit);

/**
 * Minimalist Witcher 3-inspired Trilogy Launcher rendered transparently in UE5 Slate
 * over a live 3D Sandover Village scene with Jak & Daxter idling in real time,
 * supporting SDL3/XInput controllers, unified Trilogy Continue, and BYO-ISO Setup & Custom Overrides.
 */
class SJakTrilogyLauncher : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SJakTrilogyLauncher)
		: _bInitialDevMode(false)
		, _BridgeSubsystem(nullptr)
	{}
		SLATE_ARGUMENT(bool, bInitialDevMode)
		SLATE_ARGUMENT(UJakBridgeSubsystem*, BridgeSubsystem)
		SLATE_EVENT(FOnJakTrilogyGameSelected, OnSelectGame)
		SLATE_EVENT(FOnJakTrilogyDevModeToggled, OnToggleDevMode)
		SLATE_EVENT(FOnJakTrilogyQuit, OnQuit)
	SLATE_END_ARGS()

	virtual ~SJakTrilogyLauncher() override;

	void Construct(const FArguments& InArgs);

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

	// 0:Continue Trilogy, 1:Jak1, 2:Jak2, 3:Jak3, 4:StartMode, 5:ColorGrade, 6:DevMode, 7:Setup&Overrides, 8:Quit
	static constexpr int32 NumMenuRows = 9;

	void SetFocusedRow(int32 NewIdx);
	void StepFocusedRow(int32 StepDir);
	void RefreshSelectionVisuals();
	void RefreshGameBadgesAndOverrides();
	void CycleStartMode(int32 StepDir);
	void CycleVisualGrade(int32 StepDir);
	void ToggleDevMode();
	void ToggleSetupDrawer(bool bOpen);
	void ActivateRow(int32 RowIdx);
	void LaunchContinueTrilogy();
	void LoadRemasterVisualGrade();
	void SaveRemasterVisualGrade() const;

	FReply HandleBrowseIsoClicked();
	FReply HandleRunSetupClicked();
	FReply HandleCancelSetupClicked();
	FReply HandleReloadOverridesClicked();
	void AppendSetupLogLine(const FString& Line);
	void PollSetupProcessOutput();
	void CleanupSetupProcess(bool bTerminate);

	UJakBridgeSubsystem* BridgeSubsystem = nullptr;
	FOnJakTrilogyGameSelected OnSelectGameDelegate;
	FOnJakTrilogyDevModeToggled OnToggleDevModeDelegate;
	FOnJakTrilogyQuit OnQuitDelegate;

	int32 FocusedRowIdx = 0;
	int32 SelectedGameIdx = 0; // 0=Jak1, 1=Jak2, 2=Jak3
	int32 StartModeIdx = 0;    // 0=Fast World, 1=Full OG Title & Intro
	int32 VisualGradeIdx = 0;  // 0=Auto Biome, 1=Tropical Vibrant, 2=Golden Sunset, 3=Crisp Classic HD
	bool bDevModeEnabled = false;
	bool bSetupDrawerOpen = false;
	bool bGameReady[3] = { false, false, false };

	FJakTrilogyCampaignState CampaignState;
	FChapterMeta Chapters[3];
	FLinearColor ChapterAccents[3];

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
	TSharedPtr<STextBlock> GameBadgeTexts[3];
	TSharedPtr<STextBlock> StartModeValueText;
	TSharedPtr<STextBlock> VisualGradeValueText;
	TSharedPtr<STextBlock> DevModeValueText;
	TSharedPtr<STextBlock> SetupDrawerValueText;
	TSharedPtr<STextBlock> ChapterSubtitleText;
	TSharedPtr<STextBlock> ChapterZoneCountText;
	TSharedPtr<STextBlock> ControllerBadgeText;

	TSharedPtr<SBorder> SetupDrawerBorder;
	TSharedPtr<STextBlock> IsoPathText;
	TSharedPtr<STextBlock> SetupStatusText;
	TSharedPtr<STextBlock> SetupLogText;
	TSharedPtr<SScrollBox> SetupLogScrollBox;
	TSharedPtr<STextBlock> OverridesStatusText;
};
