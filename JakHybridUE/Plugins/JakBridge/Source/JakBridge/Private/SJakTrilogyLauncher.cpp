#include "SJakTrilogyLauncher.h"
#include "JakBridgeShared.h"
#include "JakBridgeStyleHelpers.h"

#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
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
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace JakTrilogyPalette
{
static const FLinearColor LeftScrim(0.015f, 0.022f, 0.036f, 0.68f);
static const FLinearColor DrawerBg(0.018f, 0.026f, 0.044f, 0.88f);
static const FLinearColor DrawerCardBg(0.040f, 0.058f, 0.092f, 0.85f);
static const FLinearColor Gold(0.93f, 0.74f, 0.28f, 1.0f);
static const FLinearColor Parchment(0.96f, 0.94f, 0.89f, 1.0f);
static const FLinearColor ParchmentDim(0.76f, 0.78f, 0.84f, 0.88f);
static const FLinearColor AccentTeal(0.24f, 0.78f, 0.72f, 1.0f);
static const FLinearColor AccentPurple(0.68f, 0.42f, 0.96f, 1.0f);
static const FLinearColor AccentDesert(0.96f, 0.62f, 0.24f, 1.0f);
static const FLinearColor ReadyGreen(0.32f, 0.86f, 0.56f, 1.0f);
static const FLinearColor NeedsAmber(0.96f, 0.64f, 0.24f, 1.0f);
static const FLinearColor SubtleRule(1.0f, 1.0f, 1.0f, 0.14f);
}

static const TCHAR* kLauncherGradeNames[] =
{
	TEXT("Auto Biome"),
	TEXT("Tropical Vibrant"),
	TEXT("Golden Sunset"),
	TEXT("Crisp Classic HD")
};

static const TCHAR* kLauncherStartModeNames[] =
{
	TEXT("Fast World (Sandover)"),
	TEXT("Full OG Title & Intro")
};

static FButtonStyle MakeLauncherFlatStyle(const FSlateBrush* Brush, const FLinearColor& Norm, const FLinearColor& Hov, const FLinearColor& Press)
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

SJakTrilogyLauncher::~SJakTrilogyLauncher()
{
	CleanupSetupProcess(true);
}

