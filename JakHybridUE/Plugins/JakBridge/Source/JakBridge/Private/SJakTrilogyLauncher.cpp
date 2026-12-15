#include "SJakTrilogyLauncher.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Input/Reply.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace JakHubPalette
{
static const FLinearColor RailScrim(0.031f, 0.039f, 0.055f, 0.66f); // rgba(8, 10, 14, 0.66)
static const FLinearColor HairlineGold(0.91f, 0.725f, 0.28f, 0.45f);
static const FLinearColor HairlineDim(1.0f, 1.0f, 1.0f, 0.10f);
static const FLinearColor Gold(0.91f, 0.725f, 0.28f, 1.0f);
static const FLinearColor Parchment(0.96f, 0.94f, 0.88f, 1.0f);
static const FLinearColor Muted(0.70f, 0.76f, 0.84f, 0.85f);
static const FLinearColor Whisper(0.70f, 0.75f, 0.82f, 0.68f);
static const FLinearColor Transparent(0.0f, 0.0f, 0.0f, 0.0f);
}

static const TCHAR* kHubVisualGradeLabels[] = {
	TEXT("Auto Biome"),
	TEXT("Tropical Vibrant"),
	TEXT("Golden Sunset"),
	TEXT("Crisp Classic HD")
};

static FButtonStyle MakeMinimalRowButtonStyle(const FSlateBrush* Brush)
{
	FButtonStyle Style = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder");
	FSlateBrush BNorm = *Brush;
	BNorm.TintColor = FSlateColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
	FSlateBrush BHov = *Brush;
	BHov.TintColor = FSlateColor(FLinearColor(1.0f, 1.0f, 1.0f, 0.045f));
	FSlateBrush BPress = *Brush;
	BPress.TintColor = FSlateColor(FLinearColor(0.91f, 0.725f, 0.28f, 0.12f));
	Style.SetNormal(BNorm);
	Style.SetHovered(BHov);
	Style.SetPressed(BPress);
	Style.SetNormalPadding(FMargin(0.0f));
	Style.SetPressedPadding(FMargin(0.0f));
	return Style;
}

