#include "SJakRemasterMenu.h"
#include "JakBridgeStyleHelpers.h"

#include "Input/Reply.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace JakMenuPalette
{
static const FLinearColor Backdrop(0.01f, 0.015f, 0.025f, 0.48f);
static const FLinearColor PanelBg(0.024f, 0.031f, 0.048f, 0.86f);
static const FLinearColor CardInnerBg(0.045f, 0.060f, 0.095f, 0.78f);
static const FLinearColor RowNormal(1.0f, 1.0f, 1.0f, 0.025f);
static const FLinearColor RowSelected(0.91f, 0.725f, 0.28f, 0.14f);
static const FLinearColor TabInactive(1.0f, 1.0f, 1.0f, 0.03f);
static const FLinearColor TabActive(0.91f, 0.725f, 0.28f, 0.16f);
static const FLinearColor Gold(0.91f, 0.725f, 0.28f, 1.0f);
static const FLinearColor GoldBright(1.0f, 0.84f, 0.38f, 1.0f);
static const FLinearColor Teal(0.24f, 0.76f, 0.72f, 1.0f);
static const FLinearColor Parchment(0.96f, 0.94f, 0.88f, 1.0f);
static const FLinearColor Muted(0.68f, 0.74f, 0.82f, 1.0f);
}

static FButtonStyle MakeFlatButtonStyle(const FSlateBrush* Brush, const FLinearColor& Norm, const FLinearColor& Hov, const FLinearColor& Press)
{
	FButtonStyle Style = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder");
	FSlateBrush BNorm = *Brush;
	BNorm.TintColor = FSlateColor(Norm);
	FSlateBrush BHov = *Brush;
	BHov.TintColor = FSlateColor(Hov);
	FSlateBrush BPress = *Brush;
	BPress.TintColor = FSlateColor(Press);
	Style.SetNormal(BNorm);
	Style.SetHovered(BHov);
	Style.SetPressed(BPress);
	Style.SetNormalPadding(FMargin(0.0f));
	Style.SetPressedPadding(FMargin(0.0f));
	return Style;
}