void SJakTrilogyLauncher::Construct(const FArguments& InArgs)
{
	BridgeSubsystem = InArgs._BridgeSubsystem;
	OnSelectGameDelegate = InArgs._OnSelectGame;
	OnToggleDevModeDelegate = InArgs._OnToggleDevMode;
	OnQuitDelegate = InArgs._OnQuit;
	bDevModeEnabled = InArgs._bInitialDevMode;

	Chapters[0] = {
		EJakGameId::Jak1,
		TEXT("JaK and DAXTER: THE PRECURSOR LEGACY"),
		TEXT("SANDOVER VILLAGE  •  FORBIDDEN JUNGLE  •  SENTINEL BEACH"),
		TEXT("OpenGOAL Chapter I  •  Connected Live World  •  Rift Gate -> Jak II")
	};
	Chapters[1] = {
		EJakGameId::Jak2,
		TEXT("JaK II"),
		TEXT("HAVEN CITY  •  DEAD TOWN  •  METAL HEAD NEST"),
		TEXT("OpenGOAL Chapter II  •  Connected Dark Powers  •  Rift Gate -> Jak 3")
	};
	Chapters[2] = {
		EJakGameId::Jak3,
		TEXT("JaK 3"),
		TEXT("SPARGUS CITY  •  THE WASTELAND  •  PRECURSOR CORE"),
		TEXT("OpenGOAL Chapter III  •  Connected Light Powers  •  Rift Gate -> Jak 1")
	};

	ChapterAccents[0] = JakTrilogyPalette::Gold;
	ChapterAccents[1] = JakTrilogyPalette::AccentPurple;
	ChapterAccents[2] = JakTrilogyPalette::AccentDesert;

	LoadRemasterVisualGrade();

	if (BridgeSubsystem)
	{
		CampaignState = BridgeSubsystem->LoadTrilogyCampaign();
		for (int32 i = 0; i < 3; ++i)
		{
			bGameReady[i] = BridgeSubsystem->IsGameReady(static_cast<EJakGameId>(i + 1));
		}
		if (CampaignState.bHasSavedProgress)
		{
			SelectedGameIdx = FMath::Clamp(static_cast<int32>(CampaignState.LastGame) - 1, 0, 2);
		}
		// Pre-populate ISO path if previously saved in setup_settings.json
		const FString SetupJsonPath = FPaths::Combine(BridgeSubsystem->GetProjectRootDir(), TEXT("setup_settings.json"));
		FString SetupJson;
		if (FFileHelper::LoadFileToString(SetupJson, *SetupJsonPath))
		{
			TSharedPtr<FJsonObject> Obj;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(SetupJson);
			if (FJsonSerializer::Deserialize(Reader, Obj) && Obj.IsValid())
			{
				Obj->TryGetStringField(TEXT("iso_path"), SelectedIsoPath);
			}
		}
	}

	SetupStatusMessage = TEXT("Idle — Select your legal PS2 ISO and run Setup.ps1 if any game shows [NEEDS ISO].");
	SetupLogBuffer = TEXT("[Setup] Ready. Assets from CustomOverrides/override_manifest.json load automatically.\n");

	WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	RowBtnStyle = MakeLauncherFlatStyle(
		WhiteBrush,
		FLinearColor(0.0f, 0.0f, 0.0f, 0.0f),
		FLinearColor(1.0f, 1.0f, 1.0f, 0.07f),
		FLinearColor(0.93f, 0.74f, 0.28f, 0.22f));
	DrawerBtnStyle = MakeLauncherFlatStyle(
		WhiteBrush,
		FLinearColor(0.93f, 0.74f, 0.28f, 0.20f),
		FLinearColor(0.93f, 0.74f, 0.28f, 0.36f),
		FLinearColor(0.93f, 0.74f, 0.28f, 0.52f));

	const FSlateFontInfo HeroFont = JakStyleHelpers::GetMenuDisplayFont(42.0f, true);
	const FSlateFontInfo ChapterRowFont = JakStyleHelpers::GetMenuDisplayFont(17.0f, true);
	const FSlateFontInfo HeroSubFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	const FSlateFontInfo RowFont = FCoreStyle::GetDefaultFontStyle("Bold", 14);
	const FSlateFontInfo ValueFont = FCoreStyle::GetDefaultFontStyle("Bold", 12);
	const FSlateFontInfo MetaFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	const FSlateFontInfo DrawerHdrFont = FCoreStyle::GetDefaultFontStyle("Bold", 13);
	const FSlateFontInfo DrawerBodyFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	const FSlateFontInfo DrawerBtnFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);

	auto BuildRailRow = [&](int32 RowIdx, const FString& Label, TSharedPtr<SWidget> RightAccessory) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.ButtonStyle(&RowBtnStyle)
			.ContentPadding(FMargin(0.0f, 7.0f, 10.0f, 7.0f))
			.OnClicked_Lambda([this, RowIdx]()
			{
				SetFocusedRow(RowIdx);
				ActivateRow(RowIdx);
				return FReply::Handled();
			})
			.OnHovered_Lambda([this, RowIdx]()
			{
				SetFocusedRow(RowIdx);
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Fill)
				.Padding(FMargin(0.0f, 1.0f, 12.0f, 1.0f))
				[
					SAssignNew(RowAccentBars[RowIdx], SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(JakTrilogyPalette::Gold)
					[
						SNew(SBox).WidthOverride(4.0f)
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SAssignNew(RowTitleTexts[RowIdx], STextBlock)
					.Text(FText::FromString(Label))
					.Font((RowIdx >= 1 && RowIdx <= 3) ? ChapterRowFont : RowFont)
					.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
					.ShadowOffset(FVector2D(1.0f, 2.0f))
					.ShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(10.0f, 0.0f, 0.0f, 0.0f))
				[
					RightAccessory.IsValid() ? RightAccessory.ToSharedRef() : SNew(SSpacer).Size(FVector2D::ZeroVector)
				]
			];
	};

	const FString ContinueSummary = CampaignState.bHasSavedProgress
		? FString::Printf(TEXT("%s  •  %s"),
			*UJakBridgeSubsystem::GetGameCliName(CampaignState.LastGame).ToUpper(),
			*CampaignState.LastCheckpoints[FMath::Clamp(static_cast<int32>(CampaignState.LastGame) - 1, 0, 2)])
		: TEXT("NEW CAMPAIGN  •  SANDOVER VILLAGE");

	ChildSlot
	[
		SNew(SOverlay)

		// Main foreground layout: Left Witcher-style Trilogy Rail + Right Setup/Overrides Drawer
		+ SOverlay::Slot()
		[
			SNew(SHorizontalBox)

			// Left rail (38% transparent dark scrim fading softly into the live 3D Sandover backdrop)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(JakTrilogyPalette::LeftScrim)
				.Padding(FMargin(44.0f, 36.0f, 36.0f, 30.0f))
				[
					SNew(SBox)
					.WidthOverride(510.0f)
					[
						SNew(SVerticalBox)

						// Header block
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 0.0f, 0.0f, 18.0f))
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("UE5.9 LUMEN  •  OPENGOAL CONNECTED TRILOGY")))
								.Font(HeroSubFont)
								.ColorAndOpacity(JakTrilogyPalette::AccentTeal)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(FMargin(0.0f, 3.0f, 0.0f, 2.0f))
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("JaK and DAXTER")))
								.Font(HeroFont)
								.ColorAndOpacity(JakTrilogyPalette::Gold)
								.ShadowOffset(FVector2D(1.5f, 2.5f))
								.ShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.90f))
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("THE CONTINUOUS TRILOGY COLLECTION")))
								.Font(FCoreStyle::GetDefaultFontStyle("Bold", 15))
								.ColorAndOpacity(JakTrilogyPalette::Parchment)
							]
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
						[
							SNew(SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(JakTrilogyPalette::SubtleRule)
							[
								SNew(SBox).HeightOverride(1.0f)
							]
						]

						// Row 0: Continue Trilogy
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(0, TEXT("CONTINUE TRILOGY"),
								SAssignNew(ContinueValueText, STextBlock)
								.Text(FText::FromString(ContinueSummary))
								.Font(ValueFont)
								.ColorAndOpacity(JakTrilogyPalette::Gold))
						]

						// Rows 1..3: Chapters with [READY] / [NEEDS ISO] badges
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(1, Chapters[0].Title,
								SAssignNew(GameBadgeTexts[0], STextBlock)
								.Text(FText::FromString(TEXT("[CHECKING]")))
								.Font(ValueFont)
								.ColorAndOpacity(JakTrilogyPalette::ReadyGreen))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(2, Chapters[1].Title,
								SAssignNew(GameBadgeTexts[1], STextBlock)
								.Text(FText::FromString(TEXT("[CHECKING]")))
								.Font(ValueFont)
								.ColorAndOpacity(JakTrilogyPalette::ReadyGreen))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(3, Chapters[2].Title,
								SAssignNew(GameBadgeTexts[2], STextBlock)
								.Text(FText::FromString(TEXT("[CHECKING]")))
								.Font(ValueFont)
								.ColorAndOpacity(JakTrilogyPalette::ReadyGreen))
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 8.0f, 0.0f, 8.0f))
						[
							SNew(SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(JakTrilogyPalette::SubtleRule)
							[
								SNew(SBox).HeightOverride(1.0f)
							]
						]

						// Row 4: Start Mode
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(4, TEXT("START MODE"),
								SAssignNew(StartModeValueText, STextBlock)
								.Text(FText::FromString(kLauncherStartModeNames[0]))
								.Font(ValueFont)
								.ColorAndOpacity(JakTrilogyPalette::AccentTeal))
						]

						// Row 5: Color Grade
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(5, TEXT("COLOR GRADE"),
								SAssignNew(VisualGradeValueText, STextBlock)
								.Text(FText::FromString(kLauncherGradeNames[VisualGradeIdx]))
								.Font(ValueFont)
								.ColorAndOpacity(JakTrilogyPalette::Gold))
						]

						// Row 6: Dev Mode
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(6, TEXT("DEV MODE"),
								SAssignNew(DevModeValueText, STextBlock)
								.Text(FText::FromString(bDevModeEnabled ? TEXT("ON") : TEXT("OFF")))
								.Font(ValueFont)
								.ColorAndOpacity(bDevModeEnabled ? JakTrilogyPalette::Gold : JakTrilogyPalette::ParchmentDim))
						]

						// Row 7: Setup & Overrides Drawer
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(7, TEXT("SETUP & OVERRIDES"),
								SAssignNew(SetupDrawerValueText, STextBlock)
								.Text(FText::FromString(TEXT("[OPEN]")))
								.Font(ValueFont)
								.ColorAndOpacity(JakTrilogyPalette::ParchmentDim))
						]

						// Row 8: Quit
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(8, TEXT("QUIT TO DESKTOP"), TSharedPtr<SWidget>())
						]

						// Bottom chapter metadata & controller prompt
						+ SVerticalBox::Slot()
						.FillHeight(1.0f)
						[
							SNew(SSpacer)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 8.0f, 0.0f, 2.0f))
						[
							SAssignNew(ChapterSubtitleText, STextBlock)
							.Text(FText::FromString(Chapters[SelectedGameIdx].Subtitle))
							.Font(MetaFont)
							.ColorAndOpacity(JakTrilogyPalette::Parchment)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 0.0f, 0.0f, 6.0f))
						[
							SAssignNew(ChapterZoneCountText, STextBlock)
							.Text(FText::FromString(Chapters[SelectedGameIdx].ZoneBadge))
							.Font(MetaFont)
							.ColorAndOpacity(JakTrilogyPalette::AccentTeal)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SAssignNew(ControllerBadgeText, STextBlock)
							.Text(FText::FromString(TEXT("Input: Keyboard + Mouse   |   W/S / D-Pad: Select   |   A/D: Step   |   Enter / Cross: Launch")))
							.Font(MetaFont)
							.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
						]
					]
				]
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SSpacer)
			]

			// Right-side BYO-ISO Setup & Custom Overrides Drawer (collapsed until opened)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(0.0f, 36.0f, 36.0f, 36.0f))
			[
				SAssignNew(SetupDrawerBorder, SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(JakTrilogyPalette::DrawerBg)
				.Padding(FMargin(24.0f, 22.0f, 24.0f, 22.0f))
				.Visibility(EVisibility::Collapsed)
				[
					SNew(SBox)
					.WidthOverride(470.0f)
					[
						SNew(SVerticalBox)

						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.FillWidth(1.0f)
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("BYO-ISO SETUP & CUSTOM OVERRIDES")))
								.Font(DrawerHdrFont)
								.ColorAndOpacity(JakTrilogyPalette::Gold)
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SButton)
								.ButtonStyle(&DrawerBtnStyle)
								.ContentPadding(FMargin(10.0f, 4.0f))
								.OnClicked_Lambda([this]()
								{
									ToggleSetupDrawer(false);
									return FReply::Handled();
								})
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("CLOSE [O]")))
									.Font(DrawerBtnFont)
									.ColorAndOpacity(JakTrilogyPalette::Parchment)
								]
							]
						]

						// Card 1: Legal ISO Import & Setup.ps1 runner
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 0.0f, 0.0f, 12.0f))
						[
							SNew(SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(JakTrilogyPalette::DrawerCardBg)
							.Padding(FMargin(14.0f, 12.0f))
							[
								SNew(SVerticalBox)
								+ SVerticalBox::Slot()
								.AutoHeight()
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("1. EXTRACT LEGAL PS2 ISO (OPENGOAL BUILDER)")))
									.Font(DrawerBtnFont)
									.ColorAndOpacity(JakTrilogyPalette::AccentTeal)
								]
								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(FMargin(0.0f, 6.0f, 0.0f, 8.0f))
								[
									SAssignNew(IsoPathText, STextBlock)
									.Text(FText::FromString(SelectedIsoPath.IsEmpty() ? TEXT("No ISO selected yet...") : SelectedIsoPath))
									.Font(DrawerBodyFont)
									.ColorAndOpacity(JakTrilogyPalette::Parchment)
									.AutoWrapText(true)
								]
								+ SVerticalBox::Slot()
								.AutoHeight()
								[
									SNew(SHorizontalBox)
									+ SHorizontalBox::Slot()
									.AutoWidth()
									.Padding(FMargin(0.0f, 0.0f, 8.0f, 0.0f))
									[
										SNew(SButton)
										.ButtonStyle(&DrawerBtnStyle)
										.ContentPadding(FMargin(12.0f, 6.0f))
										.OnClicked(this, &SJakTrilogyLauncher::HandleBrowseIsoClicked)
										[
											SNew(STextBlock)
											.Text(FText::FromString(TEXT("BROWSE ISO...")))
											.Font(DrawerBtnFont)
											.ColorAndOpacity(JakTrilogyPalette::Parchment)
										]
									]
									+ SHorizontalBox::Slot()
									.AutoWidth()
									.Padding(FMargin(0.0f, 0.0f, 8.0f, 0.0f))
									[
										SNew(SButton)
										.ButtonStyle(&DrawerBtnStyle)
										.ContentPadding(FMargin(12.0f, 6.0f))
										.OnClicked(this, &SJakTrilogyLauncher::HandleRunSetupClicked)
										[
											SNew(STextBlock)
											.Text(FText::FromString(TEXT("RUN SETUP.PS1")))
											.Font(DrawerBtnFont)
											.ColorAndOpacity(JakTrilogyPalette::Gold)
										]
									]
									+ SHorizontalBox::Slot()
									.AutoWidth()
									[
										SNew(SButton)
										.ButtonStyle(&DrawerBtnStyle)
										.ContentPadding(FMargin(12.0f, 6.0f))
										.OnClicked(this, &SJakTrilogyLauncher::HandleCancelSetupClicked)
										[
											SNew(STextBlock)
											.Text(FText::FromString(TEXT("CANCEL")))
											.Font(DrawerBtnFont)
											.ColorAndOpacity(JakTrilogyPalette::NeedsAmber)
										]
									]
								]
								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(FMargin(0.0f, 8.0f, 0.0f, 0.0f))
								[
									SAssignNew(SetupStatusText, STextBlock)
									.Text(FText::FromString(SetupStatusMessage))
									.Font(DrawerBodyFont)
									.ColorAndOpacity(JakTrilogyPalette::Gold)
									.AutoWrapText(true)
								]
							]
						]

						// Live setup output log
						+ SVerticalBox::Slot()
						.FillHeight(1.0f)
						.Padding(FMargin(0.0f, 0.0f, 0.0f, 12.0f))
						[
							SNew(SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(JakTrilogyPalette::DrawerCardBg)
							.Padding(FMargin(10.0f))
							[
								SAssignNew(SetupLogScrollBox, SScrollBox)
								+ SScrollBox::Slot()
								[
									SAssignNew(SetupLogText, STextBlock)
									.Text(FText::FromString(SetupLogBuffer))
									.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
									.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
									.AutoWrapText(true)
								]
							]
						]

						// Card 2: Contributor Custom Asset Overrides
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(JakTrilogyPalette::DrawerCardBg)
							.Padding(FMargin(14.0f, 12.0f))
							[
								SNew(SVerticalBox)
								+ SVerticalBox::Slot()
								.AutoHeight()
								[
									SNew(SHorizontalBox)
									+ SHorizontalBox::Slot()
									.FillWidth(1.0f)
									.VAlign(VAlign_Center)
									[
										SNew(STextBlock)
										.Text(FText::FromString(TEXT("2. CONTRIBUTOR MESH & TEXTURE OVERRIDES")))
										.Font(DrawerBtnFont)
										.ColorAndOpacity(JakTrilogyPalette::AccentTeal)
									]
									+ SHorizontalBox::Slot()
									.AutoWidth()
									[
										SNew(SButton)
										.ButtonStyle(&DrawerBtnStyle)
										.ContentPadding(FMargin(10.0f, 4.0f))
										.OnClicked(this, &SJakTrilogyLauncher::HandleReloadOverridesClicked)
										[
											SNew(STextBlock)
											.Text(FText::FromString(TEXT("RELOAD MANIFEST")))
											.Font(DrawerBtnFont)
											.ColorAndOpacity(JakTrilogyPalette::Gold)
										]
									]
								]
								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(FMargin(0.0f, 6.0f, 0.0f, 0.0f))
								[
									SAssignNew(OverridesStatusText, STextBlock)
									.Text(FText::FromString(TEXT("Checking CustomOverrides/override_manifest.json...")))
									.Font(DrawerBodyFont)
									.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
									.AutoWrapText(true)
								]
							]
						]
					]
				]
			]
		]
	];

	RefreshGameBadgesAndOverrides();
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (bSetupRunning)
	{
		PollSetupProcessOutput();
	}

	if (!BridgeSubsystem || !BridgeSubsystem->HasValidFrame())
	{
		return;
	}

	const JakBridgeFrameSlot& Frame = BridgeSubsystem->GetCurrentFrame();
	const bool bSdlConn = (Frame.world.sdl_connected != 0);
	const uint16 CurrBtns = bSdlConn ? Frame.world.sdl_buttons : 0;

	if (ControllerBadgeText.IsValid())
	{
		const FString InputLabel = bSdlConn && Frame.world.controller_name[0]
			? FString::Printf(TEXT("Controller: %s [SDL]   |   D-Pad/Stick: Navigate   |   Cross: Launch   |   L1/R1: Step"),
				UTF8_TO_TCHAR(Frame.world.controller_name))
			: (bSawXInputActivity
				? TEXT("Controller: XInput Gamepad   |   D-Pad/Stick: Navigate   |   A: Launch   |   Left/Right: Step")
				: TEXT("Input: Keyboard + Mouse   |   W/S / D-Pad: Select   |   A/D: Step   |   Enter / Cross: Launch"));
		ControllerBadgeText->SetText(FText::FromString(InputLabel));
	}

	if (!bSdlConn)
	{
		PrevSdlButtons = 0;
		PrevStickYDir = 0;
		return;
	}

	auto JustPressed = [this, CurrBtns](uint16 Mask) -> bool
	{
		return ((CurrBtns & Mask) != 0) && ((PrevSdlButtons & Mask) == 0);
	};

	int32 StickYDir = 0;
	if (Frame.world.sdl_left_y < 60) StickYDir = -1;
	else if (Frame.world.sdl_left_y > 195) StickYDir = 1;

	const bool bNavUp = JustPressed(JAK_BTN_DUP) ||
		(StickYDir == -1 && (PrevStickYDir != -1 || (InCurrentTime - LastStickRepeatTime) > 0.22));
	const bool bNavDown = JustPressed(JAK_BTN_DDOWN) ||
		(StickYDir == 1 && (PrevStickYDir != 1 || (InCurrentTime - LastStickRepeatTime) > 0.22));

	if (bNavUp)
	{
		LastStickRepeatTime = InCurrentTime;
		SetFocusedRow((FocusedRowIdx - 1 + NumMenuRows) % NumMenuRows);
	}
	else if (bNavDown)
	{
		LastStickRepeatTime = InCurrentTime;
		SetFocusedRow((FocusedRowIdx + 1) % NumMenuRows);
	}

	if (JustPressed(JAK_BTN_DLEFT) || JustPressed(JAK_BTN_L1))
	{
		StepFocusedRow(-1);
	}
	else if (JustPressed(JAK_BTN_DRIGHT) || JustPressed(JAK_BTN_R1))
	{
		StepFocusedRow(1);
	}
	else if (JustPressed(JAK_BTN_CROSS))
	{
		ActivateRow(FocusedRowIdx);
	}
	else if (JustPressed(JAK_BTN_CIRCLE) && bSetupDrawerOpen)
	{
		ToggleSetupDrawer(false);
	}

	PrevSdlButtons = CurrBtns;
	PrevStickYDir = StickYDir;
}

