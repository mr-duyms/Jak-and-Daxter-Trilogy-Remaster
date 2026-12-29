#include "JakBridgeHUD.h"
#include "JakBridgeModule.h"
#include "JakBridgeSubsystem.h"
#include "JakBridgeWorldManager.h"
#include "JakCoordMath.h"
#include "JakBridgeStyleHelpers.h"
#include "SJakRemasterMenu.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "InputCoreTypes.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "RHICommandList.h"
#include "RHI.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TextureResource.h"
#include "UnrealClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWeakWidget.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_EDITOR
#include "ShaderCompiler.h"
#include "TextureCompiler.h"
#endif

namespace
{
FString GetToolsOutputPath(const FString& Filename)
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(UJakBridgeSubsystem::ResolveProjectRootDir(), TEXT("tools"), Filename));
}

FString ReadJsonVersionField(const FString& JsonPath, const FString& FieldName, const FString& Fallback)
{
	FString Text;
	if (!FPaths::FileExists(JsonPath) || !FFileHelper::LoadFileToString(Text, *JsonPath))
	{
		return Fallback;
	}
	TSharedPtr<FJsonObject> Obj;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (FJsonSerializer::Deserialize(Reader, Obj) && Obj.IsValid())
	{
		FString Val;
		if (Obj->TryGetStringField(FieldName, Val) && !Val.IsEmpty())
		{
			return Val;
		}
	}
	return Fallback;
}

constexpr float kTodHours[] = { -1.0f, 6.0f, 7.5f, 12.5f, 17.5f, 19.25f, 23.0f };
const TCHAR* kTodLabels[] = {
	TEXT("Auto (Game Cycle)"),
	TEXT("Dawn (06:00)"),
	TEXT("Morning (07:30)"),
	TEXT("Noon (12:30)"),
	TEXT("Golden Hour (17:30)"),
	TEXT("Dusk (19:15)"),
	TEXT("Night (23:00)")
};

const TCHAR* kQualityLabels[] = {
	TEXT("Low (Fast)"),
	TEXT("Medium (Balanced)"),
	TEXT("High (Remaster)"),
	TEXT("Ultra (PS5)"),
	TEXT("Cinematic (100% Native)")
};

constexpr int32 kResScales[] = { 50, 65, 75, 85, 100 };
const TCHAR* kResScaleLabels[] = {
	TEXT("50% (TSR Performance)"),
	TEXT("65% (TSR Balanced)"),
	TEXT("75% (TSR Default)"),
	TEXT("85% (TSR Quality)"),
	TEXT("100% (Native)")
};

const TCHAR* kLumenLabels[] = {
	TEXT("Off (Fast)"),
	TEXT("Medium (1)"),
	TEXT("High (2)"),
	TEXT("Epic (3)")
};

const TCHAR* kShadowLabels[] = {
	TEXT("Medium (1)"),
	TEXT("High (2)"),
	TEXT("Epic (3)")
};

const TCHAR* kFoliageLabels[] = {
	TEXT("Off"),
	TEXT("Low"),
	TEXT("Normal"),
	TEXT("Lush"),
	TEXT("Ultra Lush")
};

constexpr float kExposureVals[] = { -0.30f, -0.10f, 0.10f, 0.25f, 0.45f, 0.65f };
const TCHAR* kExposureLabels[] = {
	TEXT("-0.30 EV (Moody)"),
	TEXT("-0.10 EV (Dim)"),
	TEXT("+0.10 EV (Neutral)"),
	TEXT("+0.25 EV (Default)"),
	TEXT("+0.45 EV (Bright)"),
	TEXT("+0.65 EV (Vivid)")
};

constexpr float kVibranceVals[] = { 0.95f, 1.05f, 1.15f, 1.25f, 1.35f };
const TCHAR* kVibranceLabels[] = {
	TEXT("0.95 (Natural)"),
	TEXT("1.05 (Soft)"),
	TEXT("1.15 (Balanced)"),
	TEXT("1.25 (Vibrant)"),
	TEXT("1.35 (Whimsical Pop)")
};

const TCHAR* kVisualGradeLabels[] = {
	TEXT("Auto Biome"),
	TEXT("Tropical Vibrant"),
	TEXT("Golden Sunset"),
	TEXT("Crisp Classic HD")
};

constexpr float kBloomVals[] = { 0.0f, 0.25f, 0.42f, 0.65f };
const TCHAR* kBloomLabels[] = {
	TEXT("Off (0.00)"),
	TEXT("Subtle (0.25)"),
	TEXT("Balanced (0.42)"),
	TEXT("Cinematic (0.65)")
};

constexpr float kMaxFpsVals[] = { 60.0f, 90.0f, 120.0f, 0.0f };
const TCHAR* kMaxFpsLabels[] = {
	TEXT("60 FPS (Synced)"),
	TEXT("90 FPS"),
	TEXT("120 FPS"),
	TEXT("Unlimited")
};

const TCHAR* kHudModeLabels[] = {
	TEXT("Auto-Hide (OG)"),
	TEXT("Always On (OG)"),
	TEXT("Remaster Minimal"),
	TEXT("Hidden")
};

const TCHAR* kOgOverlayLabels[] = {
	TEXT("Auto (OG Menus & Cutscenes)"),
	TEXT("Always On (OG 2D HUD + Menus)"),
	TEXT("Off (UE5 Minimal)")
};

const TCHAR* kTrilogyJumpLabels[] = {
	TEXT("Jak 1: Sandover Village"),
	TEXT("Jak 2: Haven City"),
	TEXT("Jak 3: Spargus City"),
	TEXT("Jak X: Kras City Garage")
};

constexpr float kFovOffsets[] = { 0.0f, 10.0f, 20.0f, -5.0f };
const TCHAR* kFovLabels[] = {
	TEXT("Authentic OpenGOAL"),
	TEXT("Wide (+10 deg)"),
	TEXT("Extra Wide (+20 deg)"),
	TEXT("Narrow (-5 deg)")
};

const TCHAR* kPerfLabels[] = {
	TEXT("Off"),
	TEXT("UE5 FPS"),
	TEXT("Frame Unit Breakdown")
};

struct FWarpPreset
{
	const TCHAR* Label;
	float X;
	float Y;
	float Z;
};
constexpr FWarpPreset kWarpPresets[] = {
	{ TEXT("Samos's Hut"),      -155.97f, 34.10f,  187.99f },
	{ TEXT("Village Plaza"),     -89.36f, 11.40f,   22.43f },
	{ TEXT("Rope Bridge"),      -108.26f, 20.80f,  160.14f },
	{ TEXT("Fisherman's Pier"),   55.00f,  1.80f, -135.00f },
	{ TEXT("Sentinel Beach"),   -123.28f,  2.50f,  -54.57f }
};

struct FContinueWarpPreset
{
	const TCHAR* Label;
	const TCHAR* ContinueName;
};
constexpr FContinueWarpPreset kContinueWarps[] = {
	{ TEXT("Geyser Rock (training)"),       TEXT("training-start") },
	{ TEXT("Sandover Village (village1)"),  TEXT("village1-hut") },
	{ TEXT("Sentinel Beach (beach)"),       TEXT("beach-start") },
	{ TEXT("Forbidden Jungle (jungle)"),    TEXT("jungle-start") },
	{ TEXT("Forbidden Temple (jungleb)"),   TEXT("jungle-tower") },
	{ TEXT("Misty Island (misty)"),         TEXT("misty-start") },
	{ TEXT("Fire Canyon (firecanyon)"),     TEXT("firecanyon-start") },
	{ TEXT("Rock Village (village2)"),      TEXT("village2-start") },
	{ TEXT("Lost Precursor City (sunken)"), TEXT("sunken-start") },
	{ TEXT("LPC Lower Chamber (sunkenb)"),  TEXT("sunkenb-start") },
	{ TEXT("Boggy Swamp (swamp)"),          TEXT("swamp-start") },
	{ TEXT("Precursor Basin (rolling)"),    TEXT("rolling-start") },
	{ TEXT("Mountain Pass / Klaww (ogre)"), TEXT("ogre-start") },
	{ TEXT("Volcanic Crater (village3)"),   TEXT("village3-start") },
	{ TEXT("Snowy Mountain (snow)"),        TEXT("snow-start") },
	{ TEXT("Spider Cave (maincave)"),       TEXT("maincave-start") },
	{ TEXT("Dark Cave (darkcave)"),         TEXT("darkcave-start") },
	{ TEXT("Robot Cave (robocave)"),        TEXT("robocave-start") },
	{ TEXT("Lava Tube (lavatube)"),         TEXT("lavatube-start") },
	{ TEXT("Gol & Maia Citadel (citadel)"), TEXT("citadel-start") },
	{ TEXT("Final Boss (finalboss)"),       TEXT("finalboss-start") }
};

constexpr FContinueWarpPreset kContinueWarpsJak2[] = {
	{ TEXT("Fortress Prison (prison)"),       TEXT("prison-start") },
	{ TEXT("Haven Port (ctyport)"),           TEXT("ctyport-start") },
	{ TEXT("Haven Slums (ctysluma)"),         TEXT("ctysluma-start") },
	{ TEXT("Haven Gardens (ctygenb)"),        TEXT("ctygenb-start") },
	{ TEXT("Industrial Section (ctyinda)"),   TEXT("ctyinda-start") },
	{ TEXT("Palace Shaft (ctypal)"),          TEXT("ctypal-shaft") },
	{ TEXT("Haven Forest (forest)"),          TEXT("forest-start") },
	{ TEXT("Mountain Temple (mountain)"),     TEXT("mountain-start") },
	{ TEXT("Dead Town Ruins (ruins)"),        TEXT("ruins-start") },
	{ TEXT("Mar's Stadium (stadium)"),        TEXT("stadium-start") },
	{ TEXT("Strip Mine (strip)"),             TEXT("strip-start") },
	{ TEXT("Haven Sewers (sewer)"),           TEXT("sewer-start") },
	{ TEXT("Pumping Station (atoll)"),        TEXT("atoll-start") }
};

constexpr FContinueWarpPreset kContinueWarpsJak3[] = {
	{ TEXT("Spargus City (wascitya)"),        TEXT("wascitya-start") },
	{ TEXT("Spargus Arena (wascityb)"),       TEXT("wascityb-start") },
	{ TEXT("Damas's Palace (waspala)"),       TEXT("waspala-start") },
	{ TEXT("Wasteland South (deserta)"),      TEXT("deserta-start") },
	{ TEXT("Wasteland Oasis (desertb)"),      TEXT("desertb-start") },
	{ TEXT("Wasteland Canyon (desertd)"),     TEXT("desertd-start") },
	{ TEXT("Precursor Temple (templea)"),     TEXT("templea-start") },
	{ TEXT("Monk Temple (templex)"),          TEXT("templex-start") },
	{ TEXT("Volcano Crater (volcanoa)"),      TEXT("volcanoa-start") },
	{ TEXT("Haven City Port (ctyport)"),      TEXT("ctyport-start") },
	{ TEXT("New Haven (ctysluma)"),           TEXT("ctysluma-start") },
	{ TEXT("Metal Head City (mhcitya)"),      TEXT("mhcitya-near-ctyport") },
	{ TEXT("Haven Sewers (sewc)"),            TEXT("sewc-start") },
	{ TEXT("Precursor Core (precura)"),       TEXT("precura-start") }
};

constexpr FContinueWarpPreset kContinueWarpsJakX[] = {
	{ TEXT("Main Garage (menu2)"),            TEXT("menu2-start") },
	{ TEXT("Kras City Bridge (krasw)"),       TEXT("kras-wide-start") },
	{ TEXT("Kras City District (krasb/c)"),   TEXT("kras-wide-3") },
	{ TEXT("Kras City Dome (krasw)"),         TEXT("kras-wide-2") },
	{ TEXT("Dock Kras Harbor (dockkrax)"),    TEXT("dockkrax-start") },
	{ TEXT("Frozen Speedway (snow)"),         TEXT("snow-start") },
	{ TEXT("Snow Bowl Bridge (snobowl)"),     TEXT("snobowl-1") },
	{ TEXT("Atoll Circuit (atoll)"),          TEXT("atoll-1") },
	{ TEXT("Coastal Cliffs (cliffs)"),        TEXT("cliffs-start") },
	{ TEXT("Desert Arena (desarena)"),        TEXT("desarena-start") },
	{ TEXT("Coliseum Arena (coliseum)"),      TEXT("coliseum-spawn-1") },
	{ TEXT("Kras City Cross (kcross)"),       TEXT("kcross-start") },
	{ TEXT("Sewer Circuit (sewerx)"),         TEXT("sewerx-start") }
};

const TCHAR* kLevelTaskNames[16] = {
	TEXT("Geyser Rock"),
	TEXT("Sandover Village"),
	TEXT("Sentinel Beach"),
	TEXT("Forbidden Jungle"),
	TEXT("Misty Island"),
	TEXT("Fire Canyon"),
	TEXT("Rock Village"),
	TEXT("Lost Precursor City"),
	TEXT("Boggy Swamp"),
	TEXT("Precursor Basin"),
	TEXT("Mountain Pass"),
	TEXT("Volcanic Crater"),
	TEXT("Snowy Mountain"),
	TEXT("Spider Cave"),
	TEXT("Lava Tube"),
	TEXT("Gol and Maia's Citadel")
};

static FString FriendlyLevelName(const char* RawName)
{
	if (!RawName || !RawName[0])
	{
		return TEXT("Sandover Village");
	}
	const FString Key = FString(UTF8_TO_TCHAR(RawName)).ToLower();
	if (Key.StartsWith(TEXT("training"))) return TEXT("Geyser Rock");
	if (Key.StartsWith(TEXT("village1"))) return TEXT("Sandover Village");
	if (Key.StartsWith(TEXT("beach")))    return TEXT("Sentinel Beach");
	if (Key.StartsWith(TEXT("jungle")))   return TEXT("Forbidden Jungle");
	if (Key.StartsWith(TEXT("misty")))    return TEXT("Misty Island");
	if (Key.StartsWith(TEXT("firecanyon"))) return TEXT("Fire Canyon");
	if (Key.StartsWith(TEXT("village2"))) return TEXT("Rock Village");
	if (Key.StartsWith(TEXT("sunken")))   return TEXT("Lost Precursor City");
	if (Key.StartsWith(TEXT("swamp")))    return TEXT("Boggy Swamp");
	if (Key.StartsWith(TEXT("rolling")))  return TEXT("Precursor Basin");
	if (Key.StartsWith(TEXT("ogre")))     return TEXT("Mountain Pass");
	if (Key.StartsWith(TEXT("village3"))) return TEXT("Volcanic Crater");
	if (Key.StartsWith(TEXT("snow")))     return TEXT("Snowy Mountain");
	if (Key.Contains(TEXT("cave")))       return TEXT("Spider Cave");
	if (Key.StartsWith(TEXT("lavatube"))) return TEXT("Lava Tube");
	if (Key.StartsWith(TEXT("citadel")))  return TEXT("Gol & Maia's Citadel");
	if (Key.StartsWith(TEXT("prison")))   return TEXT("Fortress Prison");
	if (Key.StartsWith(TEXT("forexit")))  return TEXT("Fortress Exterior");
	if (Key.StartsWith(TEXT("ctyport")))  return TEXT("Haven Port");
	if (Key.StartsWith(TEXT("ctyslum")))  return TEXT("Haven Slums");
	if (Key.StartsWith(TEXT("ctygen")))   return TEXT("Haven Bazaar");
	if (Key.StartsWith(TEXT("ctymark")))  return TEXT("Haven Market");
	if (Key.StartsWith(TEXT("ctyind")))   return TEXT("Industrial Section");
	if (Key.StartsWith(TEXT("ctypal")))   return TEXT("Palace Grounds");
	if (Key.StartsWith(TEXT("ctywide")))  return TEXT("Haven City");
	if (Key.StartsWith(TEXT("forest")))   return TEXT("Haven Forest");
	if (Key.StartsWith(TEXT("mountain"))) return TEXT("Mountain Temple");
	if (Key.StartsWith(TEXT("ruins")))    return TEXT("Mar's Ruins");
	if (Key.StartsWith(TEXT("strip")))    return TEXT("Strip Mine");
	if (Key.StartsWith(TEXT("drill")))    return TEXT("Drill Platform");
	if (Key.StartsWith(TEXT("atoll")))    return TEXT("Pumping Station");
	if (Key.StartsWith(TEXT("tomb")))     return TEXT("Mar's Tomb");
	if (Key.StartsWith(TEXT("sew")))      return TEXT("Haven Sewers");
	if (Key.StartsWith(TEXT("wascitya"))) return TEXT("Spargus South");
	if (Key.StartsWith(TEXT("wascityb"))) return TEXT("Spargus Harbor");
	if (Key.StartsWith(TEXT("waswide")))  return TEXT("Spargus City");
	if (Key.StartsWith(TEXT("wasall")))   return TEXT("Spargus Perimeter");
	if (Key.StartsWith(TEXT("waspal")))   return TEXT("Spargus Palace");
	if (Key.StartsWith(TEXT("wasstad")))  return TEXT("Spargus Arena");
	if (Key.StartsWith(TEXT("wasdoor")))  return TEXT("Spargus Gates");
	if (Key.StartsWith(TEXT("oasis")))    return TEXT("Wasteland Oasis");
	if (Key.StartsWith(TEXT("temple")))   return TEXT("Monk Temple");
	if (Key.StartsWith(TEXT("volcano")))  return TEXT("Volcano");
	if (Key.StartsWith(TEXT("precur")))   return TEXT("Precursor Core");
	if (Key.StartsWith(TEXT("desert")))   return TEXT("The Wasteland");
	return UTF8_TO_TCHAR(RawName);
}

// PS5 Remaster Palette
const FLinearColor kColObsidian(0.03f, 0.045f, 0.07f, 0.80f);
const FLinearColor kColObsidianDeep(0.02f, 0.03f, 0.055f, 0.94f);
const FLinearColor kColGold(0.91f, 0.725f, 0.28f, 1.0f);
const FLinearColor kColTeal(0.22f, 0.70f, 0.67f, 1.0f);
const FLinearColor kColParchment(0.96f, 0.94f, 0.88f, 1.0f);
const FLinearColor kColMuted(0.68f, 0.74f, 0.82f, 1.0f);
const FLinearColor kColGreenEco(0.22f, 0.85f, 0.48f, 1.0f);
}

void AJakBridgeHUD::BeginPlay()
{
	Super::BeginPlay();
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoVerifyMenu="), AutoVerifyMenuMode);
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoVerifyPhase12="), AutoVerifyPhase12Mode);
	bAutoPulseStart = FParse::Param(FCommandLine::Get(), TEXT("JakAutoPulseStart"));
	bSentAutoPulseStart = false;
	AutoPulseWaitTicks = 0;
	AutoPulseSettledTicks = 0;
	bCapturedOriginalMenuShot = false;
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoShot="), AutoShotOverridePath);
	int32 AuthFlag = 0;
	FParse::Value(FCommandLine::Get(), TEXT("JakAuthenticChars="), AuthFlag);
	bUseAuthenticChars = (AuthFlag > 0);
	int32 OgHudFlag = 1;
	FParse::Value(FCommandLine::Get(), TEXT("JakOGHud="), OgHudFlag);
	bUseAuthenticOGHud = (OgHudFlag > 0);
	int32 HideHudFlag = 0;
	FParse::Value(FCommandLine::Get(), TEXT("JakHideHud="), HideHudFlag);
	bHideGameplayHud = (HideHudFlag > 0);
	HudModeIdx = bHideGameplayHud ? 3 : (bUseAuthenticOGHud ? 0 : 2);
	SavedHudModeIdx = bUseAuthenticOGHud ? 0 : 2;
	HudRevealTimer = 4.5f;
	HudCurrentAlpha = bHideGameplayHud ? 0.0f : 1.0f;
	bHasTrackedHudState = false;
	LastHudWallTime = FPlatformTime::Seconds();
	bTempHidHudForMoneyShot = false;
	if (UGameInstance* GI = GetGameInstance())
	{
		if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
		{
			if (Bridge->IsDevModeEnabled())
			{
				bDevCoordsOverlay = true;
			}
		}
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("JakDevMode")))
	{
		bDevCoordsOverlay = true;
	}
	if (UGameInstance* GI = GetGameInstance())
	{
		if (UJakBridgeSubsystem* Bridge = GI->GetSubsystem<UJakBridgeSubsystem>())
		{
			Bridge->SetDevHudToggle(bDevCoordsOverlay);
		}
	}

	HudTexPie            = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-pie.hud-pie"));
	HudTexHealth[0]      = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-health01.hud-health01"));
	HudTexHealth[1]      = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-health02.hud-health02"));
	HudTexHealth[2]      = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-health03.hud-health03"));
	HudTexEcoMeter       = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-ecometer.hud-ecometer"));
	HudTexEgg            = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-egg.hud-egg"));
	HudTexOrbIcon        = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-orb-icon.hud-orb-icon"));
	HudTexBuzzer         = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-buzzer.hud-buzzer"));
	HudTexPowerCell      = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-powercell.hud-powercell"));
	HudTexPowerCellOrbit = LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/OGHud/hud-powercell-orbit.hud-powercell-orbit"));

	if (FPackageName::DoesPackageExist(TEXT("/Game/Jak2/UI/OGHud/hud-jak-head-01")))
	{
		TrilogyTexJakHead     = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-jak-head-01.hud-jak-head-01"));
		TrilogyTexDarkJakHead = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-darkjak-head-01.hud-darkjak-head-01"));
		TrilogyTexDarkSymbol  = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-darksymbol-lit-01.hud-darksymbol-lit-01"));
		TrilogyTexSkullGem    = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-skullgem.hud-skullgem"));
		TrilogyTexOrb         = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-orb.hud-orb"));
		TrilogyTexGun[0]      = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-gun-yellow-01.hud-gun-yellow-01"));
		TrilogyTexGun[1]      = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-gun-red-01.hud-gun-red-01"));
		TrilogyTexGun[2]      = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-gun-blue-01.hud-gun-blue-01"));
		TrilogyTexGun[3]      = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Jak2/UI/OGHud/hud-gun-purple-01.hud-gun-purple-01"));
	}
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoMenuTab="), ActiveMenuTab);
	ActiveMenuTab = FMath::Clamp(ActiveMenuTab, 0, 2);
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoWarpIdx="), AutoWarpIdx);
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoContinue="), AutoContinueWarp);
	FParse::Value(FCommandLine::Get(), TEXT("JakAutoVerifyToD="), AutoVerifyToDHour);
	bSentAutoToD = false;
	AutoToDReadySeq = 0;
	FString TpArg;
	bHasAutoTeleport = FParse::Value(FCommandLine::Get(), TEXT("JakAutoTeleport="), TpArg);
	bSentAutoTeleport = false;
	if (bHasAutoTeleport)
	{
		TArray<FString> Parts;
		TpArg.ParseIntoArray(Parts, TEXT(","), true);
		if (Parts.Num() >= 3)
		{
			AutoTeleportMeters = FVector(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2]));
		}
		else
		{
			bHasAutoTeleport = false;
		}
	}

	AutoMenuTick = 0;
	Phase12Tick = 0;
	bSentAutoContinue = false;
	AutoContinueReadySeq = 0;
	AutoContinueStartWallTime = 0.0;
	bCapturedCliffsShot = false;
	bCapturedMenuShot = false;
	bCapturedP1Idle = false;
	bCapturedMoneyShotClean = false;
	bCapturedP1Action = false;
	bCapturedP2Progress = false;
	bCapturedP2Remaster = false;
}

AJakBridgeWorldManager* AJakBridgeHUD::FindWorldManager()
{
	if (CachedWorldManager.IsValid())
	{
		return CachedWorldManager.Get();
	}
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AJakBridgeWorldManager> It(World); It; ++It)
		{
			CachedWorldManager = *It;
			return *It;
		}
	}
	return nullptr;
}

void AJakBridgeHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (ActiveBugReportRequest.IsValid())
	{
		ActiveBugReportRequest->CancelRequest();
		ActiveBugReportRequest.Reset();
	}
	CloseBugReportModal(GetOwningPlayerController(), nullptr);
	UnmountOgPillBar();
	UnmountMenuWidget();
	Super::EndPlay(EndPlayReason);
}

void AJakBridgeHUD::MountMenuWidget(APlayerController* PC)
{
	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport)
	{
		return;
	}
	if (!RemasterMenuWidget.IsValid())
	{
		RemasterMenuWidget = SNew(SJakRemasterMenu)
			.OnSelectTab(FOnJakMenuTabSelected::CreateUObject(this, &AJakBridgeHUD::HandleMenuTabSelected))
			.OnHoverRow(FOnJakMenuRowEvent::CreateUObject(this, &AJakBridgeHUD::HandleMenuRowHovered))
			.OnStepRow(FOnJakMenuRowStepped::CreateUObject(this, &AJakBridgeHUD::HandleMenuRowStepped))
			.OnConfirmRow(FOnJakMenuRowEvent::CreateUObject(this, &AJakBridgeHUD::HandleMenuRowConfirmed))
			.OnRequestClose(FOnJakMenuRequestClose::CreateUObject(this, &AJakBridgeHUD::HandleMenuCloseRequested));
	}
	if (!RemasterMenuViewportHost.IsValid())
	{
		RemasterMenuViewportHost = SNew(SWeakWidget).PossiblyNullContent(RemasterMenuWidget.ToSharedRef());
		Viewport->AddViewportWidgetContent(RemasterMenuViewportHost.ToSharedRef(), 50);
	}
}

void AJakBridgeHUD::UnmountMenuWidget()
{
	if (RemasterMenuViewportHost.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			if (UGameViewportClient* Viewport = World->GetGameViewport())
			{
				Viewport->RemoveViewportWidgetContent(RemasterMenuViewportHost.ToSharedRef());
			}
		}
		RemasterMenuViewportHost.Reset();
	}
	RemasterMenuWidget.Reset();
}

void AJakBridgeHUD::HandleMenuTabSelected(int32 TabIdx)
{
	ActiveMenuTab = FMath::Clamp(TabIdx, 0, 2);
	SelectedIndex = 0;
}

void AJakBridgeHUD::HandleMenuRowHovered(int32 RowIdx)
{
	const int32 RowCount = GetTabRowCount(ActiveMenuTab);
	if (RowCount > 0)
	{
		SelectedIndex = FMath::Clamp(RowIdx, 0, RowCount - 1);
	}
}

