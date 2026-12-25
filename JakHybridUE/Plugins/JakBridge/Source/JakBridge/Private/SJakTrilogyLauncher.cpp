#include "SJakTrilogyLauncher.h"
#include "JakBridgeModule.h"
#include "JakBridgeShared.h"
#include "JakBridgeStyleHelpers.h"
#include "JakBridgeWorldManager.h"

#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HttpModule.h"
#include "Input/Reply.h"
#include "Interfaces/IHttpResponse.h"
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
static const FLinearColor LeftScrim(0.015f, 0.022f, 0.036f, 0.72f);
static const FLinearColor DrawerBg(0.018f, 0.026f, 0.044f, 0.90f);
static const FLinearColor DrawerCardBg(0.040f, 0.058f, 0.092f, 0.86f);
static const FLinearColor Gold(0.93f, 0.74f, 0.28f, 1.0f);
static const FLinearColor Parchment(0.96f, 0.94f, 0.89f, 1.0f);
static const FLinearColor ParchmentDim(0.76f, 0.78f, 0.84f, 0.88f);
static const FLinearColor AccentTeal(0.24f, 0.78f, 0.72f, 1.0f);
static const FLinearColor AccentPurple(0.68f, 0.42f, 0.96f, 1.0f);
static const FLinearColor AccentDesert(0.96f, 0.62f, 0.24f, 1.0f);
static const FLinearColor AccentCrimson(0.95f, 0.28f, 0.24f, 1.0f);
static const FLinearColor ReadyGreen(0.32f, 0.86f, 0.56f, 1.0f);
static const FLinearColor NeedsAmber(0.96f, 0.64f, 0.24f, 1.0f);
static const FLinearColor SubtleRule(1.0f, 1.0f, 1.0f, 0.14f);
}

static const TCHAR* kOptQualityLabels[] = {
	TEXT("Low (Fast)"), TEXT("Medium (Balanced)"), TEXT("High (Remaster)"), TEXT("Ultra (PS5)"), TEXT("Cinematic (100%)")
};
static const TCHAR* kOptResScaleLabels[] = {
	TEXT("50% (Performance)"), TEXT("65% (Balanced)"), TEXT("75% (Default)"), TEXT("85% (Quality)"), TEXT("100% (Native)")
};
static const TCHAR* kOptGradeLabels[] = {
	TEXT("Auto Biome"), TEXT("Tropical Vibrant"), TEXT("Golden Sunset"), TEXT("Crisp Classic HD")
};
static const TCHAR* kOptHudModeLabels[] = {
	TEXT("Auto-Hide (OG)"), TEXT("Always On (OG)"), TEXT("Remaster Minimal"), TEXT("Hidden")
};
static const TCHAR* kOptOverlayLabels[] = {
	TEXT("Auto (OG Menus & Cutscenes)"), TEXT("Always On (OG HUD + Menus)"), TEXT("Off (UE5 Minimal)")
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
	if (ActiveUpdateRequest.IsValid())
	{
		ActiveUpdateRequest->OnProcessRequestComplete().Unbind();
		ActiveUpdateRequest->CancelRequest();
		ActiveUpdateRequest.Reset();
	}
	CleanupSetupProcess(true);
}

