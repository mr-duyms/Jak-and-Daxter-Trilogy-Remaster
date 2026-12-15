#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SBorder;
class SButton;
class SScrollBox;
class STextBlock;
class SVerticalBox;

enum class EJakMenuRowKind : uint8
{
	Action,
	Stepper,
	Warp,
};

struct FJakMenuRowData
{
	EJakMenuRowKind Kind = EJakMenuRowKind::Action;
	FString Label;
	FString Value;
};

struct FJakMenuViewModel
{
	int32 ActiveTab = 0;
	int32 SelectedRow = 0;
	FString Subtitle;
	TArray<FJakMenuRowData> Rows;
	FString CompletionSummary;
	TArray<FString> SaveSlots;
	TArray<bool> SaveSlotPresent;
};

DECLARE_DELEGATE_OneParam(FOnJakMenuTabSelected, int32);
DECLARE_DELEGATE_OneParam(FOnJakMenuRowEvent, int32);
DECLARE_DELEGATE_TwoParams(FOnJakMenuRowStepped, int32, int32);
DECLARE_DELEGATE(FOnJakMenuRequestClose);

/**
 * Pure native UE5 Slate pause, settings, dev-options, and save-status menu.
 * Replaces raw Canvas hit-testing with DPI-correct Slate buttons and strict mouse/controller separation.
 */
class SJakRemasterMenu : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SJakRemasterMenu) {}
		SLATE_EVENT(FOnJakMenuTabSelected, OnSelectTab)
		SLATE_EVENT(FOnJakMenuRowEvent, OnHoverRow)
		SLATE_EVENT(FOnJakMenuRowStepped, OnStepRow)
		SLATE_EVENT(FOnJakMenuRowEvent, OnConfirmRow)
		SLATE_EVENT(FOnJakMenuRequestClose, OnRequestClose)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void UpdateState(const FJakMenuViewModel& InVM);

	virtual bool SupportsKeyboardFocus() const override { return true; }

private:
	struct FRowWidgetRefs
	{
		EJakMenuRowKind Kind = EJakMenuRowKind::Action;
		TSharedPtr<SBorder> RowBorder;
		TSharedPtr<SBorder> AccentBar;
		TSharedPtr<STextBlock> LabelText;
		TSharedPtr<STextBlock> ValueText;
	};

	void RebuildTabContents(const FJakMenuViewModel& InVM);
	TSharedRef<SWidget> BuildRowWidget(int32 RowIdx, const FJakMenuRowData& Row);

	FReply HandleBackdropMouseDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
	FReply HandleCardMouseDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
	FReply HandleRowMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, int32 RowIdx);

	FOnJakMenuTabSelected OnSelectTabDelegate;
	FOnJakMenuRowEvent OnHoverRowDelegate;
	FOnJakMenuRowStepped OnStepRowDelegate;
	FOnJakMenuRowEvent OnConfirmRowDelegate;
	FOnJakMenuRequestClose OnRequestCloseDelegate;

	const FSlateBrush* WhiteBrush = nullptr;
	FButtonStyle InvisibleBtnStyle;
	FButtonStyle TabBtnStyle;
	FButtonStyle StepBtnStyle;
	FButtonStyle WarpBtnStyle;
	FButtonStyle CloseBtnStyle;

	TSharedPtr<STextBlock> SubtitleText;
	TSharedPtr<SBorder> TabBorders[3];
	TSharedPtr<SBorder> TabUnderlines[3];
	TSharedPtr<STextBlock> TabTexts[3];

	TSharedPtr<SScrollBox> BodyScrollBox;
	TSharedPtr<SVerticalBox> BodyContainer;
	TSharedPtr<STextBlock> CompletionText;
	TArray<TSharedPtr<STextBlock>> SaveSlotTexts;
	TArray<FRowWidgetRefs> RowWidgets;
	TArray<TSharedPtr<SWidget>> RowScrollTargets;

	int32 BuiltTab = -1;
	int32 BuiltRowCount = -1;
	int32 LastScrolledRow = -1;
	FVector2D LastHoverScreenPos = FVector2D::ZeroVector;
	bool bHasHoverScreenPos = false;
};