void AJakBridgeHUD::HandleMenuRowStepped(int32 RowIdx, int32 StepDir)
{
	const int32 RowCount = GetTabRowCount(ActiveMenuTab);
	if (RowCount <= 0)
	{
		return;
	}
	SelectedIndex = FMath::Clamp(RowIdx, 0, RowCount - 1);
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	HandleMenuAction(GetOwningPlayerController(), Bridge, StepDir, false);
}

void AJakBridgeHUD::HandleMenuRowConfirmed(int32 RowIdx)
{
	const int32 RowCount = GetTabRowCount(ActiveMenuTab);
	if (RowCount <= 0)
	{
		return;
	}
	SelectedIndex = FMath::Clamp(RowIdx, 0, RowCount - 1);
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	HandleMenuAction(GetOwningPlayerController(), Bridge, 1, true);
}

void AJakBridgeHUD::HandleMenuCloseRequested()
{
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	SetMenuOpen(GetOwningPlayerController(), Bridge, false);
}

void AJakBridgeHUD::SetMenuOpen(APlayerController* PC, UJakBridgeSubsystem* Bridge, bool bOpen)
{
	bMenuOpen = bOpen;
	if (Bridge)
	{
		Bridge->SetMenuPaused(bOpen);
	}
	if (bOpen)
	{
		SelectedIndex = FMath::Clamp(SelectedIndex, 0, GetTabRowCount(ActiveMenuTab) - 1);
		MountMenuWidget(PC);
		if (Bridge && Bridge->HasValidFrame())
		{
			const JakBridgeFrameSlot& Frame = Bridge->GetCurrentFrame();
	LoadRemasterSettings(PC, Bridge);
			const FString CtrlName = (Frame.world.sdl_connected != 0 && Frame.world.controller_name[0])
				? FString::Printf(TEXT("%s [SDL]"), UTF8_TO_TCHAR(Frame.world.controller_name))
				: TEXT("Keyboard + Mouse");
			RefreshMenuWidget(Frame, Bridge, CtrlName);
		}
	}
	else
	{
		UnmountMenuWidget();
	}

	if (PC)
	{
		PC->SetShowMouseCursor(bOpen);
		if (bOpen)
		{
			FInputModeGameAndUI Mode;
			Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
			Mode.SetHideCursorDuringCapture(false);
			if (RemasterMenuWidget.IsValid())
			{
				Mode.SetWidgetToFocus(RemasterMenuWidget);
			}
			PC->SetInputMode(Mode);
		}
		else
		{
			FInputModeGameOnly Mode;
			PC->SetInputMode(Mode);
		}
	}
}

bool AJakBridgeHUD::IsJak1Active() const
{
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	return !Bridge || (Bridge->GetActiveGameId() == EJakGameId::Jak1);
}

int32 AJakBridgeHUD::GetTabRowCount(int32 TabIdx) const
{
	switch (TabIdx)
	{
		case 0:  return 24; // Settings (+ Jak Skin + Daxter Skin + Zoomer Skin + Eye Textures + Open Original PS2 Menu + Return to Trilogy Hub + Quit to Desktop)
		case 1:  return IsJak1Active() ? 16 : 15; // Dev Options + Send Bug Report + Zoomer Boat + Cross-Game Powers + Chapter Jump
		case 2:  return 2;  // Progress & Saves actions
		default: return 24;
	}
}

bool AJakBridgeHUD::IsValueRow(int32 TabIdx, int32 RowIdx) const
{
	if (TabIdx == 0)
	{
		return (RowIdx >= 1 && RowIdx <= 20);
	}
	if (TabIdx == 1)
	{
		const int32 EffIdx = (!IsJak1Active() && RowIdx >= 1) ? (RowIdx + 1) : RowIdx;
		return (EffIdx == 0 || EffIdx == 1 || (EffIdx >= 3 && EffIdx <= 7) || (EffIdx >= 11 && EffIdx <= 15));
	}
	return false;
}

void AJakBridgeHUD::ApplyRenderSettings(APlayerController* PC)
{
	if (PC)
	{
		PC->ConsoleCommand(FString::Printf(TEXT("r.ScreenPercentage %d"), kResScales[FMath::Clamp(ResScaleIdx, 0, 4)]));
		const bool bGiOn = (LumenGiIdx > 0);
		PC->ConsoleCommand(bGiOn ? TEXT("r.Lumen.DiffuseIndirect.Allow 1") : TEXT("r.Lumen.DiffuseIndirect.Allow 0"));
		if (bGiOn)
		{
			PC->ConsoleCommand(FString::Printf(TEXT("sg.GlobalIlluminationQuality %d"), LumenGiIdx));
		}
		const bool bReflOn = (LumenReflIdx > 0);
		PC->ConsoleCommand(bReflOn ? TEXT("r.Lumen.Reflections.Allow 1") : TEXT("r.Lumen.Reflections.Allow 0"));
		if (bReflOn)
		{
			PC->ConsoleCommand(FString::Printf(TEXT("sg.ReflectionQuality %d"), LumenReflIdx));
		}
		bLumenEnabled = (bGiOn || bReflOn);
		PC->ConsoleCommand(FString::Printf(TEXT("sg.ShadowQuality %d"), FMath::Clamp(ShadowQualIdx + 1, 1, 3)));
		PC->ConsoleCommand(FString::Printf(TEXT("t.MaxFPS %.0f"), kMaxFpsVals[FMath::Clamp(MaxFpsIdx, 0, 3)]));
	}
	if (AJakBridgeWorldManager* WM = FindWorldManager())
	{
		WM->SetFoliageDensityMode(FoliageModeIdx);
		WM->SetVolumetricCloudsEnabled(bVolumetricClouds);
		WM->SetPostProcessVisualOverrides(
			kExposureVals[FMath::Clamp(ExposureIdx, 0, 5)],
			kVibranceVals[FMath::Clamp(VibranceIdx, 0, 4)],
			kBloomVals[FMath::Clamp(BloomIdx, 0, 3)]);
		WM->SetVisualGradePreset(VisualGradeIdx);
	}
}

void AJakBridgeHUD::ApplyQualityPreset(APlayerController* PC, int32 PresetIdx)
{
	switch (PresetIdx)
	{
		case 0: ResScaleIdx = 0; LumenGiIdx = 0; LumenReflIdx = 0; ShadowQualIdx = 0; FoliageModeIdx = 1; bVolumetricClouds = false; break; // Low
		case 1: ResScaleIdx = 1; LumenGiIdx = 1; LumenReflIdx = 1; ShadowQualIdx = 0; FoliageModeIdx = 2; bVolumetricClouds = true;  break; // Medium
		case 2: ResScaleIdx = 2; LumenGiIdx = 2; LumenReflIdx = 2; ShadowQualIdx = 1; FoliageModeIdx = 3; bVolumetricClouds = true;  break; // High
		case 3: ResScaleIdx = 3; LumenGiIdx = 3; LumenReflIdx = 3; ShadowQualIdx = 2; FoliageModeIdx = 4; bVolumetricClouds = true;  break; // Ultra
		default: ResScaleIdx = 4; LumenGiIdx = 3; LumenReflIdx = 3; ShadowQualIdx = 2; FoliageModeIdx = 4; bVolumetricClouds = true; break; // Cinematic
	}
	ApplyRenderSettings(PC);
}

void AJakBridgeHUD::ApplyPerfOverlay(APlayerController* PC, int32 ModeIdx)
{
	if (!PC)
	{
		return;
	}
	PC->ConsoleCommand(TEXT("stat none"));
	if (ModeIdx == 1)
	{
		PC->ConsoleCommand(TEXT("stat fps"));
	}
	else if (ModeIdx == 2)
	{
		PC->ConsoleCommand(TEXT("stat unit"));
	}
}

void AJakBridgeHUD::ApplyLumenEnabled(APlayerController* PC, bool bEnable)
{
	if (!PC)
	{
		return;
	}
	PC->ConsoleCommand(bEnable ? TEXT("r.Lumen.DiffuseIndirect.Allow 1") : TEXT("r.Lumen.DiffuseIndirect.Allow 0"));
	PC->ConsoleCommand(bEnable ? TEXT("r.Lumen.Reflections.Allow 1") : TEXT("r.Lumen.Reflections.Allow 0"));
}

void AJakBridgeHUD::SaveRemasterSettings() const
{
	if (AutoVerifyPhase12Mode > 0 || AutoVerifyMenuMode > 0 || !AutoContinueWarp.IsEmpty())
	{
		return;
	}
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("QualityPresetIdx"), QualityPresetIdx);
	Root->SetNumberField(TEXT("ResScaleIdx"), ResScaleIdx);
	Root->SetNumberField(TEXT("LumenGiIdx"), LumenGiIdx);
	Root->SetNumberField(TEXT("LumenReflIdx"), LumenReflIdx);
	Root->SetNumberField(TEXT("ShadowQualIdx"), ShadowQualIdx);
	Root->SetNumberField(TEXT("FoliageModeIdx"), FoliageModeIdx);
	Root->SetBoolField(TEXT("bVolumetricClouds"), bVolumetricClouds);
	Root->SetNumberField(TEXT("ExposureIdx"), ExposureIdx);
	Root->SetNumberField(TEXT("VibranceIdx"), VibranceIdx);
	Root->SetNumberField(TEXT("VisualGradeIdx"), VisualGradeIdx);
	Root->SetNumberField(TEXT("BloomIdx"), BloomIdx);
	Root->SetNumberField(TEXT("MaxFpsIdx"), MaxFpsIdx);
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
	Root->SetNumberField(TEXT("TimeOfDayPresetIdx"), TimeOfDayPresetIdx);
	Root->SetNumberField(TEXT("FovModeIdx"), FovModeIdx);
	Root->SetBoolField(TEXT("bDevCoordsOverlay"), bDevCoordsOverlay);
	if (!CachedReporterHandle.IsEmpty())
	{
		Root->SetStringField(TEXT("ReporterHandle"), CachedReporterHandle);
	}

	FString OutJson;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutJson);
	if (FJsonSerializer::Serialize(Root, Writer))
	{
		const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Config/JakRemasterSettings.json");
		FFileHelper::SaveStringToFile(OutJson, *SavePath);
	}
}

void AJakBridgeHUD::LoadRemasterSettings(APlayerController* PC, UJakBridgeSubsystem* Bridge)
{
	if (bLoadedSavedSettings)
	{
		return;
	}
	bLoadedSavedSettings = true;
	if (AutoVerifyPhase12Mode > 0 || AutoVerifyMenuMode > 0 || !AutoContinueWarp.IsEmpty())
	{
		return;
	}
	const FString SavePath = FPaths::ProjectSavedDir() / TEXT("Config/JakRemasterSettings.json");
	FString JsonStr;
	if (!FFileHelper::LoadFileToString(JsonStr, *SavePath))
	{
		return;
	}
	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return;
	}
	auto ReadIdx = [&Root](const TCHAR* Key, int32 Cur, int32 MaxIdx) -> int32
	{
		int32 Val = Cur;
		if (Root->TryGetNumberField(Key, Val))
		{
			return FMath::Clamp(Val, 0, MaxIdx);
		}
		return Cur;
	};
	QualityPresetIdx = ReadIdx(TEXT("QualityPresetIdx"), QualityPresetIdx, UE_ARRAY_COUNT(kQualityLabels) - 1);
	ResScaleIdx = ReadIdx(TEXT("ResScaleIdx"), ResScaleIdx, UE_ARRAY_COUNT(kResScaleLabels) - 1);
	LumenGiIdx = ReadIdx(TEXT("LumenGiIdx"), LumenGiIdx, UE_ARRAY_COUNT(kLumenLabels) - 1);
	LumenReflIdx = ReadIdx(TEXT("LumenReflIdx"), LumenReflIdx, UE_ARRAY_COUNT(kLumenLabels) - 1);
	ShadowQualIdx = ReadIdx(TEXT("ShadowQualIdx"), ShadowQualIdx, UE_ARRAY_COUNT(kShadowLabels) - 1);
	FoliageModeIdx = ReadIdx(TEXT("FoliageModeIdx"), FoliageModeIdx, UE_ARRAY_COUNT(kFoliageLabels) - 1);
	bool bClouds = bVolumetricClouds;
	if (Root->TryGetBoolField(TEXT("bVolumetricClouds"), bClouds)) bVolumetricClouds = bClouds;
	ExposureIdx = ReadIdx(TEXT("ExposureIdx"), ExposureIdx, UE_ARRAY_COUNT(kExposureLabels) - 1);
	VibranceIdx = ReadIdx(TEXT("VibranceIdx"), VibranceIdx, UE_ARRAY_COUNT(kVibranceLabels) - 1);
	VisualGradeIdx = ReadIdx(TEXT("VisualGradeIdx"), VisualGradeIdx, UE_ARRAY_COUNT(kVisualGradeLabels) - 1);
	BloomIdx = ReadIdx(TEXT("BloomIdx"), BloomIdx, UE_ARRAY_COUNT(kBloomLabels) - 1);
	MaxFpsIdx = ReadIdx(TEXT("MaxFpsIdx"), MaxFpsIdx, UE_ARRAY_COUNT(kMaxFpsLabels) - 1);
	bool bAuth = bUseAuthenticChars;
	const bool bHasAuth = Root->TryGetBoolField(TEXT("bUseAuthenticChars"), bAuth);
	if (bHasAuth) bUseAuthenticChars = bAuth;
	int32 SkinVal = 0;
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak1"), SkinVal))
		CharacterSkinIdx[0] = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak1) - 1);
	else if (bHasAuth && bAuth)
		CharacterSkinIdx[0] = AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak1) - 1;
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak2"), SkinVal))
		CharacterSkinIdx[1] = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak2) - 1);
	if (Root->TryGetNumberField(TEXT("CharacterSkinJak3"), SkinVal))
		CharacterSkinIdx[2] = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak3) - 1);
	if (Root->TryGetNumberField(TEXT("CharacterSkinJakX"), SkinVal))
		CharacterSkinIdx[3] = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::JakX) - 1);
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak1"), SkinVal))
		DaxterSkinIdx[0] = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::Jak1) - 1);
	else if (bHasAuth && bAuth)
		DaxterSkinIdx[0] = AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::Jak1) - 1;
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak2"), SkinVal))
		DaxterSkinIdx[1] = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::Jak2) - 1);
	if (Root->TryGetNumberField(TEXT("DaxterSkinJak3"), SkinVal))
		DaxterSkinIdx[2] = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::Jak3) - 1);
	if (Root->TryGetNumberField(TEXT("DaxterSkinJakX"), SkinVal))
		DaxterSkinIdx[3] = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetDaxterSkinCount(EJakGameId::JakX) - 1);
	if (Root->TryGetNumberField(TEXT("ZoomerSkinJak1"), SkinVal))
		ZoomerSkinIdx = FMath::Clamp(SkinVal, 0, AJakBridgeWorldManager::GetZoomerSkinCount() - 1);
	bool bHighRes = bUseHighResEyes;
	if (Root->TryGetBoolField(TEXT("bUseHighResEyes"), bHighRes)) bUseHighResEyes = bHighRes;
	HudModeIdx = ReadIdx(TEXT("HudModeIdx"), HudModeIdx, UE_ARRAY_COUNT(kHudModeLabels) - 1);
	OgOverlayModeIdx = ReadIdx(TEXT("OgOverlayModeIdx"), OgOverlayModeIdx, UE_ARRAY_COUNT(kOgOverlayLabels) - 1);
	TimeOfDayPresetIdx = ReadIdx(TEXT("TimeOfDayPresetIdx"), TimeOfDayPresetIdx, UE_ARRAY_COUNT(kTodLabels) - 1);
	FovModeIdx = ReadIdx(TEXT("FovModeIdx"), FovModeIdx, UE_ARRAY_COUNT(kFovLabels) - 1);
	bool bDevCoords = bDevCoordsOverlay;
	if (Root->TryGetBoolField(TEXT("bDevCoordsOverlay"), bDevCoords)) bDevCoordsOverlay = bDevCoords;
	Root->TryGetStringField(TEXT("ReporterHandle"), CachedReporterHandle);
	if ((Bridge && Bridge->IsDevModeEnabled()) || FParse::Param(FCommandLine::Get(), TEXT("JakDevMode")))
	{
		bDevCoordsOverlay = true;
	}
	if (Bridge)
	{
		Bridge->SetDevHudToggle(bDevCoordsOverlay);
	}

	bHideGameplayHud = (HudModeIdx == 3);
	bUseAuthenticOGHud = (HudModeIdx != 2);
	if (HudModeIdx != 3) SavedHudModeIdx = HudModeIdx;
	HudCurrentAlpha = bHideGameplayHud ? 0.0f : 1.0f;

	ApplyRenderSettings(PC);
	if (Bridge)
	{
		Bridge->SetOverlayAlways(OgOverlayModeIdx == 1);
	}
	if (AJakBridgeWorldManager* WM = FindWorldManager())
	{
		WM->SetCharacterSkinForGame(EJakGameId::Jak1, CharacterSkinIdx[0]);
		WM->SetCharacterSkinForGame(EJakGameId::Jak2, CharacterSkinIdx[1]);
		WM->SetCharacterSkinForGame(EJakGameId::Jak3, CharacterSkinIdx[2]);
		WM->SetCharacterSkinForGame(EJakGameId::JakX, CharacterSkinIdx[3]);
		WM->SetDaxterSkinForGame(EJakGameId::Jak1, DaxterSkinIdx[0]);
		WM->SetDaxterSkinForGame(EJakGameId::Jak2, DaxterSkinIdx[1]);
		WM->SetDaxterSkinForGame(EJakGameId::Jak3, DaxterSkinIdx[2]);
		WM->SetDaxterSkinForGame(EJakGameId::JakX, DaxterSkinIdx[3]);
		WM->SetZoomerSkin(ZoomerSkinIdx);
		WM->SetUseHighResEyes(bUseHighResEyes);
	}
	if (Bridge)
	{
		Bridge->SetFovOffsetDeg(kFovOffsets[FovModeIdx]);
		if (TimeOfDayPresetIdx > 0)
		{
			Bridge->SendSetTimeOfDay(kTodHours[TimeOfDayPresetIdx], true);
		}
	}
	UE_LOG(LogJakBridge, Log, TEXT("[Settings] Loaded JakRemasterSettings.json (Res=%d, Foliage=%d, Hud=%d, ToD=%d, Fov=%d)"),
		ResScaleIdx, FoliageModeIdx, HudModeIdx, TimeOfDayPresetIdx, FovModeIdx);
}

void AJakBridgeHUD::CaptureBugSnapshot(const JakBridgeFrameSlot& Frame, bool bIncludeHud)
{
	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	const EJakGameId GId = Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1;
	const FString GameCli = UJakBridgeSubsystem::GetGameCliName(GId);

	const FString RootDir = UJakBridgeSubsystem::ResolveProjectRootDir();
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(RootDir, TEXT("BugReports")));
	IFileManager::Get().MakeDirectory(*Dir, true);

	const FString CodeVersion = ReadJsonVersionField(FPaths::Combine(RootDir, TEXT("version.json")), TEXT("version"), TEXT("unknown"));
	const FString ContentVersion = ReadJsonVersionField(FPaths::Combine(FPaths::ProjectContentDir(), TEXT("content_version.json")), TEXT("content_version"), TEXT("unknown"));
#if WITH_EDITOR
	const bool bIsPackaged = false;
#else
	const bool bIsPackaged = true;
#endif
	const FString GpuBrand = FPlatformMisc::GetPrimaryGPUBrand();

	const FDateTime NowUtc = FDateTime::Now();
	const FString Stamp = NowUtc.ToString(TEXT("%Y%m%d_%H%M%S"));
	const FString Primary = (Frame.world.active_level_count > 0)
		? FString(UTF8_TO_TCHAR(Frame.world.active_levels[0]))
		: (GId == EJakGameId::Jak1 ? TEXT("village1") : TEXT("unknown"));
	FString CleanLevel = Primary.ToLower();
	CleanLevel.ReplaceInline(TEXT("-vis"), TEXT(""));
	for (int32 c = 0; c < CleanLevel.Len(); ++c)
	{
		if (!FChar::IsAlnum(CleanLevel[c]) && CleanLevel[c] != TEXT('_') && CleanLevel[c] != TEXT('-'))
		{
			CleanLevel[c] = TEXT('_');
		}
	}

	const FString BaseName = FString::Printf(TEXT("bug_%s_%s_%s"), *GameCli, *CleanLevel, *Stamp);
	const FString ImgPath = Dir / (BaseName + TEXT(".png"));
	const FString JsonPath = Dir / (BaseName + TEXT(".json"));
	const FString IndexPath = Dir / TEXT("index.jsonl");

	const float Jx = Frame.world.jak_pos[0] / 4096.0f;
	const float Jy = Frame.world.jak_pos[1] / 4096.0f;
	const float Jz = Frame.world.jak_pos[2] / 4096.0f;
	const FVector JakUE = FJakCoordMath::GoalPosToUE(Frame.world.jak_pos);
	const float Cx = Frame.camera.pos[0] / 4096.0f;
	const float Cy = Frame.camera.pos[1] / 4096.0f;
	const float Cz = Frame.camera.pos[2] / 4096.0f;
	FVector CamLoc = FVector::ZeroVector;
	FRotator CamRot = FRotator::ZeroRotator;
	float CamFov = 64.0f;
	FJakCoordMath::GoalCameraToUE(Frame.camera, CamLoc, CamRot, CamFov);
	const float EffectiveFov = CamFov + (Bridge ? Bridge->GetFovOffsetDeg() : 0.0f);
	const float UEFps = (RenderDelta > 1e-5f) ? (1.0f / RenderDelta) : 60.0f;

	TArray<TSharedPtr<FJsonValue>> ActiveLvlsJson;
	const uint8 LvlCnt = FMath::Min(Frame.world.active_level_count, static_cast<uint8>(JAK_BRIDGE_MAX_LEVELS));
	for (uint8 i = 0; i < LvlCnt; ++i)
	{
		ActiveLvlsJson.Add(MakeShared<FJsonValueString>(UTF8_TO_TCHAR(Frame.world.active_levels[i])));
	}

	TSharedRef<FJsonObject> CamRotObj = MakeShared<FJsonObject>();
	CamRotObj->SetNumberField(TEXT("pitch"), CamRot.Pitch);
	CamRotObj->SetNumberField(TEXT("yaw"), CamRot.Yaw);
	CamRotObj->SetNumberField(TEXT("roll"), CamRot.Roll);

	TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
	const FString ContinueStr = Frame.world.current_continue[0] ? FString(UTF8_TO_TCHAR(Frame.world.current_continue)) : TEXT("");
	const FString ReproCli = FString::Printf(
		TEXT("-JakGame=%s -JakAutoContinue=%s-start -JakAutoTeleport=%.2f,%.2f,%.2f -JakAutoVerifyToD=%.2f"),
		*GameCli, *CleanLevel, Jx, Jy, Jz, Frame.world.time_of_day);

	Obj->SetStringField(TEXT("game"), GameCli);
	Obj->SetStringField(TEXT("code_version"), CodeVersion);
	Obj->SetStringField(TEXT("content_version"), ContentVersion);
	Obj->SetBoolField(TEXT("packaged"), bIsPackaged);
	Obj->SetStringField(TEXT("gpu"), GpuBrand);
	Obj->SetStringField(TEXT("timestamp"), NowUtc.ToIso8601());
	Obj->SetStringField(TEXT("screenshot"), ImgPath);
	Obj->SetArrayField(TEXT("active_levels"), ActiveLvlsJson);
	Obj->SetStringField(TEXT("primary_level"), Primary);
	Obj->SetStringField(TEXT("continue"), ContinueStr);
	Obj->SetNumberField(TEXT("time_of_day"), Frame.world.time_of_day);
	Obj->SetStringField(TEXT("visual_grade"), kVisualGradeLabels[FMath::Clamp(VisualGradeIdx, 0, 3)]);
	Obj->SetNumberField(TEXT("fps"), UEFps);
	Obj->SetArrayField(TEXT("jak_pos_m"), {
		MakeShared<FJsonValueNumber>(Jx), MakeShared<FJsonValueNumber>(Jy), MakeShared<FJsonValueNumber>(Jz)
	});
	Obj->SetArrayField(TEXT("jak_pos_ue"), {
		MakeShared<FJsonValueNumber>(JakUE.X), MakeShared<FJsonValueNumber>(JakUE.Y), MakeShared<FJsonValueNumber>(JakUE.Z)
	});
	Obj->SetArrayField(TEXT("cam_pos_m"), {
		MakeShared<FJsonValueNumber>(Cx), MakeShared<FJsonValueNumber>(Cy), MakeShared<FJsonValueNumber>(Cz)
	});
	Obj->SetObjectField(TEXT("cam_rot"), CamRotObj);
	Obj->SetNumberField(TEXT("cam_fov"), EffectiveFov);
	Obj->SetStringField(TEXT("repro_cli"), ReproCli);

	FString OutJson;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutJson);
	if (FJsonSerializer::Serialize(Obj, Writer))
	{
		FFileHelper::SaveStringToFile(OutJson, *JsonPath);
	}

	FString CompactJson;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> CompactWriter =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&CompactJson);
	if (FJsonSerializer::Serialize(Obj, CompactWriter))
	{
		CompactJson += LINE_TERMINATOR;
		FFileHelper::SaveStringToFile(CompactJson, *IndexPath, FFileHelper::EEncodingOptions::AutoDetect, &IFileManager::Get(), FILEWRITE_Append);
	}

	FScreenshotRequest::RequestScreenshot(ImgPath, bIncludeHud, false);

	LastBugImgPath = ImgPath;
	LastBugGameCli = GameCli;
	LastBugTitle = FString::Printf(TEXT("[Bug] %s — %s (%s)"), *GameCli.ToUpper(), *Primary, *CodeVersion);
	LastBugMetaSummary = FString::Printf(
		TEXT("File: %s.png   |   Game: %s   |   Level: %s (%.1f, %.1f, %.1f m)   |   v%s / content v%s   |   %s"),
		*BaseName, *GameCli.ToUpper(), *Primary, Jx, Jy, Jz, *CodeVersion, *ContentVersion, *GpuBrand);
	LastBugDiscordMarkdown = FString::Printf(
		TEXT("- **Game:** `%s`\n")
		TEXT("- **Code / Content Version:** `v%s` / `v%s` (%s)\n")
		TEXT("- **GPU:** `%s`\n")
		TEXT("- **Area / Coords:** `%s` (`%.2f, %.2f, %.2f m`, continue: `%s`, ToD: `%.2f`, FPS: `%.1f`)\n")
		TEXT("- **Repro CLI:** `%s`"),
		*GameCli, *CodeVersion, *ContentVersion,
		bIsPackaged ? TEXT("Standalone .exe") : TEXT("UE Editor"),
		*GpuBrand, *Primary, Jx, Jy, Jz, *ContinueStr, Frame.world.time_of_day, UEFps, *ReproCli);
	LastBugBody = FString::Printf(
		TEXT("## In-Game Bug Report\n")
		TEXT("- **Game:** `%s`\n")
		TEXT("- **Code / Content Version:** `v%s` / `v%s` (%s)\n")
		TEXT("- **GPU:** `%s`\n")
		TEXT("- **Area / Coords:** `%s` (`%.2f, %.2f, %.2f m`, continue: `%s`, ToD: `%.2f`, FPS: `%.1f`)\n")
		TEXT("- **Screenshot file:** `%s.png` *(drag & drop from the Explorer window that opened!)*\n")
		TEXT("- **Repro CLI:** `%s`\n\n")
		TEXT("### What happened?\n_(Describe the issue here)_\n"),
		*GameCli, *CodeVersion, *ContentVersion,
		bIsPackaged ? TEXT("Standalone .exe") : TEXT("UE Editor"),
		*GpuBrand, *Primary, Jx, Jy, Jz, *ContinueStr, Frame.world.time_of_day, UEFps,
		*BaseName, *ReproCli);

	BugToastText = FString::Printf(TEXT("Saved BugReports/%s.png — Press [F7] to Send Bug Report"),
		*BaseName);
	BugToastUntilWall = FPlatformTime::Seconds() + 8.0;
	UE_LOG(LogJakBridge, Log, TEXT("[BugCapture] %s  |  meta: %s"), *ImgPath, *JsonPath);
}

