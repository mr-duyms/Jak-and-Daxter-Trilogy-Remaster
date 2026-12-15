#pragma once

#include "CoreMinimal.h"
#include "JakBridgeSubsystem.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class SBorder;
class SButton;
class SImage;
class STextBlock;
class UTexture2D;

DECLARE_DELEGATE_OneParam(FOnJakTrilogyGameSelected, EJakGameId);
DECLARE_DELEGATE_OneParam(FOnJakTrilogyDevModeToggled, bool);
DECLARE_DELEGATE(FOnJakTrilogyQuit);

/**
 * Minimalist Witcher 3-inspired Trilogy Launcher rendered transparently in UE5 Slate
 * over a live 3D Sandover Village scene with Jak & Daxter idling in real time.
 */
class SJakTrilogyLauncher : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SJakTrilogyLauncher)
		: _bInitialDevMode(false)
	{}
		SLATE_ARGUMENT(bool, bInitialDevMode)
		SLATE_EVENT(FOnJakTrilogyGameSelected, OnSelectGame)
		SLATE_EVENT(FOnJakTrilogyDevModeToggled, OnToggleDevMode)
		SLATE_EVENT(FOnJakTrilogyQuit, OnQuit)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	struct FChapterMeta
	{
		EJakGameId GameId = EJakGameId::Jak1;
		FString Title;
		FString Subtitle;
		FString ZoneBadge;
	};

	static constexpr int32 NumMenuRows = 6; // 0:Jak1, 1:Jak2, 2:Jak3, 3:ColorGrade, 4:DevMode, 5:Quit

	void SetFocusedRow(int32 NewIdx);
	void RefreshSelectionVisuals();
	void CycleVisualGrade(int32 StepDir);
	void ToggleDevMode();
	void ActivateRow(int32 RowIdx);
	void LoadRemasterVisualGrade();
	void SaveRemasterVisualGrade() const;

	FOnJakTrilogyGameSelected OnSelectGameDelegate;
	FOnJakTrilogyDevModeToggled OnToggleDevModeDelegate;
	FOnJakTrilogyQuit OnQuitDelegate;

	int32 FocusedRowIdx = 0;
	int32 SelectedGameIdx = 0; // Last focused chapter (0=Jak1, 1=Jak2, 2=Jak3)
	int32 VisualGradeIdx = 0;  // 0=Auto Biome, 1=Tropical Vibrant, 2=Golden Sunset, 3=Crisp Classic HD
	bool bDevModeEnabled = false;

	FChapterMeta Chapters[3];
	FLinearColor ChapterAccents[3];

	const FSlateBrush* WhiteBrush = nullptr;
	FButtonStyle RowBtnStyle;

	TSharedPtr<SBorder> RowAccentBars[NumMenuRows];
	TSharedPtr<STextBlock> RowTitleTexts[NumMenuRows];
	TSharedPtr<STextBlock> VisualGradeValueText;
	TSharedPtr<STextBlock> DevModeValueText;
	TSharedPtr<STextBlock> ChapterSubtitleText;
	TSharedPtr<STextBlock> ChapterZoneCountText;
};