void SJakRemasterMenu::Construct(const FArguments& InArgs)
{
	OnSelectTabDelegate = InArgs._OnSelectTab;
	OnHoverRowDelegate = InArgs._OnHoverRow;
	OnStepRowDelegate = InArgs._OnStepRow;
	OnConfirmRowDelegate = InArgs._OnConfirmRow;
	OnRequestCloseDelegate = InArgs._OnRequestClose;

	WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	InvisibleBtnStyle = MakeFlatButtonStyle(
		WhiteBrush,
		FLinearColor(0.0f, 0.0f, 0.0f, 0.0f),
		FLinearColor(1.0f, 1.0f, 1.0f, 0.06f),
		FLinearColor(0.91f, 0.725f, 0.28f, 0.20f));
	TabBtnStyle = MakeFlatButtonStyle(
		WhiteBrush,
		FLinearColor(0.0f, 0.0f, 0.0f, 0.0f),
		FLinearColor(0.91f, 0.725f, 0.28f, 0.14f),
		FLinearColor(0.91f, 0.725f, 0.28f, 0.28f));
	StepBtnStyle = MakeFlatButtonStyle(
		WhiteBrush,
		FLinearColor(1.0f, 1.0f, 1.0f, 0.05f),
		FLinearColor(0.91f, 0.725f, 0.28f, 0.24f),
		FLinearColor(0.91f, 0.725f, 0.28f, 0.44f));
	WarpBtnStyle = MakeFlatButtonStyle(
		WhiteBrush,
		FLinearColor(0.91f, 0.725f, 0.28f, 0.18f),
		FLinearColor(0.91f, 0.725f, 0.28f, 0.42f),
		FLinearColor(1.0f, 0.84f, 0.38f, 0.65f));
	CloseBtnStyle = MakeFlatButtonStyle(
		WhiteBrush,
		FLinearColor(1.0f, 1.0f, 1.0f, 0.05f),
		FLinearColor(0.85f, 0.24f, 0.24f, 0.55f),
		FLinearColor(0.95f, 0.30f, 0.30f, 0.75f));

	const FSlateFontInfo TitleFont = JakStyleHelpers::GetMenuDisplayFont(22.0f, true);
	const FSlateFontInfo SubFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	const FSlateFontInfo TabFont = JakStyleHelpers::GetMenuDisplayFont(13.5f, true);
	const FSlateFontInfo CloseFont = JakStyleHelpers::GetMenuDisplayFont(12.0f, true);

	TSharedRef<SHorizontalBox> TabRowBox = SNew(SHorizontalBox);
	const TCHAR* TabLabels[3] = { TEXT("L1 - SETTINGS"), TEXT("DEV OPTIONS"), TEXT("PROGRESS & SAVES - R1") };
	for (int32 t = 0; t < 3; ++t)
	{
		if (t > 0)
		{
			TabRowBox->AddSlot().AutoWidth()[ SNew(SSpacer).Size(FVector2D(8.0f, 1.0f)) ];
		}
		TabRowBox->AddSlot()
		.FillWidth(1.0f)
		[
			SAssignNew(TabBorders[t], SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(JakMenuPalette::TabInactive)
			.Padding(0.0f)
			[
				SNew(SButton)
				.ButtonStyle(&TabBtnStyle)
				.IsFocusable(false)
				.ContentPadding(FMargin(0.0f))
				.OnClicked_Lambda([this, t]() -> FReply
				{
					OnSelectTabDelegate.ExecuteIfBound(t);
					return FReply::Handled();
				})
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SAssignNew(TabTexts[t], STextBlock)
						.Text(FText::FromString(TabLabels[t]))
						.Font(TabFont)
						.ColorAndOpacity(JakMenuPalette::Muted)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SAssignNew(TabUnderlines[t], SBorder)
						.BorderImage(WhiteBrush)
						.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f))
						.Padding(0.0f)
						[
							SNew(SBox).HeightOverride(3.0f)
						]
					]
				]
			]
		];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(JakMenuPalette::Backdrop)
		.OnMouseButtonDown(this, &SJakRemasterMenu::HandleBackdropMouseDown)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(940.0f)
			.HeightOverride(660.0f)
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(JakMenuPalette::PanelBg)
				.OnMouseButtonDown(this, &SJakRemasterMenu::HandleCardMouseDown)
				.Padding(0.0f)
				[
					SNew(SVerticalBox)
					// Top Gold Accent Hairline
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBorder)
						.BorderImage(WhiteBrush)
						.BorderBackgroundColor(JakMenuPalette::Gold)
						.Padding(0.0f)
						[
							SNew(SBox).HeightOverride(2.0f)
						]
					]
					// Header Bar
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(28.0f, 20.0f, 28.0f, 12.0f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("JaK & DAXTER  -  REMASTER MENU")))
								.Font(TitleFont)
								.ColorAndOpacity(JakMenuPalette::Gold)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f))
							[
								SAssignNew(SubtitleText, STextBlock)
								.Text(FText::FromString(TEXT("Keyboard + Mouse")))
								.Font(SubFont)
								.ColorAndOpacity(JakMenuPalette::Teal)
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Top)
						[
							SNew(SBox)
							.WidthOverride(96.0f)
							.HeightOverride(32.0f)
							[
								SNew(SButton)
								.ButtonStyle(&CloseBtnStyle)
								.IsFocusable(false)
								.HAlign(HAlign_Center)
								.VAlign(VAlign_Center)
								.OnClicked_Lambda([this]() -> FReply
								{
									OnRequestCloseDelegate.ExecuteIfBound();
									return FReply::Handled();
								})
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("CLOSE")))
									.Font(CloseFont)
									.ColorAndOpacity(JakMenuPalette::Parchment)
								]
							]
						]
					]
					// 3 Clickable Tabs
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(24.0f, 0.0f, 24.0f, 14.0f))
					[
						SNew(SBox)
						.HeightOverride(40.0f)
						[
							TabRowBox
						]
					]
					// Scrollable Body Rows / Saves Container
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					.Padding(FMargin(24.0f, 0.0f, 24.0f, 10.0f))
					[
						SAssignNew(BodyScrollBox, SScrollBox)
						+ SScrollBox::Slot()
						[
							SAssignNew(BodyContainer, SVerticalBox)
						]
					]
					// Footer Help Strip
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(24.0f, 4.0f, 24.0f, 14.0f))
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("L1/R1 or Q/E: Tabs   |   Arrows / WASD: Navigate   |   Enter / Cross: Confirm   |   Esc / Start: PS2 Menu   |   F1 / Tab / P / Select: Settings")))
						.Font(SubFont)
						.ColorAndOpacity(JakMenuPalette::Muted)
					]
				]
			]
		]
	];
}