static FString ResolveBugReportWebhookUrl()
{
	const FString RootDir = UJakBridgeSubsystem::ResolveProjectRootDir();
	const FString Candidates[] = {
		FPaths::Combine(RootDir, TEXT("bug_report_config.json")),
		FPaths::Combine(RootDir, TEXT("tools"), TEXT("bug_report_webhook.local.json")),
	};
	for (const FString& Path : Candidates)
	{
		FString JsonStr;
		if (!FPaths::FileExists(Path) || !FFileHelper::LoadFileToString(JsonStr, *Path))
		{
			continue;
		}
		TSharedPtr<FJsonObject> Obj;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
		if (FJsonSerializer::Deserialize(Reader, Obj) && Obj.IsValid())
		{
			FString Url;
			if (Obj->TryGetStringField(TEXT("webhook_url"), Url) && Url.StartsWith(TEXT("https://discord.com/api/webhooks/")))
			{
				return Url.TrimStartAndEnd();
			}
		}
	}
	return FString();
}

static FString BuildSanitizedLogTailUtf8()
{
	const FString GameLogFilePath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Logs"), TEXT("JakHybridUE.log"));
	FString FullLog;
	if (!FPaths::FileExists(GameLogFilePath) || !FFileHelper::LoadFileToString(FullLog, *GameLogFilePath))
	{
		return TEXT("No JakHybridUE.log found.");
	}
	TArray<FString> Lines;
	FullLog.ParseIntoArrayLines(Lines, false);
	const int32 StartIdx = FMath::Max(0, Lines.Num() - 45);
	FString Tail;
	for (int32 i = StartIdx; i < Lines.Num(); ++i)
	{
		Tail += Lines[i] + TEXT("\n");
	}
	if (Tail.Len() > 6000)
	{
		Tail = Tail.Right(6000);
	}
	// Redact local Windows user profile folder names before sending
	const FString UserProfile = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
	if (!UserProfile.IsEmpty())
	{
		Tail.ReplaceInline(*UserProfile, TEXT("C:\\Users\\<redacted>"), ESearchCase::IgnoreCase);
		FString UserProfileFwd = UserProfile;
		UserProfileFwd.ReplaceInline(TEXT("\\"), TEXT("/"));
		Tail.ReplaceInline(*UserProfileFwd, TEXT("C:/Users/<redacted>"), ESearchCase::IgnoreCase);
	}
	return Tail;
}

static void AppendMultipartText(TArray<uint8>& OutBytes, const FString& Boundary, const FString& Name, const FString& Value)
{
	const FString Header = FString::Printf(
		TEXT("--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n"),
		*Boundary, *Name, *Value);
	FTCHARToUTF8 Utf8(*Header);
	OutBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

static void AppendMultipartFile(TArray<uint8>& OutBytes, const FString& Boundary, const FString& FieldName, const FString& FileName, const FString& ContentType, const TArray<uint8>& FileBytes)
{
	const FString Header = FString::Printf(
		TEXT("--%s\r\nContent-Disposition: form-data; name=\"%s\"; filename=\"%s\"\r\nContent-Type: %s\r\n\r\n"),
		*Boundary, *FieldName, *FileName, *ContentType);
	FTCHARToUTF8 Utf8(*Header);
	OutBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	OutBytes.Append(FileBytes);
	const char* CrLf = "\r\n";
	OutBytes.Append(reinterpret_cast<const uint8*>(CrLf), 2);
}

void AJakBridgeHUD::SubmitLastBugReport(const JakBridgeFrameSlot* OptionalFrame)
{
	if (LastBugImgPath.IsEmpty() && OptionalFrame)
	{
		CaptureBugSnapshot(*OptionalFrame, true);
	}
	if (LastBugBody.IsEmpty())
	{
		BugToastText = TEXT("Press [F8] / [F12] first to capture a bug snapshot");
		BugToastUntilWall = FPlatformTime::Seconds() + 5.0;
		return;
	}

	const FString Labels = LastBugGameCli.IsEmpty()
		? TEXT("bug,triage-needed")
		: FString::Printf(TEXT("bug,triage-needed,%s"), *LastBugGameCli);
	const FString Url = FString::Printf(
		TEXT("https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/new?template=bug_report.md&title=%s&labels=%s&body=%s"),
		*FGenericPlatformHttp::UrlEncode(LastBugTitle),
		*FGenericPlatformHttp::UrlEncode(Labels),
		*FGenericPlatformHttp::UrlEncode(LastBugBody));

	FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);

	if (!LastBugImgPath.IsEmpty())
	{
		FString WinImgPath = LastBugImgPath;
		FPaths::MakePlatformFilename(WinImgPath);
		const FString ExplorerArgs = FString::Printf(TEXT("/select,\"%s\""), *WinImgPath);
		FPlatformProcess::CreateProc(TEXT("explorer.exe"), *ExplorerArgs, true, false, false, nullptr, 0, nullptr, nullptr);
	}

	BugToastText = TEXT("Opened GitHub Bug Form + BugReports folder (drag PNG to attach)");
	BugToastUntilWall = FPlatformTime::Seconds() + 8.0;
	UE_LOG(LogJakBridge, Log, TEXT("[BugSubmit] Opened GitHub bug form for %s"), *LastBugImgPath);
}

void AJakBridgeHUD::OpenBugReportModal(APlayerController* PC, UJakBridgeSubsystem* Bridge, const JakBridgeFrameSlot* OptionalFrame)
{
	if (bBugReportModalOpen)
	{
		return;
	}
	if (LastBugImgPath.IsEmpty() && OptionalFrame)
	{
		CaptureBugSnapshot(*OptionalFrame, true);
	}
	if (LastBugBody.IsEmpty())
	{
		BugToastText = TEXT("Press [F8] / [F12] first to capture a bug snapshot");
		BugToastUntilWall = FPlatformTime::Seconds() + 5.0;
		return;
	}

	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport)
	{
		SubmitLastBugReport(OptionalFrame);
		return;
	}

	bBugReportModalOpen = true;
	bBugReportSubmitting = false;
	if (Bridge)
	{
		Bridge->SetMenuPaused(true);
	}

	const bool bHasWebhook = !ResolveBugReportWebhookUrl().IsEmpty();
	const FLinearColor PanelBg(0.03f, 0.045f, 0.065f, 0.96f);
	const FLinearColor CardBg(0.06f, 0.085f, 0.12f, 1.0f);
	const FLinearColor Gold(0.91f, 0.725f, 0.28f, 1.0f);
	const FLinearColor Teal(0.28f, 0.80f, 0.76f, 1.0f);
	const FLinearColor Parchment(0.95f, 0.92f, 0.84f, 1.0f);
	const FSlateBrush* SolidBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	TWeakObjectPtr<AJakBridgeHUD> WeakThis(this);
	BugReportModalHost =
		SNew(SBorder)
		.BorderImage(SolidBrush)
		.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.65f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(640.0f)
			[
				SNew(SBorder)
				.BorderImage(SolidBrush)
				.BorderBackgroundColor(PanelBg)
				.Padding(FMargin(22.0f, 18.0f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("SEND IN-GAME BUG REPORT")))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 16))
						.ColorAndOpacity(Gold)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
					[
						SNew(STextBlock)
						.Text(FText::FromString(LastBugMetaSummary))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(Teal)
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("Your Discord Name (optional — remembered for future reports):")))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
						.ColorAndOpacity(Parchment)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
					[
						SAssignNew(BugAuthorEditBox, SEditableTextBox)
						.Text(FText::FromString(CachedReporterHandle))
						.HintText(FText::FromString(TEXT("@your_discord_handle")))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("What happened?")))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
						.ColorAndOpacity(Parchment)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
					[
						SNew(SBox)
						.HeightOverride(120.0f)
						[
							SAssignNew(BugDescEditBox, SMultiLineEditableTextBox)
							.HintText(FText::FromString(TEXT("Describe what broke, or how to reproduce it...")))
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
					[
						SAssignNew(BugModalStatusText, STextBlock)
						.Text(FText::FromString(bHasWebhook
							? TEXT("Sends screenshot + coords/GPU/version + sanitized log tail straight to #bug-reports & GitHub (no login required!).")
							: TEXT("Direct webhook not configured in this build — click OPEN GITHUB FORM to report in your browser.")))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(Parchment)
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
						[
							SNew(SButton)
							.IsEnabled_Lambda([WeakThis, bHasWebhook]() { return WeakThis.IsValid() && bHasWebhook && !WeakThis->bBugReportSubmitting; })
							.OnClicked_Lambda([WeakThis]()
							{
								if (AJakBridgeHUD* Self = WeakThis.Get())
								{
									Self->SubmitBugReportViaWebhook();
								}
								return FReply::Handled();
							})
							.ContentPadding(FMargin(14, 7))
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("SEND DIRECTLY (NO LOGIN)")))
								.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
								.ColorAndOpacity(Gold)
							]
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
						[
							SNew(SButton)
							.OnClicked_Lambda([WeakThis]()
							{
								if (AJakBridgeHUD* Self = WeakThis.Get())
								{
									if (Self->BugAuthorEditBox.IsValid())
									{
										Self->CachedReporterHandle = Self->BugAuthorEditBox->GetText().ToString().TrimStartAndEnd();
										Self->SaveRemasterSettings();
									}
									Self->SubmitLastBugReport(nullptr);
									UGameInstance* GI = Self->GetGameInstance();
									UJakBridgeSubsystem* Sub = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
									Self->CloseBugReportModal(Self->GetOwningPlayerController(), Sub);
								}
								return FReply::Handled();
							})
							.ContentPadding(FMargin(12, 7))
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("OPEN GITHUB FORM (BROWSER)")))
								.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
							]
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SButton)
							.OnClicked_Lambda([WeakThis]()
							{
								if (AJakBridgeHUD* Self = WeakThis.Get())
								{
									UGameInstance* GI = Self->GetGameInstance();
									UJakBridgeSubsystem* Sub = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
									Self->CloseBugReportModal(Self->GetOwningPlayerController(), Sub);
								}
								return FReply::Handled();
							})
							.ContentPadding(FMargin(12, 7))
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("CANCEL [ESC]")))
								.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
							]
						]
					]
				]
			]
		];

	Viewport->AddViewportWidgetContent(BugReportModalHost.ToSharedRef(), 80);

	if (PC)
	{
		PC->SetShowMouseCursor(true);
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		if (BugDescEditBox.IsValid())
		{
			Mode.SetWidgetToFocus(BugDescEditBox);
		}
		PC->SetInputMode(Mode);
	}
}

void AJakBridgeHUD::CloseBugReportModal(APlayerController* PC, UJakBridgeSubsystem* Bridge)
{
	if (BugReportModalHost.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			if (UGameViewportClient* Viewport = World->GetGameViewport())
			{
				Viewport->RemoveViewportWidgetContent(BugReportModalHost.ToSharedRef());
			}
		}
		BugReportModalHost.Reset();
	}
	BugAuthorEditBox.Reset();
	BugDescEditBox.Reset();
	BugModalStatusText.Reset();
	bBugReportModalOpen = false;
	bBugReportSubmitting = false;

	if (Bridge && !bMenuOpen && !bWarpGateMenuOpen)
	{
		Bridge->SetMenuPaused(false);
	}
	if (PC && !bMenuOpen)
	{
		PC->SetShowMouseCursor(false);
		FInputModeGameOnly Mode;
		PC->SetInputMode(Mode);
	}
}

void AJakBridgeHUD::SubmitBugReportViaWebhook()
{
	const FString WebhookUrl = ResolveBugReportWebhookUrl();
	if (WebhookUrl.IsEmpty())
	{
		if (BugModalStatusText.IsValid())
		{
			BugModalStatusText->SetText(FText::FromString(TEXT("Webhook missing — click OPEN GITHUB FORM instead.")));
		}
		return;
	}

	const FString Author = BugAuthorEditBox.IsValid()
		? BugAuthorEditBox->GetText().ToString().TrimStartAndEnd()
		: CachedReporterHandle;
	const FString Desc = BugDescEditBox.IsValid()
		? BugDescEditBox->GetText().ToString().TrimStartAndEnd()
		: FString();
	if (!Author.IsEmpty())
	{
		CachedReporterHandle = Author;
		SaveRemasterSettings();
	}

	const FString TesterDisplay = Author.IsEmpty() ? TEXT("anonymous-playtester") : Author;
	const FString DescDisplay = Desc.IsEmpty() ? TEXT("(no description entered)") : Desc;
	FString Content = FString::Printf(
		TEXT("What happened: %s\n- **Tester:** `%s`\n%s"),
		*DescDisplay,
		*TesterDisplay,
		*LastBugDiscordMarkdown);
	if (Content.Len() > 1950)
	{
		Content = Content.Left(1945) + TEXT("...");
	}

	TSharedRef<FJsonObject> PayloadObj = MakeShared<FJsonObject>();
	PayloadObj->SetStringField(TEXT("username"), TEXT("In-Game Bug Reporter"));
	PayloadObj->SetStringField(TEXT("content"), Content);
	FString PayloadJson;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> JsonWriter =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&PayloadJson);
	FJsonSerializer::Serialize(PayloadObj, JsonWriter);

	const FString Boundary = FString::Printf(TEXT("----JakBugBoundary%lld"), FDateTime::UtcNow().GetTicks());
	TArray<uint8> BodyBytes;
	AppendMultipartText(BodyBytes, Boundary, TEXT("payload_json"), PayloadJson);

	if (!LastBugImgPath.IsEmpty() && FPaths::FileExists(LastBugImgPath))
	{
		TArray<uint8> PngBytes;
		if (FFileHelper::LoadFileToArray(PngBytes, *LastBugImgPath) && PngBytes.Num() > 0)
		{
			AppendMultipartFile(BodyBytes, Boundary, TEXT("files[0]"), FPaths::GetCleanFilename(LastBugImgPath), TEXT("image/png"), PngBytes);
		}
	}

	const FString LogTail = BuildSanitizedLogTailUtf8();
	FTCHARToUTF8 LogUtf8(*LogTail);
	TArray<uint8> LogBytes;
	LogBytes.Append(reinterpret_cast<const uint8*>(LogUtf8.Get()), LogUtf8.Length());
	AppendMultipartFile(BodyBytes, Boundary, TEXT("files[1]"), TEXT("JakHybridUE_tail.log"), TEXT("text/plain; charset=utf-8"), LogBytes);

	const FString Footer = FString::Printf(TEXT("--%s--\r\n"), *Boundary);
	FTCHARToUTF8 FooterUtf8(*Footer);
	BodyBytes.Append(reinterpret_cast<const uint8*>(FooterUtf8.Get()), FooterUtf8.Length());

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	ActiveBugReportRequest = Req;
	Req->SetURL(WebhookUrl);
	Req->SetVerb(TEXT("POST"));
	Req->SetTimeout(20.0f);
	Req->SetHeader(TEXT("Content-Type"), FString::Printf(TEXT("multipart/form-data; boundary=%s"), *Boundary));
	Req->SetContent(BodyBytes);

	bBugReportSubmitting = true;
	if (BugModalStatusText.IsValid())
	{
		BugModalStatusText->SetText(FText::FromString(TEXT("Sending bug report...")));
	}

	TWeakObjectPtr<AJakBridgeHUD> WeakThis(this);
	Req->OnProcessRequestComplete().BindLambda(
		[WeakThis](FHttpRequestPtr /*Request*/, FHttpResponsePtr Response, bool bSucceeded)
		{
			AJakBridgeHUD* Self = WeakThis.Get();
			if (!Self)
			{
				return;
			}
			Self->ActiveBugReportRequest.Reset();
			Self->bBugReportSubmitting = false;

			const int32 Code = Response.IsValid() ? Response->GetResponseCode() : 0;
			if (bSucceeded && Code >= 200 && Code < 300)
			{
				UGameInstance* GI = Self->GetGameInstance();
				UJakBridgeSubsystem* Sub = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
				Self->CloseBugReportModal(Self->GetOwningPlayerController(), Sub);
				Self->BugToastText = TEXT("Bug report sent! Auto-logged to #bug-reports & GitHub.");
				Self->BugToastUntilWall = FPlatformTime::Seconds() + 8.0;
				UE_LOG(LogJakBridge, Log, TEXT("[BugSubmit] Webhook POST succeeded (HTTP %d)"), Code);
			}
			else
			{
				if (Self->BugModalStatusText.IsValid())
				{
					Self->BugModalStatusText->SetText(FText::FromString(
						FString::Printf(TEXT("Send failed (HTTP %d) — try OPEN GITHUB FORM (BROWSER) instead."), Code)));
				}
				UE_LOG(LogJakBridge, Warning, TEXT("[BugSubmit] Webhook POST failed (ok=%d code=%d)"), bSucceeded ? 1 : 0, Code);
			}
		});
	Req->ProcessRequest();
}