void SJakTrilogyLauncher::Construct(const FArguments& InArgs)
{
	bDevModeEnabled = InArgs._bInitialDevMode;
	OnSelectGameDelegate = InArgs._OnSelectGame;
	OnToggleDevModeDelegate = InArgs._OnToggleDevMode;
	OnQuitDelegate = InArgs._OnQuit;

	WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	RowBtnStyle = MakeMinimalRowButtonStyle(WhiteBrush);
	LoadRemasterVisualGrade();

	ChapterAccents[0] = FLinearColor(0.91f, 0.725f, 0.28f, 1.0f); // Jak 1 Gold
	ChapterAccents[1] = FLinearColor(0.92f, 0.42f, 0.18f, 1.0f);  // Jak 2 Krimzon Ember
	ChapterAccents[2] = FLinearColor(0.24f, 0.76f, 0.72f, 1.0f);  // Jak 3 Light Cyan

	auto CountGameZones = [](const TCHAR* GameSubdir) -> int32
	{
		TArray<FString> Found;
		const FString Pattern = FPaths::Combine(FPaths::ProjectContentDir(), GameSubdir, TEXT("Maps/Levels/L_*.umap"));
		IFileManager::Get().FindFiles(Found, *Pattern, true, false);
		return Found.Num();
	};
	const int32 Jak2Zones = CountGameZones(TEXT("Jak2"));
	const int32 Jak3Zones = CountGameZones(TEXT("Jak3"));

	Chapters[0] = {
		EJakGameId::Jak1,
		TEXT("JAK AND DAXTER"),
		TEXT("Sandover Village to Gol & Maia's Citadel"),
		TEXT("CHAPTER I   ·   22 STREAMING ZONES"),
	};
	Chapters[1] = {
		EJakGameId::Jak2,
		TEXT("JAK II"),
		TEXT("Fortress Prison, Haven City, Forest & Sewers"),
		FString::Printf(TEXT("CHAPTER II   ·   %d STREAMING ZONES"), Jak2Zones),
	};
	Chapters[2] = {
		EJakGameId::Jak3,
		TEXT("JAK 3"),
		TEXT("Spargus City, Great Wasteland & Precursor Temple"),
		FString::Printf(TEXT("CHAPTER III   ·   %d STREAMING ZONES"), Jak3Zones),
	};

	const FSlateFontInfo EyebrowFont = FCoreStyle::GetDefaultFontStyle("Bold", 9);
	const FSlateFontInfo TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 28);
	const FSlateFontInfo ItemFont = FCoreStyle::GetDefaultFontStyle("Bold", 15);
	const FSlateFontInfo OptionFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	const FSlateFontInfo ValueFont = FCoreStyle::GetDefaultFontStyle("Regular", 11);
	const FSlateFontInfo MetaFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	const FSlateFontInfo HintFont = FCoreStyle::GetDefaultFontStyle("Regular", 9);

	auto MakeMenuRow = [this](int32 RowIdx, TSharedRef<SWidget> Content, float RowHeight) -> TSharedRef<SWidget>
	{
		return SNew(SBox)
			.HeightOverride(RowHeight)
			[
				SNew(SButton)
				.ButtonStyle(&RowBtnStyle)
				.IsFocusable(false)
				.ContentPadding(FMargin(0.0f))
				.OnHovered_Lambda([this, RowIdx]() { SetFocusedRow(RowIdx); })
				.OnClicked_Lambda([this, RowIdx]() -> FReply
				{
					SetFocusedRow(RowIdx);
					ActivateRow(RowIdx);
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(FMargin(0.0f, 6.0f))
					[
						SNew(SBox)
						.WidthOverride(3.0f)
						[
							SAssignNew(RowAccentBars[RowIdx], SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(JakHubPalette::Transparent)
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(FMargin(16.0f, 0.0f, 4.0f, 0.0f))
					[
						Content
					]
				]
			];
	};

	TSharedRef<SVerticalBox> MenuListBox = SNew(SVerticalBox);
	for (int32 i = 0; i < 3; ++i)
	{
		MenuListBox->AddSlot()
		.AutoHeight()
		[
			MakeMenuRow(
				i,
				SAssignNew(RowTitleTexts[i], STextBlock)
				.Text(FText::FromString(Chapters[i].Title))
				.Font(ItemFont)
				.ColorAndOpacity(JakHubPalette::Parchment),
				46.0f)
		];
	}

	MenuListBox->AddSlot()
	.AutoHeight()
	.Padding(FMargin(19.0f, 14.0f, 0.0f, 14.0f))
	[
		SNew(SBox)
		.HeightOverride(1.0f)
		[
			SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(JakHubPalette::HairlineDim)
		]
	];

	MenuListBox->AddSlot()
	.AutoHeight()
	[
		MakeMenuRow(
			3,
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SAssignNew(RowTitleTexts[3], STextBlock)
				.Text(FText::FromString(TEXT("COLOR GRADE")))
				.Font(OptionFont)
				.ColorAndOpacity(JakHubPalette::Muted)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SAssignNew(VisualGradeValueText, STextBlock)
				.Text(FText::FromString(kHubVisualGradeLabels[VisualGradeIdx]))
				.Font(ValueFont)
				.ColorAndOpacity(JakHubPalette::Gold)
			],
			34.0f)
	];

	MenuListBox->AddSlot()
	.AutoHeight()
	[
		MakeMenuRow(
			4,
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SAssignNew(RowTitleTexts[4], STextBlock)
				.Text(FText::FromString(TEXT("DEV MODE")))
				.Font(OptionFont)
				.ColorAndOpacity(JakHubPalette::Muted)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SAssignNew(DevModeValueText, STextBlock)
				.Text(FText::FromString(bDevModeEnabled ? TEXT("ON") : TEXT("OFF")))
				.Font(ValueFont)
				.ColorAndOpacity(bDevModeEnabled ? JakHubPalette::Gold : JakHubPalette::Muted)
			],
			34.0f)
	];

	MenuListBox->AddSlot()
	.AutoHeight()
	.Padding(FMargin(0.0f, 6.0f, 0.0f, 0.0f))
	[
		MakeMenuRow(
			5,
			SAssignNew(RowTitleTexts[5], STextBlock)
			.Text(FText::FromString(TEXT("QUIT")))
			.Font(OptionFont)
			.ColorAndOpacity(JakHubPalette::Muted),
			34.0f)
	];

	// Full viewport overlay: transparent on the right so live 3D Sandover + Jak & Daxter idle scene shines
	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Fill)
		[
			SNew(SBox)
			.WidthOverride(410.0f)
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(JakHubPalette::RailScrim)
				.Padding(FMargin(44.0f, 54.0f, 32.0f, 34.0f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("T H E   P R E C U R S O R   T R I L O G Y")))
						.Font(EyebrowFont)
						.ColorAndOpacity(JakHubPalette::Gold)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.0f, 10.0f, 0.0f, 16.0f))
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("JAK & DAXTER")))
						.Font(TitleFont)
						.ColorAndOpacity(JakHubPalette::Parchment)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.0f, 0.0f, 0.0f, 36.0f))
					[
						SNew(SBox)
						.HeightOverride(1.0f)
						[
							SNew(SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(JakHubPalette::HairlineGold)
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						MenuListBox
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					[
						SNew(SSpacer)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))
					[
						SAssignNew(ChapterZoneCountText, STextBlock)
						.Text(FText::FromString(Chapters[0].ZoneBadge))
						.Font(EyebrowFont)
						.ColorAndOpacity(ChapterAccents[0])
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.0f, 0.0f, 0.0f, 16.0f))
					[
						SAssignNew(ChapterSubtitleText, STextBlock)
						.Text(FText::FromString(Chapters[0].Subtitle))
						.Font(MetaFont)
						.ColorAndOpacity(JakHubPalette::Muted)
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("W/S or Stick  Navigate   ·   Enter / X  Play   ·   F8  Bug Shot")))
						.Font(HintFont)
						.ColorAndOpacity(JakHubPalette::Whisper)
					]
				]
			]
		]
	];

	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::SetFocusedRow(int32 NewIdx)
{
	const int32 Clamped = ((NewIdx % NumMenuRows) + NumMenuRows) % NumMenuRows;
	if (Clamped != FocusedRowIdx)
	{
		FocusedRowIdx = Clamped;
		if (FocusedRowIdx >= 0 && FocusedRowIdx <= 2)
		{
			SelectedGameIdx = FocusedRowIdx;
		}
		RefreshSelectionVisuals();
	}
}