void SJakTrilogyLauncher::Construct(const FArguments& InArgs)
{
	BridgeSubsystem = InArgs._BridgeSubsystem;
	OnSelectGameDelegate = InArgs._OnSelectGame;
	OnSwitchBackdropDelegate = InArgs._OnSwitchBackdrop;
	OnToggleDevModeDelegate = InArgs._OnToggleDevMode;
	OnCharacterSkinChangedDelegate = InArgs._OnCharacterSkinChanged;
	OnDaxterSkinChangedDelegate = InArgs._OnDaxterSkinChanged;
	OnZoomerSkinChangedDelegate = InArgs._OnZoomerSkinChanged;
	OnStudioStateChangedDelegate = InArgs._OnStudioStateChanged;
	OnStudioCameraChangedDelegate = InArgs._OnStudioCameraChanged;
	OnEyeModeChangedDelegate = InArgs._OnEyeModeChanged;
	OnQuitDelegate = InArgs._OnQuit;
	bDevModeEnabled = InArgs._bInitialDevMode;
	ActiveBackdropGame = (InArgs._InitialBackdropGame != EJakGameId::None) ? InArgs._InitialBackdropGame : EJakGameId::Jak1;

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
		TEXT("OpenGOAL Chapter III  •  Connected Light Powers  •  Rift Gate -> Jak X")
	};
	Chapters[3] = {
		EJakGameId::JakX,
		TEXT("JaK X: COMBAT RACING"),
		TEXT("KRAS CITY  •  SPARGUS  •  COMBAT CIRCUIT"),
		TEXT("OpenGOAL Chapter IV  •  Combat Racing  •  UE 5.9 Hybrid")
	};

	ChapterAccents[0] = JakTrilogyPalette::Gold;
	ChapterAccents[1] = JakTrilogyPalette::AccentPurple;
	ChapterAccents[2] = JakTrilogyPalette::AccentDesert;
	ChapterAccents[3] = JakTrilogyPalette::AccentCrimson;

	LoadRemasterSettings();
	InstalledVersionStr = TEXT("0.1.0-alpha");

	if (BridgeSubsystem)
	{
		CampaignState = BridgeSubsystem->LoadTrilogyCampaign();
		for (int32 i = 0; i < 4; ++i)
		{
			bGameReady[i] = BridgeSubsystem->IsGameReady(static_cast<EJakGameId>(i + 1));
		}
		if (InArgs._InitialBackdropGame != EJakGameId::None)
		{
			SelectedGameIdx = FMath::Clamp(static_cast<int32>(ActiveBackdropGame) - 1, 0, 3);
		}
		else if (CampaignState.bHasSavedProgress)
		{
			SelectedGameIdx = FMath::Clamp(static_cast<int32>(CampaignState.LastGame) - 1, 0, 3);
		}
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
		const FString VersionJsonPath = FPaths::Combine(BridgeSubsystem->GetProjectRootDir(), TEXT("version.json"));
		FString VersionJson;
		if (FFileHelper::LoadFileToString(VersionJson, *VersionJsonPath))
		{
			TSharedPtr<FJsonObject> VObj;
			const TSharedRef<TJsonReader<>> VReader = TJsonReaderFactory<>::Create(VersionJson);
			if (FJsonSerializer::Deserialize(VReader, VObj) && VObj.IsValid())
			{
				FString ParsedVer;
				if (VObj->TryGetStringField(TEXT("version"), ParsedVer) && !ParsedVer.IsEmpty())
				{
					InstalledVersionStr = ParsedVer;
				}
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
	UpdateBannerBtnStyle = MakeLauncherFlatStyle(
		WhiteBrush,
		FLinearColor(0.93f, 0.74f, 0.28f, 0.22f),
		FLinearColor(0.93f, 0.74f, 0.28f, 0.38f),
		FLinearColor(0.93f, 0.74f, 0.28f, 0.56f));

	// Stylised Ottselesque fonts for ALL Lobby / Chapter / Load Game menu surfaces
	const FSlateFontInfo HeroFont = JakStyleHelpers::GetMenuDisplayFont(42.0f, true);
	const FSlateFontInfo HeroSubFont = JakStyleHelpers::GetMenuDisplayFont(13.0f, true);
	const FSlateFontInfo ChapterFont = JakStyleHelpers::GetMenuDisplayFont(16.0f, true);
	const FSlateFontInfo RailFont = JakStyleHelpers::GetMenuDisplayFont(19.0f, true);
	const FSlateFontInfo RailBadgeFont = JakStyleHelpers::GetMenuDisplayFont(12.0f, true);
	const FSlateFontInfo LoadHdrFont = JakStyleHelpers::GetMenuDisplayFont(18.0f, true);
	const FSlateFontInfo LoadSlotFont = JakStyleHelpers::GetMenuDisplayFont(14.0f, true);

	// Clean sans-serif fonts STRICTLY for Options/Settings parameter controls, technical logs & hint strip
	const FSlateFontInfo OptHdrFont = FCoreStyle::GetDefaultFontStyle("Bold", 14);
	const FSlateFontInfo OptLabelFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	const FSlateFontInfo OptValueFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	const FSlateFontInfo MetaFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	const FSlateFontInfo DrawerBodyFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	const FSlateFontInfo DrawerBtnFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);

	auto BuildRailRow = [&](int32 RowIdx, const FString& Label, TSharedPtr<SWidget> RightAccessory) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.ButtonStyle(&RowBtnStyle)
			.ContentPadding(FMargin(0.0f, 8.0f, 10.0f, 8.0f))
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
					.Font(RailFont)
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

	auto BuildStudioRow = [&](int32 Idx, const FString& Lbl) -> TSharedRef<SWidget>
	{
		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(JakTrilogyPalette::DrawerCardBg)
			.Padding(FMargin(10.0f, 7.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					Idx == 1
						? StaticCastSharedRef<SWidget>(SAssignNew(StudioJakSkinLabel, STextBlock).Text(FText::FromString(Lbl)).Font(OptLabelFont).ColorAndOpacity(JakTrilogyPalette::Parchment))
						: (Idx == 2
							? StaticCastSharedRef<SWidget>(SAssignNew(StudioDaxSkinLabel, STextBlock).Text(FText::FromString(Lbl)).Font(OptLabelFont).ColorAndOpacity(JakTrilogyPalette::Parchment))
							: StaticCastSharedRef<SWidget>(SNew(STextBlock).Text(FText::FromString(Lbl)).Font(OptLabelFont).ColorAndOpacity(JakTrilogyPalette::Parchment)))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton).ButtonStyle(&DrawerBtnStyle).ContentPadding(FMargin(8.0f, 2.0f))
						.OnClicked_Lambda([this, Idx]() { StepStudioRow(Idx, -1); return FReply::Handled(); })
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("<"))).Font(OptValueFont).ColorAndOpacity(JakTrilogyPalette::Parchment)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBox).WidthOverride(158.0f).HAlign(HAlign_Center)
						[
							SAssignNew(StudioValueTexts[Idx], STextBlock).Text(FText::FromString(TEXT("-"))).Font(OptValueFont).ColorAndOpacity(JakTrilogyPalette::Gold)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton).ButtonStyle(&DrawerBtnStyle).ContentPadding(FMargin(8.0f, 2.0f))
						.OnClicked_Lambda([this, Idx]() { StepStudioRow(Idx, 1); return FReply::Handled(); })
						[
							SNew(STextBlock).Text(FText::FromString(TEXT(">"))).Font(OptValueFont).ColorAndOpacity(JakTrilogyPalette::Parchment)
						]
					]
				]
			];
	};

	auto BuildOptionRow = [&](int32 OptIdx, const FString& Label) -> TSharedRef<SWidget>
	{
		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(JakTrilogyPalette::DrawerCardBg)
			.Padding(FMargin(12.0f, 9.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					OptIdx == 3
						? StaticCastSharedRef<SWidget>(
							SAssignNew(CharacterSkinRowLabel, STextBlock)
							.Text(FText::FromString(Label))
							.Font(OptLabelFont)
							.ColorAndOpacity(JakTrilogyPalette::Parchment))
						: (OptIdx == 4
							? StaticCastSharedRef<SWidget>(
								SAssignNew(DaxterSkinRowLabel, STextBlock)
								.Text(FText::FromString(Label))
								.Font(OptLabelFont)
								.ColorAndOpacity(JakTrilogyPalette::Parchment))
							: StaticCastSharedRef<SWidget>(
								SNew(STextBlock)
								.Text(FText::FromString(Label))
								.Font(OptLabelFont)
								.ColorAndOpacity(JakTrilogyPalette::Parchment)))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.ButtonStyle(&DrawerBtnStyle)
						.ContentPadding(FMargin(8.0f, 3.0f))
						.OnClicked_Lambda([this, OptIdx]()
						{
							StepOptionRow(OptIdx, -1);
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("<")))
							.Font(OptValueFont)
							.ColorAndOpacity(JakTrilogyPalette::Parchment)
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.WidthOverride(210.0f)
						.HAlign(HAlign_Center)
						[
							SAssignNew(OptionValueTexts[OptIdx], STextBlock)
							.Text(FText::FromString(TEXT("-")))
							.Font(OptValueFont)
							.ColorAndOpacity(JakTrilogyPalette::Gold)
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.ButtonStyle(&DrawerBtnStyle)
						.ContentPadding(FMargin(8.0f, 3.0f))
						.OnClicked_Lambda([this, OptIdx]()
						{
							StepOptionRow(OptIdx, 1);
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT(">")))
							.Font(OptValueFont)
							.ColorAndOpacity(JakTrilogyPalette::Parchment)
						]
					]
				]
			];
	};

	auto BuildLoadSlotCard = [&](int32 SlotIdx) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.ButtonStyle(&RowBtnStyle)
			.ContentPadding(FMargin(0.0f))
			.OnClicked_Lambda([this, SlotIdx]()
			{
				const EJakGameId TargetGame = Chapters[FMath::Clamp(SelectedGameIdx, 0, 3)].GameId;
				if (UJakBridgeSubsystem::FindGameSaveFile(TargetGame, SlotIdx))
				{
					OnSelectGameDelegate.ExecuteIfBound(TargetGame, EJakLaunchMode::Continue, FString::Printf(TEXT("__load_slot__:%d"), SlotIdx));
				}
				else if (SlotIdx == 0 && CampaignState.bHasSavedProgress)
				{
					const int32 CpIdx = FMath::Clamp(static_cast<int32>(TargetGame) - 1, 0, 3);
					const FString Cp = CampaignState.LastCheckpoints[CpIdx];
					OnSelectGameDelegate.ExecuteIfBound(TargetGame, EJakLaunchMode::Continue, Cp);
				}
				else
				{
					OnSelectGameDelegate.ExecuteIfBound(TargetGame, EJakLaunchMode::OriginalTitle, FString());
				}
				return FReply::Handled();
			})
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(JakTrilogyPalette::DrawerCardBg)
				.Padding(FMargin(14.0f, 11.0f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SAssignNew(LoadSlotTitleTexts[SlotIdx], STextBlock)
						.Text(FText::FromString(FString::Printf(TEXT("MEMORY CARD SLOT %d"), SlotIdx + 1)))
						.Font(LoadSlotFont)
						.ColorAndOpacity(JakTrilogyPalette::Gold)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.0f, 3.0f, 0.0f, 0.0f))
					[
						SAssignNew(LoadSlotMetaTexts[SlotIdx], STextBlock)
						.Text(FText::FromString(TEXT("< OPEN IN PS2 MEMORY CARD RING >")))
						.Font(LoadSlotFont)
						.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
					]
				]
			];
	};

	const FString ContinueSummary = CampaignState.bHasSavedProgress
		? FString::Printf(TEXT("%s - %s"),
			*UJakBridgeSubsystem::GetGameCliName(CampaignState.LastGame).ToUpper(),
			*CampaignState.LastCheckpoints[FMath::Clamp(static_cast<int32>(CampaignState.LastGame) - 1, 0, 3)])
		: TEXT("START NEW ADVENTURE");

	ChildSlot
	[
		SNew(SOverlay)

		+ SOverlay::Slot()
		[
			SNew(SHorizontalBox)

			// Left Stylized Lobby Rail (swaps cleanly with Skin & VFX Studio drawer so ~70% right stage stays wide open!)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SAssignNew(LeftRailBorder, SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(JakTrilogyPalette::LeftScrim)
					.Padding(FMargin(44.0f, 34.0f, 36.0f, 28.0f))
				[
					SNew(SBox)
					.WidthOverride(520.0f)
					[
						SNew(SVerticalBox)

						// Header
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 0.0f, 0.0f, 14.0f))
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("UE5.9 LUMEN - OPENGOAL CONNECTED TRILOGY")))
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
								.Font(HeroSubFont)
								.ColorAndOpacity(JakTrilogyPalette::Parchment)
							]
						]

						// Chapter Selector Strip (< Chapter > [READY])
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 0.0f, 0.0f, 12.0f))
						[
							SAssignNew(ChapterStripBorder, SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(JakTrilogyPalette::DrawerCardBg)
							.Padding(FMargin(10.0f, 8.0f))
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								[
									SNew(SButton)
									.ButtonStyle(&DrawerBtnStyle)
									.ContentPadding(FMargin(10.0f, 4.0f))
									.OnClicked_Lambda([this]()
									{
										CycleSelectedChapter(-1);
										return FReply::Handled();
									})
									[
										SNew(STextBlock)
										.Text(FText::FromString(TEXT("<")))
										.Font(OptHdrFont)
										.ColorAndOpacity(JakTrilogyPalette::Gold)
									]
								]
								+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.VAlign(VAlign_Center)
								.Padding(FMargin(10.0f, 0.0f))
								[
									SNew(SVerticalBox)
									+ SVerticalBox::Slot()
									.AutoHeight()
									[
										SAssignNew(ChapterSelectorTitleText, STextBlock)
										.Text(FText::FromString(Chapters[SelectedGameIdx].Title))
										.Font(ChapterFont)
										.ColorAndOpacity(JakTrilogyPalette::Parchment)
									]
									+ SVerticalBox::Slot()
									.AutoHeight()
									[
										SAssignNew(ChapterReadyBadgeText, STextBlock)
										.Text(FText::FromString(TEXT("CHECKING")))
										.Font(RailBadgeFont)
										.ColorAndOpacity(JakTrilogyPalette::ReadyGreen)
									]
								]
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								[
									SNew(SButton)
									.ButtonStyle(&DrawerBtnStyle)
									.ContentPadding(FMargin(10.0f, 4.0f))
									.OnClicked_Lambda([this]()
									{
										CycleSelectedChapter(1);
										return FReply::Handled();
									})
									[
										SNew(STextBlock)
										.Text(FText::FromString(TEXT(">")))
										.Font(OptHdrFont)
										.ColorAndOpacity(JakTrilogyPalette::Gold)
									]
								]
							]
						]

						// Main Trilogy Menu Rail
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(0, TEXT("CONTINUE"),
								SAssignNew(ContinueValueText, STextBlock)
								.Text(FText::FromString(ContinueSummary))
								.Font(RailBadgeFont)
								.ColorAndOpacity(JakTrilogyPalette::Gold))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(1, TEXT("NEW GAME"),
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("OPENING CUTSCENES")))
								.Font(RailBadgeFont)
								.ColorAndOpacity(JakTrilogyPalette::AccentTeal))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(2, TEXT("LOAD GAME"),
								SAssignNew(LoadDrawerValueText, STextBlock)
								.Text(FText::FromString(TEXT("SLOTS")))
								.Font(RailBadgeFont)
								.ColorAndOpacity(JakTrilogyPalette::ParchmentDim))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(3, TEXT("ORIGINAL TITLE MENU"),
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("PS2 CLASSIC RING")))
								.Font(RailBadgeFont)
								.ColorAndOpacity(JakTrilogyPalette::Gold))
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

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(4, TEXT("SKIN & VFX STUDIO"),
								SAssignNew(StudioDrawerValueText, STextBlock)
								.Text(FText::FromString(TEXT("SHOWCASE")))
								.Font(RailBadgeFont)
								.ColorAndOpacity(JakTrilogyPalette::AccentTeal))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(5, TEXT("OPTIONS"),
								SAssignNew(OptionsDrawerValueText, STextBlock)
								.Text(FText::FromString(TEXT("SETTINGS")))
								.Font(RailBadgeFont)
								.ColorAndOpacity(JakTrilogyPalette::ParchmentDim))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(6, TEXT("SETUP & OVERRIDES"),
								SAssignNew(SetupDrawerValueText, STextBlock)
								.Text(FText::FromString(TEXT("ISO AND MODS")))
								.Font(RailBadgeFont)
								.ColorAndOpacity(JakTrilogyPalette::ParchmentDim))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							BuildRailRow(7, TEXT("QUIT TO DESKTOP"), TSharedPtr<SWidget>())
						]

						+ SVerticalBox::Slot()
						.FillHeight(1.0f)
						[
							SNew(SSpacer)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 6.0f, 0.0f, 8.0f))
						[
							SAssignNew(UpdateBannerBorder, SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(FLinearColor(0.93f, 0.74f, 0.28f, 0.32f))
							.Padding(FMargin(1.0f))
							.Visibility(EVisibility::Collapsed)
							[
								SNew(SButton)
								.ButtonStyle(&UpdateBannerBtnStyle)
								.ContentPadding(FMargin(10.0f, 7.0f))
								.OnClicked(this, &SJakTrilogyLauncher::HandleOpenUpdateClicked)
								[
									SNew(SVerticalBox)
									+ SVerticalBox::Slot()
									.AutoHeight()
									[
										SAssignNew(UpdateBannerTitleText, STextBlock)
										.Text(FText::FromString(TEXT("UPDATE AVAILABLE — CLICK TO VIEW")))
										.Font(DrawerBtnFont)
										.ColorAndOpacity(JakTrilogyPalette::Gold)
									]
									+ SVerticalBox::Slot()
									.AutoHeight()
									.Padding(FMargin(0.0f, 2.0f, 0.0f, 0.0f))
									[
										SAssignNew(UpdateBannerSubText, STextBlock)
										.Text(FText::FromString(TEXT("Click or press [U] to open changelog & update guide")))
										.Font(MetaFont)
										.ColorAndOpacity(JakTrilogyPalette::Parchment)
										.AutoWrapText(true)
									]
								]
							]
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
							.Text(FText::FromString(TEXT("Input: Keyboard + Mouse   |   W/S: Select   |   Q/E: Chapter   |   Enter: Launch")))
							.Font(MetaFont)
							.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f))
						[
							SNew(SButton)
							.ButtonStyle(&RowBtnStyle)
							.ContentPadding(FMargin(2.0f, 2.0f))
							.OnClicked(this, &SJakTrilogyLauncher::HandleOpenUpdateClicked)
							[
								SAssignNew(VersionFooterText, STextBlock)
								.Text(FText::FromString(FString::Printf(TEXT("Build v%s   •   Updates & Changelog [U]"), *InstalledVersionStr)))
								.Font(MetaFont)
								.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
							]
						]
						]
					]
				]
				+ SOverlay::Slot()
				.Padding(FMargin(20.0f, 22.0f, 0.0f, 22.0f))
				[
					SAssignNew(StudioDrawerBorder, SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(JakTrilogyPalette::DrawerBg)
					.Padding(FMargin(18.0f, 16.0f))
					.Visibility(EVisibility::Collapsed)
					[
						SNew(SBox)
						.WidthOverride(395.0f)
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
									.Text(FText::FromString(TEXT("SKIN  &  VFX  STUDIO")))
									.Font(OptHdrFont)
									.ColorAndOpacity(JakTrilogyPalette::AccentTeal)
								]
								+ SHorizontalBox::Slot()
								.AutoWidth()
								[
									SNew(SButton)
									.ButtonStyle(&DrawerBtnStyle)
									.ContentPadding(FMargin(10.0f, 4.0f))
									.OnClicked_Lambda([this]()
									{
										SetActiveDrawer(EJakLobbyDrawer::None);
										return FReply::Handled();
									})
									[
										SNew(STextBlock)
										.Text(FText::FromString(TEXT("CLOSE")))
										.Font(DrawerBtnFont)
										.ColorAndOpacity(JakTrilogyPalette::Parchment)
									]
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f, 0.0f, 5.0f))
							[
								SNew(STextBlock).Text(FText::FromString(TEXT("SKINS"))).Font(DrawerBtnFont).ColorAndOpacity(JakTrilogyPalette::Gold)
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 5.0f))[ BuildStudioRow(0, TEXT("Chapter Backdrop")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 5.0f))[ BuildStudioRow(1, TEXT("Jak Skin")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 5.0f))[ BuildStudioRow(2, TEXT("Daxter Skin")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 5.0f))[ BuildStudioRow(3, TEXT("Jak 1 Zoomer")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))[ BuildStudioRow(4, TEXT("Eye Textures")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f, 0.0f, 5.0f))[ SNew(STextBlock).Text(FText::FromString(TEXT("VFX  &  ANIMATION  TESTBENCH"))).Font(DrawerBtnFont).ColorAndOpacity(JakTrilogyPalette::Gold) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 5.0f))[ BuildStudioRow(5, TEXT("Jak Eco Form")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 5.0f))[ BuildStudioRow(6, TEXT("Zoomer Drive Test")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))[ BuildStudioRow(7, TEXT("Lighting / ToD")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f, 0.0f, 5.0f))[ SNew(STextBlock).Text(FText::FromString(TEXT("STUDIO  CAMERA"))).Font(DrawerBtnFont).ColorAndOpacity(JakTrilogyPalette::Gold) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 5.0f))[ BuildStudioRow(8, TEXT("Camera Focus")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
							[
								SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(JakTrilogyPalette::DrawerCardBg).Padding(FMargin(10.0f, 7.0f))
								[
									SNew(SHorizontalBox)
									+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
									[
										SNew(STextBlock).Text(FText::FromString(TEXT("Orbit  [Q/E or LB/RB]"))).Font(OptLabelFont).ColorAndOpacity(JakTrilogyPalette::Parchment)
									]
									+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
									[
										SNew(SButton).ButtonStyle(&DrawerBtnStyle).ContentPadding(FMargin(8.0f, 3.0f)).OnClicked_Lambda([this](){ AdjustStudioOrbit(-30.0f); return FReply::Handled(); })
										[ SNew(STextBlock).Text(FText::FromString(TEXT("-30°"))).Font(OptValueFont).ColorAndOpacity(JakTrilogyPalette::Parchment) ]
									]
									+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
									[
										SNew(SButton).ButtonStyle(&DrawerBtnStyle).ContentPadding(FMargin(8.0f, 3.0f)).OnClicked_Lambda([this](){ AdjustStudioOrbit(0.0f, true); return FReply::Handled(); })
										[ SAssignNew(StudioOrbitValueText, STextBlock).Text(FText::FromString(TEXT("0°"))).Font(OptValueFont).ColorAndOpacity(JakTrilogyPalette::Gold) ]
									]
									+ SHorizontalBox::Slot().AutoWidth()
									[
										SNew(SButton).ButtonStyle(&DrawerBtnStyle).ContentPadding(FMargin(8.0f, 3.0f)).OnClicked_Lambda([this](){ AdjustStudioOrbit(30.0f); return FReply::Handled(); })
										[ SNew(STextBlock).Text(FText::FromString(TEXT("+30°"))).Font(OptValueFont).ColorAndOpacity(JakTrilogyPalette::Parchment) ]
									]
								]
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("Skin picks save automatically for gameplay. VFX, Drive & Time-of-Day tests reset cleanly when closing the Studio.")))
								.Font(MetaFont)
								.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
								.AutoWrapText(true)
							]
						]
					]
				]
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SSpacer)
			]

			// Right Contextual Drawers: Load Game, Options (Settings), Setup & Overrides
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(0.0f, 34.0f, 34.0f, 34.0f))
			[
				SNew(SOverlay)

				// 1) LOAD GAME DRAWER (Ottselesque font)
				+ SOverlay::Slot()
				[
					SAssignNew(LoadDrawerBorder, SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(JakTrilogyPalette::DrawerBg)
					.Padding(FMargin(24.0f, 22.0f))
					.Visibility(EVisibility::Collapsed)
					[
						SNew(SBox)
						.WidthOverride(470.0f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(FMargin(0.0f, 0.0f, 0.0f, 14.0f))
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("LOAD GAME  -  MEMORY CARD")))
									.Font(LoadHdrFont)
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
										SetActiveDrawer(EJakLobbyDrawer::None);
										return FReply::Handled();
									})
									[
										SNew(STextBlock)
										.Text(FText::FromString(TEXT("CLOSE")))
										.Font(LoadSlotFont)
										.ColorAndOpacity(JakTrilogyPalette::Parchment)
									]
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))[ BuildLoadSlotCard(0) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))[ BuildLoadSlotCard(1) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))[ BuildLoadSlotCard(2) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 14.0f))[ BuildLoadSlotCard(3) ]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SButton)
								.ButtonStyle(&DrawerBtnStyle)
								.ContentPadding(FMargin(14.0f, 10.0f))
								.HAlign(HAlign_Center)
								.OnClicked_Lambda([this]()
								{
									const EJakGameId TargetGame = Chapters[FMath::Clamp(SelectedGameIdx, 0, 3)].GameId;
									OnSelectGameDelegate.ExecuteIfBound(TargetGame, EJakLaunchMode::OriginalTitle, FString());
									return FReply::Handled();
								})
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("OPEN ORIGINAL PS2 LOAD RING")))
									.Font(LoadSlotFont)
									.ColorAndOpacity(JakTrilogyPalette::Gold)
								]
							]
						]
					]
				]

				// 2) OPTIONS (SETTINGS) DRAWER (Clean Sans-Serif ONLY)
				+ SOverlay::Slot()
				[
					SAssignNew(OptionsDrawerBorder, SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(JakTrilogyPalette::DrawerBg)
					.Padding(FMargin(24.0f, 22.0f))
					.Visibility(EVisibility::Collapsed)
					[
						SNew(SBox)
						.WidthOverride(470.0f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(FMargin(0.0f, 0.0f, 0.0f, 14.0f))
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("OPTIONS  &  REMASTER SETTINGS")))
									.Font(OptHdrFont)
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
										SetActiveDrawer(EJakLobbyDrawer::None);
										return FReply::Handled();
									})
									[
										SNew(STextBlock)
										.Text(FText::FromString(TEXT("CLOSE")))
										.Font(DrawerBtnFont)
										.ColorAndOpacity(JakTrilogyPalette::Parchment)
									]
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(0, TEXT("Graphics Preset")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(1, TEXT("Resolution Scale (TSR)")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(2, TEXT("Remaster Color Grade")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(3, TEXT("Jak Skin")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(4, TEXT("Daxter Skin")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(9, TEXT("Jak 1 Zoomer Skin")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(5, TEXT("Eye Textures")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(6, TEXT("HUD Visibility")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(7, TEXT("OG Menu Overlay Mode")) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 7.0f))[ BuildOptionRow(8, TEXT("Developer Mode")) ]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(FMargin(0.0f, 8.0f, 0.0f, 0.0f))
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("Saved automatically to Saved/Config/JakRemasterSettings.json. Press F1 / Tab in-game for full Lumen, Exposure, Bloom & World Warps.")))
								.Font(MetaFont)
								.ColorAndOpacity(JakTrilogyPalette::ParchmentDim)
								.AutoWrapText(true)
							]
						]
					]
				]

				// 3) BYO-ISO SETUP & OVERRIDES DRAWER
				+ SOverlay::Slot()
				[
					SAssignNew(SetupDrawerBorder, SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(JakTrilogyPalette::DrawerBg)
					.Padding(FMargin(24.0f, 22.0f))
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
									.Font(LoadSlotFont)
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
										SetActiveDrawer(EJakLobbyDrawer::None);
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
										.Text(FText::FromString(TEXT("1. SELECT LEGAL PS2 ISO (NO OPENGOAL LAUNCHER NEEDED)")))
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
										+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 8.0f, 0.0f))
										[
											SNew(SButton)
											.ButtonStyle(&DrawerBtnStyle)
											.ContentPadding(FMargin(12.0f, 6.0f))
											.OnClicked(this, &SJakTrilogyLauncher::HandleBrowseIsoClicked)
											[
												SNew(STextBlock).Text(FText::FromString(TEXT("BROWSE ISO..."))).Font(DrawerBtnFont).ColorAndOpacity(JakTrilogyPalette::Parchment)
											]
										]
										+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 8.0f, 0.0f))
										[
											SNew(SButton)
											.ButtonStyle(&DrawerBtnStyle)
											.ContentPadding(FMargin(12.0f, 6.0f))
											.OnClicked(this, &SJakTrilogyLauncher::HandleRunSetupClicked)
											[
												SNew(STextBlock).Text(FText::FromString(TEXT("RUN SETUP"))).Font(DrawerBtnFont).ColorAndOpacity(JakTrilogyPalette::Gold)
											]
										]
										+ SHorizontalBox::Slot().AutoWidth()
										[
											SNew(SButton)
											.ButtonStyle(&DrawerBtnStyle)
											.ContentPadding(FMargin(12.0f, 6.0f))
											.OnClicked(this, &SJakTrilogyLauncher::HandleCancelSetupClicked)
											[
												SNew(STextBlock).Text(FText::FromString(TEXT("CANCEL"))).Font(DrawerBtnFont).ColorAndOpacity(JakTrilogyPalette::NeedsAmber)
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
										+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
										[
											SNew(STextBlock).Text(FText::FromString(TEXT("2. CONTRIBUTOR MESH & TEXTURE OVERRIDES"))).Font(DrawerBtnFont).ColorAndOpacity(JakTrilogyPalette::AccentTeal)
										]
										+ SHorizontalBox::Slot().AutoWidth()
										[
											SNew(SButton)
											.ButtonStyle(&DrawerBtnStyle)
											.ContentPadding(FMargin(10.0f, 4.0f))
											.OnClicked(this, &SJakTrilogyLauncher::HandleReloadOverridesClicked)
											[
												SNew(STextBlock).Text(FText::FromString(TEXT("RELOAD MANIFEST"))).Font(DrawerBtnFont).ColorAndOpacity(JakTrilogyPalette::Gold)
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
		]
	];

	RefreshGameBadgesAndOverrides();
	RefreshLoadSlots();
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (!bUpdateCheckStarted)
	{
		bUpdateCheckStarted = true;
		StartUpdateCheck();
	}

	if (bSetupRunning)
	{
		PollSetupProcessOutput();
	}

	if (bPendingBackdropSwitch && InCurrentTime >= PendingBackdropExecuteTime)
	{
		const EJakGameId Target = PendingBackdropTarget;
		bPendingBackdropSwitch = false;
		ExecuteBackdropSwitch(Target);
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
			? FString::Printf(TEXT("Controller: %s [SDL]   |   D-Pad: Select   |   L1/R1: Chapter   |   X: Launch"),
				UTF8_TO_TCHAR(Frame.world.controller_name))
			: (bSawXInputActivity
				? TEXT("Controller: XInput Gamepad   |   D-Pad: Select   |   LB/RB: Chapter   |   A: Launch")
				: TEXT("Input: Keyboard + Mouse   |   W/S: Select   |   Q/E: Chapter   |   Enter: Launch"));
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

	if (JustPressed(JAK_BTN_L1))
	{
		if (ActiveDrawer == EJakLobbyDrawer::Customize) AdjustStudioOrbit(-30.0f);
		else CycleSelectedChapter(-1);
	}
	else if (JustPressed(JAK_BTN_R1))
	{
		if (ActiveDrawer == EJakLobbyDrawer::Customize) AdjustStudioOrbit(30.0f);
		else CycleSelectedChapter(1);
	}
	else if (JustPressed(JAK_BTN_DLEFT))
	{
		StepFocusedRow(-1);
	}
	else if (JustPressed(JAK_BTN_DRIGHT))
	{
		StepFocusedRow(1);
	}
	else if (JustPressed(JAK_BTN_CROSS))
	{
		ActivateRow(FocusedRowIdx);
	}
	else if (JustPressed(JAK_BTN_CIRCLE) && ActiveDrawer != EJakLobbyDrawer::None)
	{
		SetActiveDrawer(EJakLobbyDrawer::None);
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
	const int32 Clamped = FMath::Clamp(NewIdx, 0, NumMenuRows - 1);
	const bool bChanged = (Clamped != FocusedRowIdx);
	FocusedRowIdx = Clamped;
	RefreshSelectionVisuals();

	if (bChanged)
	{
		const int32 LastGameIdx = FMath::Clamp(static_cast<int32>(CampaignState.LastGame) - 1, 0, 3);
		if (FocusedRowIdx == 0 && CampaignState.bHasSavedProgress && bGameReady[LastGameIdx])
		{
			SyncLobbySceneToSelection(CampaignState.LastGame);
		}
		else if (FocusedRowIdx >= 0 && FocusedRowIdx <= 3)
		{
			SyncLobbySceneToSelection(Chapters[FMath::Clamp(SelectedGameIdx, 0, 3)].GameId);
		}
	}
}

void SJakTrilogyLauncher::CycleSelectedChapter(int32 StepDir)
{
	SelectedGameIdx = (SelectedGameIdx + StepDir + 4) % 4;
	RefreshLoadSlots();
	RefreshSelectionVisuals();
	SyncLobbySceneToSelection(Chapters[SelectedGameIdx].GameId);
}

void SJakTrilogyLauncher::SyncLobbySceneToSelection(EJakGameId TargetGame)
{
	const bool bImmediate = (BridgeSubsystem && BridgeSubsystem->HasIsolatedLobbyScene(TargetGame));
	RequestBackdropSwitch(TargetGame, bImmediate);
}

void SJakTrilogyLauncher::SyncExternalBackdropGame(EJakGameId NewGame)
{
	if (NewGame != EJakGameId::None)
	{
		ActiveBackdropGame = NewGame;
		const int32 Idx = FMath::Clamp(static_cast<int32>(NewGame) - 1, 0, 3);
		SelectedGameIdx = Idx;
		bPendingBackdropSwitch = false;
		RefreshLoadSlots();
		RefreshSelectionVisuals();
	}
}

void SJakTrilogyLauncher::RequestBackdropSwitch(EJakGameId TargetGame, bool bImmediate)
{
	if (TargetGame == EJakGameId::None)
	{
		return;
	}
	const int32 TargetIdx = FMath::Clamp(static_cast<int32>(TargetGame) - 1, 0, 3);
	if (!bGameReady[TargetIdx])
	{
		bPendingBackdropSwitch = false;
		return;
	}
	if (TargetGame == ActiveBackdropGame)
	{
		bPendingBackdropSwitch = false;
		return;
	}
	if (bImmediate)
	{
		bPendingBackdropSwitch = false;
		ExecuteBackdropSwitch(TargetGame);
	}
	else
	{
		PendingBackdropTarget = TargetGame;
		bPendingBackdropSwitch = true;
		PendingBackdropExecuteTime = FSlateApplication::Get().GetCurrentTime() + 0.30;
	}
}

void SJakTrilogyLauncher::ExecuteBackdropSwitch(EJakGameId TargetGame)
{
	if (OnSwitchBackdropDelegate.IsBound())
	{
		if (OnSwitchBackdropDelegate.Execute(TargetGame))
		{
			ActiveBackdropGame = TargetGame;
		}
		RefreshSelectionVisuals();
	}
}

void SJakTrilogyLauncher::StepFocusedRow(int32 StepDir)
{
	if (FocusedRowIdx == 5 && ActiveDrawer == EJakLobbyDrawer::Options)
	{
		StepOptionRow(0, StepDir);
	}
	else if (FocusedRowIdx == 4 && ActiveDrawer == EJakLobbyDrawer::Customize)
	{
		StepStudioRow(3, StepDir);
	}
	else
	{
		CycleSelectedChapter(StepDir);
	}
}

void SJakTrilogyLauncher::SetActiveDrawer(EJakLobbyDrawer Drawer)
{
	const bool bWasStudio = (ActiveDrawer == EJakLobbyDrawer::Customize);
	ActiveDrawer = Drawer;
	const bool bIsStudio = (ActiveDrawer == EJakLobbyDrawer::Customize);
	if (LeftRailBorder.IsValid())
	{
		LeftRailBorder->SetVisibility(bIsStudio ? EVisibility::Collapsed : EVisibility::Visible);
	}
	if (LoadDrawerBorder.IsValid())
	{
		LoadDrawerBorder->SetVisibility(ActiveDrawer == EJakLobbyDrawer::LoadGame ? EVisibility::Visible : EVisibility::Collapsed);
	}
	if (StudioDrawerBorder.IsValid())
	{
		StudioDrawerBorder->SetVisibility(bIsStudio ? EVisibility::Visible : EVisibility::Collapsed);
	}
	if (OptionsDrawerBorder.IsValid())
	{
		OptionsDrawerBorder->SetVisibility(ActiveDrawer == EJakLobbyDrawer::Options ? EVisibility::Visible : EVisibility::Collapsed);
	}
	if (SetupDrawerBorder.IsValid())
	{
		SetupDrawerBorder->SetVisibility(ActiveDrawer == EJakLobbyDrawer::Setup ? EVisibility::Visible : EVisibility::Collapsed);
	}
	if (ActiveDrawer == EJakLobbyDrawer::LoadGame)
	{
		RefreshLoadSlots();
	}
	if (bWasStudio && !bIsStudio)
	{
		StudioEcoTestIdx = 0;
		StudioZoomerTestIdx = 0;
		StudioTodIdx = 0;
		StudioFocusIdx = 0;
		StudioOrbitDeg = 0.0f;
	}
	if (bWasStudio != bIsStudio)
	{
		PushStudioDelegates();
	}
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::OpenStudioFromCLI(int32 InZoomerSkin, int32 InZoomerTest, int32 InEcoTest, int32 InTod, int32 InFocus, float InOrbitDeg)
{
	ZoomerSkinIdx = FMath::Clamp(InZoomerSkin, 0, AJakBridgeWorldManager::GetZoomerSkinCount() - 1);
	StudioZoomerTestIdx = FMath::Clamp(InZoomerTest, 0, 6);
	StudioEcoTestIdx = FMath::Clamp(InEcoTest, 0, 6);
	StudioTodIdx = FMath::Clamp(InTod, 0, 4);
	StudioFocusIdx = FMath::Clamp(InFocus, 0, 2);
	StudioOrbitDeg = InOrbitDeg;
	FocusedRowIdx = 4;
	OnZoomerSkinChangedDelegate.ExecuteIfBound(ZoomerSkinIdx);
	SetActiveDrawer(EJakLobbyDrawer::Customize);
	PushStudioDelegates();
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::PushStudioDelegates() const
{
	const bool bActive = (ActiveDrawer == EJakLobbyDrawer::Customize);
	OnStudioStateChangedDelegate.ExecuteIfBound(bActive, StudioEcoTestIdx, StudioZoomerTestIdx, StudioTodIdx);
	OnStudioCameraChangedDelegate.ExecuteIfBound(bActive, StudioOrbitDeg, StudioFocusIdx);
}

void SJakTrilogyLauncher::AdjustStudioOrbit(float DeltaDeg, bool bReset)
{
	if (bReset)
	{
		StudioOrbitDeg = 0.0f;
	}
	else
	{
		StudioOrbitDeg = FMath::UnwindDegrees(StudioOrbitDeg + DeltaDeg);
	}
	PushStudioDelegates();
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::StepStudioRow(int32 StudioIdx, int32 StepDir)
{
	const int32 CapIdx = FMath::Clamp(SelectedGameIdx, 0, 3);
	switch (StudioIdx)
	{
		case 0: // Chapter Backdrop
			CycleSelectedChapter(StepDir);
			return;
		case 1: // Jak Skin
			StepOptionRow(3, StepDir);
			return;
		case 2: // Daxter Skin
			StepOptionRow(4, StepDir);
			return;
		case 3: // Jak 1 Zoomer Skin
			StepOptionRow(9, StepDir);
			return;
		case 4: // Eye Textures
			StepOptionRow(5, StepDir);
			return;
		case 5: // Jak Eco Form
			StudioEcoTestIdx = (StudioEcoTestIdx + StepDir + 7) % 7;
			break;
		case 6: // Zoomer Drive Test
			StudioZoomerTestIdx = (StudioZoomerTestIdx + StepDir + 7) % 7;
			break;
		case 7: // Lighting / ToD
			StudioTodIdx = (StudioTodIdx + StepDir + 5) % 5;
			break;
		case 8: // Camera Focus
			StudioFocusIdx = (StudioFocusIdx + StepDir + 3) % 3;
			break;
		default:
			break;
	}
	(void)CapIdx;
	PushStudioDelegates();
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::RefreshGameBadgesAndOverrides()
{
	if (BridgeSubsystem)
	{
		for (int32 i = 0; i < 4; ++i)
		{
			const EJakGameId GId = static_cast<EJakGameId>(i + 1);
			bGameReady[i] = BridgeSubsystem->IsGameReady(GId);
			bChapterCooked[i] = BridgeSubsystem->IsChapterContentAvailable(GId);
		}
		UE_LOG(LogJakBridge, Display, TEXT("[ChapterCheck] jak1=%d jak2=%d jak3=%d jakx=%d ready=%d/%d/%d/%d"),
			bChapterCooked[0] ? 1 : 0, bChapterCooked[1] ? 1 : 0, bChapterCooked[2] ? 1 : 0, bChapterCooked[3] ? 1 : 0,
			bGameReady[0] ? 1 : 0, bGameReady[1] ? 1 : 0, bGameReady[2] ? 1 : 0, bGameReady[3] ? 1 : 0);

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

void SJakTrilogyLauncher::RefreshLoadSlots()
{
	const int32 CapIdx = FMath::Clamp(SelectedGameIdx, 0, 3);
	const EJakGameId TargetGame = Chapters[CapIdx].GameId;

	for (int32 s = 0; s < 4; ++s)
	{
		FString Title = FString::Printf(TEXT("MEMORY CARD FILE %d"), s + 1);
		FString Meta = TEXT("< CLICK TO OPEN IN PS2 LOAD RING >");

		FDateTime Stamp;
		const bool bHasFile = UJakBridgeSubsystem::FindGameSaveFile(TargetGame, s, &Stamp);

		if (s == 0 && CampaignState.bHasSavedProgress && !CampaignState.LastCheckpoints[CapIdx].IsEmpty())
		{
			Title = FString::Printf(TEXT("SLOT 1  -  %s"), *CampaignState.LastCheckpoints[CapIdx].ToUpper());
			Meta = bHasFile
				? FString::Printf(TEXT("SAVED MEMORY CARD  •  %s  (CLICK TO LOAD)"), *Stamp.ToString(TEXT("%Y-%m-%d %H:%M")))
				: TEXT("LAST TRILOGY CHECKPOINT  (CLICK TO RESUME)");
		}
		else if (bHasFile)
		{
			Title = FString::Printf(TEXT("SLOT %d  -  SAVED GAME"), s + 1);
			Meta = FString::Printf(TEXT("PS2 SAVE DATA FOUND (%s)  •  CLICK TO LOAD SLOT"), *Stamp.ToString(TEXT("%Y-%m-%d %H:%M")));
		}

		if (LoadSlotTitleTexts[s].IsValid())
		{
			LoadSlotTitleTexts[s]->SetText(FText::FromString(Title));
		}
		if (LoadSlotMetaTexts[s].IsValid())
		{
			LoadSlotMetaTexts[s]->SetText(FText::FromString(Meta));
		}
	}
}

void SJakTrilogyLauncher::StepOptionRow(int32 OptIdx, int32 StepDir)
{
	switch (OptIdx)
	{
		case 0:
		{
			const int32 N = UE_ARRAY_COUNT(kOptQualityLabels);
			QualityPresetIdx = (QualityPresetIdx + StepDir + N) % N;
			break;
		}
		case 1:
		{
			const int32 N = UE_ARRAY_COUNT(kOptResScaleLabels);
			ResScaleIdx = (ResScaleIdx + StepDir + N) % N;
			break;
		}
		case 2:
		{
			const int32 N = UE_ARRAY_COUNT(kOptGradeLabels);
			VisualGradeIdx = (VisualGradeIdx + StepDir + N) % N;
			break;
		}
		case 3:
		{
			const int32 CapIdx = FMath::Clamp(SelectedGameIdx, 0, 3);
			const EJakGameId TargetGame = Chapters[CapIdx].GameId;
			const int32 N = FMath::Max(1, AJakBridgeWorldManager::GetCharacterSkinCount(TargetGame));
			CharacterSkinIdx[CapIdx] = (CharacterSkinIdx[CapIdx] + StepDir + N) % N;
			bUseAuthenticChars = (CharacterSkinIdx[0] == AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak1) - 1);
			OnCharacterSkinChangedDelegate.ExecuteIfBound(TargetGame, CharacterSkinIdx[CapIdx]);
			break;
		}
		case 4:
		{
			const int32 CapIdx = FMath::Clamp(SelectedGameIdx, 0, 3);
			const EJakGameId TargetGame = Chapters[CapIdx].GameId;
			const int32 N = FMath::Max(1, AJakBridgeWorldManager::GetDaxterSkinCount(TargetGame));
			DaxterSkinIdx[CapIdx] = (DaxterSkinIdx[CapIdx] + StepDir + N) % N;
			OnDaxterSkinChangedDelegate.ExecuteIfBound(TargetGame, DaxterSkinIdx[CapIdx]);
			break;
		}
		case 5:
			bUseHighResEyes = !bUseHighResEyes;
			OnEyeModeChangedDelegate.ExecuteIfBound(bUseHighResEyes);
			break;
		case 6:
		{
			const int32 N = UE_ARRAY_COUNT(kOptHudModeLabels);
			HudModeIdx = (HudModeIdx + StepDir + N) % N;
			break;
		}
		case 7:
		{
			const int32 N = UE_ARRAY_COUNT(kOptOverlayLabels);
			OgOverlayModeIdx = (OgOverlayModeIdx + StepDir + N) % N;
			break;
		}
		case 8:
			bDevModeEnabled = !bDevModeEnabled;
			OnToggleDevModeDelegate.ExecuteIfBound(bDevModeEnabled);
			break;
		case 9:
		{
			const int32 N = FMath::Max(1, AJakBridgeWorldManager::GetZoomerSkinCount());
			ZoomerSkinIdx = (ZoomerSkinIdx + StepDir + N) % N;
			OnZoomerSkinChangedDelegate.ExecuteIfBound(ZoomerSkinIdx);
			break;
		}
		default:
			break;
	}
	SaveRemasterSettings();
	RefreshSelectionVisuals();
}

void SJakTrilogyLauncher::RefreshSelectionVisuals()
{
	const int32 CapIdx = FMath::Clamp(SelectedGameIdx, 0, 3);
	const FLinearColor ActiveAccent = ChapterAccents[CapIdx];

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
			RowTitleTexts[i]->SetColorAndOpacity(bSel ? ActiveAccent : (i <= 3 ? JakTrilogyPalette::Parchment : JakTrilogyPalette::ParchmentDim));
		}
	}

	if (ChapterSelectorTitleText.IsValid())
	{
		ChapterSelectorTitleText->SetText(FText::FromString(Chapters[CapIdx].Title));
		ChapterSelectorTitleText->SetColorAndOpacity(ActiveAccent);
	}
	if (ChapterReadyBadgeText.IsValid())
	{
		if (!bChapterCooked[CapIdx])
		{
			ChapterReadyBadgeText->SetText(FText::FromString(TEXT("DOWNLOAD CHAPTER PACK TO PLAY")));
			ChapterReadyBadgeText->SetColorAndOpacity(JakTrilogyPalette::ParchmentDim);
		}
		else
		{
			ChapterReadyBadgeText->SetText(FText::FromString(bGameReady[CapIdx] ? TEXT("READY TO PLAY") : TEXT("NEEDS ISO SETUP")));
			ChapterReadyBadgeText->SetColorAndOpacity(bGameReady[CapIdx] ? JakTrilogyPalette::ReadyGreen : JakTrilogyPalette::NeedsAmber);
		}
	}
	if (ChapterSubtitleText.IsValid())
	{
		ChapterSubtitleText->SetText(FText::FromString(Chapters[CapIdx].Subtitle));
	}
	if (ChapterZoneCountText.IsValid())
	{
		ChapterZoneCountText->SetText(FText::FromString(Chapters[CapIdx].ZoneBadge));
		ChapterZoneCountText->SetColorAndOpacity(ActiveAccent);
	}

	if (LoadDrawerValueText.IsValid())
	{
		LoadDrawerValueText->SetText(FText::FromString(ActiveDrawer == EJakLobbyDrawer::LoadGame ? TEXT("OPENED") : TEXT("SLOTS")));
		LoadDrawerValueText->SetColorAndOpacity(ActiveDrawer == EJakLobbyDrawer::LoadGame ? JakTrilogyPalette::Gold : JakTrilogyPalette::ParchmentDim);
	}
	if (StudioDrawerValueText.IsValid())
	{
		StudioDrawerValueText->SetText(FText::FromString(ActiveDrawer == EJakLobbyDrawer::Customize ? TEXT("OPENED") : TEXT("SHOWCASE")));
		StudioDrawerValueText->SetColorAndOpacity(ActiveDrawer == EJakLobbyDrawer::Customize ? JakTrilogyPalette::Gold : JakTrilogyPalette::AccentTeal);
	}
	if (OptionsDrawerValueText.IsValid())
	{
		OptionsDrawerValueText->SetText(FText::FromString(ActiveDrawer == EJakLobbyDrawer::Options ? TEXT("OPENED") : TEXT("SETTINGS")));
		OptionsDrawerValueText->SetColorAndOpacity(ActiveDrawer == EJakLobbyDrawer::Options ? JakTrilogyPalette::Gold : JakTrilogyPalette::ParchmentDim);
	}
	if (SetupDrawerValueText.IsValid())
	{
		SetupDrawerValueText->SetText(FText::FromString(ActiveDrawer == EJakLobbyDrawer::Setup ? TEXT("OPENED") : TEXT("ISO AND MODS")));
		SetupDrawerValueText->SetColorAndOpacity(ActiveDrawer == EJakLobbyDrawer::Setup ? JakTrilogyPalette::Gold : JakTrilogyPalette::ParchmentDim);
	}

	static const TCHAR* kSkinRowGameNames[4] = {
		TEXT("Jak 1 Jak Skin"),
		TEXT("Jak II Jak Skin"),
		TEXT("Jak 3 Jak Skin"),
		TEXT("Jak X Jak Skin")
	};
	static const TCHAR* kDaxRowGameNames[4] = {
		TEXT("Jak 1 Daxter Skin"),
		TEXT("Jak II Daxter Skin"),
		TEXT("Jak 3 Daxter Skin"),
		TEXT("Jak X Daxter Skin")
	};
	if (CharacterSkinRowLabel.IsValid())
	{
		CharacterSkinRowLabel->SetText(FText::FromString(kSkinRowGameNames[CapIdx]));
	}
	if (DaxterSkinRowLabel.IsValid())
	{
		DaxterSkinRowLabel->SetText(FText::FromString(kDaxRowGameNames[CapIdx]));
	}
	if (OptionValueTexts[0].IsValid()) OptionValueTexts[0]->SetText(FText::FromString(kOptQualityLabels[FMath::Clamp(QualityPresetIdx, 0, 4)]));
	if (OptionValueTexts[1].IsValid()) OptionValueTexts[1]->SetText(FText::FromString(kOptResScaleLabels[FMath::Clamp(ResScaleIdx, 0, 4)]));
	if (OptionValueTexts[2].IsValid()) OptionValueTexts[2]->SetText(FText::FromString(kOptGradeLabels[FMath::Clamp(VisualGradeIdx, 0, 3)]));
	if (OptionValueTexts[3].IsValid()) OptionValueTexts[3]->SetText(FText::FromString(AJakBridgeWorldManager::GetCharacterSkinLabel(Chapters[CapIdx].GameId, CharacterSkinIdx[CapIdx])));
	if (OptionValueTexts[4].IsValid()) OptionValueTexts[4]->SetText(FText::FromString(AJakBridgeWorldManager::GetDaxterSkinLabel(Chapters[CapIdx].GameId, DaxterSkinIdx[CapIdx])));
	if (OptionValueTexts[5].IsValid()) OptionValueTexts[5]->SetText(FText::FromString(bUseHighResEyes ? TEXT("HD Animated") : TEXT("PS2 Classic")));
	if (OptionValueTexts[6].IsValid()) OptionValueTexts[6]->SetText(FText::FromString(kOptHudModeLabels[FMath::Clamp(HudModeIdx, 0, 3)]));
	if (OptionValueTexts[7].IsValid()) OptionValueTexts[7]->SetText(FText::FromString(kOptOverlayLabels[FMath::Clamp(OgOverlayModeIdx, 0, 2)]));
	if (OptionValueTexts[8].IsValid())
	{
		OptionValueTexts[8]->SetText(FText::FromString(bDevModeEnabled ? TEXT("ON") : TEXT("OFF")));
		OptionValueTexts[8]->SetColorAndOpacity(bDevModeEnabled ? JakTrilogyPalette::Gold : JakTrilogyPalette::ParchmentDim);
	}
	if (OptionValueTexts[9].IsValid())
	{
		OptionValueTexts[9]->SetText(FText::FromString(AJakBridgeWorldManager::GetZoomerSkinLabel(ZoomerSkinIdx)));
	}

	static const TCHAR* kStudioEcoLabels[7] = {
		TEXT("Normal"), TEXT("Dark Jak (Horned)"), TEXT("Light Jak (Radiant)"),
		TEXT("Blue Eco Aura"), TEXT("Red Eco Aura"), TEXT("Yellow Eco Aura"), TEXT("Green Eco Aura")
	};
	static const TCHAR* kStudioZoomerTestLabels[7] = {
		TEXT("Idle Hover"), TEXT("Full Boost"), TEXT("Steer Left"), TEXT("Steer Right"), TEXT("Airbrake"), TEXT("Overheat Smoke"), TEXT("Explode!")
	};
	static const TCHAR* kStudioTodLabels[5] = {
		TEXT("Auto"), TEXT("Dawn (6:30)"), TEXT("Noon (12:30)"), TEXT("Sunset (17:45)"), TEXT("Night (22:30)")
	};
	static const TCHAR* kStudioFocusLabels[3] = {
		TEXT("All Three"), TEXT("Jak & Daxter"), TEXT("Zoomer Close-Up")
	};
	static const TCHAR* kStudioShortGame[4] = { TEXT("Jak 1"), TEXT("Jak II"), TEXT("Jak 3"), TEXT("Jak X") };
	if (StudioJakSkinLabel.IsValid()) StudioJakSkinLabel->SetText(FText::FromString(kSkinRowGameNames[CapIdx]));
	if (StudioDaxSkinLabel.IsValid()) StudioDaxSkinLabel->SetText(FText::FromString(kDaxRowGameNames[CapIdx]));
	if (StudioValueTexts[0].IsValid()) StudioValueTexts[0]->SetText(FText::FromString(kStudioShortGame[CapIdx]));
	if (StudioValueTexts[1].IsValid()) StudioValueTexts[1]->SetText(FText::FromString(AJakBridgeWorldManager::GetCharacterSkinLabel(Chapters[CapIdx].GameId, CharacterSkinIdx[CapIdx])));
	if (StudioValueTexts[2].IsValid()) StudioValueTexts[2]->SetText(FText::FromString(AJakBridgeWorldManager::GetDaxterSkinLabel(Chapters[CapIdx].GameId, DaxterSkinIdx[CapIdx])));
	if (StudioValueTexts[3].IsValid()) StudioValueTexts[3]->SetText(FText::FromString(AJakBridgeWorldManager::GetZoomerSkinLabel(ZoomerSkinIdx)));
	if (StudioValueTexts[4].IsValid()) StudioValueTexts[4]->SetText(FText::FromString(bUseHighResEyes ? TEXT("HD Animated") : TEXT("PS2 Classic")));
	if (StudioValueTexts[5].IsValid()) StudioValueTexts[5]->SetText(FText::FromString(kStudioEcoLabels[FMath::Clamp(StudioEcoTestIdx, 0, 6)]));
	if (StudioValueTexts[6].IsValid()) StudioValueTexts[6]->SetText(FText::FromString(kStudioZoomerTestLabels[FMath::Clamp(StudioZoomerTestIdx, 0, 6)]));
	if (StudioValueTexts[7].IsValid()) StudioValueTexts[7]->SetText(FText::FromString(kStudioTodLabels[FMath::Clamp(StudioTodIdx, 0, 4)]));
	if (StudioValueTexts[8].IsValid()) StudioValueTexts[8]->SetText(FText::FromString(kStudioFocusLabels[FMath::Clamp(StudioFocusIdx, 0, 2)]));
	if (StudioOrbitValueText.IsValid()) StudioOrbitValueText->SetText(FText::FromString(FString::Printf(TEXT("%.0f°"), StudioOrbitDeg)));
}

void SJakTrilogyLauncher::LaunchContinueTrilogy()
{
	if (BridgeSubsystem)
	{
		CampaignState = BridgeSubsystem->LoadTrilogyCampaign();
	}
	int32 LaunchIdx = FMath::Clamp(SelectedGameIdx, 0, 3);
	if (CampaignState.bHasSavedProgress)
	{
		const int32 SavedIdx = FMath::Clamp(static_cast<int32>(CampaignState.LastGame) - 1, 0, 3);
		if (bChapterCooked[SavedIdx])
		{
			LaunchIdx = SavedIdx;
		}
		else if (bChapterCooked[0])
		{
			LaunchIdx = 0;
		}
	}
	if (!bChapterCooked[LaunchIdx])
	{
		const FString Misplaced = BridgeSubsystem ? BridgeSubsystem->DetectMisplacedChapterPackFolder(Chapters[LaunchIdx].GameId) : FString();
		if (!Misplaced.IsEmpty())
		{
			SetupStatusMessage = FString::Printf(
				TEXT("Found chapter pack in nested folder (%s). Run Setup.cmd or Update.cmd to auto-fix it, or move its JakHybridUE\\Content\\Paks\\ files into this root folder and restart!"),
				*Misplaced);
		}
		else
		{
			SetupStatusMessage = TEXT("Chapter pack missing or incomplete. Extract Standalone_02/03/04_Chapter_*.zip (and Standalone_ChapterMaps_Patch_v0.1.18-alpha.zip if on v0.1.15) directly into this root folder so JakHybridUE\\Content\\Paks\\pakchunk2/3/4-Windows.ucas exists, then restart!");
		}
		if (SetupStatusText.IsValid()) SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		return;
	}
	if (!bGameReady[LaunchIdx])
	{
		SelectedGameIdx = LaunchIdx;
		SetupStatusMessage = TEXT("Select your PS2 .iso below (no OpenGOAL Launcher needed!) and click RUN SETUP.");
		if (SetupStatusText.IsValid()) SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		SetActiveDrawer(EJakLobbyDrawer::Setup);
		return;
	}
	OnSelectGameDelegate.ExecuteIfBound(Chapters[LaunchIdx].GameId, EJakLaunchMode::Continue, FString());
}

void SJakTrilogyLauncher::ActivateRow(int32 RowIdx)
{
	const int32 CapIdx = FMath::Clamp(SelectedGameIdx, 0, 3);
	const EJakGameId TargetGame = Chapters[CapIdx].GameId;
	if ((RowIdx == 1 || RowIdx == 3) && !bChapterCooked[CapIdx])
	{
		const FString Misplaced = BridgeSubsystem ? BridgeSubsystem->DetectMisplacedChapterPackFolder(TargetGame) : FString();
		if (!Misplaced.IsEmpty())
		{
			SetupStatusMessage = FString::Printf(
				TEXT("Found chapter pack in nested folder (%s). Run Setup.cmd or Update.cmd to auto-fix it, or move its JakHybridUE\\Content\\Paks\\ files into this root folder and restart!"),
				*Misplaced);
		}
		else
		{
			SetupStatusMessage = TEXT("Chapter pack missing or incomplete. Extract Standalone_02/03/04_Chapter_*.zip (and Standalone_ChapterMaps_Patch_v0.1.18-alpha.zip if on v0.1.15) directly into this root folder so JakHybridUE\\Content\\Paks\\pakchunk2/3/4-Windows.ucas exists, then restart!");
		}
		if (SetupStatusText.IsValid()) SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		return;
	}
	if ((RowIdx == 1 || RowIdx == 3) && !bGameReady[CapIdx])
	{
		SetupStatusMessage = TEXT("Select your PS2 .iso below (no OpenGOAL Launcher needed!) and click RUN SETUP.");
		if (SetupStatusText.IsValid()) SetupStatusText->SetText(FText::FromString(SetupStatusMessage));
		SetActiveDrawer(EJakLobbyDrawer::Setup);
		return;
	}
	switch (RowIdx)
	{
		case 0:
			LaunchContinueTrilogy();
			break;
		case 1:
			OnSelectGameDelegate.ExecuteIfBound(TargetGame, EJakLaunchMode::NewGameCutscenes, FString());
			break;
		case 2:
			SetActiveDrawer(ActiveDrawer == EJakLobbyDrawer::LoadGame ? EJakLobbyDrawer::None : EJakLobbyDrawer::LoadGame);
			break;
		case 3:
			OnSelectGameDelegate.ExecuteIfBound(TargetGame, EJakLaunchMode::OriginalTitle, FString());
			break;
		case 4:
			SetActiveDrawer(ActiveDrawer == EJakLobbyDrawer::Customize ? EJakLobbyDrawer::None : EJakLobbyDrawer::Customize);
			break;
		case 5:
			SetActiveDrawer(ActiveDrawer == EJakLobbyDrawer::Options ? EJakLobbyDrawer::None : EJakLobbyDrawer::Options);
			break;
		case 6:
			SetActiveDrawer(ActiveDrawer == EJakLobbyDrawer::Setup ? EJakLobbyDrawer::None : EJakLobbyDrawer::Setup);
			break;
		case 7:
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
	if (Key == EKeys::Q || Key == EKeys::Gamepad_LeftShoulder)
	{
		if (ActiveDrawer == EJakLobbyDrawer::Customize) AdjustStudioOrbit(-30.0f);
		else CycleSelectedChapter(-1);
		return FReply::Handled();
	}
	if (Key == EKeys::E || Key == EKeys::Gamepad_RightShoulder)
	{
		if (ActiveDrawer == EJakLobbyDrawer::Customize) AdjustStudioOrbit(30.0f);
		else CycleSelectedChapter(1);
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
		SetActiveDrawer(ActiveDrawer == EJakLobbyDrawer::Setup ? EJakLobbyDrawer::None : EJakLobbyDrawer::Setup);
		return FReply::Handled();
	}
	if (Key == EKeys::U)
	{
		return HandleOpenUpdateClicked();
	}
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right)
	{
		if (ActiveDrawer != EJakLobbyDrawer::None)
		{
			SetActiveDrawer(EJakLobbyDrawer::None);
		}
		else
		{
			OnQuitDelegate.ExecuteIfBound();
		}
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SJakTrilogyLauncher::LoadRemasterSettings()
{
	const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Config/JakRemasterSettings.json");
	FString JsonStr;
	if (!FFileHelper::LoadFileToString(JsonStr, *SavePath))
	{
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return;
	}
	int32 Val = 0;
	if (Root->TryGetNumberField(TEXT("QualityPresetIdx"), Val)) QualityPresetIdx = FMath::Clamp(Val, 0, UE_ARRAY_COUNT(kOptQualityLabels) - 1);
	if (Root->TryGetNumberField(TEXT("ResScaleIdx"), Val)) ResScaleIdx = FMath::Clamp(Val, 0, UE_ARRAY_COUNT(kOptResScaleLabels) - 1);
	if (Root->TryGetNumberField(TEXT("VisualGradeIdx"), Val)) VisualGradeIdx = FMath::Clamp(Val, 0, UE_ARRAY_COUNT(kOptGradeLabels) - 1);
	if (Root->TryGetNumberField(TEXT("HudModeIdx"), Val)) HudModeIdx = FMath::Clamp(Val, 0, UE_ARRAY_COUNT(kOptHudModeLabels) - 1);
	if (Root->TryGetNumberField(TEXT("OgOverlayModeIdx"), Val)) OgOverlayModeIdx = FMath::Clamp(Val, 0, UE_ARRAY_COUNT(kOptOverlayLabels) - 1);
	bool bAuth = false;
	const bool bHasAuth = Root->TryGetBoolField(TEXT("bUseAuthenticChars"), bAuth);
	if (bHasAuth) bUseAuthenticChars = bAuth;
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak1"), Val))
		CharacterSkinIdx[0] = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak1) - 1);
	else if (bHasAuth && bAuth)
		CharacterSkinIdx[0] = AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak1) - 1;
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak2"), Val))
		CharacterSkinIdx[1] = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak2) - 1);
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak3"), Val))
		CharacterSkinIdx[2] = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak3) - 1);
	if (Root->TryGetNumberField(TEXT("CharacterSkinJakX"), Val))
		CharacterSkinIdx[3] = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::JakX) - 1);
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak1"), Val))
		DaxterSkinIdx[0] = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::Jak1) - 1);
	else if (bHasAuth && bAuth)
		DaxterSkinIdx[0] = AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::Jak1) - 1;
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak2"), Val))
		DaxterSkinIdx[1] = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::Jak2) - 1);
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak3"), Val))
		DaxterSkinIdx[2] = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::Jak3) - 1);
	if (Root->TryGetNumberField(TEXT("DaxterSkinJakX"), Val))
		DaxterSkinIdx[3] = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::JakX) - 1);
	if (Root->TryGetNumberField(TEXT("ZoomerSkinJak1"), Val))
		ZoomerSkinIdx = FMath::Clamp(Val, 0, AJakBridgeWorldManager::GetZoomerSkinCount() - 1);
	bool bHighRes = bUseHighResEyes;
	if (Root->TryGetBoolField(TEXT("bUseHighResEyes"), bHighRes)) bUseHighResEyes = bHighRes;
}