void AJakBridgeHUD::HandleMenuAction(APlayerController* PC, UJakBridgeSubsystem* Bridge, int32 StepDir, bool bFromConfirm)
{
	if (ActiveMenuTab == 0) // SETTINGS
	{
		switch (SelectedIndex)
		{
			case 0: // Resume Game
				if (bFromConfirm) SetMenuOpen(PC, Bridge, false);
				break;
			case 1: // Graphics Preset
			{
				const int32 N = UE_ARRAY_COUNT(kQualityLabels);
				QualityPresetIdx = (QualityPresetIdx + StepDir + N) % N;
				ApplyQualityPreset(PC, QualityPresetIdx);
				break;
			}
			case 2: // Resolution Scale (TSR)
			{
				const int32 N = UE_ARRAY_COUNT(kResScaleLabels);
				ResScaleIdx = (ResScaleIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 3: // Lumen GI Quality
			{
				const int32 N = UE_ARRAY_COUNT(kLumenLabels);
				LumenGiIdx = (LumenGiIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 4: // Lumen Reflections
			{
				const int32 N = UE_ARRAY_COUNT(kLumenLabels);
				LumenReflIdx = (LumenReflIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 5: // Shadow Quality
			{
				const int32 N = UE_ARRAY_COUNT(kShadowLabels);
				ShadowQualIdx = (ShadowQualIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 6: // 3D Grass & Foliage
			{
				const int32 N = UE_ARRAY_COUNT(kFoliageLabels);
				FoliageModeIdx = (FoliageModeIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 7: // Volumetric Clouds
				bVolumetricClouds = !bVolumetricClouds;
				ApplyRenderSettings(PC);
				break;
			case 8: // Brightness / Exposure
			{
				const int32 N = UE_ARRAY_COUNT(kExposureLabels);
				ExposureIdx = (ExposureIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 9: // Color Vibrance
			{
				const int32 N = UE_ARRAY_COUNT(kVibranceLabels);
				VibranceIdx = (VibranceIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 10: // Remaster Color Grade Preset
			{
				const int32 N = UE_ARRAY_COUNT(kVisualGradeLabels);
				VisualGradeIdx = (VisualGradeIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 11: // Bloom Intensity
			{
				const int32 N = UE_ARRAY_COUNT(kBloomLabels);
				BloomIdx = (BloomIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 12: // Frame Rate Limit
			{
				const int32 N = UE_ARRAY_COUNT(kMaxFpsLabels);
				MaxFpsIdx = (MaxFpsIdx + StepDir + N) % N;
				ApplyRenderSettings(PC);
				break;
			}
			case 13: // Jak Skin
			{
				const EJakGameId GId = Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1;
				const int32 GIdx = FMath::Clamp(static_cast<int32>(GId) - 1, 0, 3);
				const int32 N = FMath::Max(1, AJakBridgeWorldManager::GetCharacterSkinCount(GId));
				CharacterSkinIdx[GIdx] = (CharacterSkinIdx[GIdx] + StepDir + N) % N;
				bUseAuthenticChars = (CharacterSkinIdx[0] == AJakBridgeWorldManager::GetCharacterSkinCount(EJakGameId::Jak1) - 1);
				if (AJakBridgeWorldManager* WM = FindWorldManager())
				{
					WM->SetCharacterSkinForGame(GId, CharacterSkinIdx[GIdx]);
				}
				break;
			}
			case 14: // Daxter Skin
			{
				const EJakGameId GId = Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1;
				const int32 GIdx = FMath::Clamp(static_cast<int32>(GId) - 1, 0, 3);
				const int32 N = FMath::Max(1, AJakBridgeWorldManager::GetDaxterSkinCount(GId));
				DaxterSkinIdx[GIdx] = (DaxterSkinIdx[GIdx] + StepDir + N) % N;
				if (AJakBridgeWorldManager* WM = FindWorldManager())
				{
					WM->SetDaxterSkinForGame(GId, DaxterSkinIdx[GIdx]);
				}
				break;
			}
			case 15: // Jak 1 Zoomer Skin
			{
				const int32 N = FMath::Max(1, AJakBridgeWorldManager::GetZoomerSkinCount());
				ZoomerSkinIdx = (ZoomerSkinIdx + StepDir + N) % N;
				if (AJakBridgeWorldManager* WM = FindWorldManager())
				{
					WM->SetZoomerSkin(ZoomerSkinIdx);
				}
				break;
			}
			case 16: // Eye Textures
				bUseHighResEyes = !bUseHighResEyes;
				if (AJakBridgeWorldManager* WM = FindWorldManager())
				{
					WM->SetUseHighResEyes(bUseHighResEyes);
				}
				break;
			case 17: // HUD Visibility
			{
				const int32 N = UE_ARRAY_COUNT(kHudModeLabels);
				HudModeIdx = (HudModeIdx + StepDir + N) % N;
				bHideGameplayHud = (HudModeIdx == 3);
				bUseAuthenticOGHud = (HudModeIdx != 2);
				if (HudModeIdx != 3) SavedHudModeIdx = HudModeIdx;
				HudRevealTimer = 4.5f;
				HudCurrentAlpha = bHideGameplayHud ? 0.0f : 1.0f;
				break;
			}
			case 18: // OG Overlay Mode
			{
				const int32 N = UE_ARRAY_COUNT(kOgOverlayLabels);
				OgOverlayModeIdx = (OgOverlayModeIdx + StepDir + N) % N;
				if (Bridge)
				{
					Bridge->SetOverlayAlways(OgOverlayModeIdx == 1);
				}
				break;
			}
			case 19: // Time of Day
			{
				const int32 N = UE_ARRAY_COUNT(kTodHours);
				TimeOfDayPresetIdx = (TimeOfDayPresetIdx + StepDir + N) % N;
				if (Bridge)
				{
					const float Hr = kTodHours[TimeOfDayPresetIdx];
					Bridge->SendSetTimeOfDay(Hr >= 0.0f ? Hr : 0.0f, Hr >= 0.0f);
				}
				break;
			}
			case 20: // Camera FOV
			{
				const int32 N = UE_ARRAY_COUNT(kFovLabels);
				FovModeIdx = (FovModeIdx + StepDir + N) % N;
				if (Bridge)
				{
					Bridge->SetFovOffsetDeg(kFovOffsets[FovModeIdx]);
				}
				break;
			}
			case 21: // Open Original PS2 Menu
				if (bFromConfirm)
				{
					SetMenuOpen(PC, Bridge, false);
					if (Bridge) Bridge->PulseOpenGoalStart();
				}
				break;
			case 22: // Return to Trilogy Hub
				if (bFromConfirm)
				{
					SetMenuOpen(PC, Bridge, false);
					if (Bridge) Bridge->StopBridge();
					if (UWorld* W = GetWorld())
					{
						UGameplayStatics::OpenLevel(W, FName(TEXT("/Game/Maps/L_JakTrilogy_Launcher")));
					}
				}
				break;
			case 23: // Quit to Desktop
				if (bFromConfirm)
				{
					if (Bridge) Bridge->StopBridge();
					FGenericPlatformMisc::RequestExit(false);
				}
				break;
			default:
				break;
		}
		if (SelectedIndex >= 1 && SelectedIndex <= 20)
		{
			SaveRemasterSettings();
		}
	}
	else if (ActiveMenuTab == 1) // DEV OPTIONS
	{
		const int32 EffIdx = (!IsJak1Active() && SelectedIndex >= 1) ? (SelectedIndex + 1) : SelectedIndex;
		switch (EffIdx)
		{
			case 0: // Level Warp
			{
				const EJakGameId GId = Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1;
				const FContinueWarpPreset* Warps = kContinueWarps;
				int32 N = UE_ARRAY_COUNT(kContinueWarps);
				if (GId == EJakGameId::Jak2) { Warps = kContinueWarpsJak2; N = UE_ARRAY_COUNT(kContinueWarpsJak2); }
				else if (GId == EJakGameId::Jak3) { Warps = kContinueWarpsJak3; N = UE_ARRAY_COUNT(kContinueWarpsJak3); }
				else if (GId == EJakGameId::JakX) { Warps = kContinueWarpsJakX; N = UE_ARRAY_COUNT(kContinueWarpsJakX); }
				if (bFromConfirm)
				{
					if (Bridge)
					{
						Bridge->SendContinueWarp(Warps[FMath::Clamp(LevelWarpIdx, 0, N - 1)].ContinueName);
					}
					SetMenuOpen(PC, Bridge, false);
				}
				else
				{
					LevelWarpIdx = (LevelWarpIdx + StepDir + N) % N;
				}
				break;
			}
			case 1: // Sandover Quick Spot Warp
				if (bFromConfirm)
				{
					if (Bridge)
					{
						const FWarpPreset& W = kWarpPresets[WarpPresetIdx];
						Bridge->SendTeleportMeters(W.X, W.Y, W.Z);
					}
					SetMenuOpen(PC, Bridge, false);
				}
				else
				{
					const int32 N = UE_ARRAY_COUNT(kWarpPresets);
					WarpPresetIdx = (WarpPresetIdx + StepDir + N) % N;
				}
				break;
			case 2: // Refill Health + Give 100 Orbs
				if (bFromConfirm && Bridge)
				{
					Bridge->SendDevRefillAndOrbs();
				}
				break;
			case 3: // Dev Coords / Bug-Report Overlay (F9)
				bDevCoordsOverlay = !bDevCoordsOverlay;
				if (Bridge) Bridge->SetDevHudToggle(bDevCoordsOverlay);
				SaveRemasterSettings();
				break;
			case 4: // Dev Telemetry Bar (F3)
				bShowTelemetry = !bShowTelemetry;
				break;
			case 5: // OpenGOAL Debug Bones
				bDebugBones = !bDebugBones;
				if (PC)
				{
					PC->ConsoleCommand(bDebugBones ? TEXT("jak.DebugBones 1") : TEXT("jak.DebugBones 0"));
				}
				break;
			case 6: // UE5 Perf Overlay
			{
				const int32 N = UE_ARRAY_COUNT(kPerfLabels);
				PerfOverlayIdx = (PerfOverlayIdx + StepDir + N) % N;
				ApplyPerfOverlay(PC, PerfOverlayIdx);
				break;
			}
			case 7: // Lumen GI & Reflections
				bLumenEnabled = !bLumenEnabled;
				ApplyLumenEnabled(PC, bLumenEnabled);
				break;
			case 8: // Capture Bug Snapshot (F8)
				if (bFromConfirm && Bridge && Bridge->HasValidFrame())
				{
					CaptureBugSnapshot(Bridge->GetCurrentFrame(), true);
				}
				break;
			case 9: // Send Bug Report (F7)
				if (bFromConfirm && Bridge && Bridge->HasValidFrame())
				{
					SetMenuOpen(PC, Bridge, false);
					OpenBugReportModal(PC, Bridge, &Bridge->GetCurrentFrame());
				}
				break;
			case 10: // Restart OpenGOAL Bridge
				if (bFromConfirm && Bridge)
				{
					Bridge->RestartBridge();
					SetMenuOpen(PC, Bridge, false);
				}
				break;
			case 11: // Drive Boat (Zoomer Physics) [B]
				if (Bridge && Bridge->GetActiveGameId() == EJakGameId::Jak1)
				{
					Bridge->SendBoatZoomerMode(-1);
				}
				break;
			case 12: // Dark Jak Surge [Z]
				if (Bridge && Bridge->HasValidFrame())
				{
					const bool bDarkOn = (Bridge->GetCurrentFrame().world.active_trilogy_flags & JAK_TRILOGY_FLAG_DARK_SURGE) != 0;
					Bridge->SendTrilogyPower(bDarkOn ? TEXT("dark:0") : TEXT("dark:1"));
				}
				break;
			case 13: // Light Jak Glide [G / Hold Space]
				if (Bridge && Bridge->HasValidFrame())
				{
					const bool bGlideOn = (Bridge->GetCurrentFrame().world.active_trilogy_flags & JAK_TRILOGY_FLAG_LIGHT_GLIDE) != 0;
					Bridge->SendTrilogyPower(bGlideOn ? TEXT("glide:0") : TEXT("glide:1"));
				}
				break;
			case 14: // Light Jak Flash Freeze [X]
				if (Bridge && Bridge->HasValidFrame())
				{
					const bool bFreezeOn = (Bridge->GetCurrentFrame().world.active_trilogy_flags & JAK_TRILOGY_FLAG_LIGHT_FREEZE) != 0;
					Bridge->SendTrilogyPower(bFreezeOn ? TEXT("freeze:0") : TEXT("freeze:1"));
				}
				break;
			case 15: // Trilogy Chapter Jump
			{
				const int32 N = UE_ARRAY_COUNT(kTrilogyJumpLabels);
				if (bFromConfirm)
				{
					const EJakGameId Target = static_cast<EJakGameId>(FMath::Clamp(TrilogyJumpGameIdx, 0, N - 1) + 1);
					SetMenuOpen(PC, Bridge, false);
					if (Bridge)
					{
						Bridge->TransitionToTrilogyChapter(GetWorld(), Target, false);
					}
				}
				else
				{
					TrilogyJumpGameIdx = (TrilogyJumpGameIdx + StepDir + N) % N;
				}
				break;
			}
			default:
				break;
		}
	}
	else // TAB 2: PROGRESS & SAVES
	{
		if (!bFromConfirm)
		{
			return;
		}
		if (SelectedIndex == 0)
		{
			SetMenuOpen(PC, Bridge, false);
			if (Bridge)
			{
				Bridge->PulseOpenGoalStart();
			}
		}
		else if (SelectedIndex == 1)
		{
			SetMenuOpen(PC, Bridge, false);
		}
	}
}

void AJakBridgeHUD::DrawAuthenticOGHud(const JakBridgeFrameSlot& Frame, float CanvasW, float CanvasH, float HudAlpha)
{
	if (HudAlpha <= 0.01f)
	{
		return;
	}
	const float TopPad = 22.0f;
	const float Hx = 28.0f;
	const float Hy = TopPad;

	// Top-Left: Authentic 3-Leaf Radial Health Emblem (OpenGOAL hud-classes.gc relative coordinates)
	// Petal 0 = hud-health01 (left-top, HP >= 1), Petal 1 = hud-health03 (bottom, HP >= 2), Petal 2 = hud-health02 (right-top, HP >= 3)
	const float HP = FMath::Max(0.0f, Frame.world.health);
	const bool bLowHP = (HP > 0.01f && HP <= 1.05f);
	const float Pulse = bLowHP ? (0.55f + 0.45f * FMath::Sin(static_cast<float>(FPlatformTime::Seconds() * 8.0))) : 1.0f;
	const float PetalSz = 74.0f;
	const FVector2D PetalPos[3] = {
		FVector2D(Hx, Hy),
		FVector2D(Hx + 0.16f * PetalSz, Hy + 0.36f * PetalSz),
		FVector2D(Hx + 0.64f * PetalSz, Hy)
	};
	UTexture2D* PetalTex[3] = { HudTexHealth[0].Get(), HudTexHealth[2].Get(), HudTexHealth[1].Get() };

	for (int32 i = 0; i < 3; ++i)
	{
		if (!PetalTex[i]) continue;
		const bool bLit = (HP >= static_cast<float>(i) + 0.5f);
		const FLinearColor SliceTint = bLit
			? (bLowHP && i == 0 ? FLinearColor(1.0f * Pulse, 0.38f, 0.28f, 0.98f * HudAlpha) : FLinearColor(1.0f, 1.0f, 1.0f, 0.98f * HudAlpha))
			: FLinearColor(0.28f, 0.32f, 0.28f, 0.32f * HudAlpha);
		DrawTexture(PetalTex[i], PetalPos[i].X, PetalPos[i].Y, PetalSz, PetalSz, 0.f, 0.f, 1.f, 1.f, SliceTint);
	}

	// Bottom-Right (above hint strip): Authentic Eco Meter Dial (shown only when Eco is active)
	const bool bHasEco = (Frame.world.eco_type != JAK_ECO_NONE && Frame.world.eco_level > 0.01f);
	if (bHasEco)
	{
		FLinearColor MeterCol(0.22f, 1.0f, 0.44f, 0.98f * HudAlpha);
		const TCHAR* EcoTag = TEXT("GREEN ECO");
		switch (Frame.world.eco_type)
		{
			case JAK_ECO_YELLOW: MeterCol = FLinearColor(1.0f, 0.86f, 0.14f, 0.98f * HudAlpha); EcoTag = TEXT("YELLOW ECO"); break;
			case JAK_ECO_RED:    MeterCol = FLinearColor(1.0f, 0.28f, 0.14f, 0.98f * HudAlpha); EcoTag = TEXT("RED ECO"); break;
			case JAK_ECO_BLUE:   MeterCol = FLinearColor(0.20f, 0.72f, 1.0f, 0.98f * HudAlpha); EcoTag = TEXT("BLUE ECO"); break;
			case JAK_ECO_DARK:   MeterCol = FLinearColor(0.72f, 0.22f, 1.0f, 0.98f * HudAlpha); EcoTag = TEXT("DARK ECO"); break;
			default: break;
		}
		const float EcoSz = 104.0f;
		const float Ex = CanvasW - EcoSz - 32.0f;
		const float Ey = CanvasH - EcoSz - 64.0f;
		if (HudTexEcoMeter)
		{
			DrawTexture(HudTexEcoMeter, Ex, Ey, EcoSz, EcoSz, 0.f, 0.f, 1.f, 1.f, FLinearColor(1.f, 1.f, 1.f, HudAlpha));
		}
		DrawRect(FLinearColor(0.04f, 0.06f, 0.08f, 0.82f * HudAlpha), Ex + 6.0f, Ey + EcoSz + 4.0f, EcoSz - 12.0f, 8.0f);
		DrawRect(MeterCol, Ex + 6.0f, Ey + EcoSz + 4.0f, (EcoSz - 12.0f) * FMath::Clamp(Frame.world.eco_level, 0.f, 1.f), 8.0f);
		DrawText(EcoTag, MeterCol, Ex + 12.0f, Ey - 16.0f, GEngine->GetSmallFont(), 0.85f);
	}

	// Top-Right: Authentic Power Cell (+ spinning orbit), Carved Bronze Precursor Orb, and Scout Fly counters
	const float IconSz = 44.0f;
	const float SpinDeg = FMath::Fmod(static_cast<float>(FPlatformTime::Seconds()) * 90.0f, 360.0f);
	const float RightEdge = CanvasW - 28.0f;
	const float PanelW = 344.0f;
	const float PanelX = RightEdge - PanelW;
	const float CellX = PanelX + 12.0f;
	const float OrbX  = PanelX + 124.0f;
	const float FlyX  = PanelX + 242.0f;
	const FLinearColor GoldNum(1.0f, 0.85f, 0.28f, HudAlpha);
	const FLinearColor ShadowCol(0.02f, 0.02f, 0.03f, 0.88f * HudAlpha);

	auto DrawShadowedText = [&](const FString& Txt, const FLinearColor& Col, float X, float Y, UFont* Font, float Scale)
	{
		DrawText(Txt, ShadowCol, X + 2.0f, Y + 2.0f, Font, Scale);
		DrawText(Txt, Col, X, Y, Font, Scale);
	};

	if (HudTexPowerCell)
	{
		DrawTexture(HudTexPowerCell, CellX, Hy + 2.0f, IconSz, IconSz, 0.f, 0.f, 1.f, 1.f, FLinearColor(1.0f, 0.90f, 0.55f, HudAlpha));
	}
	if (HudTexPowerCellOrbit)
	{
		DrawTexture(HudTexPowerCellOrbit, CellX, Hy + 2.0f, IconSz, IconSz, 0.f, 0.f, 1.f, 1.f,
			FLinearColor(0.95f, 0.95f, 1.0f, 0.90f * HudAlpha), BLEND_Translucent, 1.0f, false, SpinDeg, FVector2D(0.5f, 0.5f));
	}
	DrawShadowedText(FString::Printf(TEXT("%u"), Frame.world.power_cells), GoldNum, CellX + IconSz + 4.0f, Hy + 11.0f, GEngine->GetLargeFont(), 1.30f);

	if (HudTexOrbIcon)
	{
		if (HudTexEgg)
		{
			DrawTexture(HudTexEgg, OrbX - 3.0f, Hy - 1.0f, IconSz + 6.0f, IconSz + 6.0f, 0.f, 0.f, 1.f, 1.f,
				FLinearColor(1.0f, 0.65f, 0.22f, 0.55f * HudAlpha));
		}
		DrawTexture(HudTexOrbIcon, OrbX, Hy + 2.0f, IconSz, IconSz, 0.f, 0.f, 1.f, 1.f, FLinearColor(1.f, 1.f, 1.f, HudAlpha));
	}
	else if (HudTexEgg)
	{
		DrawTexture(HudTexEgg, OrbX, Hy + 2.0f, IconSz - 2.0f, IconSz - 2.0f, 0.f, 0.f, 1.f, 1.f, FLinearColor(0.96f, 0.54f, 0.20f, HudAlpha));
	}
	DrawShadowedText(FString::Printf(TEXT("%u"), Frame.world.precursor_orbs), GoldNum, OrbX + IconSz + 2.0f, Hy + 11.0f, GEngine->GetLargeFont(), 1.30f);

	if (HudTexBuzzer)
	{
		DrawTexture(HudTexBuzzer, FlyX, Hy + 2.0f, IconSz - 2.0f, IconSz - 2.0f, 0.f, 0.f, 1.f, 1.f, FLinearColor(1.f, 1.f, 1.f, HudAlpha));
	}
	DrawShadowedText(FString::Printf(TEXT("%u"), Frame.world.scout_flies), GoldNum, FlyX + IconSz + 2.0f, Hy + 11.0f, GEngine->GetLargeFont(), 1.30f);

	const FString ZoneName = (Frame.world.active_level_count > 0)
		? FriendlyLevelName(Frame.world.active_levels[0])
		: TEXT("Sandover Village");
	const int32 HourInt = FMath::FloorToInt(Frame.world.time_of_day);
	const int32 MinInt = FMath::FloorToInt((Frame.world.time_of_day - HourInt) * 60.0f);
	DrawShadowedText(FString::Printf(TEXT("%s   |   %02d:%02d"), *ZoneName.ToUpper(), HourInt % 24, MinInt % 60),
		FLinearColor(kColParchment.R, kColParchment.G, kColParchment.B, HudAlpha), CellX, Hy + 50.0f, GEngine->GetSmallFont(), 0.96f);
}

void AJakBridgeHUD::DrawInGameHUD(
	const JakBridgeFrameSlot& Frame,
	UJakBridgeSubsystem* Bridge,
	float UEFps,
	const FString& CtrlName,
	bool bForceRevealHud)
{
	const float CanvasW = Canvas->ClipX;
	const float CanvasH = Canvas->ClipY;
	const double NowWall = FPlatformTime::Seconds();
	const float WallDt = FMath::Clamp(static_cast<float>(NowWall - LastHudWallTime), 0.0f, 0.25f);
	LastHudWallTime = NowWall;

	// Track counter changes to auto-reveal dynamic HUD for 4.5s on collect/damage/spend/eco pickup
	if (!bHasTrackedHudState)
	{
		bHasTrackedHudState = true;
		PrevTrackedCells = Frame.world.power_cells;
		PrevTrackedOrbs = Frame.world.precursor_orbs;
		PrevTrackedFlies = Frame.world.scout_flies;
		PrevTrackedHealth = Frame.world.health;
		PrevTrackedEcoType = Frame.world.eco_type;
		PrevTrackedEcoLevel = Frame.world.eco_level;
		HudRevealTimer = 4.5f;
	}
	else
	{
		if (Frame.world.power_cells != PrevTrackedCells ||
			Frame.world.precursor_orbs != PrevTrackedOrbs ||
			Frame.world.scout_flies != PrevTrackedFlies ||
			FMath::Abs(Frame.world.health - PrevTrackedHealth) > 0.05f ||
			Frame.world.eco_type != PrevTrackedEcoType ||
			(Frame.world.eco_level > PrevTrackedEcoLevel + 0.05f))
		{
			HudRevealTimer = 4.5f;
		}
		PrevTrackedCells = Frame.world.power_cells;
		PrevTrackedOrbs = Frame.world.precursor_orbs;
		PrevTrackedFlies = Frame.world.scout_flies;
		PrevTrackedHealth = Frame.world.health;
		PrevTrackedEcoType = Frame.world.eco_type;
		PrevTrackedEcoLevel = Frame.world.eco_level;
	}

	if (bForceRevealHud)
	{
		HudRevealTimer = 4.5f;
	}

	const bool bInCutscene = (Frame.camera.is_cutscene != 0);
	if (bInCutscene)
	{
		const float BarH = FMath::Max(44.0f, CanvasH * 0.08f);
		DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.94f), 0.0f, 0.0f, CanvasW, BarH);
		DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.94f), 0.0f, CanvasH - BarH, CanvasW, BarH);

		const float SkipW = 470.0f;
		const float SkipX = (CanvasW - SkipW) * 0.5f;
		const float SkipY = CanvasH - BarH + (BarH - 28.0f) * 0.5f;
		DrawRect(FLinearColor(0.07f, 0.09f, 0.14f, 0.85f), SkipX, SkipY, SkipW, 28.0f);
		DrawText(TEXT("[ TRIANGLE / OPTIONS / SPACE / BACKSPACE ]  Skip Cutscene"),
			kColGold, SkipX + 18.0f, SkipY + 6.0f, GEngine->GetSmallFont(), 0.95f);
	}
	else if (!bMenuOpen && !bHideGameplayHud && HudModeIdx != 3)
	{
		// Contextual prompt when standing next to Fisherman's Boat (Jak 1)
		bPlayerNearFishermansBoat = false;
		if (Bridge && Bridge->GetActiveGameId() == EJakGameId::Jak1 &&
			(Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) == 0)
		{
			const FVector JakUE = FJakCoordMath::GoalPosToUE(Frame.world.jak_pos);
			const uint32 ActCnt = FMath::Min(Frame.actor_count, JAK_BRIDGE_MAX_ACTORS);
			for (uint32 ai = 0; ai < ActCnt; ++ai)
			{
				const JakBridgeActor& A = Frame.actors[ai];
				if ((A.flags & JAK_ACTOR_WORLD_BONES) == 0 || A.bone_count <= 3) continue;
				if (FCStringAnsi::Stristr(A.model_name, "fishermans-boat") == nullptr) continue;
				const uint32 RootPoolIdx = static_cast<uint32>(A.bone_offset) + 3u;
				if (RootPoolIdx >= Frame.bone_pool_used) continue;
				const FVector BoatUE = FJakCoordMath::GoalPosToUE(Frame.bone_pool[RootPoolIdx].m[3]);
				if (FVector::Dist2D(JakUE, BoatUE) < 550.0f)
				{
					bPlayerNearFishermansBoat = true;
					const float PwBoat = 490.0f;
					const float PxBoat = (CanvasW - PwBoat) * 0.5f;
					const float PyBoat = CanvasH - 156.0f;
					DrawRect(kColObsidianDeep, PxBoat, PyBoat, PwBoat, 34.0f);
					DrawRect(kColGold, PxBoat, PyBoat, 4.0f, 34.0f);
					DrawText(TEXT("[ E / CIRCLE / B ]  Drive Fisherman's Boat (Zoomer Physics)"),
						kColParchment, PxBoat + 18.0f, PyBoat + 9.0f, GEngine->GetMediumFont(), 0.95f);
					break;
				}
			}
		}
	}
	else
	{
		bPlayerNearFishermansBoat = false;
	}

	const bool bWantVisible = !bInCutscene && !bHideGameplayHud && (
		HudModeIdx == 1 ||
		HudModeIdx == 2 ||
		(HudModeIdx == 0 && (HudRevealTimer > 0.0f || bMenuOpen || (Frame.world.health > 0.01f && Frame.world.health <= 1.05f))));
	if (HudRevealTimer > 0.0f && !bMenuOpen)
	{
		HudRevealTimer = FMath::Max(0.0f, HudRevealTimer - WallDt);
	}
	const float TargetAlpha = bWantVisible ? 1.0f : 0.0f;
	const float InterpRate = (TargetAlpha > HudCurrentAlpha) ? 5.0f : 2.5f;
	HudCurrentAlpha = FMath::FInterpTo(HudCurrentAlpha, TargetAlpha, WallDt, InterpRate);
	if (AutoVerifyPhase12Mode > 0 && Phase12Tick >= 91 && bHideGameplayHud)
	{
		HudCurrentAlpha = 0.0f;
	}

	const EJakGameId ActiveGidForHud = Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1;
	const bool bPureOgJakXHud = (ActiveGidForHud == EJakGameId::JakX && OgOverlayModeIdx != 2);

	if (HudCurrentAlpha > 0.01f && !bPureOgJakXHud)
	{
		const EJakGameId GameId = ActiveGidForHud;
		if (GameId != EJakGameId::Jak1)
		{
			DrawTrilogyHud(Frame, GameId, CanvasW, CanvasH, HudCurrentAlpha);
		}
		else if (HudModeIdx != 2 && (HudTexHealth[0] || HudTexPowerCell || HudTexEgg))
		{
			DrawAuthenticOGHud(Frame, CanvasW, CanvasH, HudCurrentAlpha);
		}
		else
		{
			const float A = HudCurrentAlpha;
			const float Hx = 24.0f;
			const float Hy = 22.0f;
			const bool bHasEco = (Frame.world.eco_type != JAK_ECO_NONE && Frame.world.eco_level > 0.01f);
			const float Hw = 246.0f;
			const float Hh = bHasEco ? 82.0f : 56.0f;

			DrawRect(FLinearColor(kColObsidian.R, kColObsidian.G, kColObsidian.B, kColObsidian.A * A), Hx, Hy, Hw, Hh);
			DrawRect(FLinearColor(kColGold.R, kColGold.G, kColGold.B, A), Hx, Hy, 4.0f, Hh);

			const int32 MaxHP = FMath::Clamp(FMath::RoundToInt(Frame.world.health_max > 0.5f ? Frame.world.health_max : 3.0f), 1, 4);
			const float HP = FMath::Max(0.0f, Frame.world.health);
			const bool bLowHP = (HP <= 1.01f);
			const float Pulse = bLowHP ? (0.55f + 0.45f * FMath::Sin(static_cast<float>(FPlatformTime::Seconds() * 8.0))) : 1.0f;

			DrawText(TEXT("ECO HEALTH"), FLinearColor(kColMuted.R, kColMuted.G, kColMuted.B, A), Hx + 14.0f, Hy + 7.0f, GEngine->GetSmallFont(), 0.9f);
			for (int32 p = 0; p < MaxHP; ++p)
			{
				const float Px = Hx + 14.0f + p * 42.0f;
				const float Py = Hy + 25.0f;
				const bool bLit = (HP >= static_cast<float>(p) + 0.5f);
				FLinearColor PetalCol = bLit
					? (bLowHP ? FLinearColor(0.95f * Pulse, 0.18f, 0.14f, A) : FLinearColor(kColGreenEco.R, kColGreenEco.G, kColGreenEco.B, A))
					: FLinearColor(0.14f, 0.18f, 0.22f, 0.85f * A);
				DrawRect(FLinearColor(0.91f, 0.725f, 0.28f, (bLit ? 0.85f : 0.25f) * A), Px - 1.5f, Py - 1.5f, 35.0f, 21.0f);
				DrawRect(PetalCol, Px, Py, 32.0f, 18.0f);
			}
			DrawText(FString::Printf(TEXT("%.0f / %d"), HP, MaxHP),
				bLowHP ? FLinearColor(1.0f, 0.42f, 0.35f, A) : FLinearColor(kColParchment.R, kColParchment.G, kColParchment.B, A),
				Hx + 14.0f + MaxHP * 42.0f + 8.0f, Hy + 25.0f, GEngine->GetMediumFont(), 0.95f);

			if (bHasEco)
			{
				FLinearColor EcoCol(kColGreenEco.R, kColGreenEco.G, kColGreenEco.B, A);
				const TCHAR* EcoLabel = TEXT("GREEN ECO");
				switch (Frame.world.eco_type)
				{
					case JAK_ECO_YELLOW: EcoCol = FLinearColor(1.0f, 0.84f, 0.12f, A); EcoLabel = TEXT("YELLOW ECO"); break;
					case JAK_ECO_RED:    EcoCol = FLinearColor(0.98f, 0.26f, 0.14f, A); EcoLabel = TEXT("RED ECO"); break;
					case JAK_ECO_BLUE:   EcoCol = FLinearColor(0.20f, 0.68f, 1.0f, A); EcoLabel = TEXT("BLUE ECO"); break;
					case JAK_ECO_DARK:   EcoCol = FLinearColor(0.68f, 0.20f, 0.95f, A); EcoLabel = TEXT("DARK ECO"); break;
					default: break;
				}
				DrawText(FString::Printf(TEXT("%s  %.0f%%"), EcoLabel, Frame.world.eco_level * 100.0f),
					EcoCol, Hx + 14.0f, Hy + 52.0f, GEngine->GetSmallFont(), 0.88f);
				DrawRect(FLinearColor(0.10f, 0.13f, 0.18f, 0.95f * A), Hx + 14.0f, Hy + 68.0f, Hw - 28.0f, 7.0f);
				DrawRect(EcoCol, Hx + 14.0f, Hy + 68.0f, (Hw - 28.0f) * FMath::Clamp(Frame.world.eco_level, 0.0f, 1.0f), 7.0f);
			}

			const float RxW = 336.0f;
			const float RxH = 74.0f;
			const float Rx = CanvasW - RxW - 24.0f;
			const float Ry = Hy;
			DrawRect(FLinearColor(kColObsidian.R, kColObsidian.G, kColObsidian.B, kColObsidian.A * A), Rx, Ry, RxW, RxH);
			DrawRect(FLinearColor(kColTeal.R, kColTeal.G, kColTeal.B, A), Rx + RxW - 4.0f, Ry, 4.0f, RxH);

			DrawText(FString::Printf(TEXT("CELLS %u"), Frame.world.power_cells),
				FLinearColor(kColGold.R, kColGold.G, kColGold.B, A), Rx + 16.0f, Ry + 10.0f, GEngine->GetMediumFont(), 1.05f);
			DrawText(FString::Printf(TEXT("ORBS %u"), Frame.world.precursor_orbs),
				FLinearColor(kColTeal.R, kColTeal.G, kColTeal.B, A), Rx + 124.0f, Ry + 10.0f, GEngine->GetMediumFont(), 1.05f);
			DrawText(FString::Printf(TEXT("FLIES %u"), Frame.world.scout_flies),
				FLinearColor(kColGreenEco.R, kColGreenEco.G, kColGreenEco.B, A), Rx + 230.0f, Ry + 10.0f, GEngine->GetMediumFont(), 1.05f);

			const FString ZoneName = (Frame.world.active_level_count > 0)
				? FriendlyLevelName(Frame.world.active_levels[0])
				: TEXT("Sandover Village");
			const int32 HourInt = FMath::FloorToInt(Frame.world.time_of_day);
			const int32 MinInt = FMath::FloorToInt((Frame.world.time_of_day - HourInt) * 60.0f);
			DrawText(FString::Printf(TEXT("%s   |   %02d:%02d"), *ZoneName.ToUpper(), HourInt % 24, MinInt % 60),
				FLinearColor(kColParchment.R, kColParchment.G, kColParchment.B, A), Rx + 16.0f, Ry + 44.0f, GEngine->GetSmallFont(), 0.98f);
		}
	}

	if (Frame.world.subtitle_text[0] != '\0' && !(bOverlayActive && OgOverlayModeIdx != 2))
	{
		const FString SubStr = UTF8_TO_TCHAR(Frame.world.subtitle_text);
		const float SubW = FMath::Min(CanvasW * 0.68f, 920.0f);
		const float SubX = (CanvasW - SubW) * 0.5f;
		const float SubY = CanvasH - (bInCutscene ? (CanvasH * 0.08f + 64.0f) : 108.0f);
		DrawRect(kColObsidianDeep, SubX, SubY, SubW, 44.0f);
		DrawText(SubStr, kColParchment, SubX + 20.0f, SubY + 12.0f, GEngine->GetMediumFont(), 1.0f);
	}

	if (!bInCutscene && !bHideGameplayHud && HudModeIdx != 3)
	{
		const bool bDevMode = (Bridge && Bridge->IsDevModeEnabled());
		if (!bPureOgJakXHud || bDevMode)
		{
			const FString CtrlTag = (Frame.world.sdl_connected != 0) ? UTF8_TO_TCHAR(Frame.world.controller_name) : TEXT("Keyboard/Mouse");
			const FString Prompt = bDevMode
				? FString::Printf(TEXT("DEV MODE  |  F8 / L3+R3: Bug Snap  |  [ESC] PS2 Menu  |  [F1 / TAB] Settings  |  %s"), *CtrlTag)
				: FString::Printf(TEXT("[H / L2] HUD  |  [ESC] PS2 Menu  |  [F1 / TAB] Settings  |  [F9] Dev  |  %s"), *CtrlTag);
			const float Pw = bDevMode ? 760.0f : 720.0f;
			DrawRect(kColObsidian, CanvasW - Pw - 24.0f, CanvasH - 46.0f, Pw, 28.0f);
			DrawText(Prompt, bDevMode ? kColGold : kColMuted, CanvasW - Pw - 12.0f, CanvasH - 40.0f, GEngine->GetSmallFont(), 0.88f);
		}
	}

	if (bDevCoordsOverlay)
	{
		const FString Primary = (Frame.world.active_level_count > 0)
			? FString(UTF8_TO_TCHAR(Frame.world.active_levels[0]))
			: TEXT("village1");
		const int32 HInt = FMath::FloorToInt(Frame.world.time_of_day) % 24;
		const int32 MInt = FMath::FloorToInt((Frame.world.time_of_day - FMath::FloorToFloat(Frame.world.time_of_day)) * 60.0f) % 60;
		FVector CamLoc = FVector::ZeroVector;
		FRotator CamRot = FRotator::ZeroRotator;
		float CamFov = 64.0f;
		FJakCoordMath::GoalCameraToUE(Frame.camera, CamLoc, CamRot, CamFov);
		const FString CoordsBar = FString::Printf(
			TEXT("DEV [F9]  |  LVL: %s  |  JAK(m): %.1f, %.1f, %.1f  |  CAM(m): %.1f, %.1f, %.1f  |  YAW: %.0f  |  ToD: %02d:%02d  |  [F8] Bug Snap"),
			*Primary,
			Frame.world.jak_pos[0] / 4096.0f, Frame.world.jak_pos[1] / 4096.0f, Frame.world.jak_pos[2] / 4096.0f,
			Frame.camera.pos[0] / 4096.0f, Frame.camera.pos[1] / 4096.0f, Frame.camera.pos[2] / 4096.0f,
			CamRot.Yaw, HInt, MInt);
		const float Bw = FMath::Min(CanvasW - 60.0f, 1080.0f);
		const float Bx = (CanvasW - Bw) * 0.5f;
		DrawRect(kColObsidianDeep, Bx, 12.0f, Bw, 28.0f);
		DrawRect(kColGold, Bx, 12.0f, Bw, 2.0f);
		DrawText(CoordsBar, kColParchment, Bx + 14.0f, 18.0f, GEngine->GetSmallFont(), 0.90f);
	}

	if (FPlatformTime::Seconds() < BugToastUntilWall && !BugToastText.IsEmpty())
	{
		const float Tw = FMath::Min(CanvasW - 80.0f, 760.0f);
		DrawRect(kColObsidianDeep, (CanvasW - Tw) * 0.5f, 48.0f, Tw, 30.0f);
		DrawText(BugToastText, kColGold, (CanvasW - Tw) * 0.5f + 16.0f, 55.0f, GEngine->GetSmallFont(), 0.95f);
	}

	if (bShowTelemetry)
	{
		FString LevelsStr;
		for (uint8 i = 0; i < Frame.world.active_level_count; ++i)
		{
			if (!LevelsStr.IsEmpty()) LevelsStr += TEXT(", ");
			LevelsStr += UTF8_TO_TCHAR(Frame.world.active_levels[i]);
		}
		const FString Telemetry = FString::Printf(
			TEXT("DEV [F3]: UE5 %.1f FPS  |  OpenGOAL %.2f Hz (seq=%llu)  |  [%s]  |  Actors %u (%u bones)  |  Pos=(%.1f, %.1f, %.1f)m  |  %s"),
			UEFps,
			Bridge->GetOpenGoalHz(),
			static_cast<unsigned long long>(Frame.frame_seq),
			*LevelsStr,
			Frame.actor_count,
			Frame.bone_pool_used,
			Frame.world.jak_pos[0] / 4096.0f, Frame.world.jak_pos[1] / 4096.0f, Frame.world.jak_pos[2] / 4096.0f,
			*CtrlName);
		const float Tw = FMath::Max(760.0f, CanvasW - 580.0f);
		DrawRect(kColObsidian, 290.0f, 16.0f, Tw, 28.0f);
		DrawText(Telemetry, kColTeal, 302.0f, 22.0f, GEngine->GetSmallFont(), 0.88f);
	}
}

void AJakBridgeHUD::DrawProgressRingMenu(const JakBridgeFrameSlot& Frame)
{
	const float CanvasW = Canvas->ClipX;
	const float CanvasH = Canvas->ClipY;
	const int32 Screen = Frame.world.progress_screen;
	const int32 OptIdx = Frame.world.progress_option_idx;
	const int32 LvlIdx = FMath::Clamp(Frame.world.progress_level_idx, 0, 15);

	DrawRect(FLinearColor(0.01f, 0.02f, 0.04f, 0.42f), 0.0f, 0.0f, CanvasW, CanvasH);

	const float BarW = 760.0f;
	const float BarX = (CanvasW - BarW) * 0.5f;
	const float BarY = 86.0f;
	DrawRect(kColObsidianDeep, BarX, BarY, BarW, 74.0f);
	DrawRect(kColGold, BarX, BarY, BarW, 3.0f);

	int32 ActiveTab = 0;
	if (Screen == 1) ActiveTab = 1;
	else if (Screen == 2) ActiveTab = 2;
	else if (Screen >= 3) ActiveTab = 3;

	const EJakGameId RingGameId = (GetGameInstance() && GetGameInstance()->GetSubsystem<UJakBridgeSubsystem>())
		? GetGameInstance()->GetSubsystem<UJakBridgeSubsystem>()->GetActiveGameId()
		: EJakGameId::Jak1;
	const TCHAR* Tabs[4] = {
		(RingGameId == EJakGameId::Jak1) ? TEXT("POWER CELLS") : TEXT("MISSIONS / MAP"),
		TEXT("PRECURSOR ORBS"),
		(RingGameId == EJakGameId::Jak1) ? TEXT("SCOUT FLIES") : ((RingGameId == EJakGameId::Jak2) ? TEXT("SKULL GEMS") : TEXT("ECO POWERS")),
		TEXT("OPTIONS / SAVE")
	};
	const float TabW = (BarW - 24.0f) / 4.0f;
	for (int32 t = 0; t < 4; ++t)
	{
		const float Tx = BarX + 12.0f + t * TabW;
		const bool bAct = (t == ActiveTab);
		if (bAct)
		{
			DrawRect(FLinearColor(0.91f, 0.725f, 0.28f, 0.24f), Tx, BarY + 8.0f, TabW - 6.0f, 34.0f);
			DrawRect(kColGold, Tx, BarY + 39.0f, TabW - 6.0f, 3.0f);
		}
		DrawText(Tabs[t], bAct ? kColGold : kColMuted, Tx + 14.0f, BarY + 16.0f, GEngine->GetSmallFont(), 1.02f);
	}
	const FString CompLine = (RingGameId == EJakGameId::Jak2)
		? FString::Printf(TEXT("JAK II  |  %u SKULL GEMS  •  %u ORBS  •  %.0f%% DARK ECO"),
			Frame.world.skull_gems, Frame.world.precursor_orbs, Frame.world.dark_eco)
		: ((RingGameId == EJakGameId::Jak3)
			? FString::Printf(TEXT("JAK 3  •  COMPLETION: %.1f%%  |  %u SKULL GEMS  •  %u ORBS"),
				Frame.world.completion_pct, Frame.world.skull_gems, Frame.world.precursor_orbs)
			: ((RingGameId == EJakGameId::JakX)
				? FString(TEXT("JAK X: COMBAT RACING  |  KRAS CITY CIRCUIT"))
				: FString::Printf(TEXT("COMPLETION: %.1f%%   |   TOTAL: %u / 101 CELLS   •   %u / 2000 ORBS   •   %u / 112 FLIES"),
					Frame.world.completion_pct, Frame.world.power_cells, Frame.world.precursor_orbs, Frame.world.scout_flies)));
	DrawText(CompLine, kColParchment, BarX + 20.0f, BarY + 49.0f, GEngine->GetSmallFont(), 0.95f);

	const float CardW = 760.0f;
	const float CardH = 420.0f;
	const float CardX = (CanvasW - CardW) * 0.5f;
	const float CardY = BarY + 90.0f;
	DrawRect(kColObsidianDeep, CardX, CardY, CardW, CardH);
	DrawRect(kColTeal, CardX, CardY, 4.0f, CardH);

	if (Screen == 0 || Screen == 1 || Screen == 2)
	{
		const TCHAR* CategoryTitle = (Screen == 0) ? TEXT("POWER CELL TASKS")
			: ((Screen == 1) ? TEXT("PRECURSOR ORBS") : TEXT("SCOUT FLIES (BUZZERS)"));
		DrawText(FString::Printf(TEXT("<  %s  >"), kLevelTaskNames[LvlIdx]),
			kColGold, CardX + 28.0f, CardY + 24.0f, GEngine->GetLargeFont(), 1.05f);
		DrawText(CategoryTitle, kColTeal, CardX + 28.0f, CardY + 66.0f, GEngine->GetMediumFont(), 1.0f);

		DrawRect(FLinearColor(1.0f, 1.0f, 1.0f, 0.05f), CardX + 28.0f, CardY + 108.0f, CardW - 56.0f, 190.0f);
		if (Screen == 0)
		{
			DrawText(FString::Printf(TEXT("Selected Task Slot: %d   (Up / Down to inspect tasks)"), Frame.world.progress_task_idx + 1),
				kColParchment, CardX + 46.0f, CardY + 130.0f, GEngine->GetMediumFont(), 1.0f);
			DrawText(FString::Printf(TEXT("Zone Power Cells Collected Globally: %u / 101"), Frame.world.power_cells),
				kColGold, CardX + 46.0f, CardY + 170.0f, GEngine->GetSmallFont(), 1.05f);
			DrawText(TEXT("Use D-Pad / Arrows Left & Right to cycle Zones, L1/R1 to rotate the Progress Ring."),
				kColMuted, CardX + 46.0f, CardY + 210.0f, GEngine->GetSmallFont(), 0.98f);
		}
		else if (Screen == 1)
		{
			DrawText(FString::Printf(TEXT("Total Precursor Orbs: %u / 2000"), Frame.world.precursor_orbs),
				kColTeal, CardX + 46.0f, CardY + 135.0f, GEngine->GetMediumFont(), 1.15f);
			DrawText(TEXT("Trade Precursor Orbs to Villagers, Sculptor, Mayor, & Oracle for Power Cells."),
				kColParchment, CardX + 46.0f, CardY + 185.0f, GEngine->GetSmallFont(), 1.0f);
		}
		else
		{
			DrawText(FString::Printf(TEXT("Total Scout Flies Freed: %u / 112"), Frame.world.scout_flies),
				kColGreenEco, CardX + 46.0f, CardY + 135.0f, GEngine->GetMediumFont(), 1.15f);
			DrawText(TEXT("Collect all 7 Scout Flies in a zone to unlock a bonus Power Cell."),
				kColParchment, CardX + 46.0f, CardY + 185.0f, GEngine->GetSmallFont(), 1.0f);
		}
	}
	else if (Screen == 16 || Screen == 17 || Screen == 18)
	{
		const TCHAR* MemTitle = (Screen == 16) ? TEXT("LOAD GAME  (MEMORY CARD)")
			: ((Screen == 17) ? TEXT("SAVE GAME  (MEMORY CARD)") : TEXT("NEW GAME  -  SELECT SAVE SLOT"));
		DrawText(MemTitle, kColGold, CardX + 28.0f, CardY + 22.0f, GEngine->GetLargeFont(), 1.0f);

		const float RowY0 = CardY + 74.0f;
		const float RowH = 54.0f;
		for (int32 s = 0; s < 4; ++s)
		{
			const JakBridgeSaveSlot& Sv = Frame.world.save_slots[s];
			const bool bSel = (OptIdx == s);
			const float RY = RowY0 + s * RowH;
			DrawRect(bSel ? FLinearColor(0.91f, 0.725f, 0.28f, 0.26f) : FLinearColor(1.0f, 1.0f, 1.0f, 0.05f),
				CardX + 28.0f, RY, CardW - 56.0f, RowH - 6.0f);
			if (bSel) DrawRect(kColGold, CardX + 28.0f, RY, 5.0f, RowH - 6.0f);

			FString SlotText;
			if (Sv.present != 0)
			{
				const int32 Lvl = FMath::Clamp(static_cast<int32>(Sv.level_index), 0, 15);
				SlotText = FString::Printf(
					TEXT("FILE %d:  %s   |   %.0f Cells  •  %.0f Orbs  •  %.0f Flies   (%.1f%%)   %02u/%02u/20%02u %02u:%02u"),
					s + 1, kLevelTaskNames[Lvl], Sv.cells, Sv.orbs, Sv.flies, Sv.completion_pct,
					Sv.month, Sv.day, Sv.year, Sv.hour, Sv.minute);
			}
			else
			{
				SlotText = FString::Printf(TEXT("FILE %d:  < EMPTY SLOT >"), s + 1);
			}
			DrawText(SlotText, bSel ? kColParchment : kColMuted, CardX + 46.0f, RY + 15.0f, GEngine->GetMediumFont(), 0.96f);
		}
		const bool bBackSel = (OptIdx == 4);
		const float RY4 = RowY0 + 4 * RowH + 8.0f;
		DrawRect(bBackSel ? FLinearColor(0.91f, 0.725f, 0.28f, 0.26f) : FLinearColor(1.0f, 1.0f, 1.0f, 0.05f),
			CardX + 28.0f, RY4, CardW - 56.0f, 40.0f);
		DrawText(TEXT("Back"), bBackSel ? kColGold : kColParchment, CardX + 46.0f, RY4 + 10.0f, GEngine->GetMediumFont(), 1.0f);
	}
	else
	{
		const TCHAR* MenuTitle = TEXT("PAUSE MENU OPTIONS");
		TArray<FString> Rows;
		if (Screen == 3)
		{
			MenuTitle = TEXT("OPTIONS & SAVE / LOAD");
			Rows = { TEXT("Game Options"), TEXT("Graphic Options"), TEXT("Sound Options"), TEXT("Load Game"), TEXT("Save Game"), TEXT("Quit Game"), TEXT("Back") };
		}
		else if (Screen == 4)
		{
			MenuTitle = TEXT("GAME OPTIONS");
			Rows = { TEXT("Vibration  (On / Off)"), TEXT("Play Hints  (On / Off)"), TEXT("Language"), TEXT("Back") };
		}
		else if (Screen == 5)
		{
			MenuTitle = TEXT("GRAPHIC OPTIONS");
			Rows = { TEXT("Center Screen"), TEXT("Aspect Ratio"), TEXT("Back") };
		}
		else if (Screen == 6)
		{
			MenuTitle = TEXT("SOUND OPTIONS  (989SND NATIVE)");
			Rows = { TEXT("SFX Volume"), TEXT("Music Volume"), TEXT("Speech Volume"), TEXT("Back") };
		}
		else
		{
			MenuTitle = TEXT("OPENGOAL PROGRESS RING");
			Rows = { FString::Printf(TEXT("Screen ID: %d   (Option Index: %d)"), Screen, OptIdx) };
		}

		DrawText(MenuTitle, kColGold, CardX + 28.0f, CardY + 24.0f, GEngine->GetLargeFont(), 1.0f);
		const float RowY0 = CardY + 80.0f;
		const float RowH = 40.0f;
		for (int32 i = 0; i < Rows.Num(); ++i)
		{
			const bool bSel = (i == OptIdx);
			const float RY = RowY0 + i * RowH;
			DrawRect(bSel ? FLinearColor(0.91f, 0.725f, 0.28f, 0.26f) : FLinearColor(1.0f, 1.0f, 1.0f, 0.05f),
				CardX + 28.0f, RY, CardW - 56.0f, RowH - 5.0f);
			if (bSel) DrawRect(kColGold, CardX + 28.0f, RY, 5.0f, RowH - 5.0f);
			DrawText(Rows[i], bSel ? kColParchment : kColMuted, CardX + 48.0f, RY + 9.0f, GEngine->GetMediumFont(), 1.0f);
		}
	}

	DrawText(TEXT("D-Pad / Arrows: Navigate   |   L1/R1: Ring Tabs   |   Cross / Enter: Confirm   |   Options / Tab: Close"),
		kColMuted, CardX + 24.0f, CardY + CardH - 32.0f, GEngine->GetSmallFont(), 0.90f);
}

void AJakBridgeHUD::RefreshMenuWidget(const JakBridgeFrameSlot& Frame, UJakBridgeSubsystem* Bridge, const FString& CtrlName)
{
	if (!RemasterMenuWidget.IsValid())
	{
		return;
	}

	FJakMenuViewModel VM;
	VM.ActiveTab = ActiveMenuTab;
	VM.SelectedRow = SelectedIndex;
	VM.Subtitle = FString::Printf(TEXT("%s   |   OpenGOAL %.1f Hz   |   Checkpoint: %s"),
		*CtrlName,
		Bridge ? Bridge->GetOpenGoalHz() : 60.0,
		Frame.world.current_continue[0] ? UTF8_TO_TCHAR(Frame.world.current_continue) : TEXT("village1-hut"));

	if (ActiveMenuTab == 0)
	{
		VM.Rows = {
			{ EJakMenuRowKind::Action,  TEXT("Resume Game"),            TEXT("") },
			{ EJakMenuRowKind::Stepper, TEXT("Graphics Preset"),        kQualityLabels[FMath::Clamp(QualityPresetIdx, 0, 4)] },
			{ EJakMenuRowKind::Stepper, TEXT("Resolution Scale (TSR)"), kResScaleLabels[FMath::Clamp(ResScaleIdx, 0, 4)] },
			{ EJakMenuRowKind::Stepper, TEXT("Lumen GI Quality"),       kLumenLabels[FMath::Clamp(LumenGiIdx, 0, 3)] },
			{ EJakMenuRowKind::Stepper, TEXT("Lumen Reflections"),      kLumenLabels[FMath::Clamp(LumenReflIdx, 0, 3)] },
			{ EJakMenuRowKind::Stepper, TEXT("Shadow Quality (VSM)"),   kShadowLabels[FMath::Clamp(ShadowQualIdx, 0, 2)] },
			{ EJakMenuRowKind::Stepper, TEXT("3D Grass & Foliage"),     kFoliageLabels[FMath::Clamp(FoliageModeIdx, 0, 4)] },
			{ EJakMenuRowKind::Stepper, TEXT("Volumetric Clouds"),      bVolumetricClouds ? TEXT("On (Enabled)") : TEXT("Off") },
			{ EJakMenuRowKind::Stepper, TEXT("Brightness / Exposure"),  kExposureLabels[FMath::Clamp(ExposureIdx, 0, 5)] },
			{ EJakMenuRowKind::Stepper, TEXT("Color Vibrance"),         kVibranceLabels[FMath::Clamp(VibranceIdx, 0, 4)] },
			{ EJakMenuRowKind::Stepper, TEXT("Remaster Color Grade"),   kVisualGradeLabels[FMath::Clamp(VisualGradeIdx, 0, 3)] },
			{ EJakMenuRowKind::Stepper, TEXT("Bloom Intensity"),        kBloomLabels[FMath::Clamp(BloomIdx, 0, 3)] },
			{ EJakMenuRowKind::Stepper, TEXT("Frame Rate Limit"),       kMaxFpsLabels[FMath::Clamp(MaxFpsIdx, 0, 3)] },
			{ EJakMenuRowKind::Stepper, TEXT("Jak Skin"),               AJakBridgeWorldManager::GetCharacterSkinLabel(Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1, CharacterSkinIdx[FMath::Clamp(static_cast<int32>(Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1) - 1, 0, 3)]) },
			{ EJakMenuRowKind::Stepper, TEXT("Daxter Skin"),            AJakBridgeWorldManager::GetDaxterSkinLabel(Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1, DaxterSkinIdx[FMath::Clamp(static_cast<int32>(Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1) - 1, 0, 3)]) },
			{ EJakMenuRowKind::Stepper, TEXT("Jak 1 Zoomer Skin"),      AJakBridgeWorldManager::GetZoomerSkinLabel(ZoomerSkinIdx) },
			{ EJakMenuRowKind::Stepper, TEXT("Eye Textures"),           bUseHighResEyes ? TEXT("HD Animated") : TEXT("PS2 Classic") },
			{ EJakMenuRowKind::Stepper, TEXT("HUD Visibility"),         kHudModeLabels[FMath::Clamp(HudModeIdx, 0, 3)] },
			{ EJakMenuRowKind::Stepper, TEXT("OG Overlay Mode"),        kOgOverlayLabels[FMath::Clamp(OgOverlayModeIdx, 0, 2)] },
			{ EJakMenuRowKind::Stepper, TEXT("Time of Day"),            kTodLabels[FMath::Clamp(TimeOfDayPresetIdx, 0, 6)] },
			{ EJakMenuRowKind::Stepper, TEXT("Camera FOV"),             kFovLabels[FMath::Clamp(FovModeIdx, 0, 3)] },
			{ EJakMenuRowKind::Action,  TEXT("Open Original PS2 Menu"), TEXT("") },
			{ EJakMenuRowKind::Action,  TEXT("Return to Trilogy Hub"),  TEXT("") },
			{ EJakMenuRowKind::Action,  TEXT("Quit to Desktop"),        TEXT("") },
		};
	}
	else if (ActiveMenuTab == 1)
	{
		const EJakGameId GId = Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1;
		const FContinueWarpPreset* Warps = kContinueWarps;
		int32 N = UE_ARRAY_COUNT(kContinueWarps);
		if (GId == EJakGameId::Jak2) { Warps = kContinueWarpsJak2; N = UE_ARRAY_COUNT(kContinueWarpsJak2); }
		else if (GId == EJakGameId::Jak3) { Warps = kContinueWarpsJak3; N = UE_ARRAY_COUNT(kContinueWarpsJak3); }
		else if (GId == EJakGameId::JakX) { Warps = kContinueWarpsJakX; N = UE_ARRAY_COUNT(kContinueWarpsJakX); }
		VM.Rows = {
			{ EJakMenuRowKind::Warp,    TEXT("Level Warp"),                      Warps[FMath::Clamp(LevelWarpIdx, 0, N - 1)].Label },
		};
		if (GId == EJakGameId::Jak1)
		{
			VM.Rows.Add({ EJakMenuRowKind::Warp, TEXT("Sandover Quick Spot"), kWarpPresets[WarpPresetIdx].Label });
		}
		const uint32 TFlags = Frame.world.active_trilogy_flags;
		const bool bBoatOn = (TFlags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) != 0;
		const bool bDarkOn = (TFlags & JAK_TRILOGY_FLAG_DARK_SURGE) != 0;
		const bool bGlideOn = (TFlags & JAK_TRILOGY_FLAG_LIGHT_GLIDE) != 0;
		const bool bFreezeOn = (TFlags & JAK_TRILOGY_FLAG_LIGHT_FREEZE) != 0;
		VM.Rows.Append({
			{ EJakMenuRowKind::Action,  TEXT("Refill Health + Give 100 Orbs"),  TEXT("") },
			{ EJakMenuRowKind::Stepper, TEXT("Dev Coords / Bug Overlay (F9)"),  bDevCoordsOverlay ? TEXT("On") : TEXT("Off") },
			{ EJakMenuRowKind::Stepper, TEXT("Dev Telemetry Bar (F3)"),         bShowTelemetry ? TEXT("On") : TEXT("Off") },
			{ EJakMenuRowKind::Stepper, TEXT("OpenGOAL Debug Bones"),           bDebugBones ? TEXT("On") : TEXT("Off") },
			{ EJakMenuRowKind::Stepper, TEXT("UE5 Perf Overlay"),               kPerfLabels[PerfOverlayIdx] },
			{ EJakMenuRowKind::Stepper, TEXT("Lumen GI & Reflections"),         bLumenEnabled ? TEXT("On (PS5)") : TEXT("Off (Fast)") },
			{ EJakMenuRowKind::Action,  TEXT("Capture Bug Snapshot (F8/F12)"),  TEXT("") },
			{ EJakMenuRowKind::Action,  TEXT("Send Bug Report (F7)"),           TEXT("") },
			{ EJakMenuRowKind::Action,  TEXT("Restart OpenGOAL Bridge (gk.exe)"), TEXT("") },
			{ EJakMenuRowKind::Stepper, TEXT("Drive Boat (Zoomer Physics) [B]"), (GId == EJakGameId::Jak1) ? (bBoatOn ? TEXT("On") : TEXT("Off")) : TEXT("Jak 1 Only") },
			{ EJakMenuRowKind::Stepper, TEXT("Dark Jak Surge [Z]"),              bDarkOn ? TEXT("On") : TEXT("Off") },
			{ EJakMenuRowKind::Stepper, TEXT("Light Jak Glide [G / Hold Space]"), bGlideOn ? TEXT("On") : TEXT("Off") },
			{ EJakMenuRowKind::Stepper, TEXT("Light Jak Flash Freeze [X]"),      bFreezeOn ? TEXT("On (0.5x)") : TEXT("Off") },
			{ EJakMenuRowKind::Warp,    TEXT("Trilogy Chapter Jump"),           kTrilogyJumpLabels[FMath::Clamp(TrilogyJumpGameIdx, 0, static_cast<int32>(UE_ARRAY_COUNT(kTrilogyJumpLabels)) - 1)] },
		});
	}
	else
	{
		const EJakGameId SumGameId = Bridge ? Bridge->GetActiveGameId() : EJakGameId::Jak1;
		VM.CompletionSummary = (SumGameId == EJakGameId::Jak2)
			? FString::Printf(TEXT("JAK II   |   %u SKULL GEMS   •   %u PRECURSOR ORBS   •   %.0f%% DARK ECO"),
				Frame.world.skull_gems, Frame.world.precursor_orbs, Frame.world.dark_eco)
			: ((SumGameId == EJakGameId::Jak3)
				? FString::Printf(TEXT("JAK 3   |   COMPLETION: %.1f%%   •   %u SKULL GEMS   •   %u PRECURSOR ORBS"),
					Frame.world.completion_pct, Frame.world.skull_gems, Frame.world.precursor_orbs)
				: ((SumGameId == EJakGameId::JakX)
					? FString(TEXT("JAK X: COMBAT RACING  |  KRAS CITY CIRCUIT"))
					: FString::Printf(
						TEXT("COMPLETION: %.1f%%   |   %u / 101 CELLS   •   %u / 2000 ORBS   •   %u / 112 FLIES"),
						Frame.world.completion_pct, Frame.world.power_cells, Frame.world.precursor_orbs, Frame.world.scout_flies)));
		for (int32 s = 0; s < 4; ++s)
		{
			const JakBridgeSaveSlot& Sv = Frame.world.save_slots[s];
			VM.SaveSlotPresent.Add(Sv.present != 0);
			if (Sv.present != 0)
			{
				const int32 Lvl = FMath::Clamp(static_cast<int32>(Sv.level_index), 0, 15);
				VM.SaveSlots.Add(FString::Printf(
					TEXT("MEMORY CARD FILE %d:  %s  |  %.0f Cells • %.0f Orbs • %.0f Flies  (%.1f%%)  %02u/%02u/20%02u"),
					s + 1, kLevelTaskNames[Lvl], Sv.cells, Sv.orbs, Sv.flies, Sv.completion_pct, Sv.month, Sv.day, Sv.year));
			}
			else
			{
				VM.SaveSlots.Add(FString::Printf(TEXT("MEMORY CARD FILE %d:  < EMPTY SLOT >"), s + 1));
			}
		}
		VM.Rows = {
			{ EJakMenuRowKind::Action, TEXT("Open OpenGOAL Native Save / Load Ring"), TEXT("") },
			{ EJakMenuRowKind::Action, TEXT("Resume Game"),                           TEXT("") },
		};
	}

	RemasterMenuWidget->UpdateState(VM);
}

void AJakBridgeHUD::TickAutoVerifyPhase12(APlayerController* PC, UJakBridgeSubsystem* Bridge, const JakBridgeFrameSlot& Frame)
{
	if ((AutoVerifyPhase12Mode <= 0 && AutoContinueWarp.IsEmpty() && !bAutoPulseStart) || Frame.frame_seq < 60)
	{
		return;
	}

	if (bAutoPulseStart)
	{
		if (!bSentAutoPulseStart && Frame.frame_seq >= 180 && Frame.camera.pmode_alp >= 0.99f)
		{
			bSentAutoPulseStart = true;
			AutoPulseWaitTicks = 0;
			AutoPulseSettledTicks = 0;
			Bridge->PulseOpenGoalStart();
			return;
		}
		if (bSentAutoPulseStart)
		{
			AutoPulseWaitTicks++;
			if (AutoPulseWaitTicks == 45 && !Bridge->IsOriginalMenuOrTitleOpen())
			{
				Bridge->PulseOpenGoalStart();
			}
			if ((bOverlayActive && Bridge->IsOriginalMenuOrTitleOpen()) || AutoPulseWaitTicks >= 160)
			{
				if (AutoPulseSettledTicks == 0)
				{
					AutoPulseSettledTicks = static_cast<int32>(Frame.frame_seq);
				}
			}
			if (AutoPulseSettledTicks > 0)
			{
				const uint64 SettledGoalFrames = (Frame.frame_seq >= static_cast<uint64>(AutoPulseSettledTicks))
					? (Frame.frame_seq - static_cast<uint64>(AutoPulseSettledTicks))
					: 0ULL;
				if (!bCapturedOriginalMenuShot && SettledGoalFrames >= 150)
				{
					bCapturedOriginalMenuShot = true;
					const FString TargetShot = AutoShotOverridePath.IsEmpty()
						? GetToolsOutputPath(TEXT("verify_original_menu.png"))
						: AutoShotOverridePath;
					UE_LOG(LogJakBridge, Log, TEXT("[AutoPulseStart] Capturing OG Pause Ring (overlay=%d %ux%u prog=%u mode=%u seq=%llu) -> %s"),
						bOverlayActive ? 1 : 0, OverlayTexW, OverlayTexH,
						Frame.world.progress_active, Frame.world.master_mode,
						static_cast<unsigned long long>(Frame.frame_seq), *TargetShot);
					FScreenshotRequest::RequestScreenshot(TargetShot, true, false);
				}
				else if (bCapturedOriginalMenuShot && SettledGoalFrames >= 165)
				{
					Bridge->StopBridge();
					FGenericPlatformMisc::RequestExit(false);
				}
			}
		}
		return;
	}

	AJakBridgeWorldManager* WM = FindWorldManager();

	if (!AutoContinueWarp.IsEmpty())
	{
		if (AutoContinueStartWallTime <= 0.0)
		{
			AutoContinueStartWallTime = FPlatformTime::Seconds();
		}
		const double ElapsedWall = FPlatformTime::Seconds() - AutoContinueStartWallTime;

		const bool bJakXBootReady =
			(Bridge->GetActiveGameId() != EJakGameId::JakX) ||
			(AutoContinueWarp == TEXT("__new_game__")) ||
			(AutoContinueWarp == TEXT("__title_screen__")) ||
			(Bridge->HasLiveCarPaintTex()) ||
			(Frame.frame_seq >= 720);
		if (!bSentAutoContinue && Frame.frame_seq >= 70 && bJakXBootReady)
		{
			bSentAutoContinue = true;
			AutoContinueStartWallTime = FPlatformTime::Seconds();
			Bridge->SendContinueWarp(AutoContinueWarp);
			return;
		}

		if (bSentAutoContinue)
		{
			FString TargetPrefix = AutoContinueWarp;
			AutoContinueWarp.Split(TEXT("-"), &TargetPrefix, nullptr);
			TargetPrefix = TargetPrefix.ToLower();

			bool bTargetActive = false;
			const uint8 Cnt = FMath::Min(Frame.world.active_level_count, static_cast<uint8>(JAK_BRIDGE_MAX_LEVELS));
			for (uint8 i = 0; i < Cnt; ++i)
			{
				FString Lvl = UTF8_TO_TCHAR(Frame.world.active_levels[i]);
				Lvl = Lvl.ToLower().TrimStartAndEnd();
				Lvl.ReplaceInline(TEXT("-vis"), TEXT(""));
				if (Lvl == TargetPrefix)
				{
					bTargetActive = true;
					break;
				}
			}

			const bool bTargetVis = (WM && WM->IsLevelStreamedAndVisible(TargetPrefix));
			const bool bLevelsVis = (bTargetVis && WM->AreActiveSublevelsVisible());
			const bool bFadeClear = (Frame.camera.pmode_alp >= 0.98f);
#if WITH_EDITOR
			const int32 TexRemaining = FTextureCompilingManager::Get().GetNumRemainingTextures();
			const int32 ShadersRemaining = GShaderCompilingManager ? GShaderCompilingManager->GetNumRemainingJobs() : 0;
			const bool bTexReady = (TexRemaining == 0) && (ShadersRemaining == 0);
#else
			const int32 TexRemaining = 0;
			const int32 ShadersRemaining = 0;
			const bool bTexReady = true;
#endif

			if (bTargetActive && bLevelsVis && bFadeClear && Frame.camera.is_cutscene != 0 && AutoContinueReadySeq == 0)
			{
				const bool bPulse = ((Frame.frame_seq % 20) < 6);
				Bridge->SetSyntheticInputOverride(true, bPulse ? JAK_BTN_TRIANGLE : 0, 127, 127, 127, 127);
			}
			else if (AutoContinueReadySeq == 0)
			{
				Bridge->SetSyntheticInputOverride(false);
			}

			const bool bReady = (bTargetActive && bLevelsVis && bTexReady && bFadeClear && (Frame.camera.is_cutscene == 0 || ElapsedWall > 6.0));
			if (AutoContinueReadySeq == 0 && (bReady || ElapsedWall > 45.0))
			{
				Bridge->SetSyntheticInputOverride(false);
				AutoContinueReadySeq = Frame.frame_seq;
			}
			else if (AutoContinueReadySeq > 0)
			{
				if ((!bTexReady || !bLevelsVis) && ElapsedWall <= 45.0 && !bCapturedP1Idle)
				{
					AutoContinueReadySeq = Frame.frame_seq;
				}
				else
				{
					if (bHasAutoTeleport && !bSentAutoTeleport && Frame.frame_seq >= AutoContinueReadySeq + 10)
					{
						bSentAutoTeleport = true;
						Bridge->SendTeleportMeters(AutoTeleportMeters.X, AutoTeleportMeters.Y, AutoTeleportMeters.Z);
					}
					if (AutoVerifyToDHour >= 0.0f && !bSentAutoToD && Frame.frame_seq >= AutoContinueReadySeq + 5)
					{
						bSentAutoToD = true;
						AutoToDReadySeq = Frame.frame_seq;
						Bridge->SendSetTimeOfDay(AutoVerifyToDHour, true);
					}
					const uint64 WaitUntilSeq = (AutoVerifyToDHour >= 0.0f)
						? (bSentAutoToD ? (AutoToDReadySeq + 45) : MAX_uint64)
						: (AutoContinueReadySeq + 45);
					if (Frame.frame_seq >= WaitUntilSeq && !bCapturedP1Idle)
					{
						bCapturedP1Idle = true;
						const FString Suffix = (AutoVerifyToDHour >= 0.0f) ? FString::Printf(TEXT("_tod%.0f"), AutoVerifyToDHour) : TEXT("");
						const FString Path = AutoShotOverridePath.IsEmpty()
							? GetToolsOutputPath(FString::Printf(TEXT("verify_level_%s%s.png"), *AutoContinueWarp, *Suffix))
							: AutoShotOverridePath;
						const bool bShowUi = !AutoShotOverridePath.IsEmpty() &&
							(FParse::Param(FCommandLine::Get(), TEXT("JakDevMode")) || FParse::Param(FCommandLine::Get(), TEXT("JakAutoShotWithUI")));
						UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyLevel] Capturing continue='%s' levels=%u actors=%u vis=%d tvis=%d texRem=%d alp=%.2f cut=%u tod=%.2f (%s)"),
							*AutoContinueWarp, Frame.world.active_level_count, Frame.actor_count, bLevelsVis ? 1 : 0, bTargetVis ? 1 : 0, TexRemaining, Frame.camera.pmode_alp, Frame.camera.is_cutscene, Frame.world.time_of_day, *Path);
						FScreenshotRequest::RequestScreenshot(Path, bShowUi, false);
					}
					else if (Frame.frame_seq >= WaitUntilSeq + 15)
					{
						Bridge->StopBridge();
						FGenericPlatformMisc::RequestExit(false);
					}
				}
			}
		}
		return;
	}

	// Gate standard Sandover/warp verification until streamed sublevels, textures, shaders & blackout fade are fully ready
#if WITH_EDITOR
	const bool bStdTexReady = (FTextureCompilingManager::Get().GetNumRemainingTextures() == 0) &&
		(!GShaderCompilingManager || GShaderCompilingManager->GetNumRemainingJobs() == 0);
#else
	const bool bStdTexReady = true;
#endif
	if (Phase12Tick == 0 && (!WM || !WM->AreActiveSublevelsVisible() || !bStdTexReady || Frame.camera.pmode_alp < 0.98f))
	{
		return;
	}

	Phase12Tick++;
	if (AutoWarpIdx >= 0 && AutoWarpIdx < static_cast<int32>(UE_ARRAY_COUNT(kWarpPresets)))
	{
		if (Phase12Tick == 20)
		{
			const FWarpPreset& W = kWarpPresets[AutoWarpIdx];
			Bridge->SendTeleportMeters(W.X, W.Y, W.Z);
		}
		else if (Phase12Tick == 95 && !bCapturedP1Idle)
		{
			bCapturedP1Idle = true;
			const FString Path = GetToolsOutputPath(FString::Printf(TEXT("verify_warp_%d.png"), AutoWarpIdx));
			UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyWarp] Capturing %s (%s)"), kWarpPresets[AutoWarpIdx].Label, *Path);
			FScreenshotRequest::RequestScreenshot(Path, false, false);
		}
		else if (Phase12Tick >= 115)
		{
			Bridge->StopBridge();
			FGenericPlatformMisc::RequestExit(false);
		}
		return;
	}

	if (Phase12Tick == 90 && !bCapturedP1Idle)
	{
		bCapturedP1Idle = true;
		const FString Path = GetToolsOutputPath(TEXT("verify_p1_idle.png"));
		UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyPhase12] Capturing P1 Idle (%s)"), *Path);
		FScreenshotRequest::RequestScreenshot(Path, false, false);
	}
	else if (Phase12Tick == 91)
	{
		if (!bHideGameplayHud)
		{
			bTempHidHudForMoneyShot = true;
			bHideGameplayHud = true;
		}
	}
	else if (Phase12Tick == 92 && !bCapturedMoneyShotClean)
	{
		bCapturedMoneyShotClean = true;
		const FString Path = GetToolsOutputPath(TEXT("verify_money_shot_clean.png"));
		UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyPhase12] Capturing Clean Money Shot (%s)"), *Path);
		FScreenshotRequest::RequestScreenshot(Path, false, false);
	}
	else if (Phase12Tick == 94)
	{
		if (bTempHidHudForMoneyShot)
		{
			bHideGameplayHud = false;
			bTempHidHudForMoneyShot = false;
		}
	}
	else if (Phase12Tick >= 96 && Phase12Tick <= 166)
	{
		uint16 Btns = 0;
		if (Phase12Tick >= 111 && Phase12Tick <= 131) Btns |= JAK_BTN_CROSS;
		if (Phase12Tick >= 141 && Phase12Tick <= 163) Btns |= JAK_BTN_CIRCLE;
		Bridge->SetSyntheticInputOverride(true, Btns, 127, 0, 127, 127);

		if (Phase12Tick == 157 && !bCapturedP1Action)
		{
			bCapturedP1Action = true;
			const FString Path = GetToolsOutputPath(TEXT("verify_p1_action.png"));
			UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyPhase12] Capturing P1 Action (%s)"), *Path);
			FScreenshotRequest::RequestScreenshot(Path, false, false);
		}
	}
	else if (Phase12Tick >= 166 && Phase12Tick <= 180)
	{
		Bridge->SetSyntheticInputOverride(true, 0, 127, 127, 127, 127);
	}
	else if (Phase12Tick >= 182 && Phase12Tick <= 188)
	{
		Bridge->SetSyntheticInputOverride(true, JAK_BTN_START, 127, 127, 127, 127);
	}
	else if (Phase12Tick >= 189 && Phase12Tick <= 235)
	{
		Bridge->SetSyntheticInputOverride(true, 0, 127, 127, 127, 127);
		if (Phase12Tick == 220 && !bCapturedP2Progress)
		{
			bCapturedP2Progress = true;
			UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyPhase12] Capturing P2 Progress Menu (master_mode=%u active=%u screen=%d lvl=%d)"),
				Frame.world.master_mode, Frame.world.progress_active, Frame.world.progress_screen, Frame.world.progress_level_idx);
			FScreenshotRequest::RequestScreenshot(
				GetToolsOutputPath(TEXT("verify_p2_progress_menu.png")), false, false);
		}
	}
	else if (Phase12Tick >= 236 && Phase12Tick <= 246)
	{
		Bridge->SetSyntheticInputOverride(true, JAK_BTN_TRIANGLE, 127, 127, 127, 127);
	}
	else if (Phase12Tick >= 247 && Phase12Tick <= 258)
	{
		Bridge->SetSyntheticInputOverride(false);
	}
	else if (Phase12Tick == 260)
	{
		SetMenuOpen(PC, Bridge, true);
	}
	else if (Phase12Tick == 264)
	{
		// Sample OpenGOAL frame_seq once pause flag is active
		PausedVerifyStartSeq = Frame.frame_seq;
	}
	else if (Phase12Tick == 284 && !bCapturedP2Remaster)
	{
		bCapturedP2Remaster = true;
		const uint64 PausedEndSeq = Frame.frame_seq;
		const uint64 PausedDelta = (PausedEndSeq >= PausedVerifyStartSeq) ? (PausedEndSeq - PausedVerifyStartSeq) : 999999ULL;
		UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyPause] StartSeq=%llu EndSeq=%llu Delta=%llu SpriteCount=%u"),
			static_cast<unsigned long long>(PausedVerifyStartSeq),
			static_cast<unsigned long long>(PausedEndSeq),
			static_cast<unsigned long long>(PausedDelta),
			Frame.sprite_count);
		UE_LOG(LogJakBridge, Log, TEXT("[AutoVerifyPhase12] Capturing Slate Unified Menu Tab=%d"), ActiveMenuTab);
		FScreenshotRequest::RequestScreenshot(
			GetToolsOutputPath(TEXT("verify_p2_remaster_menu.png")), true, false);
	}
	else if (Phase12Tick >= 298)
	{
		SetMenuOpen(PC, Bridge, false);
		Bridge->StopBridge();
		FGenericPlatformMisc::RequestExit(false);
	}
}

void AJakBridgeHUD::DrawTrilogyHud(const JakBridgeFrameSlot& Frame, EJakGameId GameId, float CanvasW, float CanvasH, float HudAlpha)
{
	if (HudAlpha <= 0.01f)
	{
		return;
	}
	const float A = HudAlpha;
	const float Hx = 24.0f;
	const float Hy = 22.0f;
	const int32 MaxHP = FMath::Clamp(FMath::RoundToInt(Frame.world.health_max > 0.5f ? Frame.world.health_max : 8.0f), 1, 16);
	const float HP = FMath::Max(0.0f, Frame.world.health);
	const bool bLowHP = (HP > 0.01f && HP <= 2.05f);
	const float Pulse = bLowHP ? (0.55f + 0.45f * FMath::Sin(static_cast<float>(FPlatformTime::Seconds() * 8.0))) : 1.0f;
	const bool bJak3 = (GameId == EJakGameId::Jak3);
	const bool bJakX = (GameId == EJakGameId::JakX);
	const float DarkFrac = FMath::Clamp(Frame.world.dark_eco / 100.0f, 0.0f, 1.0f);
	const float LightFrac = FMath::Clamp(Frame.world.light_eco / 100.0f, 0.0f, 1.0f);
	const float PipW = (MaxHP > 8) ? 14.0f : 22.0f;

	const FLinearColor AccentCol = bJakX ? FLinearColor(0.95f, 0.28f, 0.24f, A) : (bJak3 ? kColTeal : FLinearColor(0.92f, 0.42f, 0.18f, A));
	const bool bHasPortrait = (TrilogyTexJakHead != nullptr || TrilogyTexDarkJakHead != nullptr);
	const float IconOffset = bHasPortrait ? 56.0f : 0.0f;
	const float Hw = FMath::Max(280.0f, IconOffset + 28.0f + MaxHP * (PipW + 4.0f) + 56.0f);
	const float Hh = bJak3 ? 108.0f : 86.0f;

	DrawRect(FLinearColor(kColObsidian.R, kColObsidian.G, kColObsidian.B, kColObsidian.A * A), Hx, Hy, Hw, Hh);
	DrawRect(FLinearColor(AccentCol.R, AccentCol.G, AccentCol.B, A), Hx, Hy, 4.0f, Hh);

	UTexture2D* PortraitTex = (DarkFrac > 0.85f && TrilogyTexDarkJakHead) ? TrilogyTexDarkJakHead.Get() : TrilogyTexJakHead.Get();
	if (PortraitTex)
	{
		DrawTexture(PortraitTex, Hx + 10.0f, Hy + 10.0f, 46.0f, 46.0f, 0.0f, 0.0f, 1.0f, 1.0f, FLinearColor(1.0f, 1.0f, 1.0f, A));
	}

	DrawText(bJakX ? TEXT("JAK X  •  VEHICLE") : (bJak3 ? TEXT("JAK 3  •  HEALTH") : TEXT("JAK II  •  HEALTH")),
		FLinearColor(kColMuted.R, kColMuted.G, kColMuted.B, A), Hx + 14.0f + IconOffset, Hy + 7.0f, GEngine->GetSmallFont(), 0.90f);

	for (int32 p = 0; p < MaxHP; ++p)
	{
		const float Px = Hx + 14.0f + IconOffset + p * (PipW + 4.0f);
		const float Py = Hy + 25.0f;
		const bool bLit = (HP >= static_cast<float>(p) + 0.5f);
		FLinearColor PipCol = bLit
			? (bLowHP ? FLinearColor(0.95f * Pulse, 0.18f, 0.14f, A) : FLinearColor(0.24f, 0.88f, 0.46f, A))
			: FLinearColor(0.14f, 0.18f, 0.22f, 0.85f * A);
		DrawRect(FLinearColor(kColGold.R, kColGold.G, kColGold.B, (bLit ? 0.75f : 0.22f) * A), Px - 1.0f, Py - 1.0f, PipW + 2.0f, 16.0f);
		DrawRect(PipCol, Px, Py, PipW, 14.0f);
	}
	DrawText(FString::Printf(TEXT("%.0f / %d"), HP, MaxHP),
		bLowHP ? FLinearColor(1.0f, 0.42f, 0.35f, A) : FLinearColor(kColParchment.R, kColParchment.G, kColParchment.B, A),
		Hx + 14.0f + IconOffset + MaxHP * (PipW + 4.0f) + 6.0f, Hy + 22.0f, GEngine->GetMediumFont(), 0.92f);

	// Dark Eco Meter (with HD Dark Symbol badge)
	const FLinearColor DarkCol(0.68f, 0.22f, 0.96f, A);
	if (TrilogyTexDarkSymbol)
	{
		DrawTexture(TrilogyTexDarkSymbol.Get(), Hx + 14.0f + IconOffset, Hy + 47.0f, 16.0f, 16.0f, 0.0f, 0.0f, 1.0f, 1.0f, FLinearColor(1.0f, 1.0f, 1.0f, A));
	}
	DrawText(FString::Printf(TEXT("DARK ECO  %.0f%%"), DarkFrac * 100.0f), DarkCol, Hx + 14.0f + IconOffset + (TrilogyTexDarkSymbol ? 20.0f : 0.0f), Hy + 47.0f, GEngine->GetSmallFont(), 0.86f);
	DrawRect(FLinearColor(0.10f, 0.13f, 0.18f, 0.95f * A), Hx + 14.0f + IconOffset, Hy + 65.0f, Hw - 28.0f - IconOffset, 7.0f);
	DrawRect(DarkCol, Hx + 14.0f + IconOffset, Hy + 65.0f, (Hw - 28.0f - IconOffset) * DarkFrac, 7.0f);

	if (bJak3)
	{
		const FLinearColor LightCol(0.62f, 0.94f, 1.0f, A);
		DrawText(FString::Printf(TEXT("LIGHT ECO  %.0f%%"), LightFrac * 100.0f), LightCol, Hx + 14.0f + IconOffset, Hy + 76.0f, GEngine->GetSmallFont(), 0.86f);
		DrawRect(FLinearColor(0.10f, 0.13f, 0.18f, 0.95f * A), Hx + 14.0f + IconOffset, Hy + 92.0f, Hw - 28.0f - IconOffset, 7.0f);
		DrawRect(LightCol, Hx + 14.0f + IconOffset, Hy + 92.0f, (Hw - 28.0f - IconOffset) * LightFrac, 7.0f);
	}

	// Top-Right: Skull Gems, Precursor Orbs, Zone & Clock (with Refreshed HD 1.2 icons)
	const float RxW = 336.0f;
	const float RxH = 76.0f;
	const float Rx = CanvasW - RxW - 24.0f;
	const float Ry = Hy;
	DrawRect(FLinearColor(kColObsidian.R, kColObsidian.G, kColObsidian.B, kColObsidian.A * A), Rx, Ry, RxW, RxH);
	DrawRect(FLinearColor(AccentCol.R, AccentCol.G, AccentCol.B, A), Rx + RxW - 4.0f, Ry, 4.0f, RxH);
	if (TrilogyTexSkullGem)
	{
		DrawTexture(TrilogyTexSkullGem.Get(), Rx + 14.0f, Ry + 9.0f, 24.0f, 24.0f, 0.0f, 0.0f, 1.0f, 1.0f, FLinearColor(1.0f, 1.0f, 1.0f, A));
	}
	DrawText(FString::Printf(TEXT("%u"), Frame.world.skull_gems),
		FLinearColor(0.86f, 0.44f, 0.98f, A), Rx + (TrilogyTexSkullGem ? 44.0f : 16.0f), Ry + 11.0f, GEngine->GetMediumFont(), 1.08f);

	if (TrilogyTexOrb)
	{
		DrawTexture(TrilogyTexOrb.Get(), Rx + 174.0f, Ry + 9.0f, 24.0f, 24.0f, 0.0f, 0.0f, 1.0f, 1.0f, FLinearColor(1.0f, 1.0f, 1.0f, A));
	}
	DrawText(FString::Printf(TEXT("%u"), Frame.world.precursor_orbs),
		FLinearColor(kColGold.R, kColGold.G, kColGold.B, A), Rx + (TrilogyTexOrb ? 204.0f : 174.0f), Ry + 11.0f, GEngine->GetMediumFont(), 1.08f);

	const FString ZoneName = (Frame.world.active_level_count > 0)
		? FriendlyLevelName(Frame.world.active_levels[0])
		: (bJak3 ? TEXT("Spargus South") : TEXT("Fortress Prison"));
	const int32 HourInt = FMath::FloorToInt(Frame.world.time_of_day);
	const int32 MinInt = FMath::FloorToInt((Frame.world.time_of_day - HourInt) * 60.0f);
	DrawText(FString::Printf(TEXT("%s   |   %02d:%02d"), *ZoneName.ToUpper(), HourInt % 24, MinInt % 60),
		FLinearColor(kColParchment.R, kColParchment.G, kColParchment.B, A), Rx + 16.0f, Ry + 46.0f, GEngine->GetSmallFont(), 0.96f);

	// Bottom-Right Morph Gun & Ammo (supports both Jak 2 4-mode and Jak 3 12-mode gun IDs + HD gun icon)
	const TCHAR* GunName = TEXT("NONE");
	FLinearColor GunCol(kColMuted.R, kColMuted.G, kColMuted.B, A);
	float Ammo = 0.0f;
	int32 GunIconSlot = -1;
	switch (Frame.world.gun_type)
	{
		case 1: case 26: GunName = TEXT("BLASTER (YELLOW)");   GunCol = FLinearColor(1.0f, 0.86f, 0.14f, A); Ammo = Frame.world.gun_ammo[0]; GunIconSlot = 0; break;
		case 30:         GunName = TEXT("BEAM REFLEXOR");      GunCol = FLinearColor(1.0f, 0.86f, 0.14f, A); Ammo = Frame.world.gun_ammo[0]; GunIconSlot = 0; break;
		case 31:         GunName = TEXT("GYRO BURSTER");       GunCol = FLinearColor(1.0f, 0.86f, 0.14f, A); Ammo = Frame.world.gun_ammo[0]; GunIconSlot = 0; break;
		case 2: case 27: GunName = TEXT("SCATTER GUN (RED)");  GunCol = FLinearColor(0.98f, 0.28f, 0.18f, A); Ammo = Frame.world.gun_ammo[1]; GunIconSlot = 1; break;
		case 32:         GunName = TEXT("WAVE CONCUSSOR");     GunCol = FLinearColor(0.98f, 0.28f, 0.18f, A); Ammo = Frame.world.gun_ammo[1]; GunIconSlot = 1; break;
		case 33:         GunName = TEXT("PLASMITE RPG");       GunCol = FLinearColor(0.98f, 0.28f, 0.18f, A); Ammo = Frame.world.gun_ammo[1]; GunIconSlot = 1; break;
		case 3: case 28: GunName = TEXT("VULCAN FURY (BLUE)"); GunCol = FLinearColor(0.24f, 0.72f, 1.0f, A); Ammo = Frame.world.gun_ammo[2]; GunIconSlot = 2; break;
		case 34:         GunName = TEXT("ARC WIELDER");        GunCol = FLinearColor(0.24f, 0.72f, 1.0f, A); Ammo = Frame.world.gun_ammo[2]; GunIconSlot = 2; break;
		case 35:         GunName = TEXT("NEEDLE LAZER");       GunCol = FLinearColor(0.24f, 0.72f, 1.0f, A); Ammo = Frame.world.gun_ammo[2]; GunIconSlot = 2; break;
		case 4: case 29: GunName = TEXT("PEACE MAKER (DARK)"); GunCol = FLinearColor(0.76f, 0.26f, 0.98f, A); Ammo = Frame.world.gun_ammo[3]; GunIconSlot = 3; break;
		case 36:         GunName = TEXT("MASS INVERTER");      GunCol = FLinearColor(0.76f, 0.26f, 0.98f, A); Ammo = Frame.world.gun_ammo[3]; GunIconSlot = 3; break;
		case 37:         GunName = TEXT("SUPER NOVA");         GunCol = FLinearColor(0.76f, 0.26f, 0.98f, A); Ammo = Frame.world.gun_ammo[3]; GunIconSlot = 3; break;
		default:
			if (Frame.world.gun_type != 0)
			{
				GunName = TEXT("MORPH GUN");
				GunCol = FLinearColor(kColGold.R, kColGold.G, kColGold.B, A);
				Ammo = FMath::Max(FMath::Max(Frame.world.gun_ammo[0], Frame.world.gun_ammo[1]),
				                  FMath::Max(Frame.world.gun_ammo[2], Frame.world.gun_ammo[3]));
			}
			break;
	}
	const bool bHasGunTex = (GunIconSlot >= 0 && GunIconSlot < 4 && TrilogyTexGun[GunIconSlot] != nullptr);
	const float GunIconW = bHasGunTex ? 44.0f : 0.0f;
	const float GxW = bHasGunTex ? 286.0f : 248.0f;
	const float GxH = 56.0f;
	const float Gx = CanvasW - GxW - 24.0f;
	const float Gy = CanvasH - GxH - 60.0f;
	DrawRect(FLinearColor(kColObsidian.R, kColObsidian.G, kColObsidian.B, kColObsidian.A * A), Gx, Gy, GxW, GxH);
	DrawRect(GunCol, Gx, Gy, 4.0f, GxH);
	if (bHasGunTex)
	{
		DrawTexture(TrilogyTexGun[GunIconSlot].Get(), Gx + 12.0f, Gy + 8.0f, 38.0f, 38.0f, 0.0f, 0.0f, 1.0f, 1.0f, FLinearColor(1.0f, 1.0f, 1.0f, A));
	}
	DrawText(GunName, GunCol, Gx + 14.0f + GunIconW, Gy + 8.0f, GEngine->GetSmallFont(), 0.88f);
	DrawText(FString::Printf(TEXT("AMMO  %.0f"), Ammo),
		FLinearColor(kColParchment.R, kColParchment.G, kColParchment.B, A), Gx + 14.0f + GunIconW, Gy + 28.0f, GEngine->GetMediumFont(), 1.00f);
}

struct FWarpGateDest
{
	EJakGameId Game;
	FString Label;
	FString ContinueName;
	bool bUnlocked;
	bool bPlayOpeningCutscene = false;
};

static TArray<FWarpGateDest> BuildWarpGateDestinations(UJakBridgeSubsystem* Bridge, AJakBridgeWorldManager* WM = nullptr)
{
	struct FStaticHub { EJakGameId Game; const TCHAR* Label; const TCHAR* Cont; };
	static constexpr FStaticHub kHubs[] = {
		{ EJakGameId::Jak1, TEXT("Jak 1  —  Sandover Village (Samos's Hut)"),   TEXT("village1-hut") },
		{ EJakGameId::Jak1, TEXT("Jak 1  —  Rock Village Hub"),                 TEXT("village2-start") },
		{ EJakGameId::Jak1, TEXT("Jak 1  —  Volcanic Crater Hub"),              TEXT("village3-start") },
		{ EJakGameId::Jak1, TEXT("Jak 1  —  Gol & Maia's Citadel"),             TEXT("citadel-elevator") },
		{ EJakGameId::Jak2, TEXT("Jak II —  Fortress Prison (Start)"),          TEXT("game-start") },
		{ EJakGameId::Jak2, TEXT("Jak II —  Haven City (Vin's Power Station)"), TEXT("vinroom-start") },
		{ EJakGameId::Jak2, TEXT("Jak II —  Haven City Port (Hip Hog)"),        TEXT("ctyport-hiphog") },
		{ EJakGameId::Jak3, TEXT("Jak 3  —  Spargus City (South Gate)"),        TEXT("wascitya-start") },
		{ EJakGameId::Jak3, TEXT("Jak 3  —  Haven City Port"),                  TEXT("ctyport-start") },
		{ EJakGameId::Jak3, TEXT("Jak 3  —  Precursor Core"),                   TEXT("precura-start") },
		{ EJakGameId::JakX, TEXT("Jak X  —  Kras City Garage (Menu)"),          TEXT("menu2-start") },
	};
	TArray<FWarpGateDest> Out;
	if (WM)
	{
		FString StoryLabel;
		EJakGameId StoryNext = EJakGameId::Jak2;
		bool bDevOnly = false;
		if (WM->IsAtStoryProgressionSpot(StoryLabel, StoryNext, bDevOnly))
		{
			const FString RowLabel = bDevOnly
				? FString::Printf(TEXT("STORY NEXT: %s [DEV]"), *StoryLabel)
				: FString::Printf(TEXT("STORY NEXT: %s"), *StoryLabel);
			Out.Add({ StoryNext, RowLabel, FString(), true, true });
		}
	}
	TSet<FString> SeenKeys;
	for (const FStaticHub& H : kHubs)
	{
		const FString Key = FString::Printf(TEXT("%s:%s"), *UJakBridgeSubsystem::GetGameCliName(H.Game), H.Cont).ToLower();
		SeenKeys.Add(Key);
		Out.Add({ H.Game, H.Label, H.Cont, Bridge ? Bridge->IsDestinationUnlocked(H.Game, H.Cont) : false, false });
	}
	if (Bridge)
	{
		const FJakTrilogyCampaignState State = Bridge->LoadTrilogyCampaign();
		for (const FString& RawKey : State.UnlockedDestinations)
		{
			const FString KeyLower = RawKey.ToLower();
			if (SeenKeys.Contains(KeyLower)) continue;
			FString CliPart, ContPart;
			if (!KeyLower.Split(TEXT(":"), &CliPart, &ContPart) || ContPart.IsEmpty()) continue;
			EJakGameId G = EJakGameId::Jak1;
			const TCHAR* Prefix = TEXT("Jak 1");
			if (CliPart == TEXT("jak2")) { G = EJakGameId::Jak2; Prefix = TEXT("Jak II"); }
			else if (CliPart == TEXT("jak3")) { G = EJakGameId::Jak3; Prefix = TEXT("Jak 3"); }
			else if (CliPart == TEXT("jakx")) { G = EJakGameId::JakX; Prefix = TEXT("Jak X"); }
			SeenKeys.Add(KeyLower);
			Out.Add({ G, FString::Printf(TEXT("%s —  Visited Checkpoint (%s)"), Prefix, *ContPart), ContPart, true, false });
		}
	}
	return Out;
}

void AJakBridgeHUD::DrawHUD()
{
	Super::DrawHUD();

	static const bool bMarketingNoHud = (FCString::Stristr(FCommandLine::Get(), TEXT("JakAutoZoomerMarketing=")) != nullptr);
	if (bMarketingNoHud)
	{
		return;
	}

	if (UWorld* W = GetWorld())
	{
		if (W->GetMapName().Contains(TEXT("L_JakTrilogy_Launcher")))
		{
			return;
		}
	}

	UGameInstance* GI = GetGameInstance();
	UJakBridgeSubsystem* Bridge = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
	APlayerController* PC = GetOwningPlayerController();
	if (!Bridge || !Canvas || Bridge->IsAmbientLauncherMode())
	{
		return;
	}

	const float UE_Fps = (RenderDelta > 1e-5f) ? (1.0f / RenderDelta) : 0.0f;
	if (!Bridge->HasValidFrame())
	{
		if (PC && (PC->WasInputKeyJustPressed(EKeys::Escape) || PC->WasInputKeyJustPressed(EKeys::Gamepad_Special_Left)))
		{
			Bridge->StopBridge();
			UGameplayStatics::OpenLevel(GetWorld(), FName(TEXT("/Game/Maps/L_JakTrilogy_Launcher")));
			return;
		}
		const FString& LaunchErr = Bridge->GetLastLaunchError();
		if (!LaunchErr.IsEmpty())
		{
			TArray<FString> ErrLines;
			LaunchErr.ParseIntoArrayLines(ErrLines, false);
			const float BoxW = 980.0f;
			const float BoxH = 88.0f + ErrLines.Num() * 22.0f;
			DrawRect(kColObsidianDeep, 28.0f, 28.0f, BoxW, BoxH);
			DrawRect(FLinearColor(0.90f, 0.25f, 0.25f, 1.0f), 28.0f, 28.0f, 5.0f, BoxH);
			DrawText(TEXT("JakBridge: OpenGOAL Launch Error"),
				FLinearColor(1.0f, 0.45f, 0.45f, 1.0f), 46.0f, 40.0f, GEngine->GetMediumFont(), 1.15f);
			float LineY = 72.0f;
			for (const FString& Line : ErrLines)
			{
				DrawText(Line, kColParchment, 46.0f, LineY, GEngine->GetSmallFont(), 1.0f);
				LineY += 22.0f;
			}
			DrawText(TEXT("[ESC / Select] Return to Trilogy Launcher (open Setup [O])"),
				kColTeal, 46.0f, LineY + 8.0f, GEngine->GetSmallFont(), 1.0f);
		}
		else
		{
			DrawText(TEXT("JakBridge: Starting headless OpenGOAL 60Hz simulation & audio..."),
				kColGold, 28.0f, 28.0f, GEngine->GetMediumFont(), 1.15f);
			DrawText(TEXT("(Press ESC / Select to return to Trilogy Launcher)"),
				kColMuted, 28.0f, 56.0f, GEngine->GetSmallFont(), 0.95f);
		}
		return;
	}

	const JakBridgeFrameSlot& Frame = Bridge->GetCurrentFrame();
	LoadRemasterSettings(PC, Bridge);
	const bool bUseSdlCtrl = (Frame.world.sdl_connected != 0);
	const uint16 CurrSdl = bUseSdlCtrl ? Frame.world.sdl_buttons : 0;
	auto SdlJustPressed = [this, CurrSdl](uint16 Mask) -> bool
	{
		return ((CurrSdl & Mask) != 0) && ((PrevSdlButtons & Mask) == 0);
	};

	if (PC && PC->WasInputKeyJustPressed(EKeys::F3))
	{
		bShowTelemetry = !bShowTelemetry;
	}
	if (PC && PC->WasInputKeyJustPressed(EKeys::F9))
	{
		bDevCoordsOverlay = !bDevCoordsOverlay;
		if (Bridge) Bridge->SetDevHudToggle(bDevCoordsOverlay);
		SaveRemasterSettings();
	}
	const bool bSdlBugChord = ((CurrSdl & (JAK_BTN_L3 | JAK_BTN_R3)) == (JAK_BTN_L3 | JAK_BTN_R3)) &&
		((PrevSdlButtons & (JAK_BTN_L3 | JAK_BTN_R3)) != (JAK_BTN_L3 | JAK_BTN_R3));
	const bool bUeBugChord = PC && PC->IsInputKeyDown(EKeys::Gamepad_LeftThumbstick) && PC->IsInputKeyDown(EKeys::Gamepad_RightThumbstick) &&
		(PC->WasInputKeyJustPressed(EKeys::Gamepad_LeftThumbstick) || PC->WasInputKeyJustPressed(EKeys::Gamepad_RightThumbstick));
	if (bBugReportModalOpen)
	{
		if (PC && PC->WasInputKeyJustPressed(EKeys::Escape))
		{
			CloseBugReportModal(PC, Bridge);
		}
		PrevSdlButtons = CurrSdl;
		return;
	}
	if ((PC && (PC->WasInputKeyJustPressed(EKeys::F8) || PC->WasInputKeyJustPressed(EKeys::F12))) || bSdlBugChord || bUeBugChord)
	{
		CaptureBugSnapshot(Frame, true);
	}
	if (PC && PC->WasInputKeyJustPressed(EKeys::F7))
	{
		OpenBugReportModal(PC, Bridge, &Frame);
	}
	if (PC && PC->WasInputKeyJustPressed(EKeys::F4))
	{
		if (HudModeIdx == 3)
		{
			HudModeIdx = SavedHudModeIdx;
			bHideGameplayHud = false;
			HudRevealTimer = 4.5f;
			HudCurrentAlpha = 1.0f;
		}
		else
		{
			SavedHudModeIdx = HudModeIdx;
			HudModeIdx = 3;
			bHideGameplayHud = true;
			HudCurrentAlpha = 0.0f;
		}
	}
	const bool bHudRevealPressed = !bMenuOpen && (
		(PC && (PC->WasInputKeyJustPressed(EKeys::H) || PC->WasInputKeyJustPressed(EKeys::Gamepad_LeftTrigger) || PC->WasInputKeyJustPressed(EKeys::Gamepad_RightThumbstick))) ||
		SdlJustPressed(JAK_BTN_L2) || SdlJustPressed(JAK_BTN_R3));

	const bool bGoalRingOpen = Bridge->IsOriginalMenuOrTitleOpen();

	// Esc toggles Original PS2 Pause Ring (or closes Remaster Settings if open); F1/Tab/P/Select toggles Remaster Settings.
	// Reserve [P] for direct Story Progression when standing beside both a Warp Gate and Story Progression spot in gameplay.
	bool bReservePForStoryProgress = false;
	if (!bMenuOpen && !bGoalRingOpen && !bWarpGateMenuOpen && Frame.camera.is_cutscene == 0 &&
		(Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) == 0)
	{
		if (AJakBridgeWorldManager* WM = FindWorldManager())
		{
			FString DummyLbl;
			EJakGameId DummyGateGame = EJakGameId::Jak2, DummyStoryGame = EJakGameId::Jak2;
			bool bDummyDev = false;
			bReservePForStoryProgress = WM->IsNearRiftGate(DummyLbl, DummyGateGame) &&
				WM->IsAtStoryProgressionSpot(DummyLbl, DummyStoryGame, bDummyDev);
		}
	}
	const bool bRemasterTogglePressed =
		(PC && (PC->WasInputKeyJustPressed(EKeys::F1) || PC->WasInputKeyJustPressed(EKeys::Tab) ||
			(!bReservePForStoryProgress && PC->WasInputKeyJustPressed(EKeys::P)))) ||
		(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_Special_Left)) ||
		SdlJustPressed(JAK_BTN_SELECT);
	const bool bEscPressed = (PC && PC->WasInputKeyJustPressed(EKeys::Escape));

	bool bJustOpenedMenu = false;
	bool bJustClosedWarpGate = false;
	if (bEscPressed)
	{
		if (bWarpGateMenuOpen)
		{
			bWarpGateMenuOpen = false;
			bJustClosedWarpGate = true;
			Bridge->SetMenuPaused(false);
		}
		else if (bMenuOpen)
		{
			SetMenuOpen(PC, Bridge, false);
		}
		else
		{
			Bridge->PulseOpenGoalStart();
		}
	}
	else if (bRemasterTogglePressed)
	{
		if (bWarpGateMenuOpen)
		{
			bWarpGateMenuOpen = false;
			bJustClosedWarpGate = true;
			Bridge->SetMenuPaused(false);
		}
		const bool bNextOpen = !bMenuOpen;
		SetMenuOpen(PC, Bridge, bNextOpen);
		bJustOpenedMenu = bNextOpen;
	}

	if (AutoVerifyMenuMode > 0 && Frame.frame_seq >= 60)
	{
		AutoMenuTick++;
		if (AutoMenuTick == 30 && !bCapturedCliffsShot)
		{
			bCapturedCliffsShot = true;
			FScreenshotRequest::RequestScreenshot(
				GetToolsOutputPath(TEXT("verify_sandover_cliffs.png")), false, false);
		}
		else if (AutoMenuTick == 55)
		{
			SetMenuOpen(PC, Bridge, true);
		}
		else if (AutoMenuTick == 75 && !bCapturedMenuShot)
		{
			bCapturedMenuShot = true;
			FScreenshotRequest::RequestScreenshot(
				GetToolsOutputPath(TEXT("verify_sandover_menu.png")), true, false);
		}
		else if (AutoMenuTick >= 100)
		{
			SetMenuOpen(PC, Bridge, false);
			Bridge->StopBridge();
			FGenericPlatformMisc::RequestExit(false);
		}
	}

	TickAutoVerifyPhase12(PC, Bridge, Frame);

	const FString CtrlName = bUseSdlCtrl && Frame.world.controller_name[0]
		? FString::Printf(TEXT("%s [SDL]"), UTF8_TO_TCHAR(Frame.world.controller_name))
		: TEXT("Keyboard + Mouse");

	if (bMenuOpen && !bJustOpenedMenu)
	{
		const int32 RowCount = GetTabRowCount(ActiveMenuTab);

		// Deduplicated Controller / Keyboard Tab Switch
		const bool bTabLeft =
			(PC && PC->WasInputKeyJustPressed(EKeys::Q)) ||
			(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_LeftShoulder)) ||
			SdlJustPressed(JAK_BTN_L1);
		const bool bTabRight =
			(PC && PC->WasInputKeyJustPressed(EKeys::E)) ||
			(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_RightShoulder)) ||
			SdlJustPressed(JAK_BTN_R1);
		if (bTabLeft)
		{
			ActiveMenuTab = (ActiveMenuTab + 2) % 3;
			SelectedIndex = 0;
		}
		else if (bTabRight)
		{
			ActiveMenuTab = (ActiveMenuTab + 1) % 3;
			SelectedIndex = 0;
		}

		// Analog stick navigation (SDL takes precedence when connected)
		int32 StickYDir = 0;
		int32 StickXDir = 0;
		if (bUseSdlCtrl)
		{
			if (Frame.world.sdl_left_y < 60) StickYDir = -1;
			else if (Frame.world.sdl_left_y > 195) StickYDir = 1;
			if (Frame.world.sdl_left_x < 60) StickXDir = -1;
			else if (Frame.world.sdl_left_x > 195) StickXDir = 1;
		}
		else if (PC)
		{
			const float GX = PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftX);
			const float GY = PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftY);
			if (GY > 0.55f) StickYDir = -1;
			else if (GY < -0.55f) StickYDir = 1;
			if (GX < -0.55f) StickXDir = -1;
			else if (GX > 0.55f) StickXDir = 1;
		}

		const double Now = FPlatformTime::Seconds();
		const bool bNavUp =
			(PC && (PC->WasInputKeyJustPressed(EKeys::Up) || PC->WasInputKeyJustPressed(EKeys::W))) ||
			(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Up)) ||
			SdlJustPressed(JAK_BTN_DUP) ||
			(StickYDir == -1 && (PrevStickYDir != -1 || (Now - LastStickRepeatTime) > 0.22));
		const bool bNavDown =
			(PC && (PC->WasInputKeyJustPressed(EKeys::Down) || PC->WasInputKeyJustPressed(EKeys::S))) ||
			(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Down)) ||
			SdlJustPressed(JAK_BTN_DDOWN) ||
			(StickYDir == 1 && (PrevStickYDir != 1 || (Now - LastStickRepeatTime) > 0.22));
		const bool bNavLeft =
			(PC && (PC->WasInputKeyJustPressed(EKeys::Left) || PC->WasInputKeyJustPressed(EKeys::A))) ||
			(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Left)) ||
			SdlJustPressed(JAK_BTN_DLEFT) ||
			(StickXDir == -1 && (PrevStickXDir != -1 || (Now - LastStickRepeatTime) > 0.22));
		const bool bNavRight =
			(PC && (PC->WasInputKeyJustPressed(EKeys::Right) || PC->WasInputKeyJustPressed(EKeys::D))) ||
			(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right)) ||
			SdlJustPressed(JAK_BTN_DRIGHT) ||
			(StickXDir == 1 && (PrevStickXDir != 1 || (Now - LastStickRepeatTime) > 0.22));

		if (bNavUp || bNavDown || bNavLeft || bNavRight)
		{
			LastStickRepeatTime = Now;
		}
		if (bNavUp)   SelectedIndex = (SelectedIndex - 1 + RowCount) % RowCount;
		if (bNavDown) SelectedIndex = (SelectedIndex + 1) % RowCount;

		PrevStickYDir = StickYDir;
		PrevStickXDir = StickXDir;

		const bool bConfirmKey =
			(PC && (PC->WasInputKeyJustPressed(EKeys::Enter) || PC->WasInputKeyJustPressed(EKeys::SpaceBar))) ||
			(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom)) ||
			SdlJustPressed(JAK_BTN_CROSS);
		const bool bBack =
			(PC && PC->WasInputKeyJustPressed(EKeys::RightMouseButton)) ||
			(!bUseSdlCtrl && PC && PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Right)) ||
			SdlJustPressed(JAK_BTN_CIRCLE);

		if (bBack)
		{
			SetMenuOpen(PC, Bridge, false);
		}
		else if (bConfirmKey)
		{
			HandleMenuAction(PC, Bridge, 1, true);
		}
		else if (bNavLeft && IsValueRow(ActiveMenuTab, SelectedIndex))
		{
			HandleMenuAction(PC, Bridge, -1, false);
		}
		else if (bNavRight && IsValueRow(ActiveMenuTab, SelectedIndex))
		{
			HandleMenuAction(PC, Bridge, 1, false);
		}
	}
	else if (!bMenuOpen)
	{
		PrevStickYDir = 0;
		PrevStickXDir = 0;
	}

	if (bWarpGateMenuOpen && !bJustClosedWarpGate && !bMenuOpen && PC)
	{
		TArray<FWarpGateDest> Dests = BuildWarpGateDestinations(Bridge, FindWorldManager());
		const int32 DestCount = Dests.Num();
		if (DestCount > 0)
		{
			WarpGateSelectedIdx = FMath::Clamp(WarpGateSelectedIdx, 0, DestCount - 1);
			const bool bNavUpW =
				PC->WasInputKeyJustPressed(EKeys::Up) || PC->WasInputKeyJustPressed(EKeys::W) ||
				(!bUseSdlCtrl && PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Up)) ||
				SdlJustPressed(JAK_BTN_DUP);
			const bool bNavDownW =
				PC->WasInputKeyJustPressed(EKeys::Down) || PC->WasInputKeyJustPressed(EKeys::S) ||
				(!bUseSdlCtrl && PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Down)) ||
				SdlJustPressed(JAK_BTN_DDOWN);
			const bool bConfirmW =
				PC->WasInputKeyJustPressed(EKeys::Enter) || PC->WasInputKeyJustPressed(EKeys::SpaceBar) ||
				PC->WasInputKeyJustPressed(EKeys::F) ||
				(!bUseSdlCtrl && PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom)) ||
				SdlJustPressed(JAK_BTN_CROSS);
			const bool bCancelW =
				PC->WasInputKeyJustPressed(EKeys::RightMouseButton) ||
				(!bUseSdlCtrl && PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Right)) ||
				SdlJustPressed(JAK_BTN_CIRCLE);

			if (bNavUpW)   WarpGateSelectedIdx = (WarpGateSelectedIdx - 1 + DestCount) % DestCount;
			if (bNavDownW) WarpGateSelectedIdx = (WarpGateSelectedIdx + 1) % DestCount;
			if (bCancelW)
			{
				bWarpGateMenuOpen = false;
				Bridge->SetMenuPaused(false);
			}
			else if (bConfirmW)
			{
				const FWarpGateDest& Chosen = Dests[WarpGateSelectedIdx];
				if (Chosen.bUnlocked)
				{
					bWarpGateMenuOpen = false;
					Bridge->SetMenuPaused(false);
					if (Chosen.bPlayOpeningCutscene)
					{
						Bridge->TransitionToTrilogyChapterWithMode(GetWorld(), Chosen.Game, EJakLaunchMode::NewGameCutscenes, FString());
					}
					else if (Chosen.Game == Bridge->GetActiveGameId())
					{
						Bridge->SendContinueWarp(Chosen.ContinueName);
					}
					else
					{
						Bridge->TransitionToTrilogyChapterWithMode(GetWorld(), Chosen.Game, EJakLaunchMode::FastSandbox, Chosen.ContinueName);
					}
				}
			}
		}
		else
		{
			bWarpGateMenuOpen = false;
			Bridge->SetMenuPaused(false);
		}
	}
	else if (!bMenuOpen && !bGoalRingOpen && !bWarpGateMenuOpen && Frame.camera.is_cutscene == 0 && PC)
	{
		const bool bBoatZoomerOn = (Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) != 0;
		if (Bridge->GetActiveGameId() == EJakGameId::Jak1)
		{
			if (bBoatZoomerOn)
			{
				if (PC->WasInputKeyJustPressed(EKeys::B) ||
					PC->WasInputKeyJustPressed(EKeys::E) ||
					SdlJustPressed(JAK_BTN_TRIANGLE))
				{
					Bridge->SendBoatZoomerMode(0);
				}
			}
			else if (PC->WasInputKeyJustPressed(EKeys::B) ||
				(bPlayerNearFishermansBoat && (PC->WasInputKeyJustPressed(EKeys::E) ||
					PC->WasInputKeyJustPressed(EKeys::RightMouseButton) ||
					SdlJustPressed(JAK_BTN_CIRCLE))))
			{
				Bridge->SendBoatZoomerMode(1);
			}
		}
		if (PC->WasInputKeyJustPressed(EKeys::Z))
		{
			const bool bDarkOn = (Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_DARK_SURGE) != 0;
			Bridge->SendTrilogyPower(bDarkOn ? TEXT("dark:0") : TEXT("dark:1"));
		}
		if (PC->WasInputKeyJustPressed(EKeys::X))
		{
			const bool bFreezeOn = (Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_LIGHT_FREEZE) != 0;
			Bridge->SendTrilogyPower(bFreezeOn ? TEXT("freeze:0") : TEXT("freeze:1"));
		}
		if (PC->WasInputKeyJustPressed(EKeys::G))
		{
			const bool bGlideOn = (Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_LIGHT_GLIDE) != 0;
			Bridge->SendTrilogyPower(bGlideOn ? TEXT("glide:0") : TEXT("glide:1"));
		}
		const bool bSpaceHeld = PC->IsInputKeyDown(EKeys::SpaceBar);
		if (bSpaceHeld)
		{
			GlideSpaceHoldSec += RenderDelta;
			if (!bGlideSpaceActive && GlideSpaceHoldSec >= 0.35f &&
				(Frame.world.active_trilogy_flags & JAK_TRILOGY_FLAG_LIGHT_GLIDE) == 0)
			{
				bGlideSpaceActive = true;
				Bridge->SendTrilogyPower(TEXT("glide:1"));
			}
		}
		else
		{
			GlideSpaceHoldSec = 0.0f;
			if (bGlideSpaceActive)
			{
				bGlideSpaceActive = false;
				Bridge->SendTrilogyPower(TEXT("glide:0"));
			}
		}

		if (!bBoatZoomerOn)
		{
			if (AJakBridgeWorldManager* WM = FindWorldManager())
			{
				FString GateLabel, StoryLabel;
				EJakGameId TargetGame = EJakGameId::Jak2;
				EJakGameId StoryNextGame = EJakGameId::Jak2;
				bool bStoryDevOnly = false;
				const bool bNearGate = WM->IsNearRiftGate(GateLabel, TargetGame);
				const bool bAtStorySpot = WM->IsAtStoryProgressionSpot(StoryLabel, StoryNextGame, bStoryDevOnly);
				if (bNearGate)
				{
					if (bAtStorySpot && PC->WasInputKeyJustPressed(EKeys::P))
					{
						Bridge->TransitionToTrilogyChapterWithMode(GetWorld(), StoryNextGame, EJakLaunchMode::NewGameCutscenes, FString());
					}
					else if (PC->WasInputKeyJustPressed(EKeys::F) || SdlJustPressed(JAK_BTN_TRIANGLE))
					{
						bWarpGateMenuOpen = true;
						WarpGateSelectedIdx = 0;
						Bridge->SetMenuPaused(true);
					}
				}
				else if (bAtStorySpot)
				{
					if (PC->WasInputKeyJustPressed(EKeys::F) || SdlJustPressed(JAK_BTN_TRIANGLE))
					{
						Bridge->TransitionToTrilogyChapterWithMode(GetWorld(), StoryNextGame, EJakLaunchMode::NewGameCutscenes, FString());
					}
				}
			}
		}
	}

	PrevSdlButtons = CurrSdl;

	if (!Bridge->IsOriginalMenuOrTitleOpen())
	{
		DrawInGameHUD(Frame, Bridge, UE_Fps, CtrlName, bHudRevealPressed);
	}
	UpdateAndDrawOgOverlay(Bridge, Frame);
	HandleOriginalMenuOverlayUX(PC, Bridge, Frame);
	DrawTrilogyGameplayOverlays(Frame, Bridge);
	if (bWarpGateMenuOpen)
	{
		DrawWarpGateOverlay(Bridge);
	}

	if (bMenuOpen)
	{
		RefreshMenuWidget(Frame, Bridge, CtrlName);
	}
	else if (bGoalRingOpen && !(bOverlayActive && OgOverlayModeIdx != 2))
	{
		DrawProgressRingMenu(Frame);
	}
}