FReply SJakTrilogyLauncher::OnAnalogValueChanged(const FGeometry& MyGeometry, const FAnalogInputEvent& InAnalogEvent)
{
	if (BridgeSubsystem && BridgeSubsystem->HasValidFrame() && BridgeSubsystem->GetCurrentFrame().world.sdl_connected != 0)
	{
		return FReply::Unhandled();
	}

	if (InAnalogEvent.GetKey() == EKeys::Gamepad_LeftY)
	{
		bSawXInputActivity = true;
		const float Val = InAnalogEvent.GetAnalogValue();
		const double Now = FSlateApplication::Get().GetCurrentTime();
		if (FMath::Abs(Val) < 0.35f)
		{
			bAnalogNeedsReset = false;
			return FReply::Handled();
		}
		if (!bAnalogNeedsReset || (Now - LastAnalogNavTime) > 0.22)
		{
			LastAnalogNavTime = Now;
			bAnalogNeedsReset = true;
			if (Val > 0.55f)
			{
				SetFocusedRow((FocusedRowIdx - 1 + NumMenuRows) % NumMenuRows);
			}
			else if (Val < -0.55f)
			{
				SetFocusedRow((FocusedRowIdx + 1) % NumMenuRows);
			}
		}
		return FReply::Handled();
	}

	return SCompoundWidget::OnAnalogValueChanged(MyGeometry, InAnalogEvent);
}