TSharedRef<SWidget> SJakRemasterMenu::BuildRowWidget(int32 RowIdx, const FJakMenuRowData& Row)
{
	// Action rows & Progress tab use Ottselesque display font; Settings & Dev Options parameter rows stay clean sans-serif.
	const FSlateFontInfo ActionFont = JakStyleHelpers::GetMenuDisplayFont(15.0f, true);
	const FSlateFontInfo SettingsRowFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	const FSlateFontInfo RowFont = (Row.Kind == EJakMenuRowKind::Action || BuiltTab == 2) ? ActionFont : SettingsRowFont;
	const FSlateFontInfo StepFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);

	FRowWidgetRefs Refs;
	Refs.Kind = Row.Kind;

	TSharedRef<SBorder> Border = SNew(SBorder)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(JakMenuPalette::RowNormal)
		.OnMouseMove(this, &SJakRemasterMenu::HandleRowMouseMove, RowIdx)
		.Padding(0.0f);
	Refs.RowBorder = Border;

	TSharedRef<SHorizontalBox> RowHBox = SNew(SHorizontalBox);
	RowHBox->AddSlot()
	.AutoWidth()
	[
		SAssignNew(Refs.AccentBar, SBorder)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f))
		.Padding(0.0f)
		[
			SNew(SBox).WidthOverride(3.0f)
		]
	];

	if (Row.Kind == EJakMenuRowKind::Action)
	{
		RowHBox->AddSlot()
		.FillWidth(1.0f)
		[
			SNew(SButton)
			.ButtonStyle(&InvisibleBtnStyle)
			.IsFocusable(false)
			.ContentPadding(FMargin(16.0f, 0.0f, 16.0f, 0.0f))
			.VAlign(VAlign_Center)
			.OnClicked_Lambda([this, RowIdx]() -> FReply
			{
				OnConfirmRowDelegate.ExecuteIfBound(RowIdx);
				return FReply::Handled();
			})
			[
				SAssignNew(Refs.LabelText, STextBlock)
				.Text(FText::FromString(Row.Label))
				.Font(RowFont)
				.ColorAndOpacity(JakMenuPalette::Muted)
			]
		];
	}
	else if (Row.Kind == EJakMenuRowKind::Stepper)
	{
		RowHBox->AddSlot()
		.FillWidth(1.0f)
		.Padding(FMargin(16.0f, 0.0f, 12.0f, 0.0f))
		.VAlign(VAlign_Center)
		[
			SAssignNew(Refs.LabelText, STextBlock)
			.Text(FText::FromString(Row.Label))
			.Font(RowFont)
			.ColorAndOpacity(JakMenuPalette::Muted)
		];

		RowHBox->AddSlot()
		.AutoWidth()
		.Padding(FMargin(0.0f, 5.0f, 12.0f, 5.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(36.0f)
				[
					SNew(SButton)
					.ButtonStyle(&StepBtnStyle)
					.IsFocusable(false)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.OnClicked_Lambda([this, RowIdx]() -> FReply
					{
						OnHoverRowDelegate.ExecuteIfBound(RowIdx);
						OnStepRowDelegate.ExecuteIfBound(RowIdx, -1);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("<")))
						.Font(StepFont)
						.ColorAndOpacity(JakMenuPalette::Parchment)
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(290.0f)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SAssignNew(Refs.ValueText, STextBlock)
					.Text(FText::FromString(Row.Value))
					.Font(RowFont)
					.ColorAndOpacity(JakMenuPalette::Teal)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(36.0f)
				[
					SNew(SButton)
					.ButtonStyle(&StepBtnStyle)
					.IsFocusable(false)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.OnClicked_Lambda([this, RowIdx]() -> FReply
					{
						OnHoverRowDelegate.ExecuteIfBound(RowIdx);
						OnStepRowDelegate.ExecuteIfBound(RowIdx, 1);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT(">")))
						.Font(StepFont)
						.ColorAndOpacity(JakMenuPalette::Parchment)
					]
				]
			]
		];
	}
	else // Warp
	{
		RowHBox->AddSlot()
		.FillWidth(1.0f)
		.Padding(FMargin(16.0f, 0.0f, 12.0f, 0.0f))
		.VAlign(VAlign_Center)
		[
			SAssignNew(Refs.LabelText, STextBlock)
			.Text(FText::FromString(Row.Label))
			.Font(RowFont)
			.ColorAndOpacity(JakMenuPalette::Muted)
		];

		RowHBox->AddSlot()
		.AutoWidth()
		.Padding(FMargin(0.0f, 5.0f, 12.0f, 5.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(36.0f)
				[
					SNew(SButton)
					.ButtonStyle(&StepBtnStyle)
					.IsFocusable(false)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.OnClicked_Lambda([this, RowIdx]() -> FReply
					{
						OnHoverRowDelegate.ExecuteIfBound(RowIdx);
						OnStepRowDelegate.ExecuteIfBound(RowIdx, -1);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("<")))
						.Font(StepFont)
						.ColorAndOpacity(JakMenuPalette::Parchment)
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(290.0f)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SAssignNew(Refs.ValueText, STextBlock)
					.Text(FText::FromString(Row.Value))
					.Font(RowFont)
					.ColorAndOpacity(JakMenuPalette::Teal)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(36.0f)
				[
					SNew(SButton)
					.ButtonStyle(&StepBtnStyle)
					.IsFocusable(false)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.OnClicked_Lambda([this, RowIdx]() -> FReply
					{
						OnHoverRowDelegate.ExecuteIfBound(RowIdx);
						OnStepRowDelegate.ExecuteIfBound(RowIdx, 1);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT(">")))
						.Font(StepFont)
						.ColorAndOpacity(JakMenuPalette::Parchment)
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(10.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(SBox)
				.WidthOverride(78.0f)
				[
					SNew(SButton)
					.ButtonStyle(&WarpBtnStyle)
					.IsFocusable(false)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.OnClicked_Lambda([this, RowIdx]() -> FReply
					{
						OnHoverRowDelegate.ExecuteIfBound(RowIdx);
						OnConfirmRowDelegate.ExecuteIfBound(RowIdx);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("WARP")))
						.Font(StepFont)
						.ColorAndOpacity(JakMenuPalette::GoldBright)
					]
				]
			]
		];
	}

	Border->SetContent(RowHBox);
	RowWidgets.Add(Refs);

	TSharedRef<SWidget> RowBox = SNew(SBox)
		.HeightOverride((BuiltTab == 1) ? 44.0f : 42.0f)
		[
			Border
		];
	RowScrollTargets.Add(RowBox);
	return RowBox;
}

void SJakRemasterMenu::RebuildTabContents(const FJakMenuViewModel& InVM)
{
	if (!BodyContainer.IsValid())
	{
		return;
	}

	BuiltTab = InVM.ActiveTab;
	BuiltRowCount = InVM.Rows.Num();
	LastScrolledRow = -1;
	BodyContainer->ClearChildren();
	RowWidgets.Reset();
	RowScrollTargets.Reset();
	SaveSlotTexts.Reset();
	CompletionText.Reset();

	if (InVM.ActiveTab == 2)
	{
		const FSlateFontInfo CompFont = JakStyleHelpers::GetMenuDisplayFont(13.5f, true);
		const FSlateFontInfo SlotFont = JakStyleHelpers::GetMenuDisplayFont(12.5f, true);

		BodyContainer->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
		[
			SNew(SBox)
			.HeightOverride(42.0f)
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(JakMenuPalette::CardInnerBg)
				.Padding(FMargin(16.0f, 0.0f))
				.VAlign(VAlign_Center)
				[
					SAssignNew(CompletionText, STextBlock)
					.Text(FText::FromString(InVM.CompletionSummary))
					.Font(CompFont)
					.ColorAndOpacity(JakMenuPalette::Gold)
				]
			]
		];

		for (int32 s = 0; s < 4; ++s)
		{
			TSharedPtr<STextBlock> SlotTxt;
			const FString InitialSlot = InVM.SaveSlots.IsValidIndex(s) ? InVM.SaveSlots[s] : TEXT("");
			const bool bPresent = InVM.SaveSlotPresent.IsValidIndex(s) ? InVM.SaveSlotPresent[s] : false;

			BodyContainer->AddSlot()
			.AutoHeight()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 6.0f))
			[
				SNew(SBox)
				.HeightOverride(40.0f)
				[
					SNew(SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(JakMenuPalette::RowNormal)
					.Padding(FMargin(16.0f, 0.0f))
					.VAlign(VAlign_Center)
					[
						SAssignNew(SlotTxt, STextBlock)
						.Text(FText::FromString(InitialSlot))
						.Font(SlotFont)
						.ColorAndOpacity(bPresent ? JakMenuPalette::Parchment : JakMenuPalette::Muted)
					]
				]
			];
			SaveSlotTexts.Add(SlotTxt);
		}

		BodyContainer->AddSlot().FillHeight(1.0f)[ SNew(SSpacer) ];
	}

	for (int32 i = 0; i < InVM.Rows.Num(); ++i)
	{
		BodyContainer->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 5.0f))
		[
			BuildRowWidget(i, InVM.Rows[i])
		];
	}
}