void AJakBridgeHUD::UpdateAndDrawOgOverlay(UJakBridgeSubsystem* Bridge, const JakBridgeFrameSlot& Frame)
{
	if (!Bridge || !Canvas)
	{
		return;
	}
	if (Bridge->IsAmbientLauncherMode() || OgOverlayModeIdx == 2)
	{
		bOverlayActive = false;
		return;
	}

	uint32 NewW = 0;
	uint32 NewH = 0;
	bool bNewActive = false;
	if (Bridge->CopyLatestOverlay(OverlayScratchRGBA, NewW, NewH, bNewActive, LastOverlaySeq))
	{
		bOverlayActive = bNewActive;
		if (bNewActive && NewW > 0 && NewH > 0)
		{
			if (!OverlayTexture || OverlayTexW != NewW || OverlayTexH != NewH)
			{
				OverlayTexture = UTexture2D::CreateTransient(NewW, NewH, PF_R8G8B8A8, TEXT("JakOgOverlayTex"));
				if (OverlayTexture)
				{
					OverlayTexture->Filter = TF_Bilinear;
					OverlayTexture->SRGB = true;
					OverlayTexture->UpdateResource();
					OverlayTexW = NewW;
					OverlayTexH = NewH;
				}
			}

			if (OverlayTexture && OverlayTexture->GetResource() &&
				OverlayScratchRGBA.Num() == static_cast<int32>(NewW * NewH * 4u))
			{
				FTextureResource* TexRes = OverlayTexture->GetResource();
				TArray<uint8> UploadCopy = OverlayScratchRGBA;
				ENQUEUE_RENDER_COMMAND(UpdateJakOverlayTex)(
					[TexRes, Data = MoveTemp(UploadCopy), NewW, NewH](FRHICommandListImmediate& RHICmdList)
					{
						if (FRHITexture* RHI = TexRes ? TexRes->GetTexture2DRHI() : nullptr)
						{
							const FUpdateTextureRegion2D Region(0, 0, 0, 0, NewW, NewH);
							RHICmdList.UpdateTexture2D(RHI, 0, Region, NewW * 4u, Data.GetData());
						}
					});
			}
		}
	}

	if (bOverlayActive && OverlayTexture && OverlayTexture->GetResource())
	{
		FCanvasTileItem Tile(
			FVector2D(0.0f, 0.0f),
			OverlayTexture->GetResource(),
			FVector2D(Canvas->ClipX, Canvas->ClipY),
			FLinearColor::White);
		Tile.BlendMode = SE_BLEND_AlphaComposite;
		Canvas->DrawItem(Tile);
	}
}