void SJakTrilogyLauncher::SetFocusedRow(int32 NewIdx)
{
	FocusedRowIdx = FMath::Clamp(NewIdx, 0, NumMenuRows - 1);
	if (FocusedRowIdx >= 1 && FocusedRowIdx <= 3)
	{
		SelectedGameIdx = FocusedRowIdx - 1;
	}
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::StepFocusedRow(int32 StepDir)
{
	if (FocusedRowIdx == 4)
	{
		CycleStartMode(StepDir);
	}
	else if (FocusedRowIdx == 5)
	{
		CycleVisualGrade(StepDir);
	}
	else if (FocusedRowIdx == 6)
	{
		ToggleDevMode();
	}
	else if (FocusedRowIdx == 7)
	{
		ToggleSetupDrawer(!bSetupDrawerOpen);
	}
}

void SJakTrilogyLauncher::CycleStartMode(int32 StepDir)
{
	const int32 N = UE_ARRAY_COUNT(kLauncherStartModeNames);
	StartModeIdx = (StartModeIdx + StepDir + N) % N;
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::CycleVisualGrade(int32 StepDir)
{
	const int32 N = UE_ARRAY_COUNT(kLauncherGradeNames);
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

void SJakTrilogyLauncher::ToggleSetupDrawer(bool bOpen)
{
	bSetupDrawerOpen = bOpen;
	if (SetupDrawerBorder.IsValid())
	{
		SetupDrawerBorder->SetVisibility(bSetupDrawerOpen ? EVisibility::Visible : EVisibility::Collapsed);
	}
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::RefreshGameBadgesAndOverrides()
{
	if (BridgeSubsystem)
	{
		for (int32 i = 0; i < 3; ++i)
		{
			bGameReady[i] = BridgeSubsystem->IsGameReady(static_cast<EJakGameId>(i + 1));
			if (GameBadgeTexts[i].IsValid())
			{
				GameBadgeTexts[i]->SetText(FText::FromString(bGameReady[i] ? TEXT("[READY]") : TEXT("[NEEDS ISO]")));
				GameBadgeTexts[i]->SetColorAndOpacity(bGameReady[i] ? JakTrilogyPalette::ReadyGreen : JakTrilogyPalette::NeedsAmber);
			}
		}

		const FString RootDir = BridgeSubsystem->GetProjectRootDir();
		const FString ManifestPath = FPaths::Combine(RootDir, TEXT("CustomOverrides"), TEXT("override_manifest.json"));
		const FString ExamplePath = FPaths::Combine(RootDir, TEXT("CustomOverrides"), TEXT("override_manifest.example.json"));
		CustomOverrideCount = 0;
		FString JsonText;
		if (FFileHelper::LoadFileToString(JsonText, *ManifestPath))
		{
			TSharedPtr<FJsonObject> RootObj;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
			if (FJsonSerializer::Deserialize(Reader, RootObj) && RootObj.IsValid())
			{
				const TSharedPtr<FJsonObject>* SkelObj = nullptr;
				if (RootObj->TryGetObjectField(TEXT("skeletal_overrides"), SkelObj) && SkelObj && SkelObj->IsValid())
				{
					CustomOverrideCount += (*SkelObj)->Values.Num();
				}
				const TSharedPtr<FJsonObject>* StatObj = nullptr;
				if (RootObj->TryGetObjectField(TEXT("static_overrides"), StatObj) && StatObj && StatObj->IsValid())
				{
					CustomOverrideCount += (*StatObj)->Values.Num();
				}
			}
			CustomOverrideStatus = FString::Printf(
				TEXT("Loaded CustomOverrides/override_manifest.json: %d custom override entry/entries active."),
				CustomOverrideCount);
		}
		else
		{
			CustomOverrideStatus = FPaths::FileExists(ExamplePath)
				? TEXT("Using default ISO-extracted meshes. Copy CustomOverrides/override_manifest.example.json -> override_manifest.json to swap original meshes/textures.")
				: TEXT("No CustomOverrides/override_manifest.json found (using extracted ISO + curated meshes).");
		}
		if (OverridesStatusText.IsValid())
		{
			OverridesStatusText->SetText(FText::FromString(CustomOverrideStatus));
		}
	}
}

void SJakTrilogyLauncher::RefreshSelectionVisuals()
{
	const FLinearColor ActiveAccent = (FocusedRowIdx >= 1 && FocusedRowIdx <= 3)
		? ChapterAccents[FocusedRowIdx - 1]
		: JakTrilogyPalette::Gold;

	for (int32 i = 0; i < NumMenuRows; ++i)
	{
		const bool bSel = (i == FocusedRowIdx);
		const FLinearColor BarCol = bSel ? ActiveAccent : FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
		if (RowAccentBars[i].IsValid())
		{
			RowAccentBars[i]->SetBorderBackgroundColor(BarCol);
		}
		if (RowTitleTexts[i].IsValid())
		{
			FLinearColor TextCol = bSel ? ActiveAccent : JakTrilogyPalette::ParchmentDim;
			if (!bSel && (i == 0 || (i >= 1 && i <= 3)))
			{
				TextCol = JakTrilogyPalette::Parchment;
			}
			RowTitleTexts[i]->SetColorAndOpacity(TextCol);
		}
	}

	if (StartModeValueText.IsValid())
	{
		StartModeValueText->SetText(FText::FromString(kLauncherStartModeNames[FMath::Clamp(StartModeIdx, 0, 1)]));
	}
	if (VisualGradeValueText.IsValid())
	{
		VisualGradeValueText->SetText(FText::FromString(kLauncherGradeNames[FMath::Clamp(VisualGradeIdx, 0, 3)]));
	}
	if (DevModeValueText.IsValid())
	{
		DevModeValueText->SetText(FText::FromString(bDevModeEnabled ? TEXT("ON") : TEXT("OFF")));
		DevModeValueText->SetColorAndOpacity(bDevModeEnabled ? JakTrilogyPalette::Gold : JakTrilogyPalette::ParchmentDim);
	}
	if (SetupDrawerValueText.IsValid())
	{
		SetupDrawerValueText->SetText(FText::FromString(bSetupDrawerOpen ? TEXT("[OPENED]") : TEXT("[OPEN]")));
		SetupDrawerValueText->SetColorAndOpacity(bSetupDrawerOpen ? JakTrilogyPalette::Gold : JakTrilogyPalette::ParchmentDim);
	}

	const int32 CapIdx = FMath::Clamp(SelectedGameIdx, 0, 2);
	if (ChapterSubtitleText.IsValid())
	{
		ChapterSubtitleText->SetText(FText::FromString(Chapters[CapIdx].Subtitle));
	}
	if (ChapterZoneCountText.IsValid())
	{
		ChapterZoneCountText->SetText(FText::FromString(Chapters[CapIdx].ZoneBadge));
		ChapterZoneCountText->SetColorAndOpacity(ChapterAccents[CapIdx]);
	}
}

void SJakTrilogyLauncher::LaunchContinueTrilogy()
{
	if (BridgeSubsystem)
	{
		CampaignState = BridgeSubsystem->LoadTrilogyCampaign();
	}
	const EJakGameId GameToLaunch = CampaignState.bHasSavedProgress ? CampaignState.LastGame : EJakGameId::Jak1;
	const int32 Idx = FMath::Clamp(static_cast<int32>(GameToLaunch) - 1, 0, 2);
	const FString Checkpoint = (CampaignState.bHasSavedProgress && !CampaignState.LastCheckpoints[Idx].IsEmpty())
		? CampaignState.LastCheckpoints[Idx]
		: FString();
	OnSelectGameDelegate.ExecuteIfBound(GameToLaunch, false, Checkpoint);
}

void SJakTrilogyLauncher::ActivateRow(int32 RowIdx)
{
	const bool bStoryIntro = (StartModeIdx == 1);
	switch (RowIdx)
	{
		case 0:
			LaunchContinueTrilogy();
			break;
		case 1:
			OnSelectGameDelegate.ExecuteIfBound(EJakGameId::Jak1, bStoryIntro, FString());
			break;
		case 2:
			OnSelectGameDelegate.ExecuteIfBound(EJakGameId::Jak2, bStoryIntro, FString());
			break;
		case 3:
			OnSelectGameDelegate.ExecuteIfBound(EJakGameId::Jak3, bStoryIntro, FString());
			break;
		case 4:
			CycleStartMode(1);
			break;
		case 5:
			CycleVisualGrade(1);
			break;
		case 6:
			ToggleDevMode();
			break;
		case 7:
			ToggleSetupDrawer(!bSetupDrawerOpen);
			break;
		case 8:
			OnQuitDelegate.ExecuteIfBound();
			break;
		default:
			break;
	}
}

FReply SJakTrilogyLauncher::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	const bool bSdlCtrl = BridgeSubsystem && BridgeSubsystem->HasValidFrame() && BridgeSubsystem->GetCurrentFrame().world.sdl_connected != 0;
	if (!bSdlCtrl && Key.IsGamepadKey())
	{
		bSawXInputActivity = true;
	}
	if (bSdlCtrl && Key.IsGamepadKey())
	{
		return FReply::Unhandled();
	}

	if (Key == EKeys::Up || Key == EKeys::W || Key == EKeys::Gamepad_DPad_Up)
	{
		SetFocusedRow((FocusedRowIdx - 1 + NumMenuRows) % NumMenuRows);
		return FReply::Handled();
	}
	if (Key == EKeys::Down || Key == EKeys::S || Key == EKeys::Gamepad_DPad_Down)
	{
		SetFocusedRow((FocusedRowIdx + 1) % NumMenuRows);
		return FReply::Handled();
	}
	if (Key == EKeys::Left || Key == EKeys::A || Key == EKeys::Gamepad_DPad_Left)
	{
		StepFocusedRow(-1);
		return FReply::Handled();
	}
	if (Key == EKeys::Right || Key == EKeys::D || Key == EKeys::Gamepad_DPad_Right)
	{
		StepFocusedRow(1);
		return FReply::Handled();
	}
	if (Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		ActivateRow(FocusedRowIdx);
		return FReply::Handled();
	}
	if (Key == EKeys::O)
	{
		ToggleSetupDrawer(!bSetupDrawerOpen);
		return FReply::Handled();
	}
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right)
	{
		if (bSetupDrawerOpen)
		{
			ToggleSetupDrawer(false);
		}
		else
		{
			OnQuitDelegate.ExecuteIfBound();
		}
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SJakTrilogyLauncher::LoadRemasterVisualGrade()
{
	const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Config/JakRemasterSettings.json");
	FString JsonStr;
	if (!FFileHelper::LoadFileToString(JsonStr, *SavePath))
	{
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
	if (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid())
	{
		int32 Val = 0;
		if (Root->TryGetNumberField(TEXT("VisualGradeIdx"), Val))
		{
			VisualGradeIdx = FMath::Clamp(Val, 0, UE_ARRAY_COUNT(kLauncherGradeNames) - 1);
		}
	}
}

void SJakTrilogyLauncher::SaveRemasterVisualGrade() const
{
	const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Config/JakRemasterSettings.json");
	TSharedPtr<FJsonObject> Root;
	FString JsonStr;
	if (FFileHelper::LoadFileToString(JsonStr, *SavePath))
	{
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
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
		FFileHelper::SaveStringToFile(OutJson, *SavePath);
	}
}

FReply SJakTrilogyLauncher::HandleBrowseIsoClicked()
{
#if PLATFORM_WINDOWS
	wchar_t FileBuf[MAX_PATH] = {};
	if (!SelectedIsoPath.IsEmpty())
	{
		FCString::Strncpy(FileBuf, *SelectedIsoPath, MAX_PATH - 1);
	}
	OPENFILENAMEW Ofn{};
	Ofn.lStructSize = sizeof(OPENFILENAMEW);
	Ofn.lpstrFilter = L"PS2 ISO Images (*.iso)\0*.iso\0All Files (*.*)\0*.*\0";
	Ofn.lpstrFile = FileBuf;
	Ofn.nMaxFile = MAX_PATH;
	Ofn.lpstrTitle = L"Select Legal Jak and Daxter PS2 ISO";
	Ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
	if (GetOpenFileNameW(&Ofn))
	{
		SelectedIsoPath = FString(FileBuf);
		if (IsoPathText.IsValid())
		{
			IsoPathText->SetText(FText::FromString(SelectedIsoPath));
		}
		AppendSetupLogLine(FString::Printf(TEXT("[ISO] Selected: %s"), *SelectedIsoPath));
	}
#endif
	return FReply::Handled();
}

FReply SJakTrilogyLauncher::HandleRunSetupClicked()
{
	if (bSetupRunning || !BridgeSubsystem)
	{
		return FReply::Handled();
	}
	if (SelectedIsoPath.IsEmpty() || !FPaths::FileExists(SelectedIsoPath))
	{
		SetupStatusMessage = TEXT("Select a valid .iso file first via BROWSE ISO...");
		if (SetupStatusText.IsValid())
		{
			SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		}
		return FReply::Handled();
	}

	const FString RootDir = BridgeSubsystem->GetProjectRootDir();
	const FString SetupPs1 = FPaths::Combine(RootDir, TEXT("Setup.ps1"));
	if (!FPaths::FileExists(SetupPs1))
	{
		SetupStatusMessage = FString::Printf(TEXT("Setup.ps1 not found at %s"), *SetupPs1);
		if (SetupStatusText.IsValid())
		{
			SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		}
		return FReply::Handled();
	}

	CleanupSetupProcess(true);
	if (!FPlatformProcess::CreatePipe(SetupReadPipe, SetupWritePipe))
	{
		SetupStatusMessage = TEXT("Failed to allocate stdout pipe for Setup.ps1.");
		if (SetupStatusText.IsValid())
		{
			SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		}
		return FReply::Handled();
	}

	const FString Params = FString::Printf(
		TEXT("-NoProfile -ExecutionPolicy Bypass -File \"%s\" -IsoPath \"%s\""),
		*SetupPs1,
		*SelectedIsoPath);

	uint32 ChildPid = 0;
	SetupProcHandle = FPlatformProcess::CreateProc(
		TEXT("powershell.exe"),
		*Params,
		true,
		true,
		true,
		&ChildPid,
		0,
		*RootDir,
		SetupWritePipe,
		nullptr);

	if (!SetupProcHandle.IsValid())
	{
		CleanupSetupProcess(false);
		SetupStatusMessage = TEXT("Failed to spawn powershell.exe for Setup.ps1.");
		if (SetupStatusText.IsValid())
		{
			SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		}
		return FReply::Handled();
	}

	bSetupRunning = true;
	SetupStatusMessage = FString::Printf(TEXT("Running Setup.ps1 (pid=%u)... Extracting & compiling OpenGOAL data."), ChildPid);
	if (SetupStatusText.IsValid())
	{
		SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
	}
	AppendSetupLogLine(FString::Printf(TEXT("[Setup] Started: powershell.exe %s"), *Params));
	return FReply::Handled();
}

FReply SJakTrilogyLauncher::HandleCancelSetupClicked()
{
	if (bSetupRunning)
	{
		CleanupSetupProcess(true);
		SetupStatusMessage = TEXT("Setup.ps1 cancelled by user.");
		if (SetupStatusText.IsValid())
		{
			SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		}
		AppendSetupLogLine(TEXT("[Setup] Cancelled."));
	}
	return FReply::Handled();
}

FReply SJakTrilogyLauncher::HandleReloadOverridesClicked()
{
	RefreshGameBadgesAndOverrides();
	AppendSetupLogLine(FString::Printf(TEXT("[Overrides] %s"), *CustomOverrideStatus));
	return FReply::Handled();
}

void SJakTrilogyLauncher::AppendSetupLogLine(const FString& Line)
{
	SetupLogBuffer += Line + TEXT("\n");
	constexpr int32 MaxLogChars = 12000;
	if (SetupLogBuffer.Len() > MaxLogChars)
	{
		SetupLogBuffer = SetupLogBuffer.Right(MaxLogChars);
	}
	if (SetupLogText.IsValid())
	{
		SetupLogText->SetText(FText::FromString(SetupLogBuffer));
	}
	if (SetupLogScrollBox.IsValid())
	{
		SetupLogScrollBox->ScrollToEnd();
	}
}

void SJakTrilogyLauncher::PollSetupProcessOutput()
{
	if (SetupReadPipe)
	{
		const FString Chunk = FPlatformProcess::ReadPipe(SetupReadPipe);
		if (!Chunk.IsEmpty())
		{
			PendingSetupLineRemainder += Chunk;
			FString Left;
			FString Right;
			while (PendingSetupLineRemainder.Split(TEXT("\n"), &Left, &Right))
			{
				Left.TrimEndInline();
				if (!Left.IsEmpty())
				{
					AppendSetupLogLine(Left);
				}
				PendingSetupLineRemainder = Right;
			}
		}
	}

	if (SetupProcHandle.IsValid() && !FPlatformProcess::IsProcRunning(SetupProcHandle))
	{
		int32 ExitCode = -1;
		FPlatformProcess::GetProcReturnCode(SetupProcHandle, &ExitCode);
		if (!PendingSetupLineRemainder.IsEmpty())
		{
			AppendSetupLogLine(PendingSetupLineRemainder);
			PendingSetupLineRemainder.Empty();
		}
		CleanupSetupProcess(false);
		SetupStatusMessage = (ExitCode == 0)
			? TEXT("Setup.ps1 completed cleanly! Game readiness badges refreshed.")
			: FString::Printf(TEXT("Setup.ps1 exited with code %d — check log above."), ExitCode);
		if (SetupStatusText.IsValid())
		{
			SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		}
		RefreshGameBadgesAndOverrides();
	}
}

void SJakTrilogyLauncher::CleanupSetupProcess(bool bTerminate)
{
	bSetupRunning = false;
	if (SetupProcHandle.IsValid())
	{
		if (bTerminate && FPlatformProcess::IsProcRunning(SetupProcHandle))
		{
			FPlatformProcess::TerminateProc(SetupProcHandle, true);
		}
		FPlatformProcess::CloseProc(SetupProcHandle);
	}
	if (SetupReadPipe || SetupWritePipe)
	{
		FPlatformProcess::ClosePipe(SetupReadPipe, SetupWritePipe);
		SetupReadPipe = nullptr;
		SetupWritePipe = nullptr;
	}
}