void SJakRemasterMenu::UpdateState(const FJakMenuViewModel& InVM)
{
	if (SubtitleText.IsValid())
	{
		SubtitleText->SetText(FText::FromString(InVM.Subtitle));
	}

	for (int32 t = 0; t < 3; ++t)
	{
		const bool bAct = (t == InVM.ActiveTab);
		if (TabBorders[t].IsValid())
		{
			TabBorders[t]->SetBorderBackgroundColor(bAct ? JakMenuPalette::TabActive : JakMenuPalette::TabInactive);
		}
		if (TabUnderlines[t].IsValid())
		{
			TabUnderlines[t]->SetBorderBackgroundColor(bAct ? JakMenuPalette::Gold : FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		}
		if (TabTexts[t].IsValid())
		{
			TabTexts[t]->SetColorAndOpacity(bAct ? JakMenuPalette::Gold : JakMenuPalette::Muted);
		}
	}

	if (BuiltTab != InVM.ActiveTab || BuiltRowCount != InVM.Rows.Num())
	{
		RebuildTabContents(InVM);
	}

	if (InVM.ActiveTab == 2)
	{
		if (CompletionText.IsValid())
		{
			CompletionText->SetText(FText::FromString(InVM.CompletionSummary));
		}
		for (int32 s = 0; s < SaveSlotTexts.Num(); ++s)
		{
			if (SaveSlotTexts[s].IsValid() && InVM.SaveSlots.IsValidIndex(s))
			{
				const bool bPresent = InVM.SaveSlotPresent.IsValidIndex(s) ? InVM.SaveSlotPresent[s] : false;
				SaveSlotTexts[s]->SetText(FText::FromString(InVM.SaveSlots[s]));
				SaveSlotTexts[s]->SetColorAndOpacity(bPresent ? JakMenuPalette::Parchment : JakMenuPalette::Muted);
			}
		}
	}

	for (int32 i = 0; i < RowWidgets.Num() && i < InVM.Rows.Num(); ++i)
	{
		const bool bSel = (i == InVM.SelectedRow);
		const FRowWidgetRefs& R = RowWidgets[i];
		if (R.RowBorder.IsValid())
		{
			R.RowBorder->SetBorderBackgroundColor(bSel ? JakMenuPalette::RowSelected : JakMenuPalette::RowNormal);
		}
		if (R.AccentBar.IsValid())
		{
			R.AccentBar->SetBorderBackgroundColor(bSel ? JakMenuPalette::Gold : FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		}
		if (R.LabelText.IsValid())
		{
			R.LabelText->SetText(FText::FromString(InVM.Rows[i].Label));
			R.LabelText->SetColorAndOpacity(bSel ? JakMenuPalette::Parchment : JakMenuPalette::Muted);
		}
		if (R.ValueText.IsValid())
		{
			R.ValueText->SetText(FText::FromString(InVM.Rows[i].Value));
			R.ValueText->SetColorAndOpacity(bSel ? JakMenuPalette::Gold : JakMenuPalette::Teal);
		}
	}

	if (BodyScrollBox.IsValid() && InVM.SelectedRow != LastScrolledRow && RowScrollTargets.IsValidIndex(InVM.SelectedRow) && RowScrollTargets[InVM.SelectedRow].IsValid())
	{
		LastScrolledRow = InVM.SelectedRow;
		BodyScrollBox->ScrollDescendantIntoView(RowScrollTargets[InVM.SelectedRow], true, EDescendantScrollDestination::IntoView);
	}
}

FReply SJakRemasterMenu::HandleBackdropMouseDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton ||
		MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		OnRequestCloseDelegate.ExecuteIfBound();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SJakRemasterMenu::HandleCardMouseDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		OnRequestCloseDelegate.ExecuteIfBound();
		return FReply::Handled();
	}
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SJakRemasterMenu::HandleRowMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, int32 RowIdx)
{
	const FVector2D ScreenPos = MouseEvent.GetScreenSpacePosition();
	if (!bHasHoverScreenPos)
	{
		LastHoverScreenPos = ScreenPos;
		bHasHoverScreenPos = true;
		return FReply::Unhandled();
	}
	if ((ScreenPos - LastHoverScreenPos).SizeSquared() > 4.0)
	{
		LastHoverScreenPos = ScreenPos;
		OnHoverRowDelegate.ExecuteIfBound(RowIdx);
	}
	return FReply::Unhandled();
}