void AJakBridgeHUD::MountOgPillBar(APlayerController* PC, UJakBridgeSubsystem* Bridge)
{
	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport || OgPillBarViewportHost.IsValid() || !Bridge)
	{
		return;
	}

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	static FButtonStyle PillBtnStyle;
	static bool bInitStyle = false;
	if (!bInitStyle)
	{
		bInitStyle = true;
		PillBtnStyle = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder");
		FSlateBrush BNorm = *WhiteBrush;
		BNorm.TintColor = FSlateColor(FLinearColor(0.02f, 0.03f, 0.055f, 0.88f));
		FSlateBrush BHov = *WhiteBrush;
		BHov.TintColor = FSlateColor(FLinearColor(0.91f, 0.725f, 0.28f, 0.34f));
		FSlateBrush BPress = *WhiteBrush;
		BPress.TintColor = FSlateColor(FLinearColor(0.91f, 0.725f, 0.28f, 0.56f));
		PillBtnStyle.SetNormal(BNorm);
		PillBtnStyle.SetHovered(BHov);
		PillBtnStyle.SetPressed(BPress);
		PillBtnStyle.SetNormalPadding(FMargin(0.0f));
		PillBtnStyle.SetPressedPadding(FMargin(0.0f));
	}

	struct FPillDef
	{
		const TCHAR* Label;
		uint16 BtnMask;
		int32 Special;
	};
	static const FPillDef kPills[] = {
		{ TEXT("PREV"),          JAK_BTN_DLEFT,    0 },
		{ TEXT("NEXT"),          JAK_BTN_DRIGHT,   0 },
		{ TEXT("UP"),            JAK_BTN_DUP,      0 },
		{ TEXT("DOWN"),          JAK_BTN_DDOWN,    0 },
		{ TEXT("SELECT"),        JAK_BTN_CROSS,    0 },
		{ TEXT("BACK"),          JAK_BTN_TRIANGLE, 0 },
		{ TEXT("RESUME - ESC"),  0,                3 },
		{ TEXT("SETTINGS - F1"), 0,                1 },
		{ TEXT("LOBBY"),         0,                2 },
	};

	const FSlateFontInfo PillFont = JakStyleHelpers::GetMenuDisplayFont(14.0f, true);
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	for (int32 i = 0; i < UE_ARRAY_COUNT(kPills); ++i)
	{
		const FPillDef& Def = kPills[i];
		const uint16 Mask = Def.BtnMask;
		const int32 Special = Def.Special;
		Row->AddSlot()
		.AutoWidth()
		.Padding(FMargin(i == 0 ? 0.0f : 8.0f, 0.0f, 0.0f, 0.0f))
		[
			SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(kColTeal)
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 2.0f))
			[
				SNew(SButton)
				.ButtonStyle(&PillBtnStyle)
				.IsFocusable(false)
				.ContentPadding(FMargin(14.0f, 6.0f))
				.OnClicked_Lambda([WeakThis = TWeakObjectPtr<AJakBridgeHUD>(this), Mask, Special]() -> FReply
				{
					AJakBridgeHUD* Self = WeakThis.Get();
					if (!Self)
					{
						return FReply::Handled();
					}
					UGameInstance* GI = Self->GetGameInstance();
					UJakBridgeSubsystem* B = GI ? GI->GetSubsystem<UJakBridgeSubsystem>() : nullptr;
					APlayerController* OwnPC = Self->GetOwningPlayerController();
					if (Special == 1)
					{
						Self->SetMenuOpen(OwnPC, B, true);
					}
					else if (Special == 2)
					{
						if (B) B->StopBridge();
						if (UWorld* W = Self->GetWorld())
						{
							UGameplayStatics::OpenLevel(W, FName(TEXT("/Game/Maps/L_JakTrilogy_Launcher")));
						}
					}
					else if (Special == 3)
					{
						if (B) B->PulseOpenGoalStart();
					}
					else if (B && Mask != 0)
					{
						B->PulseOriginalMenuButton(Mask, 3);
					}
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(Def.Label))
					.Font(PillFont)
					.ColorAndOpacity(kColGold)
					.ShadowOffset(FVector2D(1.0f, 1.5f))
					.ShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.90f))
				]
			]
		];
	}

	OgPillBarViewportHost = SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 22.0f))
		[
			Row
		];
	Viewport->AddViewportWidgetContent(OgPillBarViewportHost.ToSharedRef(), 95);
}