void SJakTrilogyLauncher::SaveRemasterSettings() const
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
	Root->SetNumberField(TEXT("QualityPresetIdx"), QualityPresetIdx);
	Root->SetNumberField(TEXT("ResScaleIdx"), ResScaleIdx);
	Root->SetNumberField(TEXT("VisualGradeIdx"), VisualGradeIdx);
	Root->SetBoolField(TEXT("bUseAuthenticChars"), bUseAuthenticChars);
	Root->SetNumberField(TEXT("CharacterSkinJak1"), CharacterSkinIdx[0]);
	Root->SetNumberField(TEXT("CharacterSkinJak2"), CharacterSkinIdx[1]);
	Root->SetNumberField(TEXT("CharacterSkinJak3"), CharacterSkinIdx[2]);
	Root->SetNumberField(TEXT("CharacterSkinJakX"), CharacterSkinIdx[3]);
	Root->SetNumberField(TEXT("DaxterSkinJak1"), DaxterSkinIdx[0]);
	Root->SetNumberField(TEXT("DaxterSkinJak2"), DaxterSkinIdx[1]);
	Root->SetNumberField(TEXT("DaxterSkinJak3"), DaxterSkinIdx[2]);
	Root->SetNumberField(TEXT("DaxterSkinJakX"), DaxterSkinIdx[3]);
	Root->SetNumberField(TEXT("ZoomerSkinJak1"), ZoomerSkinIdx);
	Root->SetBoolField(TEXT("bUseHighResEyes"), bUseHighResEyes);
	Root->SetNumberField(TEXT("HudModeIdx"), HudModeIdx);
	Root->SetNumberField(TEXT("OgOverlayModeIdx"), OgOverlayModeIdx);
	FString OutJson;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutJson);
	if (FJsonSerializer::Serialize(Root.ToSharedRef(), Writer))
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(SavePath), true);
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

	const int32 CapIdx = FMath::Clamp(SelectedGameIdx, 0, 3);
	const EJakGameId SelectedGId = Chapters[CapIdx].GameId;
	const FString GameArg = FString::Printf(TEXT(" -Game %s"), *UJakBridgeSubsystem::GetGameCliName(SelectedGId));
	const FString Params = FString::Printf(
		TEXT("-NoProfile -ExecutionPolicy Bypass -File \"%s\" -IsoPath \"%s\"%s"),
		*SetupPs1,
		*SelectedIsoPath,
		*GameArg);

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