void SJakTrilogyLauncher::CycleVisualGrade(int32 StepDir)
{
	const int32 N = UE_ARRAY_COUNT(kHubVisualGradeLabels);
	VisualGradeIdx = (VisualGradeIdx + StepDir + N) % N;
	SaveRemasterVisualGrade();
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::ToggleDevMode()
{
	bDevModeEnabled = !bDevModeEnabled;
	OnToggleDevModeDelegate.ExecuteIfBound(bDevModeEnabled);
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::ActivateRow(int32 RowIdx)
{
	if (RowIdx >= 0 && RowIdx <= 2)
	{
		SelectedGameIdx = RowIdx;
		SaveRemasterVisualGrade();
		OnSelectGameDelegate.ExecuteIfBound(Chapters[SelectedGameIdx].GameId);
	}
	else if (RowIdx == 3)
	{
		CycleVisualGrade(1);
	}
	else if (RowIdx == 4)
	{
		ToggleDevMode();
	}
	else if (RowIdx == 5)
	{
		OnQuitDelegate.ExecuteIfBound();
	}
}

void SJakTrilogyLauncher::LoadRemasterVisualGrade()
{
	const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Config/JakRemasterSettings.json");
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *SavePath))
	{
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid())
	{
		int32 Parsed = 0;
		if (Root->TryGetNumberField(TEXT("VisualGradeIdx"), Parsed))
		{
			VisualGradeIdx = FMath::Clamp(Parsed, 0, 3);
		}
	}
}

void SJakTrilogyLauncher::SaveRemasterVisualGrade() const
{
	const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Config/JakRemasterSettings.json");
	TSharedPtr<FJsonObject> Root;
	FString ExistingJson;
	if (FFileHelper::LoadFileToString(ExistingJson, *SavePath))
	{
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ExistingJson);
		FJsonSerializer::Deserialize(Reader, Root);
	}
	if (!Root.IsValid())
	{
		Root = MakeShared<FJsonObject>();
	}
	Root->SetNumberField(TEXT("VisualGradeIdx"), VisualGradeIdx);

	FString OutJson;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutJson);
	if (FJsonSerializer::Serialize(Root.ToSharedRef(), Writer))
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(SavePath), true);
		FFileHelper::SaveStringToFile(OutJson, *SavePath);
	}
}