void AJakBridgeHUD::UnmountOgPillBar()
{
	if (UWorld* World = GetWorld())
	{
		if (UGameViewportClient* Viewport = World->GetGameViewport())
		{
			if (OgPillBarViewportHost.IsValid())
			{
				Viewport->RemoveViewportWidgetContent(OgPillBarViewportHost.ToSharedRef());
			}
		}
	}
	OgPillBarViewportHost.Reset();
}

void AJakBridgeHUD::HandleOriginalMenuOverlayUX(APlayerController* PC, UJakBridgeSubsystem* Bridge, const JakBridgeFrameSlot& Frame)
{
	const bool bOgInteractive = Bridge && !bMenuOpen && Bridge->IsOriginalMenuOrTitleOpen();
	if (bOgInteractive != bOgMenuCursorActive)
	{
		bOgMenuCursorActive = bOgInteractive;
		if (bOgInteractive)
		{
			MountOgPillBar(PC, Bridge);
			if (PC)
			{
				PC->SetShowMouseCursor(true);
				FInputModeGameAndUI Mode;
				Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
				Mode.SetHideCursorDuringCapture(false);
				PC->SetInputMode(Mode);
			}
		}
		else
		{
			UnmountOgPillBar();
			if (PC && !bMenuOpen)
			{
				PC->SetShowMouseCursor(false);
				FInputModeGameOnly Mode;
				PC->SetInputMode(Mode);
			}
		}
	}

	if (!bOgInteractive || !PC || !Canvas)
	{
		return;
	}

	float MX = -1.0f;
	float MY = -1.0f;
	const bool bHasMouse = PC->GetMousePosition(MX, MY);
	const float CanvasW = Canvas->ClipX;
	const float CanvasH = Canvas->ClipY;
	// Click outside the bottom pill zone navigates the PS2 menu ring directly
	if (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton) && bHasMouse && CanvasW > 1.0f && MY < (CanvasH - 72.0f))
	{
		const float FracX = MX / CanvasW;
		if (FracX < 0.28f)
		{
			Bridge->PulseOriginalMenuButton(JAK_BTN_DLEFT, 3);
		}
		else if (FracX > 0.72f)
		{
			Bridge->PulseOriginalMenuButton(JAK_BTN_DRIGHT, 3);
		}
		else
		{
			Bridge->PulseOriginalMenuButton(JAK_BTN_CROSS, 3);
		}
	}
	else if (PC->WasInputKeyJustPressed(EKeys::RightMouseButton))
	{
		Bridge->PulseOriginalMenuButton(JAK_BTN_TRIANGLE, 3);
	}
	else if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp))
	{
		Bridge->PulseOriginalMenuButton(JAK_BTN_DUP, 2);
	}
	else if (PC->WasInputKeyJustPressed(EKeys::MouseScrollDown))
	{
		Bridge->PulseOriginalMenuButton(JAK_BTN_DDOWN, 2);
	}
}