void SJakTrilogyLauncher::StartUpdateCheck()
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	ActiveUpdateRequest = Req;
	Req->SetURL(TEXT("https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/latest.json"));
	Req->SetVerb(TEXT("GET"));
	Req->SetTimeout(5.0f);

	TWeakPtr<SJakTrilogyLauncher> WeakSelf = StaticCastSharedRef<SJakTrilogyLauncher>(AsShared());
	Req->OnProcessRequestComplete().BindLambda(
		[WeakSelf](FHttpRequestPtr /*Request*/, FHttpResponsePtr Response, bool bSucceeded)
		{
			TSharedPtr<SJakTrilogyLauncher> Self = WeakSelf.Pin();
			if (!Self.IsValid())
			{
				return;
			}
			Self->ActiveUpdateRequest.Reset();

			if (!bSucceeded || !Response.IsValid() || !EHttpResponseCodes::IsOk(Response->GetResponseCode()))
			{
				return;
			}

			TSharedPtr<FJsonObject> Obj;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Response->GetContentAsString());
			if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
			{
				return;
			}

			FString RemoteVer;
			if (!Obj->TryGetStringField(TEXT("version"), RemoteVer) || RemoteVer.IsEmpty())
			{
				return;
			}

			if (RemoteVer == Self->InstalledVersionStr)
			{
				if (Self->VersionFooterText.IsValid())
				{
					Self->VersionFooterText->SetText(FText::FromString(FString::Printf(
						TEXT("Build v%s (Up to date)   •   Updates & Changelog [U]"), *Self->InstalledVersionStr)));
				}
				return;
			}

			Self->bUpdateAvailable = true;
			Self->AvailableUpdateVersion = RemoteVer;

			TArray<FString> Zips;
			const TArray<TSharedPtr<FJsonValue>>* ZipArr = nullptr;
			if (Obj->TryGetArrayField(TEXT("changed_zips"), ZipArr) && ZipArr)
			{
				for (const TSharedPtr<FJsonValue>& Val : *ZipArr)
				{
					FString ZipStr;
					if (Val.IsValid() && Val->TryGetString(ZipStr) && !ZipStr.IsEmpty())
					{
						Zips.Add(ZipStr);
					}
				}
			}
			Self->AvailableUpdateZips = Zips.Num() > 0 ? FString::Join(Zips, TEXT(", ")) : TEXT("See website for details");
			Self->UpdatePageUrl = TEXT("https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/#updates");

			if (Self->UpdateBannerTitleText.IsValid())
			{
				Self->UpdateBannerTitleText->SetText(FText::FromString(FString::Printf(
					TEXT("UPDATE AVAILABLE: v%s  —  CLICK TO OPEN"), *Self->AvailableUpdateVersion)));
			}
			if (Self->UpdateBannerSubText.IsValid())
			{
				Self->UpdateBannerSubText->SetText(FText::FromString(FString::Printf(
					TEXT("Installed: v%s  |  Changed: %s  |  Click or [U]"),
					*Self->InstalledVersionStr, *Self->AvailableUpdateZips)));
			}
			if (Self->UpdateBannerBorder.IsValid())
			{
				Self->UpdateBannerBorder->SetVisibility(EVisibility::Visible);
			}
			if (Self->VersionFooterText.IsValid())
			{
				Self->VersionFooterText->SetText(FText::FromString(FString::Printf(
					TEXT("Build v%s  ->  v%s AVAILABLE!  Click or press [U]"),
					*Self->InstalledVersionStr, *Self->AvailableUpdateVersion)));
				Self->VersionFooterText->SetColorAndOpacity(JakTrilogyPalette::Gold);
			}
		});

	Req->ProcessRequest();
}

FReply SJakTrilogyLauncher::HandleOpenUpdateClicked()
{
	if (!UpdatePageUrl.StartsWith(TEXT("https://")))
	{
		UpdatePageUrl = TEXT("https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/#updates");
	}
	FPlatformProcess::LaunchURL(*UpdatePageUrl, nullptr, nullptr);
	if (bUpdateAvailable && UpdateBannerSubText.IsValid())
	{
		UpdateBannerSubText->SetText(FText::FromString(TEXT("Opened update & changelog page in your browser!")));
	}
	else if (VersionFooterText.IsValid())
	{
		VersionFooterText->SetText(FText::FromString(FString::Printf(
			TEXT("Build v%s   •   Opened changelog in browser!"), *InstalledVersionStr)));
	}
	return FReply::Handled();
}