void SJakTrilogyLauncher::RefreshSelectionVisuals()
{
	const int32 ActiveChapter = FMath::Clamp(SelectedGameIdx, 0, 2);
	const FLinearColor& ActiveAccent = ChapterAccents[ActiveChapter];

	if (ChapterZoneCountText.IsValid())
	{
		ChapterZoneCountText->SetText(FText::FromString(Chapters[ActiveChapter].ZoneBadge));
		ChapterZoneCountText->SetColorAndOpacity(ActiveAccent);
	}
	if (ChapterSubtitleText.IsValid())
	{
		ChapterSubtitleText->SetText(FText::FromString(Chapters[ActiveChapter].Subtitle));
	}
	if (VisualGradeValueText.IsValid())
	{
		VisualGradeValueText->SetText(FText::FromString(
			FString::Printf(TEXT("< %s >"), kHubVisualGradeLabels[FMath::Clamp(VisualGradeIdx, 0, 3)])));
		VisualGradeValueText->SetColorAndOpacity(FocusedRowIdx == 3 ? JakHubPalette::Gold : JakHubPalette::Muted);
	}
	if (DevModeValueText.IsValid())
	{
		DevModeValueText->SetText(FText::FromString(bDevModeEnabled ? TEXT("ON") : TEXT("OFF")));
		DevModeValueText->SetColorAndOpacity(
			bDevModeEnabled ? JakHubPalette::Gold : (FocusedRowIdx == 4 ? JakHubPalette::Parchment : JakHubPalette::Muted));
	}

	for (int32 i = 0; i < NumMenuRows; ++i)
	{
		const bool bFocused = (i == FocusedRowIdx);
		const FLinearColor Accent = (i < 3) ? ChapterAccents[i] : JakHubPalette::Gold;
		if (RowAccentBars[i].IsValid())
		{
			RowAccentBars[i]->SetBorderBackgroundColor(bFocused ? Accent : JakHubPalette::Transparent);
		}
		if (RowTitleTexts[i].IsValid())
		{
			const FLinearColor TextCol = bFocused
				? (i < 3 ? Accent : JakHubPalette::Parchment)
				: (i < 3 ? JakHubPalette::Parchment : JakHubPalette::Muted);
			RowTitleTexts[i]->SetColorAndOpacity(TextCol);
		}
	}
}

FReply SJakTrilogyLauncher::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	if (Key == EKeys::Up || Key == EKeys::W || Key == EKeys::Gamepad_DPad_Up)
	{
		SetFocusedRow(FocusedRowIdx - 1);
		return FReply::Handled();
	}
	if (Key == EKeys::Down || Key == EKeys::S || Key == EKeys::Gamepad_DPad_Down)
	{
		SetFocusedRow(FocusedRowIdx + 1);
		return FReply::Handled();
	}
	if (Key == EKeys::Left || Key == EKeys::A || Key == EKeys::Gamepad_DPad_Left)
	{
		if (FocusedRowIdx == 3)
		{
			CycleVisualGrade(-1);
		}
		else if (FocusedRowIdx == 4)
		{
			ToggleDevMode();
		}
		return FReply::Handled();
	}
	if (Key == EKeys::Right || Key == EKeys::D || Key == EKeys::Gamepad_DPad_Right)
	{
		if (FocusedRowIdx == 3)
		{
			CycleVisualGrade(1);
		}
		else if (FocusedRowIdx == 4)
		{
			ToggleDevMode();
		}
		return FReply::Handled();
	}
	if (Key == EKeys::G || Key == EKeys::Gamepad_FaceButton_Left)
	{
		CycleVisualGrade(1);
		return FReply::Handled();
	}
	if (Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		ActivateRow(FocusedRowIdx);
		return FReply::Handled();
	}
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right)
	{
		OnQuitDelegate.ExecuteIfBound();
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}