void AJakBridgeHUD::DrawTrilogyGameplayOverlays(const JakBridgeFrameSlot& Frame, UJakBridgeSubsystem* Bridge)
{
	if (!Canvas || bMenuOpen || bOverlayActive || Frame.world.progress_active != 0 || Frame.world.master_mode != JAK_MODE_GAME)
	{
		return;
	}
	if (Bridge && Bridge->GetActiveGameId() == EJakGameId::JakX && OgOverlayModeIdx != 2)
	{
		return;
	}
	const float CanvasW = Canvas->ClipX;
	const float CanvasH = Canvas->ClipY;
	const uint32 TFlags = Frame.world.active_trilogy_flags;

	auto DrawBox = [this](const FLinearColor& Col, float X, float Y, float W, float H)
	{
		FCanvasTileItem Item(FVector2D(X, Y), FVector2D(W, H), Col);
		Item.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Item);
	};

	if ((TFlags & JAK_TRILOGY_FLAG_LIGHT_FREEZE) != 0)
	{
		const FLinearColor FreezeCol(0.65f, 0.88f, 1.0f, 0.16f);
		DrawBox(FreezeCol, 0.0f, 0.0f, CanvasW, 18.0f);
		DrawBox(FreezeCol, 0.0f, CanvasH - 18.0f, CanvasW, 18.0f);
		DrawBox(FreezeCol, 0.0f, 18.0f, 18.0f, CanvasH - 36.0f);
		DrawBox(FreezeCol, CanvasW - 18.0f, 18.0f, 18.0f, CanvasH - 36.0f);

		DrawBox(kColObsidianDeep, CanvasW * 0.5f - 175.0f, 56.0f, 350.0f, 30.0f);
		DrawText(TEXT("LIGHT JAK FLASH FREEZE (0.5x TIME)   [X]"),
			FLinearColor(0.75f, 0.94f, 1.0f, 1.0f), CanvasW * 0.5f - 156.0f, 62.0f, GEngine->GetSmallFont(), 0.92f);
	}

	if ((TFlags & JAK_TRILOGY_FLAG_DARK_SURGE) != 0)
	{
		DrawBox(kColObsidianDeep, 24.0f, CanvasH - 96.0f, 250.0f, 28.0f);
		DrawBox(FLinearColor(0.68f, 0.14f, 1.0f, 1.0f), 24.0f, CanvasH - 96.0f, 4.0f, 28.0f);
		DrawText(TEXT("DARK JAK SURGE   [Z]"),
			FLinearColor(0.84f, 0.52f, 1.0f, 1.0f), 38.0f, CanvasH - 90.0f, GEngine->GetSmallFont(), 0.92f);
	}

	if ((TFlags & JAK_TRILOGY_FLAG_LIGHT_GLIDE) != 0)
	{
		DrawBox(kColObsidianDeep, 24.0f, CanvasH - 62.0f, 250.0f, 28.0f);
		DrawBox(kColGold, 24.0f, CanvasH - 62.0f, 4.0f, 28.0f);
		DrawText(TEXT("LIGHT JAK GLIDE   [G / SPACE]"),
			kColGold, 38.0f, CanvasH - 56.0f, GEngine->GetSmallFont(), 0.92f);
	}

	if ((TFlags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) != 0)
	{
		const float Kmh = FMath::Abs(Frame.world.boat_speed_mps) * 3.6f;
		const float Bw = 600.0f;
		const float Bx = (CanvasW - Bw) * 0.5f;
		const float By = CanvasH - 92.0f;
		DrawBox(kColObsidianDeep, Bx, By, Bw, 34.0f);
		DrawBox(kColTeal, Bx, By, Bw, 3.0f);
		DrawText(FString::Printf(TEXT("ZOOMER BOAT   %.0f km/h   |   [L1/R1/Shift] Boost   |   [Space/X] Hop   |   [B / E / Triangle] Exit"), Kmh),
			kColParchment, Bx + 16.0f, By + 8.0f, GEngine->GetMediumFont(), 0.90f);
	}

	if (!bWarpGateMenuOpen && (TFlags & JAK_TRILOGY_FLAG_BOAT_ZOOMER) == 0)
	{
		if (AJakBridgeWorldManager* WM = FindWorldManager())
		{
			FString GateLabel, StoryLabel;
			EJakGameId TargetGame = EJakGameId::Jak2;
			EJakGameId StoryNextGame = EJakGameId::Jak2;
			bool bStoryDevOnly = false;
			const bool bNearGate = WM->IsNearRiftGate(GateLabel, TargetGame);
			const bool bAtStorySpot = WM->IsAtStoryProgressionSpot(StoryLabel, StoryNextGame, bStoryDevOnly);
			const FString DevSuffix = bStoryDevOnly ? TEXT("  [DEV]") : TEXT("");

			const float Gw = 540.0f;
			const float Gx = (CanvasW - Gw) * 0.5f;
			const float Gy = CanvasH - 146.0f;

			if (bAtStorySpot && !bNearGate)
			{
				DrawBox(kColObsidianDeep, Gx, Gy, Gw, 38.0f);
				DrawBox(kColGold, Gx, Gy, Gw, 3.0f);
				DrawText(FString::Printf(TEXT("[ F / Triangle ]  %s%s"), *StoryLabel, *DevSuffix),
					kColGold, Gx + 18.0f, Gy + 9.0f, GEngine->GetMediumFont(), 0.96f);
			}
			else if (bAtStorySpot && bNearGate)
			{
				const float Uy = Gy - 46.0f;
				DrawBox(kColObsidianDeep, Gx, Uy, Gw, 38.0f);
				DrawBox(kColTeal, Gx, Uy, Gw, 3.0f);
				DrawText(FString::Printf(TEXT("[ P ]  %s%s"), *StoryLabel, *DevSuffix),
					kColGold, Gx + 18.0f, Uy + 9.0f, GEngine->GetMediumFont(), 0.96f);

				DrawBox(kColObsidianDeep, Gx, Gy, Gw, 38.0f);
				DrawBox(kColGold, Gx, Gy, Gw, 3.0f);
				DrawText(TEXT("[ F / Triangle ]  Use Warp Gate (Unlocked Travel + Story Next)"),
					kColGold, Gx + 18.0f, Gy + 9.0f, GEngine->GetMediumFont(), 0.94f);
			}
			else if (bNearGate)
			{
				DrawBox(kColObsidianDeep, Gx, Gy, Gw, 38.0f);
				DrawBox(kColGold, Gx, Gy, Gw, 3.0f);
				DrawText(TEXT("[ F / Triangle ]  Use Warp Gate (Unlocked Travel)"),
					kColGold, Gx + 18.0f, Gy + 9.0f, GEngine->GetMediumFont(), 0.98f);
			}
		}
	}
}

void AJakBridgeHUD::DrawWarpGateOverlay(UJakBridgeSubsystem* Bridge)
{
	if (!Canvas || !Bridge)
	{
		return;
	}

	const TArray<FWarpGateDest> Rows = BuildWarpGateDestinations(Bridge, FindWorldManager());
	int32 UnlockedCount = 0;
	for (const FWarpGateDest& R : Rows)
	{
		if (R.bUnlocked)
		{
			UnlockedCount++;
		}
	}

	const float CanvasW = Canvas->ClipX;
	const float CanvasH = Canvas->ClipY;
	const float PanelW = 700.0f;
	const float RowH = 34.0f;
	const float PanelH = 126.0f + Rows.Num() * RowH + 44.0f;
	const float Px = (CanvasW - PanelW) * 0.5f;
	const float Py = FMath::Max(24.0f, (CanvasH - PanelH) * 0.5f);

	auto DrawBox = [this](const FLinearColor& Col, float X, float Y, float W, float H)
	{
		FCanvasTileItem Item(FVector2D(X, Y), FVector2D(W, H), Col);
		Item.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Item);
	};

	DrawBox(FLinearColor(0.01f, 0.015f, 0.025f, 0.72f), 0.0f, 0.0f, CanvasW, CanvasH);
	DrawBox(kColObsidianDeep, Px, Py, PanelW, PanelH);
	DrawBox(kColGold, Px, Py, PanelW, 3.0f);
	DrawBox(kColGold, Px, Py + PanelH - 2.0f, PanelW, 2.0f);

	DrawText(TEXT("PRECURSOR WARP GATE  —  UNLOCKED DESTINATIONS"),
		kColGold, Px + 22.0f, Py + 18.0f, GEngine->GetLargeFont(), 1.0f);
	DrawText(FString::Printf(TEXT("%d / %d Destinations Unlocked   (Dev Mode [F9] unlocks all for testing)"),
		UnlockedCount, Rows.Num()),
		kColTeal, Px + 22.0f, Py + 48.0f, GEngine->GetSmallFont(), 0.92f);

	const int32 Sel = FMath::Clamp(WarpGateSelectedIdx, 0, FMath::Max(0, Rows.Num() - 1));
	for (int32 i = 0; i < Rows.Num(); ++i)
	{
		const float Ry = Py + 82.0f + i * RowH;
		const bool bSel = (i == Sel);
		if (bSel)
		{
			DrawBox(FLinearColor(0.91f, 0.725f, 0.28f, 0.20f), Px + 14.0f, Ry, PanelW - 28.0f, RowH - 4.0f);
			DrawBox(kColGold, Px + 14.0f, Ry, 4.0f, RowH - 4.0f);
		}
		else
		{
			DrawBox(FLinearColor(1.0f, 1.0f, 1.0f, 0.03f), Px + 14.0f, Ry, PanelW - 28.0f, RowH - 4.0f);
		}
		const FLinearColor LabelCol = Rows[i].bUnlocked
			? (bSel ? kColGold : kColParchment)
			: FLinearColor(0.48f, 0.52f, 0.58f, 0.85f);
		DrawText(Rows[i].Label, LabelCol, Px + 28.0f, Ry + 6.0f, GEngine->GetMediumFont(), 0.92f);

		const TCHAR* Badge = Rows[i].bPlayOpeningCutscene
			? TEXT("STORY NEXT")
			: (Rows[i].bUnlocked ? TEXT("UNLOCKED") : TEXT("LOCKED"));
		const FLinearColor BadgeCol = Rows[i].bPlayOpeningCutscene
			? kColGold
			: (Rows[i].bUnlocked ? kColTeal : FLinearColor(0.55f, 0.35f, 0.35f, 0.90f));
		DrawText(Badge, BadgeCol, Px + PanelW - 128.0f, Ry + 7.0f, GEngine->GetSmallFont(), 0.90f);
	}

	DrawText(TEXT("[W/S / D-Pad] Select   |   [Enter / F / Cross] Warp   |   [Esc / Circle / RMB] Close"),
		kColMuted, Px + 22.0f, Py + PanelH - 30.0f, GEngine->GetSmallFont(), 0.90f);
}
