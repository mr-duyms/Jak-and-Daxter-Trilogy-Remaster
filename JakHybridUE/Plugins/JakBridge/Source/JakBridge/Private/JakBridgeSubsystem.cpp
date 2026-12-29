#include "JakBridgeSubsystem.h"
#include "JakBridgeModule.h"
#include "JakLobbyScene.h"

#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

#include <atomic>
#include <cstdio>
#include <cstring>

void UJakBridgeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	FMemory::Memzero(CurrFrame);
	FMemory::Memzero(PrevFrame);
	bDevModeEnabled = FParse::Param(FCommandLine::Get(), TEXT("JakDevMode"));
	bAmbientLauncherMode = false;
	if (FParse::Param(FCommandLine::Get(), TEXT("JakNewGame")))
	{
		NextLaunchMode = EJakLaunchMode::NewGameCutscenes;
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("JakOriginalTitle")))
	{
		NextLaunchMode = EJakLaunchMode::OriginalTitle;
	}
	else
	{
		NextLaunchMode = EJakLaunchMode::FastSandbox;
	}
}

void UJakBridgeSubsystem::Deinitialize()
{
	StopBridge();
	Super::Deinitialize();
}

TStatId UJakBridgeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UJakBridgeSubsystem, STATGROUP_Tickables);
}

bool UJakBridgeSubsystem::OpenOrCreateSharedMemory()
{
	if (ShmPtr)
	{
		return true;
	}

	HANDLE hMap = CreateFileMappingW(
		INVALID_HANDLE_VALUE,
		nullptr,
		PAGE_READWRITE,
		0,
		static_cast<DWORD>(sizeof(JakBridgeSharedMemory)),
		JAK_BRIDGE_SHM_NAME);

	if (!hMap)
	{
		UE_LOG(LogJakBridge, Error, TEXT("CreateFileMappingW failed: %lu"), GetLastError());
		return false;
	}

	const bool bAlreadyExists = (GetLastError() == ERROR_ALREADY_EXISTS);
	void* View = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(JakBridgeSharedMemory));
	if (!View)
	{
		UE_LOG(LogJakBridge, Error, TEXT("MapViewOfFile failed: %lu"), GetLastError());
		CloseHandle(hMap);
		return false;
	}

	ShmHandle = hMap;
	ShmPtr = static_cast<JakBridgeSharedMemory*>(View);
	FrameEventHandle = CreateEventW(nullptr, 0, 0, JAK_BRIDGE_EVENT_FRAME_READY);

	if (!bAlreadyExists || ShmPtr->magic != JAK_BRIDGE_MAGIC || ShmPtr->version != JAK_BRIDGE_VERSION)
	{
		std::memset(ShmPtr, 0, sizeof(JakBridgeSharedMemory));
		ShmPtr->magic = JAK_BRIDGE_MAGIC;
		ShmPtr->version = JAK_BRIDGE_VERSION;
		ShmPtr->published_slot.store(0, std::memory_order_relaxed);
		ShmPtr->ue_reading_slot.store(0xFFFFFFFFu, std::memory_order_relaxed);
	}

	ShmPtr->input.ue_pid = GetCurrentProcessId();
	ShmPtr->input.flags = JAK_INPUT_UE_CONNECTED;
	ShmPtr->input.buttons = 0;
	ShmPtr->input.left_x = 127;
	ShmPtr->input.left_y = 127;
	ShmPtr->input.right_x = 127;
	ShmPtr->input.right_y = 127;
	std::memset(ShmPtr->input.pressure, 0, sizeof(ShmPtr->input.pressure));

	if (!OverlayShmPtr)
	{
		HANDLE hOv = CreateFileMappingW(
			INVALID_HANDLE_VALUE,
			nullptr,
			PAGE_READWRITE,
			0,
			static_cast<DWORD>(sizeof(JakBridgeOverlayShared)),
			JAK_BRIDGE_OVERLAY_SHM_NAME);
		if (hOv)
		{
			const bool bOvExists = (GetLastError() == ERROR_ALREADY_EXISTS);
			void* OvView = MapViewOfFile(hOv, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(JakBridgeOverlayShared));
			if (OvView)
			{
				OverlayShmHandle = hOv;
				OverlayShmPtr = static_cast<JakBridgeOverlayShared*>(OvView);
				if (!bOvExists || OverlayShmPtr->magic != JAK_BRIDGE_MAGIC || OverlayShmPtr->version != JAK_BRIDGE_VERSION)
				{
					std::memset(OverlayShmPtr, 0, sizeof(JakBridgeOverlayShared));
					OverlayShmPtr->magic = JAK_BRIDGE_MAGIC;
					OverlayShmPtr->version = JAK_BRIDGE_VERSION;
					OverlayShmPtr->write_slot.store(0, std::memory_order_relaxed);
					OverlayShmPtr->published_seq.store(0, std::memory_order_relaxed);
				}
			}
			else
			{
				UE_LOG(LogJakBridge, Warning, TEXT("MapViewOfFile(Overlay) failed: %lu"), GetLastError());
				CloseHandle(hOv);
			}
		}
		else
		{
			UE_LOG(LogJakBridge, Warning, TEXT("CreateFileMappingW(Overlay) failed: %lu"), GetLastError());
		}
	}

	if (!EyesShmPtr)
	{
		HANDLE hEyes = CreateFileMappingW(
			INVALID_HANDLE_VALUE,
			nullptr,
			PAGE_READWRITE,
			0,
			static_cast<DWORD>(sizeof(JakBridgeEyesShared)),
			JAK_BRIDGE_EYES_SHM_NAME);
		if (hEyes)
		{
			const bool bEyesExists = (GetLastError() == ERROR_ALREADY_EXISTS);
			void* EyesView = MapViewOfFile(hEyes, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(JakBridgeEyesShared));
			if (EyesView)
			{
				EyesShmHandle = hEyes;
				EyesShmPtr = static_cast<JakBridgeEyesShared*>(EyesView);
				if (!bEyesExists || EyesShmPtr->magic != JAK_BRIDGE_MAGIC || EyesShmPtr->version != JAK_BRIDGE_VERSION)
				{
					std::memset(EyesShmPtr, 0, sizeof(JakBridgeEyesShared));
					EyesShmPtr->magic = JAK_BRIDGE_MAGIC;
					EyesShmPtr->version = JAK_BRIDGE_VERSION;
					EyesShmPtr->seq.store(0, std::memory_order_relaxed);
					EyesShmPtr->valid_mask.store(0, std::memory_order_relaxed);
				}
			}
			else
			{
				UE_LOG(LogJakBridge, Warning, TEXT("MapViewOfFile(Eyes) failed: %lu"), GetLastError());
				CloseHandle(hEyes);
			}
		}
		else
		{
			UE_LOG(LogJakBridge, Warning, TEXT("CreateFileMappingW(Eyes) failed: %lu"), GetLastError());
		}
	}

	if (!CarTexShmPtr)
	{
		HANDLE hCt = CreateFileMappingW(
			INVALID_HANDLE_VALUE,
			nullptr,
			PAGE_READWRITE,
			0,
			static_cast<DWORD>(sizeof(JakBridgeCarTexShared)),
			JAK_BRIDGE_CARTEX_SHM_NAME);
		if (hCt)
		{
			const bool bCtExists = (GetLastError() == ERROR_ALREADY_EXISTS);
			void* CtView = MapViewOfFile(hCt, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(JakBridgeCarTexShared));
			if (CtView)
			{
				CarTexShmHandle = hCt;
				CarTexShmPtr = static_cast<JakBridgeCarTexShared*>(CtView);
				if (!bCtExists || CarTexShmPtr->magic != JAK_BRIDGE_MAGIC || CarTexShmPtr->version != JAK_BRIDGE_VERSION)
				{
					std::memset(CarTexShmPtr, 0, sizeof(JakBridgeCarTexShared));
					CarTexShmPtr->magic = JAK_BRIDGE_MAGIC;
					CarTexShmPtr->version = JAK_BRIDGE_VERSION;
					CarTexShmPtr->global_seq.store(0, std::memory_order_relaxed);
					CarTexShmPtr->slot_count.store(0, std::memory_order_relaxed);
				}
			}
			else
			{
				UE_LOG(LogJakBridge, Warning, TEXT("MapViewOfFile(CarTex) failed: %lu"), GetLastError());
				CloseHandle(hCt);
			}
		}
		else
		{
			UE_LOG(LogJakBridge, Warning, TEXT("CreateFileMappingW(CarTex) failed: %lu"), GetLastError());
		}
	}
	return true;
}

FString UJakBridgeSubsystem::GetGameCliName(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak2: return TEXT("jak2");
		case EJakGameId::Jak3: return TEXT("jak3");
		case EJakGameId::JakX: return TEXT("jakx");
		default:               return TEXT("jak1");
	}
}

static bool HasExtractedGameData(const FString& DataDir, const FString& CliName)
{
	if (DataDir.IsEmpty())
	{
		return false;
	}
	return FPaths::DirectoryExists(FPaths::Combine(DataDir, TEXT("out"), CliName, TEXT("iso")))
		|| FPaths::DirectoryExists(FPaths::Combine(DataDir, TEXT("iso_data"), CliName))
		|| FPaths::DirectoryExists(FPaths::Combine(DataDir, TEXT("iso_data")));
}

static FString ReadOpenGoalLauncherInstallDir()
{
	const FString AppData = FPlatformMisc::GetEnvironmentVariable(TEXT("APPDATA"));
	if (AppData.IsEmpty())
	{
		return FString();
	}
	const FString SettingsPath = FPaths::Combine(AppData, TEXT("OpenGOAL-Launcher"), TEXT("settings.json"));
	FString JsonText;
	if (!FPaths::FileExists(SettingsPath) || !FFileHelper::LoadFileToString(JsonText, *SettingsPath))
	{
		return FString();
	}
	TSharedPtr<FJsonObject> RootObj;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (FJsonSerializer::Deserialize(Reader, RootObj) && RootObj.IsValid())
	{
		FString InstallDir;
		if (RootObj->TryGetStringField(TEXT("installationDir"), InstallDir) && !InstallDir.IsEmpty())
		{
			InstallDir.TrimEndInline();
			while (InstallDir.EndsWith(TEXT("\\")) || InstallDir.EndsWith(TEXT("/")))
			{
				InstallDir.LeftChopInline(1);
			}
			return InstallDir;
		}
	}
	return FString();
}

static FString ResolveGameDataDir(const FString& RootDir, const FString& CliName)
{
	TArray<FString> Candidates;
	auto AddCandidate = [&Candidates](const FString& Dir)
	{
		if (!Dir.IsEmpty())
		{
			Candidates.AddUnique(Dir);
		}
	};

	// 1. Explicit environment variable override
	const FString EnvRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("JAK_DATA_ROOT"));
	if (!EnvRoot.IsEmpty())
	{
		AddCandidate(FPaths::Combine(EnvRoot, CliName, TEXT("data")));
		AddCandidate(EnvRoot);
	}

	// 2. Local setup_settings.json written by Setup.ps1
	const FString SettingsPath = FPaths::Combine(RootDir, TEXT("setup_settings.json"));
	FString SettingsText;
	if (FPaths::FileExists(SettingsPath) && FFileHelper::LoadFileToString(SettingsText, *SettingsPath))
	{
		TSharedPtr<FJsonObject> RootObj;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(SettingsText);
		if (FJsonSerializer::Deserialize(Reader, RootObj) && RootObj.IsValid())
		{
			FString ConfiguredDir;
			const FString KeyPerGame = CliName + TEXT("_data_root");
			if (RootObj->TryGetStringField(KeyPerGame, ConfiguredDir))
			{
				AddCandidate(ConfiguredDir);
			}
		}
	}

	// 3. Repo-local gamedata/<game>/data created by Setup.ps1
	AddCandidate(FPaths::Combine(RootDir, TEXT("gamedata"), CliName, TEXT("data")));

	// 4. Custom installationDir configured in the official OpenGOAL Launcher (%APPDATA%\OpenGOAL-Launcher\settings.json)
	const FString LauncherInstallDir = ReadOpenGoalLauncherInstallDir();
	if (!LauncherInstallDir.IsEmpty())
	{
		AddCandidate(FPaths::Combine(LauncherInstallDir, TEXT("active"), CliName, TEXT("data")));
	}

	// 5. Standard OpenGOAL Launcher AppData / LocalAppData folders
	const FString AppData = FPlatformMisc::GetEnvironmentVariable(TEXT("APPDATA"));
	if (!AppData.IsEmpty())
	{
		AddCandidate(FPaths::Combine(AppData, TEXT("OpenGOAL-Launcher"), TEXT("active"), CliName, TEXT("data")));
	}
	const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
	if (!LocalAppData.IsEmpty())
	{
		AddCandidate(FPaths::Combine(LocalAppData, TEXT("OpenGOAL-Launcher"), TEXT("active"), CliName, TEXT("data")));
	}

	// 6. Documents/active/<game>/data fallback
	AddCandidate(FPaths::Combine(FPlatformProcess::UserDir(), TEXT("active"), CliName, TEXT("data")));

	// 7. Repo-local opengoal fallback if ISO data was extracted directly there
	AddCandidate(FPaths::Combine(RootDir, TEXT("opengoal")));

	for (const FString& Cand : Candidates)
	{
		if (HasExtractedGameData(Cand, CliName))
		{
			return Cand;
		}
	}

	return FPaths::Combine(RootDir, TEXT("gamedata"), CliName, TEXT("data"));
}

bool UJakBridgeSubsystem::LaunchOpenGoalProcess(const FString& StartLevel)
{
	const uint32 DesiredGameId = static_cast<uint32>(ActiveGameId);
	// Attach if an external gk.exe --ue-bridge for THIS game is already live and publishing
	if (ShmPtr && ShmPtr->gk_ready == 1 && ShmPtr->gk_pid != 0 && ShmPtr->active_game_id == DesiredGameId)
	{
		HANDLE hExisting = OpenProcess(SYNCHRONIZE, 0, ShmPtr->gk_pid);
		if (hExisting)
		{
			const DWORD waitRes = WaitForSingleObject(hExisting, 0);
			CloseHandle(hExisting);
			if (waitRes == WAIT_TIMEOUT)
			{
				UE_LOG(LogJakBridge, Log, TEXT("Attached to running gk.exe (pid=%u, game=%s)"), ShmPtr->gk_pid, *GetGameCliName(ActiveGameId));
				bWeSpawnedGk = false;
				return true;
			}
		}
	}

	const FString RootDir = GetProjectRootDir();
	FString GkExe = FPaths::Combine(RootDir, TEXT("opengoal/out/build/Release/bin/gk.exe"));
	if (!FPaths::FileExists(GkExe))
	{
		const FString SubmoduleGkExe = FPaths::Combine(RootDir, TEXT("external/opengoal/out/build/Release/bin/gk.exe"));
		if (FPaths::FileExists(SubmoduleGkExe))
		{
			GkExe = SubmoduleGkExe;
		}
	}
	const FString GkWorkDir = FPaths::GetPath(GkExe);
	const FString ConfigDir = FPaths::Combine(RootDir, TEXT("opengoal_config"));
	const FString CliName = GetGameCliName(ActiveGameId);
	const FString ProjDir = ResolveGameDataDir(RootDir, CliName);

	if (!FPaths::FileExists(GkExe))
	{
		LastLaunchError = FString::Printf(
			TEXT("Missing OpenGOAL runtime (gk.exe) at:\n%s\nRun Setup.cmd or re-extract the Core zip."),
			*GkExe);
		UE_LOG(LogJakBridge, Error, TEXT("Missing gk.exe at %s"), *GkExe);
		return false;
	}

	if (!HasExtractedGameData(ProjDir, CliName))
	{
		LastLaunchError = FString::Printf(
			TEXT("No extracted %s game data found.\nChecked: %s (and OpenGOAL Launcher / gamedata folders).\nInstall %s once in the official OpenGOAL Launcher or run Setup [O] / Setup.cmd with your legal PS2 ISO."),
			*CliName.ToUpper(),
			*ProjDir,
			*CliName.ToUpper());
		UE_LOG(LogJakBridge, Error, TEXT("Missing extracted %s game data in %s"), *CliName, *ProjDir);
		return false;
	}

	const EJakLaunchMode Mode = NextLaunchMode;
	NextLaunchMode = EJakLaunchMode::FastSandbox;
	const bool bUseOverlay = !FParse::Param(FCommandLine::Get(), TEXT("JakNoOverlay"));
	FString Params = FString::Printf(
		TEXT("--ue-bridge%s -g %s --proj-path \"%s\" --config-path \"%s\" -- -boot -fakeiso -debug"),
		bUseOverlay ? TEXT(" --ue-overlay") : TEXT(""),
		*CliName,
		*ProjDir,
		*ConfigDir);
	if (Mode == EJakLaunchMode::NewGameCutscenes)
	{
		PendingContinueWarp = TEXT("__new_game__");
	}
	else if (Mode == EJakLaunchMode::OriginalTitle)
	{
		PendingContinueWarp = TEXT("__title_screen__");
	}
	else if (ActiveGameId == EJakGameId::Jak1 && !StartLevel.IsEmpty())
	{
		Params += FString::Printf(TEXT(" -level %s"), *StartLevel);
	}

	UE_LOG(LogJakBridge, Log, TEXT("Launching OpenGOAL headless: %s %s"), *GkExe, *Params);

	const FString JointDumpDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(RootDir, TEXT("tools/joint_dumps")));
	FPlatformMisc::SetEnvironmentVar(TEXT("JAK_JOINT_DUMP_DIR"), *JointDumpDir);

	// Always point gk.exe at the repo's up-to-date shader directory so external read-only
	// OpenGOAL Launcher active/<game>/data directories load Jak X & patched shaders cleanly.
	FString ShaderDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(RootDir, TEXT("opengoal/game/graphics/opengl_renderer/shaders")));
	if (!FPaths::DirectoryExists(ShaderDir))
	{
		const FString AltShaderDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(RootDir, TEXT("external/opengoal/game/graphics/opengl_renderer/shaders")));
		if (FPaths::DirectoryExists(AltShaderDir))
		{
			ShaderDir = AltShaderDir;
		}
	}
	if (FPaths::DirectoryExists(ShaderDir))
	{
		FPlatformMisc::SetEnvironmentVar(TEXT("JAK_SHADER_DIR"), *ShaderDir);
	}

	const bool bHasAudioCapture = !PendingAudioCaptureWavPath.IsEmpty();
	if (bHasAudioCapture)
	{
		FPlatformMisc::SetEnvironmentVar(TEXT("JAK_AUDIO_CAPTURE_WAV"), *PendingAudioCaptureWavPath);
		FPlatformMisc::SetEnvironmentVar(TEXT("JAK_AUDIO_CAPTURE_SEC"), TEXT("26.0"));
		FPlatformMisc::SetEnvironmentVar(TEXT("JAK_AUDIO_CAPTURE_SKIP_SEC"), TEXT("4.5"));
		UE_LOG(LogJakBridge, Log, TEXT("[LobbyAudioCapture] Launching gk.exe with WAV capture -> %s"), *PendingAudioCaptureWavPath);
	}

	uint32 ChildPid = 0;
	GkProcHandle = FPlatformProcess::CreateProc(
		*GkExe,
		*Params,
		true,   // bLaunchDetached
		true,   // bLaunchHidden (no extra console popup)
		true,   // bLaunchReallyHidden
		&ChildPid,
		0,
		*GkWorkDir,
		nullptr);

	if (bHasAudioCapture)
	{
		FPlatformMisc::SetEnvironmentVar(TEXT("JAK_AUDIO_CAPTURE_WAV"), TEXT(""));
		FPlatformMisc::SetEnvironmentVar(TEXT("JAK_AUDIO_CAPTURE_SEC"), TEXT(""));
		FPlatformMisc::SetEnvironmentVar(TEXT("JAK_AUDIO_CAPTURE_SKIP_SEC"), TEXT(""));
		PendingAudioCaptureWavPath.Empty();
	}

	if (!GkProcHandle.IsValid())
	{
		LastLaunchError = FString::Printf(TEXT("Failed to launch gk.exe at:\n%s"), *GkExe);
		UE_LOG(LogJakBridge, Error, TEXT("Failed to launch gk.exe"));
		return false;
	}

	bWeSpawnedGk = true;
	UE_LOG(LogJakBridge, Log, TEXT("Launched gk.exe (pid=%u)"), ChildPid);
	return true;
}

void UJakBridgeSubsystem::CloseSharedMemory()
{
	if (CarTexShmPtr)
	{
		UnmapViewOfFile(CarTexShmPtr);
		CarTexShmPtr = nullptr;
	}
	if (CarTexShmHandle)
	{
		CloseHandle(static_cast<HANDLE>(CarTexShmHandle));
		CarTexShmHandle = nullptr;
	}
	LastCarTexGlobalSeq = 0;
	FMemory::Memzero(CarTexSlotLastSeq, sizeof(CarTexSlotLastSeq));
	FlushRenderingCommands();
	LiveCarTextures.Empty();
	LiveCarTexturesFallback.Empty();
	if (EyesShmPtr)
	{
		UnmapViewOfFile(EyesShmPtr);
		EyesShmPtr = nullptr;
	}
	if (EyesShmHandle)
	{
		CloseHandle(static_cast<HANDLE>(EyesShmHandle));
		EyesShmHandle = nullptr;
	}
	LastEyesSeq = 0;
	ValidEyesMask = 0;
	FMemory::Memzero(LiveEyeSlotAnims, sizeof(LiveEyeSlotAnims));
	if (OverlayShmPtr)
	{
		UnmapViewOfFile(OverlayShmPtr);
		OverlayShmPtr = nullptr;
	}
	if (OverlayShmHandle)
	{
		CloseHandle(static_cast<HANDLE>(OverlayShmHandle));
		OverlayShmHandle = nullptr;
	}
	if (ShmPtr)
	{
		ShmPtr->input.flags &= ~JAK_INPUT_UE_CONNECTED;
		UnmapViewOfFile(ShmPtr);
		ShmPtr = nullptr;
	}
	if (FrameEventHandle)
	{
		CloseHandle(static_cast<HANDLE>(FrameEventHandle));
		FrameEventHandle = nullptr;
	}
	if (ShmHandle)
	{
		CloseHandle(static_cast<HANDLE>(ShmHandle));
		ShmHandle = nullptr;
	}
}

bool UJakBridgeSubsystem::StartBridge(const FString& StartLevel)
{
	return StartBridgeForGame(EJakGameId::Jak1, StartLevel);
}

bool UJakBridgeSubsystem::StartBridgeForGame(EJakGameId InGame, const FString& StartLevel)
{
	StopIsolatedLobbyScene();
	if (bBridgeActive)
	{
		if (ActiveGameId == InGame)
		{
			return true;
		}
		StopBridge();
	}

	ActiveGameId = InGame;
	LastStartLevel = StartLevel;
	GkRestartCount = 0;
	LastRestartAttemptTime = 0.0;
	bGkCrashPendingRestart = false;
	LastGkExitCode = 0;
	LastLaunchError.Empty();

	if (!OpenOrCreateSharedMemory())
	{
		return false;
	}

	if (!LaunchOpenGoalProcess(StartLevel))
	{
		CloseSharedMemory();
		return false;
	}

	bBridgeActive = true;
	bHasCurrFrame = false;
	bHasPrevFrame = false;
	LastNewFrameWallTime = FPlatformTime::Seconds();
	LastHzSampleTime = LastNewFrameWallTime;
	LastHzSampleSeq = 0;
	return true;
}

void UJakBridgeSubsystem::StopBridge()
{
	if (!bBridgeActive && !ShmPtr)
	{
		return;
	}

	bBridgeActive = false;

	if (ShmPtr && bWeSpawnedGk)
	{
		ShmPtr->input.flags |= JAK_INPUT_REQUEST_SHUTDOWN;
		if (GkProcHandle.IsValid())
		{
			const double WaitStart = FPlatformTime::Seconds();
			while (FPlatformProcess::IsProcRunning(GkProcHandle) && (FPlatformTime::Seconds() - WaitStart) < 2.5)
			{
				FPlatformProcess::Sleep(0.02f);
			}
			if (FPlatformProcess::IsProcRunning(GkProcHandle))
			{
				FPlatformProcess::TerminateProc(GkProcHandle, true);
			}
			FPlatformProcess::CloseProc(GkProcHandle);
		}
	}

	bWeSpawnedGk = false;
	bGkCrashPendingRestart = false;
	LastGkExitCode = 0;
	bLobbyCaptureActive = false;
	ActiveLobbyCaptureData.Reset();
	PendingAudioCaptureWavPath.Empty();
	CloseSharedMemory();

	FMemory::Memzero(CurrFrame);
	FMemory::Memzero(PrevFrame);
	bHasCurrFrame = false;
	bHasPrevFrame = false;
	PendingContinueWarp.Empty();
	FlushRenderingCommands();
	LiveCarTextures.Empty();
	LiveCarTexturesFallback.Empty();
	LastCarTexGlobalSeq = 0;
	bHasLiveCarPaintTex = false;
	FMemory::Memzero(CarTexSlotLastSeq, sizeof(CarTexSlotLastSeq));
	RepeatedFrameCount = 0;
	MeasuredOpenGoalHz = 60.0;
	LastHzSampleSeq = 0;
	LastSavedCampaignKey.Empty();
}

FString UJakBridgeSubsystem::GetLobbyBackdropLabel(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak2: return TEXT("Haven City Port");
		case EJakGameId::Jak3: return TEXT("Spargus City");
		case EJakGameId::JakX: return TEXT("Kras City Garage");
		default:               return TEXT("Sandover Village");
	}
}

FString UJakBridgeSubsystem::GetLobbyCheckPackagePath(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak2: return TEXT("/Game/Jak2/Maps/Levels/L_ctyport");
		case EJakGameId::Jak3: return TEXT("/Game/Jak3/Maps/Levels/L_wascitya");
		case EJakGameId::JakX: return TEXT("/Game/JakX/Maps/Levels/L_menu2");
		default:               return TEXT("/Game/Maps/Levels/L_village1");
	}
}

FString UJakBridgeSubsystem::GetChapterAssetCheckPackagePath(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak2: return TEXT("/Game/Jak2/Authentic/ctyport/ctyport-background/StaticMeshes/city-port-grnd-cobl-01");
		case EJakGameId::Jak3: return TEXT("/Game/Jak3/Authentic/wascitya/wascitya-background/StaticMeshes/wascitya-facade-16h-steps-up_mb");
		case EJakGameId::JakX: return TEXT("/Game/JakX/Authentic/menu2/menu2-background/StaticMeshes/grg-pipe-05");
		default:               return TEXT("/Game/Maps/Levels/L_village1");
	}
}

static FString GetChapterPakChunkStem(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak2: return TEXT("pakchunk2-Windows.ucas");
		case EJakGameId::Jak3: return TEXT("pakchunk3-Windows.ucas");
		case EJakGameId::JakX: return TEXT("pakchunk4-Windows.ucas");
		default:               return TEXT("pakchunk0-Windows.ucas");
	}
}

FString UJakBridgeSubsystem::DetectMisplacedChapterPackFolder(EJakGameId Game) const
{
	if (Game == EJakGameId::Jak1 || Game == EJakGameId::None)
	{
		return FString();
	}
	const FString RootDir = GetProjectRootDir();
	const FString PakFileName = GetChapterPakChunkStem(Game);
	const FString ExpectedPath = FPaths::Combine(RootDir, TEXT("JakHybridUE"), TEXT("Content"), TEXT("Paks"), PakFileName);
	if (FPaths::FileExists(ExpectedPath))
	{
		return FString();
	}

	IFileManager& FM = IFileManager::Get();
	TArray<FString> TopDirs;
	FM.FindFiles(TopDirs, *FPaths::Combine(RootDir, TEXT("*")), false, true);
	for (const FString& SubName : TopDirs)
	{
		if (SubName.Equals(TEXT("JakHybridUE"), ESearchCase::IgnoreCase)
			|| SubName.Equals(TEXT("Engine"), ESearchCase::IgnoreCase)
			|| SubName.Equals(TEXT("opengoal"), ESearchCase::IgnoreCase)
			|| SubName.Equals(TEXT("gamedata"), ESearchCase::IgnoreCase)
			|| SubName.Equals(TEXT("BugReports"), ESearchCase::IgnoreCase))
		{
			continue;
		}
		const FString SubRoot = FPaths::Combine(RootDir, SubName);
		if (FPaths::FileExists(FPaths::Combine(SubRoot, TEXT("JakHybridUE"), TEXT("Content"), TEXT("Paks"), PakFileName))
			|| FPaths::FileExists(FPaths::Combine(SubRoot, TEXT("Content"), TEXT("Paks"), PakFileName))
			|| FPaths::FileExists(FPaths::Combine(SubRoot, PakFileName)))
		{
			return SubRoot;
		}
		// One extra nesting level (e.g. extracted archive inside an outer folder)
		TArray<FString> NestedDirs;
		FM.FindFiles(NestedDirs, *FPaths::Combine(SubRoot, TEXT("*")), false, true);
		for (const FString& NestedName : NestedDirs)
		{
			const FString NestedRoot = FPaths::Combine(SubRoot, NestedName);
			if (FPaths::FileExists(FPaths::Combine(NestedRoot, TEXT("JakHybridUE"), TEXT("Content"), TEXT("Paks"), PakFileName))
				|| FPaths::FileExists(FPaths::Combine(NestedRoot, TEXT("Content"), TEXT("Paks"), PakFileName))
				|| FPaths::FileExists(FPaths::Combine(NestedRoot, PakFileName)))
			{
				return NestedRoot;
			}
		}
	}
	return FString();
}

bool UJakBridgeSubsystem::HasIsolatedLobbyScene(EJakGameId Game) const
{
	return FPaths::FileExists(JakLobbySceneIO::GetLobbySceneFilePath(Game));
}

bool UJakBridgeSubsystem::HasLobbyMusicFile(EJakGameId Game) const
{
	return FPaths::FileExists(JakLobbySceneIO::GetLobbyMusicFilePath(Game));
}

TSharedPtr<FJakLobbyMusicData> UJakBridgeSubsystem::GetLobbyMusicData(EJakGameId Game) const
{
	if (const TSharedPtr<FJakLobbyMusicData>* Found = CachedLobbyMusic.Find(Game))
	{
		return *Found;
	}
	return nullptr;
}

TSharedPtr<FJakLobbySceneData> UJakBridgeSubsystem::LoadOrGetCachedLobbyScene(EJakGameId Game)
{
	if (const TSharedPtr<FJakLobbySceneData>* Found = CachedLobbyScenes.Find(Game))
	{
		return *Found;
	}
	TSharedPtr<FJakLobbySceneData> Scene = MakeShared<FJakLobbySceneData>();
	if (JakLobbySceneIO::LoadLobbyScene(JakLobbySceneIO::GetLobbySceneFilePath(Game), *Scene))
	{
		CachedLobbyScenes.Add(Game, Scene);
		return Scene;
	}
	return nullptr;
}

TSharedPtr<FJakLobbyMusicData> UJakBridgeSubsystem::LoadOrGetCachedLobbyMusic(EJakGameId Game)
{
	if (const TSharedPtr<FJakLobbyMusicData>* Found = CachedLobbyMusic.Find(Game))
	{
		return *Found;
	}
	const FString WavPath = JakLobbySceneIO::GetLobbyMusicFilePath(Game);
	if (!FPaths::FileExists(WavPath))
	{
		return nullptr;
	}
	TSharedPtr<FJakLobbyMusicData> Music = MakeShared<FJakLobbyMusicData>();
	if (JakLobbySceneIO::LoadLobbyMusicWavPcm(WavPath, *Music) && Music->IsValid())
	{
		CachedLobbyMusic.Add(Game, Music);
		return Music;
	}
	return nullptr;
}

void UJakBridgeSubsystem::StopIsolatedLobbyScene()
{
	if (!bIsolatedLobbyActive)
	{
		return;
	}
	bIsolatedLobbyActive = false;
	IsolatedLobbyElapsedSec = 0.0;
	IsolatedLobbyLastSampleIdx = -1;
	bHasCurrFrame = false;
	bHasPrevFrame = false;
	FMemory::Memzero(CurrFrame);
	FMemory::Memzero(PrevFrame);
	FlushRenderingCommands();
	LiveCarTextures.Empty();
	LiveCarTexturesFallback.Empty();
	LastCarTexGlobalSeq = 0;
	bHasLiveCarPaintTex = false;
	ValidEyesMask = 0;
	FMemory::Memzero(LiveEyeSlotAnims, sizeof(LiveEyeSlotAnims));
}

void UJakBridgeSubsystem::UploadIsolatedLobbyTextures(const FJakLobbySceneData& Scene)
{
	// Upload cached eye atlas snapshot (if present)
	ValidEyesMask = Scene.EyeValidMask;
	constexpr uint32 Dim = JAK_EYE_TEX_DIM;
	constexpr uint32 AtlasW = JAK_EYE_ATLAS_COLS * Dim;
	constexpr uint32 AtlasH = JAK_EYE_ATLAS_ROWS * Dim;
	const int32 ExpectedEyeBytes = static_cast<int32>(AtlasW * AtlasH * 4u);
	if (Scene.EyeValidMask != 0 && Scene.EyeAtlasRGBA.Num() == ExpectedEyeBytes)
	{
		if (!LiveEyeAtlasTexture)
		{
			LiveEyeAtlasTexture = UTexture2D::CreateTransient(AtlasW, AtlasH, PF_R8G8B8A8, TEXT("JakLiveEyeAtlas"));
			if (LiveEyeAtlasTexture)
			{
				LiveEyeAtlasTexture->Filter = TF_Bilinear;
				LiveEyeAtlasTexture->SRGB = true;
				LiveEyeAtlasTexture->AddressX = TA_Clamp;
				LiveEyeAtlasTexture->AddressY = TA_Clamp;
				LiveEyeAtlasTexture->NeverStream = true;
				LiveEyeAtlasTexture->UpdateResource();
			}
		}
		if (LiveEyeAtlasTexture && LiveEyeAtlasTexture->GetResource())
		{
			FTextureResource* TexRes = LiveEyeAtlasTexture->GetResource();
			TArray<uint8> Copy = Scene.EyeAtlasRGBA;
			ENQUEUE_RENDER_COMMAND(UpdateJakIsolatedEyeAtlas)(
				[TexRes, Data = MoveTemp(Copy), AtlasW, AtlasH](FRHICommandListImmediate& RHICmdList)
				{
					if (FRHITexture* RHI = TexRes ? TexRes->GetTexture2DRHI() : nullptr)
					{
						const FUpdateTextureRegion2D Region(0, 0, 0, 0, AtlasW, AtlasH);
						RHICmdList.UpdateTexture2D(RHI, 0, Region, AtlasW * 4u, Data.GetData());
					}
				});
		}
	}

	// Upload cached car/wheel dynamic textures (Jak X)
	FlushRenderingCommands();
	LiveCarTextures.Empty();
	LiveCarTexturesFallback.Empty();
	bHasLiveCarPaintTex = false;
	if (Scene.CarTextures.Num() > 0)
	{
		for (int32 i = 0; i < Scene.CarTextures.Num(); ++i)
		{
			const FJakLobbyCarTexSnapshot& Snap = Scene.CarTextures[i];
			const int32 ExpectedBytes = static_cast<int32>(Snap.Width * Snap.Height * 4u);
			if (Snap.Width == 0 || Snap.Height == 0 || Snap.RGBA.Num() != ExpectedBytes || Snap.TexName.IsEmpty())
			{
				continue;
			}
			UTexture2D* Tex = UTexture2D::CreateTransient(static_cast<int32>(Snap.Width), static_cast<int32>(Snap.Height), PF_R8G8B8A8,
				FName(*FString::Printf(TEXT("JakLobbyCarTex_%d_%d"), static_cast<int32>(Scene.GameId), i)));
			if (!Tex)
			{
				continue;
			}
			Tex->Filter = TF_Bilinear;
			Tex->SRGB = true;
			Tex->AddressX = TA_Wrap;
			Tex->AddressY = TA_Wrap;
			Tex->NeverStream = true;
			Tex->UpdateResource();

			const FString LowLvl = Snap.LevelName.ToLower();
			const FString LowTex = Snap.TexName.ToLower();
			if (!LowLvl.IsEmpty())
			{
				LiveCarTextures.Add(FString::Printf(TEXT("%s:%s"), *LowLvl, *LowTex), Tex);
				bHasLiveCarPaintTex = true;
			}
			LiveCarTexturesFallback.FindOrAdd(LowTex) = Tex;

			if (FTextureResource* TexRes = Tex->GetResource())
			{
				TArray<uint8> Copy = Snap.RGBA;
				const uint32 W = Snap.Width;
				const uint32 H = Snap.Height;
				ENQUEUE_RENDER_COMMAND(UpdateJakIsolatedCarTex)(
					[TexRes, Data = MoveTemp(Copy), W, H](FRHICommandListImmediate& RHICmdList)
					{
						if (FRHITexture* RHI = TexRes ? TexRes->GetTexture2DRHI() : nullptr)
						{
							const FUpdateTextureRegion2D Region(0, 0, 0, 0, W, H);
							RHICmdList.UpdateTexture2D(RHI, 0, Region, W * 4u, Data.GetData());
						}
					});
			}
		}
		static uint64 GLobbyCarTexSeq = 10000u;
		LastCarTexGlobalSeq = ++GLobbyCarTexSeq;
	}
}

bool UJakBridgeSubsystem::IsLobbySceneCaptureComplete() const
{
	if (!bLobbyCaptureActive)
	{
		return true;
	}
	if (!bLobbyCaptureSceneSaved)
	{
		return false;
	}
	return HasLobbyMusicFile(LobbyCaptureGame);
}

bool UJakBridgeSubsystem::BeginLobbySceneCapture(EJakGameId TargetGame)
{
	if (TargetGame == EJakGameId::None)
	{
		TargetGame = EJakGameId::Jak1;
	}
	if (!IsGameReady(TargetGame))
	{
		UE_LOG(LogJakBridge, Warning, TEXT("[LobbyCapture] Skipping %s: ISO game data not extracted."), *GetGameCliName(TargetGame));
		return false;
	}
	if (!FPackageName::DoesPackageExist(GetLobbyCheckPackagePath(TargetGame)))
	{
		UE_LOG(LogJakBridge, Warning, TEXT("[LobbyCapture] Skipping %s: UE package missing."), *GetGameCliName(TargetGame));
		return false;
	}

	StopIsolatedLobbyScene();
	StopBridge();

	FString StartLevel;
	FString LobbyWarp;
	if (TargetGame == EJakGameId::Jak1)
	{
		StartLevel = TEXT("village1");
	}
	else if (TargetGame == EJakGameId::Jak2)
	{
		LobbyWarp = TEXT("ctyport-hiphog");
	}
	else if (TargetGame == EJakGameId::Jak3)
	{
		LobbyWarp = TEXT("wascitya-start");
	}

	const FString MusicPath = JakLobbySceneIO::GetLobbyMusicFilePath(TargetGame);
	IFileManager::Get().Delete(*MusicPath, false, true);
	PendingAudioCaptureWavPath = MusicPath;

	SetAmbientLauncherMode(true);
	NextLaunchMode = EJakLaunchMode::FastSandbox;

	const bool bOk = StartBridgeForGame(TargetGame, StartLevel);
	if (!bOk)
	{
		PendingAudioCaptureWavPath.Empty();
		return false;
	}
	if (!LobbyWarp.IsEmpty())
	{
		SetPendingContinueWarp(LobbyWarp);
	}

	bLobbyCaptureActive = true;
	bLobbyCaptureSceneSaved = false;
	LobbyCaptureGame = TargetGame;
	LobbyCaptureTargetSettleFrames = (TargetGame == EJakGameId::Jak1) ? 90 : 60;
	LobbyCaptureFrameToggle = 0;
	LobbyCaptureStartSeq = 0;
	LobbyCaptureStartedWallTime = FPlatformTime::Seconds();
	ActiveLobbyCaptureData = MakeShared<FJakLobbySceneData>();
	ActiveLobbyCaptureData->GameId = TargetGame;
	ActiveLobbyCaptureData->SampleFps = 30.0f;
	ActiveLobbyCaptureData->bPingPongLoop = (TargetGame != EJakGameId::JakX);
	UE_LOG(LogJakBridge, Log, TEXT("[LobbyCapture] Started live capture for %s -> %s"),
		*GetGameCliName(TargetGame), *JakLobbySceneIO::GetLobbySceneDir(TargetGame));
	return true;
}

bool UJakBridgeSubsystem::SwitchAmbientLobbyGame(EJakGameId TargetGame)
{
	if (TargetGame == EJakGameId::None)
	{
		TargetGame = EJakGameId::Jak1;
	}

	if (!IsGameReady(TargetGame))
	{
		UE_LOG(LogJakBridge, Warning, TEXT("[LobbyBackdrop] Cannot switch to %s: ISO game data is not extracted."), *GetGameCliName(TargetGame));
		return false;
	}

	const FString CheckPkg = GetLobbyCheckPackagePath(TargetGame);
	if (!FPackageName::DoesPackageExist(CheckPkg))
	{
		UE_LOG(LogJakBridge, Warning, TEXT("[LobbyBackdrop] Cannot switch to %s: UE sublevel package %s is missing."), *GetGameCliName(TargetGame), *CheckPkg);
		return false;
	}

	const double SwitchStartSec = FPlatformTime::Seconds();

	// Fast path: isolated native lobby diorama (zero gk.exe spawn, instant switch + looping music!)
	if (!bLobbyCaptureActive && HasIsolatedLobbyScene(TargetGame))
	{
		if (bIsolatedLobbyActive && ActiveGameId == TargetGame)
		{
			return true;
		}
		if (bBridgeActive)
		{
			StopBridge();
		}
		TSharedPtr<FJakLobbySceneData> Scene = LoadOrGetCachedLobbyScene(TargetGame);
		if (Scene.IsValid() && Scene->IsValid())
		{
			LoadOrGetCachedLobbyMusic(TargetGame);
			ActiveGameId = TargetGame;
			SetAmbientLauncherMode(true);
			bIsolatedLobbyActive = true;
			IsolatedLobbyElapsedSec = 0.0;
			IsolatedLobbyFrameSeq = FMath::Max<uint64>(100, IsolatedLobbyFrameSeq + 10);
			IsolatedLobbyLastSampleIdx = 0;
			LastLaunchError.Empty();
			UploadIsolatedLobbyTextures(*Scene);
			FMemory::Memzero(PrevFrame);
			bHasPrevFrame = false;
			Scene->BuildFrameSlot(0.0, IsolatedLobbyFrameSeq, SwitchStartSec, CurrFrame);
			bHasCurrFrame = true;
			LastNewFrameWallTime = SwitchStartSec;
			InterpAlpha = 1.0f;
			UE_LOG(LogJakBridge, Log, TEXT("[LobbyBackdrop] Instant isolated switch -> %s (%s) in %.1f ms (frames=%d, music=%d)"),
				*GetLobbyBackdropLabel(TargetGame), *GetGameCliName(TargetGame),
				(FPlatformTime::Seconds() - SwitchStartSec) * 1000.0,
				Scene->Frames.Num(),
				CachedLobbyMusic.Contains(TargetGame) ? 1 : 0);
			return true;
		}
	}

	if (bBridgeActive && bAmbientLauncherMode && ActiveGameId == TargetGame)
	{
		return true;
	}

	// Fallback path: boot live gk.exe and passively capture the isolated scene for next time
	if (!HasIsolatedLobbyScene(TargetGame) && !bLobbyCaptureActive)
	{
		return BeginLobbySceneCapture(TargetGame);
	}

	StopIsolatedLobbyScene();

	FString StartLevel;
	FString LobbyWarp;
	if (TargetGame == EJakGameId::Jak1)
	{
		StartLevel = TEXT("village1");
	}
	else if (TargetGame == EJakGameId::Jak2)
	{
		LobbyWarp = TEXT("ctyport-hiphog");
	}
	else if (TargetGame == EJakGameId::Jak3)
	{
		LobbyWarp = TEXT("wascitya-start");
	}

	SetAmbientLauncherMode(true);
	NextLaunchMode = EJakLaunchMode::FastSandbox;
	StopBridge();

	const bool bOk = StartBridgeForGame(TargetGame, StartLevel);
	if (bOk && !LobbyWarp.IsEmpty())
	{
		SetPendingContinueWarp(LobbyWarp);
	}
	UE_LOG(LogJakBridge, Log, TEXT("[LobbyBackdrop] Switched live lobby world to %s (%s, warp='%s', ok=%d)"),
		*GetLobbyBackdropLabel(TargetGame), *GetGameCliName(TargetGame), *LobbyWarp, bOk ? 1 : 0);
	return bOk;
}

void UJakBridgeSubsystem::SendBridgeCommand(uint32 CmdType, const FString& Arg)
{
	if (!ShmPtr)
	{
		return;
	}
	auto AnsiArg = StringCast<ANSICHAR>(*Arg);

	// Push onto lock-free SPSC ring buffer so back-to-back commands never overwrite each other.
	const uint32 WriteIdx = ShmPtr->input.cmd_write_idx.load(std::memory_order_relaxed);
	const uint32 ReadIdx = ShmPtr->input.cmd_read_idx.load(std::memory_order_acquire);
	if (static_cast<uint32>(WriteIdx - ReadIdx) < JAK_BRIDGE_CMD_QUEUE_SIZE)
	{
		JakBridgeCmdEntry& Entry = ShmPtr->input.cmd_queue[WriteIdx % JAK_BRIDGE_CMD_QUEUE_SIZE];
		Entry.cmd_type = CmdType;
		std::snprintf(Entry.cmd_arg, sizeof(Entry.cmd_arg), "%s", AnsiArg.Get());
		ShmPtr->input.cmd_write_idx.store(WriteIdx + 1u, std::memory_order_release);
	}
	else
	{
		UE_LOG(LogJakBridge, Warning, TEXT("Bridge command queue full; dropping cmd_type=%u arg='%s'"), CmdType, *Arg);
	}

	// Mirror into legacy single-slot fields for older diagnostic tools.
	ShmPtr->input.cmd_type = CmdType;
	std::snprintf(ShmPtr->input.cmd_arg, sizeof(ShmPtr->input.cmd_arg), "%s", AnsiArg.Get());
	ShmPtr->input.cmd_seq.fetch_add(1u, std::memory_order_release);
}

void UJakBridgeSubsystem::SendSetTimeOfDay(float Hour, bool bLock)
{
	if (!bLock)
	{
		SendBridgeCommand(2, TEXT("auto"));
	}
	else
	{
		const float ClampedHour = FMath::Clamp(Hour, 0.0f, 23.99f);
		SendBridgeCommand(2, FString::Printf(TEXT("%.2f,lock"), ClampedHour));
	}
}

void UJakBridgeSubsystem::SendTeleportMeters(float X, float Y, float Z)
{
	SendBridgeCommand(3, FString::Printf(TEXT("%.2f,%.2f,%.2f"), X, Y, Z));
}

void UJakBridgeSubsystem::SendDevRefillAndOrbs()
{
	SendBridgeCommand(4, TEXT("1"));
}

void UJakBridgeSubsystem::SendContinueWarp(const FString& ContinueName)
{
	if (!ContinueName.IsEmpty())
	{
		SendBridgeCommand(5, ContinueName);
	}
}

void UJakBridgeSubsystem::SendBoatZoomerMode(int32 Mode)
{
	const FString Arg = (Mode < 0) ? TEXT("toggle") : (Mode > 0 ? TEXT("on") : TEXT("off"));
	SendBridgeCommand(6, Arg);
}

void UJakBridgeSubsystem::SendTrilogyPower(const FString& PowerCmd)
{
	if (!PowerCmd.IsEmpty())
	{
		SendBridgeCommand(7, PowerCmd);
	}
}

void UJakBridgeSubsystem::RestartBridge()
{
	const EJakGameId Game = ActiveGameId;
	const FString Level = LastStartLevel;
	StopIsolatedLobbyScene();
	StopBridge();
	GkRestartCount = 0;
	bGkCrashPendingRestart = false;
	LastGkExitCode = 0;
	StartBridgeForGame(Game, Level);
}

void UJakBridgeSubsystem::SetMenuPaused(bool bPaused)
{
	if (bMenuPaused && !bPaused)
	{
		MenuCloseCooldownUntil = FPlatformTime::Seconds() + 0.25;
	}
	bMenuPaused = bPaused;
}

void UJakBridgeSubsystem::PulseOpenGoalStart()
{
	PulseStartFrames = 4;
}

void UJakBridgeSubsystem::PulseOriginalMenuButton(uint16 BtnMask, int32 Frames)
{
	PulsedMenuButtons |= BtnMask;
	PulsedMenuButtonFrames = FMath::Max(PulsedMenuButtonFrames, FMath::Max(1, Frames));
}

bool UJakBridgeSubsystem::IsOriginalMenuOrTitleOpen() const
{
	if (!bHasCurrFrame)
	{
		return false;
	}
	if (CurrFrame.world.progress_active != 0 ||
		CurrFrame.world.master_mode == JAK_MODE_PROGRESS ||
		CurrFrame.world.master_mode == JAK_MODE_PAUSE ||
		CurrFrame.world.master_mode == JAK_MODE_MENU)
	{
		return true;
	}
	const bool bIsJakX = (ActiveGameId == EJakGameId::JakX);
	if (bIsJakX && CurrFrame.camera.is_cutscene != 0)
	{
		return true;
	}
	for (uint8 i = 0; i < FMath::Min<uint8>(CurrFrame.world.active_level_count, JAK_BRIDGE_MAX_LEVELS); ++i)
	{
		const char* Lvl = CurrFrame.world.active_levels[i];
		if (FCStringAnsi::Stricmp(Lvl, "title") == 0)
		{
			return true;
		}
		if (bIsJakX &&
			(FCStringAnsi::Stricmp(Lvl, "menu2") == 0 ||
			 FCStringAnsi::Stricmp(Lvl, "menumap") == 0 ||
			 FCStringAnsi::Stricmp(Lvl, "garage") == 0 ||
			 FCStringAnsi::Stricmp(Lvl, "garageb") == 0 ||
			 FCStringAnsi::Stricmp(Lvl, "fmvlev") == 0 ||
			 FCStringAnsi::Stricmp(Lvl, "credits") == 0))
		{
			return true;
		}
	}
	if (bIsJakX &&
		(FCStringAnsi::Stristr(CurrFrame.world.current_continue, "menu2") != nullptr ||
		 FCStringAnsi::Stristr(CurrFrame.world.current_continue, "fmv") != nullptr))
	{
		return true;
	}
	return (FCStringAnsi::Stristr(CurrFrame.world.current_continue, "title") != nullptr);
}

bool UJakBridgeSubsystem::IsCutsceneActive() const
{
	return bHasCurrFrame && (CurrFrame.camera.is_cutscene != 0);
}

void UJakBridgeSubsystem::SetSyntheticInputOverride(bool bEnable, uint16 InButtons, uint8 InLX, uint8 InLY, uint8 InRX, uint8 InRY)
{
	bUseSyntheticInput = bEnable;
	SynthButtons = InButtons;
	SynthLX = InLX;
	SynthLY = InLY;
	SynthRX = InRX;
	SynthRY = InRY;
}

void UJakBridgeSubsystem::PollAndWriteInput(float DeltaTime)
{
	if (!ShmPtr)
	{
		return;
	}

	if (bUseSyntheticInput)
	{
		ShmPtr->input.flags = GetCommonInputFlags() | (((SynthButtons & JAK_BTN_START) != 0) ? JAK_INPUT_ALLOW_START : 0u);
		ShmPtr->input.buttons = SynthButtons;
		ShmPtr->input.left_x  = SynthLX;
		ShmPtr->input.left_y  = SynthLY;
		ShmPtr->input.right_x = SynthRX;
		ShmPtr->input.right_y = SynthRY;
		std::atomic_thread_fence(std::memory_order_release);
		ShmPtr->input.input_seq.fetch_add(1, std::memory_order_release);
		return;
	}

	if (PulseStartFrames > 0)
	{
		PulseStartFrames--;
		ShmPtr->input.flags = GetCommonInputFlags() | JAK_INPUT_ALLOW_START;
		ShmPtr->input.buttons = JAK_BTN_START;
		ShmPtr->input.left_x  = 127;
		ShmPtr->input.left_y  = 127;
		ShmPtr->input.right_x = 127;
		ShmPtr->input.right_y = 127;
		std::atomic_thread_fence(std::memory_order_release);
		ShmPtr->input.input_seq.fetch_add(1, std::memory_order_release);
		return;
	}

	const bool bInCooldown = (!bMenuPaused && FPlatformTime::Seconds() < MenuCloseCooldownUntil);
	if (bAmbientLauncherMode || bMenuPaused || bInCooldown)
	{
		ShmPtr->input.flags = GetCommonInputFlags() | (bMenuPaused ? JAK_INPUT_PAUSE_SIM : JAK_INPUT_NEUTRAL_PAD);
		ShmPtr->input.buttons = 0;
		ShmPtr->input.left_x  = 127;
		ShmPtr->input.left_y  = 127;
		ShmPtr->input.right_x = 127;
		ShmPtr->input.right_y = 127;
		std::memset(ShmPtr->input.pressure, 0, sizeof(ShmPtr->input.pressure));
		std::atomic_thread_fence(std::memory_order_release);
		ShmPtr->input.input_seq.fetch_add(1, std::memory_order_release);
		return;
	}

	UGameInstance* GI = GetGameInstance();
	UWorld* World = GI ? GI->GetWorld() : nullptr;
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;

	const bool bGoalMenuOpen = IsOriginalMenuOrTitleOpen();
	const bool bInCutscene = bHasCurrFrame && (CurrFrame.camera.is_cutscene != 0);
	const uint32 OutFlags = GetCommonInputFlags() | JAK_INPUT_ALLOW_START |
		(bOverlayAlways ? JAK_INPUT_OVERLAY_ALWAYS : 0u);

	uint16 Buttons = 0;
	if (PulsedMenuButtonFrames > 0)
	{
		Buttons |= PulsedMenuButtons;
		PulsedMenuButtonFrames--;
		if (PulsedMenuButtonFrames <= 0)
		{
			PulsedMenuButtons = 0;
		}
	}
	float LX = 0.0f;
	float LY = 0.0f;
	float RX = 0.0f;
	float RY = 0.0f;

	if (PC)
	{
		// Gamepad sticks ([-1, 1], +Y up -> PS2 0=up, 255=down)
		LX += PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftX);
		LY += PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftY);
		RX += PC->GetInputAnalogKeyState(EKeys::Gamepad_RightX);
		RY += PC->GetInputAnalogKeyState(EKeys::Gamepad_RightY);

		if (bGoalMenuOpen)
		{
			// OpenGOAL Save/Load Ring & Title Menu: zero mouse-look leakage; Escape is handled via PulseOpenGoalStart in HUD
			if (PC->IsInputKeyDown(EKeys::Up)    || PC->IsInputKeyDown(EKeys::W)) Buttons |= JAK_BTN_DUP;
			if (PC->IsInputKeyDown(EKeys::Right) || PC->IsInputKeyDown(EKeys::D)) Buttons |= JAK_BTN_DRIGHT;
			if (PC->IsInputKeyDown(EKeys::Down)  || PC->IsInputKeyDown(EKeys::S)) Buttons |= JAK_BTN_DDOWN;
			if (PC->IsInputKeyDown(EKeys::Left)  || PC->IsInputKeyDown(EKeys::A)) Buttons |= JAK_BTN_DLEFT;
			if (PC->IsInputKeyDown(EKeys::Enter) || PC->IsInputKeyDown(EKeys::SpaceBar) || PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Bottom))
				Buttons |= JAK_BTN_CROSS;
			if (PC->IsInputKeyDown(EKeys::BackSpace) || PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Top))
				Buttons |= JAK_BTN_TRIANGLE;
			if (PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Right))
				Buttons |= JAK_BTN_CIRCLE;
			if (PC->IsInputKeyDown(EKeys::Gamepad_LeftShoulder)  || PC->IsInputKeyDown(EKeys::Q)) Buttons |= JAK_BTN_L1;
			if (PC->IsInputKeyDown(EKeys::Gamepad_RightShoulder) || PC->IsInputKeyDown(EKeys::E)) Buttons |= JAK_BTN_R1;
			if (PC->IsInputKeyDown(EKeys::Gamepad_Special_Right))
				Buttons |= JAK_BTN_START;
		}
		else
		{
			// Keyboard movement (WASD)
			if (PC->IsInputKeyDown(EKeys::D)) LX += 1.0f;
			if (PC->IsInputKeyDown(EKeys::A)) LX -= 1.0f;
			if (PC->IsInputKeyDown(EKeys::W)) LY += 1.0f;
			if (PC->IsInputKeyDown(EKeys::S)) LY -= 1.0f;

			// Keyboard camera (Arrow keys)
			if (PC->IsInputKeyDown(EKeys::Right)) RX += 0.75f;
			if (PC->IsInputKeyDown(EKeys::Left))  RX -= 0.75f;
			if (PC->IsInputKeyDown(EKeys::Up))    RY += 0.75f;
			if (PC->IsInputKeyDown(EKeys::Down))  RY -= 0.75f;

			// Mouse look -> right stick
			float MouseDX = 0.0f;
			float MouseDY = 0.0f;
			PC->GetInputMouseDelta(MouseDX, MouseDY);
			if (FMath::Abs(MouseDX) > 0.001f || FMath::Abs(MouseDY) > 0.001f)
			{
				RX += FMath::Clamp(MouseDX * 0.25f, -1.0f, 1.0f);
				RY += FMath::Clamp(MouseDY * 0.25f, -1.0f, 1.0f);
			}

			// Face & shoulder buttons (no Tab/Select/R2 clashes with OpenGOAL -debug pause/menu)
			if (PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Bottom) || PC->IsInputKeyDown(EKeys::SpaceBar))
				Buttons |= JAK_BTN_CROSS;
			if (PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Left) || PC->IsInputKeyDown(EKeys::F) || PC->IsInputKeyDown(EKeys::LeftMouseButton))
				Buttons |= JAK_BTN_SQUARE;
			if (PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Right) || PC->IsInputKeyDown(EKeys::E) || PC->IsInputKeyDown(EKeys::RightMouseButton))
				Buttons |= JAK_BTN_CIRCLE;
			if (PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Top) || PC->IsInputKeyDown(EKeys::Q) || PC->IsInputKeyDown(EKeys::BackSpace))
				Buttons |= JAK_BTN_TRIANGLE;
			if (PC->IsInputKeyDown(EKeys::Gamepad_Special_Right))
				Buttons |= JAK_BTN_START;
			if (bInCutscene && (PC->IsInputKeyDown(EKeys::SpaceBar) || PC->IsInputKeyDown(EKeys::Enter)))
				Buttons |= JAK_BTN_TRIANGLE;

			if (PC->IsInputKeyDown(EKeys::Gamepad_LeftShoulder) || PC->IsInputKeyDown(EKeys::LeftControl) || PC->IsInputKeyDown(EKeys::C))
				Buttons |= JAK_BTN_L1;
			if (PC->IsInputKeyDown(EKeys::Gamepad_RightShoulder) || PC->IsInputKeyDown(EKeys::LeftShift))
				Buttons |= JAK_BTN_R1;
			if (PC->IsInputKeyDown(EKeys::Gamepad_LeftTrigger) || PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftTriggerAxis) > 0.4f || PC->IsInputKeyDown(EKeys::Z))
				Buttons |= JAK_BTN_L2;
			if (ActiveGameId != EJakGameId::Jak1)
			{
				if (PC->IsInputKeyDown(EKeys::Gamepad_RightTrigger) || PC->GetInputAnalogKeyState(EKeys::Gamepad_RightTriggerAxis) > 0.4f || PC->IsInputKeyDown(EKeys::V))
					Buttons |= JAK_BTN_R2;
			}
		}

		if (PC->IsInputKeyDown(EKeys::Gamepad_DPad_Up)    || PC->IsInputKeyDown(EKeys::One))   Buttons |= JAK_BTN_DUP;
		if (PC->IsInputKeyDown(EKeys::Gamepad_DPad_Right) || PC->IsInputKeyDown(EKeys::Two))   Buttons |= JAK_BTN_DRIGHT;
		if (PC->IsInputKeyDown(EKeys::Gamepad_DPad_Down)  || PC->IsInputKeyDown(EKeys::Three)) Buttons |= JAK_BTN_DDOWN;
		if (PC->IsInputKeyDown(EKeys::Gamepad_DPad_Left)  || PC->IsInputKeyDown(EKeys::Four))  Buttons |= JAK_BTN_DLEFT;
	}

	auto ToAxisByte = [](float V, bool bInvert) -> uint8
	{
		const float Clamped = FMath::Clamp(bInvert ? -V : V, -1.0f, 1.0f);
		return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(127.0f + Clamped * 127.0f), 0, 255));
	};

	ShmPtr->input.flags = OutFlags;
	ShmPtr->input.buttons = Buttons;
	ShmPtr->input.left_x  = ToAxisByte(LX, false);
	ShmPtr->input.left_y  = ToAxisByte(LY, true);  // PS2: 0=up, 255=down
	ShmPtr->input.right_x = ToAxisByte(RX, false);
	ShmPtr->input.right_y = ToAxisByte(RY, true);
	// DualShock 2 analog pressure bytes (pad.gc abutton-idx: 0=R,1=L,2=U,3=D,4=Tri,5=Cir,6=X,7=Sq,8=L1,9=R1,10=L2,11=R2)
	ShmPtr->input.pressure[0] = (Buttons & JAK_BTN_DRIGHT)   ? 255u : 0u;
	ShmPtr->input.pressure[1] = (Buttons & JAK_BTN_DLEFT)    ? 255u : 0u;
	ShmPtr->input.pressure[2] = (Buttons & JAK_BTN_DUP)      ? 255u : 0u;
	ShmPtr->input.pressure[3] = (Buttons & JAK_BTN_DDOWN)    ? 255u : 0u;
	ShmPtr->input.pressure[4] = (Buttons & JAK_BTN_TRIANGLE) ? 255u : 0u;
	ShmPtr->input.pressure[5] = (Buttons & JAK_BTN_CIRCLE)   ? 255u : 0u;
	ShmPtr->input.pressure[6] = (Buttons & JAK_BTN_CROSS)    ? 255u : 0u;
	ShmPtr->input.pressure[7] = (Buttons & JAK_BTN_SQUARE)   ? 255u : 0u;
	ShmPtr->input.pressure[8] = (Buttons & JAK_BTN_L1)       ? 255u : 0u;
	ShmPtr->input.pressure[9] = (Buttons & JAK_BTN_R1)       ? 255u : 0u;
	const uint8 TrigL = (PC && !bGoalMenuOpen)
		? static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftTriggerAxis) * 255.0f), 0, 255))
		: 0u;
	const uint8 TrigR = (PC && !bGoalMenuOpen && ActiveGameId != EJakGameId::Jak1)
		? static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(PC->GetInputAnalogKeyState(EKeys::Gamepad_RightTriggerAxis) * 255.0f), 0, 255))
		: 0u;
	ShmPtr->input.pressure[10] = FMath::Max<uint8>(TrigL, (Buttons & JAK_BTN_L2) ? 255u : 0u);
	ShmPtr->input.pressure[11] = (ActiveGameId == EJakGameId::Jak1)
		? 0u
		: FMath::Max<uint8>(TrigR, (Buttons & JAK_BTN_R2) ? 255u : 0u);
	std::atomic_thread_fence(std::memory_order_release);
	ShmPtr->input.input_seq.fetch_add(1, std::memory_order_release);
}

bool UJakBridgeSubsystem::ReadLatestSlotLockFree()
{
	if (!ShmPtr || ShmPtr->gk_ready == 0)
	{
		return false;
	}

	// Full seq_cst handshake prevents StoreLoad reordering between claiming ue_reading_slot
	// and re-checking published_slot.
	uint32 Pub = JAK_BRIDGE_RING_SLOTS;
	for (int32 Attempt = 0; Attempt < 4; ++Attempt)
	{
		const uint32 Cand = ShmPtr->published_slot.load(std::memory_order_seq_cst);
		if (Cand >= JAK_BRIDGE_RING_SLOTS)
		{
			return false;
		}
		ShmPtr->ue_reading_slot.store(Cand, std::memory_order_seq_cst);
		const uint32 Confirm = ShmPtr->published_slot.load(std::memory_order_seq_cst);
		if (Confirm == Cand)
		{
			Pub = Cand;
			break;
		}
	}
	if (Pub >= JAK_BRIDGE_RING_SLOTS)
	{
		ShmPtr->ue_reading_slot.store(0xFFFFFFFFu, std::memory_order_release);
		return false;
	}

	const JakBridgeFrameSlot& Slot = ShmPtr->slots[Pub];
	const bool bIsNew = !bHasCurrFrame || (Slot.frame_seq != CurrFrame.frame_seq);
	if (bIsNew)
	{
		if (bHasCurrFrame)
		{
			std::memcpy(&PrevFrame, &CurrFrame, sizeof(JakBridgeFrameSlot));
			bHasPrevFrame = true;
		}
		std::memcpy(&CurrFrame, &Slot, sizeof(JakBridgeFrameSlot));
		bHasCurrFrame = true;
	}
	else if (bHasCurrFrame)
	{
		// When OpenGOAL sim is paused (frame_seq frozen), keep SDL3 pad & paused world/HUD state live
		std::memcpy(&CurrFrame.world, &Slot.world, sizeof(JakBridgeWorldState));
		CurrFrame.sim_time_sec = Slot.sim_time_sec;
	}

	ShmPtr->ue_reading_slot.store(0xFFFFFFFFu, std::memory_order_release);
	return bIsNew;
}

bool UJakBridgeSubsystem::IsSimAdvancing() const
{
	return bHasCurrFrame && (FPlatformTime::Seconds() - LastNewFrameWallTime) < 1.0;
}

void UJakBridgeSubsystem::SampleLobbySceneCaptureFrame()
{
	if (!bLobbyCaptureActive || bLobbyCaptureSceneSaved || !ActiveLobbyCaptureData.IsValid() || !bHasCurrFrame)
	{
		return;
	}
	if (!PendingContinueWarp.IsEmpty())
	{
		return;
	}

	const FString ExpectedLvl = (LobbyCaptureGame == EJakGameId::Jak2)
		? TEXT("ctyport")
		: ((LobbyCaptureGame == EJakGameId::Jak3)
			? TEXT("wascitya")
			: ((LobbyCaptureGame == EJakGameId::JakX) ? TEXT("menu2") : TEXT("village1")));

	bool bHasExpectedLvl = false;
	const uint8 LvlCnt = FMath::Min<uint8>(CurrFrame.world.active_level_count, JAK_BRIDGE_MAX_LEVELS);
	for (uint8 i = 0; i < LvlCnt; ++i)
	{
		FString Lvl = UTF8_TO_TCHAR(CurrFrame.world.active_levels[i]);
		Lvl = Lvl.ToLower().TrimStartAndEnd();
		Lvl.ReplaceInline(TEXT("-vis"), TEXT(""));
		if (Lvl == ExpectedLvl)
		{
			bHasExpectedLvl = true;
			break;
		}
	}
	if (!bHasExpectedLvl)
	{
		return;
	}
	if (LobbyCaptureGame == EJakGameId::JakX && !bHasLiveCarPaintTex && CurrFrame.frame_seq < 720u)
	{
		return;
	}
	if (LobbyCaptureStartSeq == 0)
	{
		LobbyCaptureStartSeq = CurrFrame.frame_seq;
		return;
	}
	if (static_cast<int64>(CurrFrame.frame_seq - LobbyCaptureStartSeq) < LobbyCaptureTargetSettleFrames)
	{
		return;
	}

	// Sample every 2nd 60Hz frame (30 Hz)
	if ((++LobbyCaptureFrameToggle & 1) != 0)
	{
		return;
	}

	FJakLobbyRecordedFrame Rec;
	Rec.Camera = CurrFrame.camera;
	FMemory::Memcpy(Rec.JakPos, CurrFrame.world.jak_pos, sizeof(Rec.JakPos));

	const uint32 ActorCnt = FMath::Min(CurrFrame.actor_count, JAK_BRIDGE_MAX_ACTORS);
	const uint32 BonePoolUsed = FMath::Min(CurrFrame.bone_pool_used, JAK_BRIDGE_MAX_BONES);
	bool bAnySkin = false;
	for (uint32 i = 0; i < ActorCnt; ++i)
	{
		const JakBridgeActor& Src = CurrFrame.actors[i];
		if ((Src.flags & JAK_ACTOR_HUD_SPACE) != 0)
		{
			continue;
		}
		const FString ModelName = UTF8_TO_TCHAR(Src.model_name);
		if (!JakLobbySceneIO::ShouldKeepActorForLobby(LobbyCaptureGame, ModelName))
		{
			continue;
		}
		if (static_cast<uint32>(Src.bone_offset) + static_cast<uint32>(Src.bone_count) > BonePoolUsed)
		{
			continue;
		}
		if (Rec.BonePool.Num() + Src.bone_count > static_cast<int32>(JAK_BRIDGE_MAX_BONES))
		{
			break;
		}

		JakBridgeActor Copy = Src;
		const uint32 NewBoneOff = static_cast<uint32>(Rec.BonePool.Num());
		Copy.bone_offset = static_cast<uint16>(NewBoneOff);
		Rec.BonePool.Append(CurrFrame.bone_pool + Src.bone_offset, Src.bone_count);
		if ((Src.flags & JAK_ACTOR_SKIN_MATS) != 0)
		{
			bAnySkin = true;
			Rec.SkinPool.Append(CurrFrame.skin_pool + Src.bone_offset, Src.bone_count);
		}
		else
		{
			const int32 OldLen = Rec.SkinPool.Num();
			Rec.SkinPool.SetNumZeroed(OldLen + Src.bone_count);
		}
		Rec.Actors.Add(Copy);
	}

	if (Rec.Actors.IsEmpty())
	{
		return;
	}
	if (!bAnySkin)
	{
		Rec.SkinPool.Empty();
	}

	if (ActiveLobbyCaptureData->ActiveLevels.IsEmpty())
	{
		ActiveLobbyCaptureData->TimeOfDay = CurrFrame.world.time_of_day;
		for (uint8 i = 0; i < LvlCnt; ++i)
		{
			FString Lvl = UTF8_TO_TCHAR(CurrFrame.world.active_levels[i]);
			Lvl = Lvl.ToLower().TrimStartAndEnd();
			Lvl.ReplaceInline(TEXT("-vis"), TEXT(""));
			if (!Lvl.IsEmpty() && Lvl != TEXT("none") && Lvl != TEXT("#f") && Lvl != TEXT("title"))
			{
				ActiveLobbyCaptureData->ActiveLevels.AddUnique(Lvl);
			}
		}
		if (!ActiveLobbyCaptureData->ActiveLevels.Contains(ExpectedLvl))
		{
			ActiveLobbyCaptureData->ActiveLevels.Insert(ExpectedLvl, 0);
		}
	}

	ActiveLobbyCaptureData->Frames.Add(MoveTemp(Rec));

	if (ActiveLobbyCaptureData->Frames.Num() >= 150)
	{
		FinalizeLobbySceneCapture();
	}
}

void UJakBridgeSubsystem::FinalizeLobbySceneCapture()
{
	if (!ActiveLobbyCaptureData.IsValid() || bLobbyCaptureSceneSaved)
	{
		return;
	}

	// Snapshot live eye atlas
	if (EyesShmPtr && EyesShmPtr->magic == JAK_BRIDGE_MAGIC && EyesShmPtr->version == JAK_BRIDGE_VERSION)
	{
		const uint64 Mask = EyesShmPtr->valid_mask.load(std::memory_order_acquire);
		if (Mask != 0)
		{
			constexpr uint32 Dim = JAK_EYE_TEX_DIM;
			constexpr uint32 AtlasW = JAK_EYE_ATLAS_COLS * Dim;
			constexpr uint32 AtlasH = JAK_EYE_ATLAS_ROWS * Dim;
			constexpr uint32 SlotRowBytes = Dim * 4u;
			constexpr uint32 AtlasRowBytes = AtlasW * 4u;
			ActiveLobbyCaptureData->EyeValidMask = Mask;
			ActiveLobbyCaptureData->EyeAtlasRGBA.SetNumZeroed(static_cast<int32>(AtlasW * AtlasH * 4u));
			uint8* DstBase = ActiveLobbyCaptureData->EyeAtlasRGBA.GetData();
			for (uint32 s = 0; s < JAK_EYE_MAX_SLOTS; ++s)
			{
				if ((Mask & (1ULL << s)) == 0) continue;
				const uint32 Col = s % JAK_EYE_ATLAS_COLS;
				const uint32 Row = s / JAK_EYE_ATLAS_COLS;
				const uint8* Src = EyesShmPtr->rgba[s];
				for (uint32 y = 0; y < Dim; ++y)
				{
					FMemory::Memcpy(DstBase + static_cast<SIZE_T>((Row * Dim + y) * AtlasRowBytes + Col * SlotRowBytes),
						Src + static_cast<SIZE_T>(y) * SlotRowBytes, SlotRowBytes);
				}
			}
		}
	}

	// Snapshot live Jak X car/wheel textures
	if (CarTexShmPtr && CarTexShmPtr->magic == JAK_BRIDGE_MAGIC && CarTexShmPtr->version == JAK_BRIDGE_VERSION)
	{
		const uint32 Count = FMath::Min<uint32>(CarTexShmPtr->slot_count.load(std::memory_order_acquire), JAK_CARTEX_MAX_SLOTS);
		for (uint32 i = 0; i < Count; ++i)
		{
			const JakBridgeCarTexSlot& Slot = CarTexShmPtr->slots[i];
			if (Slot.seq.load(std::memory_order_acquire) == 0 || Slot.width == 0 || Slot.height == 0 ||
				Slot.width > JAK_CARTEX_MAX_DIM || Slot.height > JAK_CARTEX_MAX_DIM)
			{
				continue;
			}
			char TexBuf[65] = {};
			char LvlBuf[33] = {};
			FMemory::Memcpy(TexBuf, Slot.tex_name, 63);
			FMemory::Memcpy(LvlBuf, Slot.level_name, 31);
			const FString TexName = UTF8_TO_TCHAR(TexBuf);
			if (TexName.IsEmpty()) continue;

			FJakLobbyCarTexSnapshot Snap;
			Snap.TexName = TexName.ToLower();
			Snap.LevelName = FString(UTF8_TO_TCHAR(LvlBuf)).ToLower();
			Snap.Width = Slot.width;
			Snap.Height = Slot.height;
			const int32 NumBytes = static_cast<int32>(Slot.width * Slot.height * 4u);
			Snap.RGBA.SetNumUninitialized(NumBytes);
			FMemory::Memcpy(Snap.RGBA.GetData(), Slot.rgba, NumBytes);
			ActiveLobbyCaptureData->CarTextures.Add(MoveTemp(Snap));
		}
	}

	const FString SavePath = JakLobbySceneIO::GetLobbySceneFilePath(LobbyCaptureGame);
	if (JakLobbySceneIO::SaveLobbyScene(*ActiveLobbyCaptureData, SavePath))
	{
		CachedLobbyScenes.Add(LobbyCaptureGame, ActiveLobbyCaptureData);
	}
	bLobbyCaptureSceneSaved = true;
}

void UJakBridgeSubsystem::Tick(float DeltaTime)
{
	const double Now = FPlatformTime::Seconds();

	if (bIsolatedLobbyActive && !bBridgeActive)
	{
		TSharedPtr<FJakLobbySceneData> Scene = LoadOrGetCachedLobbyScene(ActiveGameId);
		if (Scene.IsValid() && Scene->IsValid())
		{
			IsolatedLobbyElapsedSec += FMath::Clamp(static_cast<double>(DeltaTime), 0.0, 0.1);
			const int32 RawIdx = FMath::FloorToInt(IsolatedLobbyElapsedSec * FMath::Max(1.0f, Scene->SampleFps));
			if (RawIdx != IsolatedLobbyLastSampleIdx)
			{
				IsolatedLobbyLastSampleIdx = RawIdx;
				if (bHasCurrFrame)
				{
					std::memcpy(&PrevFrame, &CurrFrame, sizeof(JakBridgeFrameSlot));
					bHasPrevFrame = true;
				}
				IsolatedLobbyFrameSeq++;
				Scene->BuildFrameSlot(IsolatedLobbyElapsedSec, IsolatedLobbyFrameSeq, Now, CurrFrame);
				bHasCurrFrame = true;
				LastNewFrameWallTime = Now;
			}
			InterpAlpha = 1.0f;
		}
		return;
	}

	if (!bBridgeActive)
	{
		return;
	}

	if (bWeSpawnedGk && GkProcHandle.IsValid() && !FPlatformProcess::IsProcRunning(GkProcHandle))
	{
		LastGkExitCode = -1;
		FPlatformProcess::GetProcReturnCode(GkProcHandle, &LastGkExitCode);
		FPlatformProcess::CloseProc(GkProcHandle);
		if (ShmPtr)
		{
			ShmPtr->gk_ready = 0;
			ShmPtr->input.flags &= ~JAK_INPUT_REQUEST_SHUTDOWN;
		}
		bGkCrashPendingRestart = true;
		if (LastRestartAttemptTime == 0.0)
		{
			LastRestartAttemptTime = Now;
		}
		UE_LOG(LogJakBridge, Warning, TEXT("gk.exe exited unexpectedly (code=%d, restart_count=%d/3)"), LastGkExitCode, GkRestartCount);
	}

	if (bGkCrashPendingRestart)
	{
		if (GkRestartCount < 3)
		{
			if ((Now - LastRestartAttemptTime) > 1.5)
			{
				bGkCrashPendingRestart = false;
				GkRestartCount++;
				LastRestartAttemptTime = Now;
				UE_LOG(LogJakBridge, Warning, TEXT("Auto-restarting gk.exe (%d/3, last_code=%d)..."), GkRestartCount, LastGkExitCode);
				LaunchOpenGoalProcess(LastStartLevel);
			}
		}
		else
		{
			bGkCrashPendingRestart = false;
			bWeSpawnedGk = false;
			const FString CliName = GetGameCliName(ActiveGameId);
			const FString DataDir = ResolveGameDataDir(GetProjectRootDir(), CliName);
			LastLaunchError = FString::Printf(
				TEXT("OpenGOAL (gk.exe) exited immediately (code %d) after 3 attempts.\nData dir: %s\nVerify %s is installed in OpenGOAL Launcher or re-run Setup [O] with your ISO."),
				LastGkExitCode,
				*DataDir,
				*CliName.ToUpper());
			UE_LOG(LogJakBridge, Error, TEXT("%s"), *LastLaunchError);
		}
	}

	SmoothedUEDeltaTime = FMath::Lerp(SmoothedUEDeltaTime, static_cast<double>(FMath::Max(DeltaTime, 1e-4f)), 0.15);

	PollAndWriteInput(DeltaTime);

	const bool bGotNew = ReadLatestSlotLockFree();
	UpdateLiveEyeAtlas();
	UpdateLiveCarTextures();
	if (bGotNew)
	{
		LastNewFrameWallTime = Now;
		if (LastHzSampleSeq == 0)
		{
			LastHzSampleSeq = CurrFrame.frame_seq;
			LastHzSampleTime = Now;
		}
		else if ((Now - LastHzSampleTime) >= 1.0)
		{
			const uint64 DeltaSeq = CurrFrame.frame_seq - LastHzSampleSeq;
			MeasuredOpenGoalHz = static_cast<double>(DeltaSeq) / (Now - LastHzSampleTime);
			LastHzSampleSeq = CurrFrame.frame_seq;
			LastHzSampleTime = Now;
		}
	}
	else if (bHasCurrFrame)
	{
		RepeatedFrameCount++;
	}

	// Hysteresis-gated monotonic phase-locked sub-frame interpolation clock.
	// Prevents 0/1 ping-pong jitter when UE5 FPS hovers near 60 Hz and removes phase jumps on new frames.
	const bool bSequential = bHasCurrFrame && bHasPrevFrame && (PrevFrame.frame_seq + 1 == CurrFrame.frame_seq);
	if (!bSubFrameInterpActive && SmoothedUEDeltaTime < (1.0 / 70.0))
	{
		bSubFrameInterpActive = true;
	}
	else if (bSubFrameInterpActive && SmoothedUEDeltaTime > (1.0 / 63.0))
	{
		bSubFrameInterpActive = false;
	}
	if (bSequential && bSubFrameInterpActive)
	{
		const double CurrSeq = static_cast<double>(CurrFrame.frame_seq);
		if (InterpRenderSeq < (CurrSeq - 1.5) || InterpRenderSeq > (CurrSeq + 0.5))
		{
			InterpRenderSeq = CurrSeq - 1.0;
		}
		const double PhaseErr = (CurrSeq - 0.5) - InterpRenderSeq;
		const double EffHz = FMath::Clamp(60.0 + PhaseErr * 6.0, 57.0, 63.0);
		InterpRenderSeq += static_cast<double>(FMath::Clamp(DeltaTime, 0.0f, 0.05f)) * EffHz;
		InterpRenderSeq = FMath::Clamp(InterpRenderSeq, CurrSeq - 1.0, CurrSeq);
		InterpAlpha = static_cast<float>(FMath::Clamp(InterpRenderSeq - (CurrSeq - 1.0), 0.0, 1.0));
	}
	else
	{
		InterpAlpha = 1.0f;
		InterpRenderSeq = static_cast<double>(CurrFrame.frame_seq);
	}

	if (bHasCurrFrame)
	{
		const bool bIsJakXTrackWarp =
			(ActiveGameId == EJakGameId::JakX &&
			 PendingContinueWarp != TEXT("__new_game__") &&
			 PendingContinueWarp != TEXT("__title_screen__"));
		const bool bWarpReady = bIsJakXTrackWarp
			? (bHasLiveCarPaintTex || CurrFrame.frame_seq >= 720u)
			: (CurrFrame.frame_seq >= 45u);
		if (!PendingContinueWarp.IsEmpty() && bWarpReady)
		{
			const FString WarpToSend = PendingContinueWarp;
			PendingContinueWarp.Empty();
			SendContinueWarp(WarpToSend);
		}
		if (bLobbyCaptureActive && !bLobbyCaptureSceneSaved)
		{
			if (bGotNew)
			{
				SampleLobbySceneCaptureFrame();
			}
		}
		if (!bAmbientLauncherMode && CurrFrame.world.current_continue[0] != '\0' && (Now - LastCampaignSaveTime) >= 3.0)
		{
			const FString CurrCont = UTF8_TO_TCHAR(CurrFrame.world.current_continue);
			const FString LowerCont = CurrCont.ToLower().TrimStartAndEnd();
			const bool bSkipTitleIntro =
				LowerCont == TEXT("title-start") ||
				LowerCont == TEXT("title-restart") ||
				LowerCont == TEXT("demo-start") ||
				LowerCont == TEXT("intro-start") ||
				LowerCont == TEXT("pre-intro-start");
			const FString Key = FString::Printf(TEXT("%d:%s"), static_cast<int32>(ActiveGameId), *CurrCont);
			if (!bSkipTitleIntro && Key != LastSavedCampaignKey)
			{
				LastCampaignSaveTime = Now;
				LastSavedCampaignKey = Key;
				SaveTrilogyCampaign(ActiveGameId, CurrCont);
			}
		}
	}
}

FString UJakBridgeSubsystem::ResolveProjectRootDir()
{
	auto LooksLikeRoot = [](const FString& Candidate) -> bool
	{
		if (Candidate.IsEmpty())
		{
			return false;
		}
		return FPaths::FileExists(FPaths::Combine(Candidate, TEXT("opengoal/out/build/Release/bin/gk.exe")))
			|| FPaths::FileExists(FPaths::Combine(Candidate, TEXT("external/opengoal/out/build/Release/bin/gk.exe")))
			|| FPaths::FileExists(FPaths::Combine(Candidate, TEXT("version.json")));
	};

	const TArray<FString> Candidates = {
		FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT(".."))),
		FPaths::ConvertRelativePathToFull(FPaths::LaunchDir()),
		FPaths::ConvertRelativePathToFull(FPaths::Combine(FPlatformProcess::BaseDir(), TEXT("../../.."))),
		FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir()),
	};
	for (const FString& Cand : Candidates)
	{
		if (LooksLikeRoot(Cand))
		{
			return Cand;
		}
	}
	return Candidates[0];
}

FString UJakBridgeSubsystem::GetProjectRootDir() const
{
	return ResolveProjectRootDir();
}

static const TCHAR* GetGameMemcardSerialDir(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak1: return TEXT("BASCUS-97124AYBABTU!");
		case EJakGameId::Jak2: return TEXT("BASCUS-97265AYBABTU!");
		case EJakGameId::Jak3: return TEXT("BASCUS-97330AYBABTU!");
		case EJakGameId::JakX: return TEXT("BASCUS-97429AYBABTU!");
		default: return TEXT("BASCUS-97124AYBABTU!");
	}
}

static bool IsNonEmptyBankFile(const FString& Path, FDateTime& OutStamp)
{
	if (!FPaths::FileExists(Path))
	{
		return false;
	}
	const int64 Size = IFileManager::Get().FileSize(*Path);
	if (Size < 64)
	{
		return false;
	}
	if (TUniquePtr<FArchive> Ar = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*Path)))
	{
		uint32 SaveCount = 0;
		Ar->Serialize(&SaveCount, sizeof(SaveCount));
		if (SaveCount == 0)
		{
			return false;
		}
	}
	OutStamp = IFileManager::Get().GetTimeStamp(*Path);
	return true;
}

bool UJakBridgeSubsystem::FindGameSaveFile(EJakGameId Game, int32 SlotIdx, FDateTime* OutStamp)
{
	if (SlotIdx < 0 || SlotIdx >= 4)
	{
		return false;
	}
	const FString RootDir = ResolveProjectRootDir();
	const FString Cli = GetGameCliName(Game);
	const TCHAR* Serial = GetGameMemcardSerialDir(Game);

	TArray<FString> Candidates;
	const FString OpenGoalSaveDir = FPaths::Combine(RootDir, TEXT("opengoal_config"), TEXT("OpenGOAL"), Cli, TEXT("saves"));
	Candidates.Add(FPaths::Combine(OpenGoalSaveDir, Serial, FString::Printf(TEXT("bank%d.bin"), SlotIdx * 2)));
	Candidates.Add(FPaths::Combine(OpenGoalSaveDir, Serial, FString::Printf(TEXT("bank%d.bin"), SlotIdx * 2 + 1)));
	Candidates.Add(FPaths::Combine(OpenGoalSaveDir, FString::Printf(TEXT("SAVE%d.bin"), SlotIdx)));
	Candidates.Add(FPaths::Combine(OpenGoalSaveDir, FString::Printf(TEXT("bank%d.bin"), SlotIdx)));

	const FString LegacySaveDir = FPaths::Combine(RootDir, TEXT("opengoal_config"), Cli, TEXT("saves"));
	Candidates.Add(FPaths::Combine(LegacySaveDir, Serial, FString::Printf(TEXT("bank%d.bin"), SlotIdx * 2)));
	Candidates.Add(FPaths::Combine(LegacySaveDir, Serial, FString::Printf(TEXT("bank%d.bin"), SlotIdx * 2 + 1)));
	Candidates.Add(FPaths::Combine(LegacySaveDir, FString::Printf(TEXT("SAVE%d.bin"), SlotIdx)));
	Candidates.Add(FPaths::Combine(LegacySaveDir, FString::Printf(TEXT("bank%d.bin"), SlotIdx)));

	bool bFound = false;
	FDateTime BestStamp(0);
	for (const FString& Cand : Candidates)
	{
		FDateTime Stamp(0);
		if (IsNonEmptyBankFile(Cand, Stamp))
		{
			if (!bFound || Stamp > BestStamp)
			{
				BestStamp = Stamp;
			}
			bFound = true;
		}
	}
	if (bFound && OutStamp)
	{
		*OutStamp = BestStamp;
	}
	return bFound;
}

int32 UJakBridgeSubsystem::FindFirstGameSaveSlot(EJakGameId Game)
{
	int32 BestSlot = -1;
	FDateTime BestStamp(0);
	for (int32 s = 0; s < 4; ++s)
	{
		FDateTime Stamp(0);
		if (FindGameSaveFile(Game, s, &Stamp))
		{
			if (BestSlot < 0 || Stamp > BestStamp)
			{
				BestSlot = s;
				BestStamp = Stamp;
			}
		}
	}
	return BestSlot;
}

FString UJakBridgeSubsystem::GetCampaignSavePath() const
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config"), TEXT("JakTrilogyCampaign.json"));
}

bool UJakBridgeSubsystem::IsGameReady(EJakGameId Game) const
{
	const FString RootDir = GetProjectRootDir();
	const FString CliName = GetGameCliName(Game);
	const FString DataDir = ResolveGameDataDir(RootDir, CliName);
	return HasExtractedGameData(DataDir, CliName);
}

bool UJakBridgeSubsystem::IsChapterContentAvailable(EJakGameId Game) const
{
	return FPackageName::DoesPackageExist(GetLobbyCheckPackagePath(Game))
		&& FPackageName::DoesPackageExist(GetChapterAssetCheckPackagePath(Game));
}

FJakTrilogyCampaignState UJakBridgeSubsystem::LoadTrilogyCampaign() const
{
	FJakTrilogyCampaignState State;
	State.UnlockedDestinations.AddUnique(TEXT("jak1:village1-hut"));

	FString JsonStr;
	if (FFileHelper::LoadFileToString(JsonStr, *GetCampaignSavePath()))
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
		if (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid())
		{
			FString LastGameStr;
			if (Root->TryGetStringField(TEXT("last_game"), LastGameStr))
			{
				if (LastGameStr.Equals(TEXT("jak2"), ESearchCase::IgnoreCase)) State.LastGame = EJakGameId::Jak2;
				else if (LastGameStr.Equals(TEXT("jak3"), ESearchCase::IgnoreCase)) State.LastGame = EJakGameId::Jak3;
				else if (LastGameStr.Equals(TEXT("jakx"), ESearchCase::IgnoreCase)) State.LastGame = EJakGameId::JakX;
				else State.LastGame = EJakGameId::Jak1;
			}
			const TSharedPtr<FJsonObject>* CpsObj = nullptr;
			if (Root->TryGetObjectField(TEXT("checkpoints"), CpsObj) && CpsObj && CpsObj->IsValid())
			{
				(*CpsObj)->TryGetStringField(TEXT("jak1"), State.LastCheckpoints[0]);
				(*CpsObj)->TryGetStringField(TEXT("jak2"), State.LastCheckpoints[1]);
				(*CpsObj)->TryGetStringField(TEXT("jak3"), State.LastCheckpoints[2]);
				(*CpsObj)->TryGetStringField(TEXT("jakx"), State.LastCheckpoints[3]);
			}
			const TArray<TSharedPtr<FJsonValue>>* UnlocksArr = nullptr;
			if (Root->TryGetArrayField(TEXT("unlocked_destinations"), UnlocksArr) && UnlocksArr)
			{
				for (const TSharedPtr<FJsonValue>& Val : *UnlocksArr)
				{
					FString DestStr;
					if (Val.IsValid() && Val->TryGetString(DestStr) && !DestStr.IsEmpty())
					{
						State.UnlockedDestinations.AddUnique(DestStr.ToLower());
					}
				}
			}
			Root->TryGetBoolField(TEXT("has_saved_progress"), State.bHasSavedProgress);
			Root->TryGetStringField(TEXT("updated_at"), State.LastUpdatedIso);
		}
	}

	if (FindFirstGameSaveSlot(EJakGameId::Jak2) >= 0) State.UnlockedDestinations.AddUnique(TEXT("jak2:game-start"));
	if (FindFirstGameSaveSlot(EJakGameId::Jak3) >= 0) State.UnlockedDestinations.AddUnique(TEXT("jak3:wascitya-start"));
	if (FindFirstGameSaveSlot(EJakGameId::JakX) >= 0) State.UnlockedDestinations.AddUnique(TEXT("jakx:menu2-start"));
	if (State.bHasSavedProgress)
	{
		for (int32 i = 0; i < 4; ++i)
		{
			if (!State.LastCheckpoints[i].IsEmpty())
			{
				const FString Cli = GetGameCliName(static_cast<EJakGameId>(i + 1));
				State.UnlockedDestinations.AddUnique(FString::Printf(TEXT("%s:%s"), *Cli, *State.LastCheckpoints[i].ToLower()));
			}
		}
	}
	return State;
}

static bool IsTitleOrIntroContinue(const FString& Cp)
{
	const FString L = Cp.ToLower().TrimStartAndEnd();
	return L.IsEmpty() ||
		L == TEXT("title-start") ||
		L == TEXT("title-restart") ||
		L == TEXT("demo-start") ||
		L == TEXT("intro-start") ||
		L == TEXT("pre-intro-start") ||
		L == TEXT("fmv-intro") ||
		L == TEXT("fmv-outro");
}

void UJakBridgeSubsystem::SaveTrilogyCampaign(EJakGameId Game, const FString& Checkpoint)
{
	if (IsTitleOrIntroContinue(Checkpoint))
	{
		return;
	}
	FJakTrilogyCampaignState State = LoadTrilogyCampaign();
	State.LastGame = Game;
	const int32 Idx = FMath::Clamp(static_cast<int32>(Game) - 1, 0, 3);
	if (!Checkpoint.IsEmpty())
	{
		State.LastCheckpoints[Idx] = Checkpoint;
		const FString Cli = GetGameCliName(Game);
		const FString LowerCp = Checkpoint.ToLower();
		State.UnlockedDestinations.AddUnique(FString::Printf(TEXT("%s:%s"), *Cli, *LowerCp));

		if (Game == EJakGameId::Jak1)
		{
			if (LowerCp.StartsWith(TEXT("village1")) || LowerCp.StartsWith(TEXT("beach")) ||
				LowerCp.StartsWith(TEXT("jungle")) || LowerCp.StartsWith(TEXT("misty")) ||
				LowerCp.StartsWith(TEXT("training")))
			{
				State.UnlockedDestinations.AddUnique(TEXT("jak1:village1-hut"));
			}
			else if (LowerCp.StartsWith(TEXT("village2")) || LowerCp.StartsWith(TEXT("sunken")) ||
				LowerCp.StartsWith(TEXT("swamp")) || LowerCp.StartsWith(TEXT("rolling")) ||
				LowerCp.StartsWith(TEXT("firecanyon")))
			{
				State.UnlockedDestinations.AddUnique(TEXT("jak1:village2-start"));
			}
			else if (LowerCp.StartsWith(TEXT("village3")) || LowerCp.StartsWith(TEXT("snow")) ||
				LowerCp.StartsWith(TEXT("maincave")) || LowerCp.StartsWith(TEXT("darkcave")) ||
				LowerCp.StartsWith(TEXT("robocave")) || LowerCp.StartsWith(TEXT("ogre")))
			{
				State.UnlockedDestinations.AddUnique(TEXT("jak1:village3-start"));
			}
			else if (LowerCp.StartsWith(TEXT("citadel")) || LowerCp.StartsWith(TEXT("lavatube")) ||
				LowerCp.StartsWith(TEXT("finalboss")))
			{
				State.UnlockedDestinations.AddUnique(TEXT("jak1:citadel-elevator"));
			}
		}
		else if (Game == EJakGameId::Jak2)
		{
			if (LowerCp.StartsWith(TEXT("prison")) || LowerCp.StartsWith(TEXT("game-start")) ||
				LowerCp.StartsWith(TEXT("fortress")))
			{
				State.UnlockedDestinations.AddUnique(TEXT("jak2:game-start"));
			}
			else
			{
				State.UnlockedDestinations.AddUnique(TEXT("jak2:vinroom-start"));
				if (LowerCp.StartsWith(TEXT("ctyport")) || LowerCp.StartsWith(TEXT("hiphog")))
				{
					State.UnlockedDestinations.AddUnique(TEXT("jak2:ctyport-hiphog"));
				}
			}
		}
		else if (Game == EJakGameId::Jak3)
		{
			if (LowerCp.StartsWith(TEXT("was")) || LowerCp.StartsWith(TEXT("desert")) ||
				LowerCp.StartsWith(TEXT("temple")) || LowerCp.StartsWith(TEXT("volcano")))
			{
				State.UnlockedDestinations.AddUnique(TEXT("jak3:wascitya-start"));
			}
			else
			{
				State.UnlockedDestinations.AddUnique(TEXT("jak3:ctyport-start"));
				if (LowerCp.StartsWith(TEXT("precur")))
				{
					State.UnlockedDestinations.AddUnique(TEXT("jak3:precura-start"));
				}
			}
		}
	}
	State.bHasSavedProgress = true;
	State.LastUpdatedIso = FDateTime::UtcNow().ToIso8601();

	TSharedRef<FJsonObject> CpsObj = MakeShared<FJsonObject>();
	CpsObj->SetStringField(TEXT("jak1"), State.LastCheckpoints[0]);
	CpsObj->SetStringField(TEXT("jak2"), State.LastCheckpoints[1]);
	CpsObj->SetStringField(TEXT("jak3"), State.LastCheckpoints[2]);
	CpsObj->SetStringField(TEXT("jakx"), State.LastCheckpoints[3]);

	TArray<TSharedPtr<FJsonValue>> UnlocksJson;
	for (const FString& Dest : State.UnlockedDestinations)
	{
		UnlocksJson.Add(MakeShared<FJsonValueString>(Dest));
	}

	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("last_game"), GetGameCliName(State.LastGame));
	Root->SetObjectField(TEXT("checkpoints"), CpsObj);
	Root->SetArrayField(TEXT("unlocked_destinations"), UnlocksJson);
	Root->SetBoolField(TEXT("has_saved_progress"), State.bHasSavedProgress);
	Root->SetStringField(TEXT("updated_at"), State.LastUpdatedIso);

	FString OutJson;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutJson);
	FJsonSerializer::Serialize(Root, Writer);
	const FString SavePath = GetCampaignSavePath();
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(SavePath), true);
	FFileHelper::SaveStringToFile(OutJson, *SavePath);
}

bool UJakBridgeSubsystem::IsDestinationUnlocked(EJakGameId Game, const FString& ContinueName) const
{
	if (IsAnyDevModeActive())
	{
		return true;
	}
	const FString Key = FString::Printf(TEXT("%s:%s"), *GetGameCliName(Game), *ContinueName.ToLower());
	const FJakTrilogyCampaignState State = LoadTrilogyCampaign();
	if (State.UnlockedDestinations.Contains(Key))
	{
		return true;
	}
	const int32 Idx = FMath::Clamp(static_cast<int32>(Game) - 1, 0, 3);
	return State.bHasSavedProgress && State.LastCheckpoints[Idx].Equals(ContinueName, ESearchCase::IgnoreCase);
}

bool UJakBridgeSubsystem::TransitionToTrilogyChapter(UWorld* World, EJakGameId TargetGame, bool bStoryIntro, const FString& OptionalCheckpoint)
{
	return TransitionToTrilogyChapterWithMode(
		World,
		TargetGame,
		bStoryIntro ? EJakLaunchMode::NewGameCutscenes : EJakLaunchMode::FastSandbox,
		OptionalCheckpoint);
}

bool UJakBridgeSubsystem::TransitionToTrilogyChapterWithMode(UWorld* World, EJakGameId TargetGame, EJakLaunchMode LaunchMode, const FString& OptionalCheckpoint)
{
	if (!World)
	{
		return false;
	}
	if (!bAmbientLauncherMode && bHasCurrFrame && CurrFrame.world.current_continue[0] != '\0')
	{
		SaveTrilogyCampaign(ActiveGameId, UTF8_TO_TCHAR(CurrFrame.world.current_continue));
	}

	EJakLaunchMode EffectiveMode = LaunchMode;
	FString EffectiveCheckpoint = OptionalCheckpoint;
	if (EffectiveMode == EJakLaunchMode::Continue)
	{
		if (EffectiveCheckpoint.StartsWith(TEXT("__load_slot__:")))
		{
			EffectiveMode = EJakLaunchMode::FastSandbox;
		}
		else
		{
			const FJakTrilogyCampaignState State = LoadTrilogyCampaign();
			const int32 Idx = FMath::Clamp(static_cast<int32>(TargetGame) - 1, 0, 3);
			const FString SavedCp = State.LastCheckpoints[Idx];
			const int32 SaveSlot = FindFirstGameSaveSlot(TargetGame);
			if (EffectiveCheckpoint.IsEmpty() && SaveSlot >= 0)
			{
				EffectiveMode = EJakLaunchMode::FastSandbox;
				EffectiveCheckpoint = FString::Printf(TEXT("__load_slot__:%d"), SaveSlot);
			}
			else if (State.bHasSavedProgress && !SavedCp.IsEmpty())
			{
				EffectiveMode = EJakLaunchMode::FastSandbox;
				if (EffectiveCheckpoint.IsEmpty())
				{
					EffectiveCheckpoint = SavedCp;
				}
			}
			else
			{
				EffectiveMode = EJakLaunchMode::NewGameCutscenes;
				EffectiveCheckpoint.Empty();
			}
		}
	}

	SetAmbientLauncherMode(false);
	StopIsolatedLobbyScene();
	SetNextLaunchMode(EffectiveMode);
	SetPendingContinueWarp(EffectiveCheckpoint);
	if (EffectiveMode == EJakLaunchMode::NewGameCutscenes ||
		EffectiveMode == EJakLaunchMode::OriginalTitle ||
		TargetGame != ActiveGameId)
	{
		StopBridge();
	}
	const TCHAR* TargetMap = TEXT("/Game/Maps/L_JakWorld_Hybrid");
	if (TargetGame == EJakGameId::Jak2) TargetMap = TEXT("/Game/Jak2/Maps/L_Jak2World_Hybrid");
	else if (TargetGame == EJakGameId::Jak3) TargetMap = TEXT("/Game/Jak3/Maps/L_Jak3World_Hybrid");
	else if (TargetGame == EJakGameId::JakX) TargetMap = TEXT("/Game/JakX/Maps/L_JakXWorld_Hybrid");
	UGameplayStatics::OpenLevel(World, FName(TargetMap));
	return true;
}

bool UJakBridgeSubsystem::CopyLatestOverlay(TArray<uint8>& OutRGBA, uint32& OutWidth, uint32& OutHeight, bool& bOutActive, uint64& InOutLastSeq)
{
	if (!OverlayShmPtr || OverlayShmPtr->magic != JAK_BRIDGE_MAGIC || OverlayShmPtr->version != JAK_BRIDGE_VERSION)
	{
		return false;
	}
	const uint64 Pub = OverlayShmPtr->published_seq.load(std::memory_order_acquire);
	if (Pub == 0 || Pub == InOutLastSeq)
	{
		return false;
	}

	int32 BestIdx = -1;
	uint64 BestSeq = 0;
	for (uint32 i = 0; i < JAK_OVERLAY_SLOTS; ++i)
	{
		const uint64 S = OverlayShmPtr->slots[i].seq.load(std::memory_order_acquire);
		if (S == Pub)
		{
			BestIdx = static_cast<int32>(i);
			BestSeq = S;
			break;
		}
		if (S > BestSeq)
		{
			BestIdx = static_cast<int32>(i);
			BestSeq = S;
		}
	}
	if (BestIdx < 0 || BestSeq == 0 || BestSeq == InOutLastSeq)
	{
		return false;
	}
	const JakBridgeOverlaySlot& Slot = OverlayShmPtr->slots[BestIdx];
	const uint64 SeqBefore = BestSeq;

	if (Slot.active == 0 || Slot.width == 0 || Slot.height == 0 ||
		Slot.width > JAK_OVERLAY_MAX_W || Slot.height > JAK_OVERLAY_MAX_H)
	{
		if (Slot.seq.load(std::memory_order_acquire) != SeqBefore)
		{
			return false;
		}
		OutWidth = 0;
		OutHeight = 0;
		bOutActive = false;
		InOutLastSeq = SeqBefore;
		return true;
	}

	const uint32 W = Slot.width;
	const uint32 H = Slot.height;
	const uint32 RowBytes = W * 4u;
	OutRGBA.SetNumUninitialized(static_cast<int32>(RowBytes * H));
	if (Slot.flip_y != 0)
	{
		for (uint32 Y = 0; Y < H; ++Y)
		{
			const uint32 SrcRow = H - 1u - Y;
			FMemory::Memcpy(
				OutRGBA.GetData() + static_cast<SIZE_T>(Y) * RowBytes,
				Slot.rgba + static_cast<SIZE_T>(SrcRow) * RowBytes,
				RowBytes);
		}
	}
	else
	{
		FMemory::Memcpy(OutRGBA.GetData(), Slot.rgba, static_cast<SIZE_T>(RowBytes) * H);
	}
	if (Slot.seq.load(std::memory_order_acquire) != SeqBefore)
	{
		return false;
	}

	OutWidth = W;
	OutHeight = H;
	bOutActive = true;
	InOutLastSeq = SeqBefore;
	return true;
}

void UJakBridgeSubsystem::UpdateLiveEyeAtlas()
{
	if (!EyesShmPtr || EyesShmPtr->magic != JAK_BRIDGE_MAGIC || EyesShmPtr->version != JAK_BRIDGE_VERSION)
	{
		return;
	}

	// Seqlock: odd seq means writer is mid-update; wait until an even, changed seq is observed.
	const uint64 PubSeq = EyesShmPtr->seq.load(std::memory_order_acquire);
	if (PubSeq == 0 || (PubSeq & 1ULL) != 0 || PubSeq == LastEyesSeq)
	{
		return;
	}

	const uint64 Mask = EyesShmPtr->valid_mask.load(std::memory_order_acquire);
	if (Mask == 0)
	{
		return;
	}

	constexpr uint32 Dim = JAK_EYE_TEX_DIM;
	constexpr uint32 AtlasW = JAK_EYE_ATLAS_COLS * Dim;
	constexpr uint32 AtlasH = JAK_EYE_ATLAS_ROWS * Dim;

	const int32 TotalBytes = static_cast<int32>(AtlasW * AtlasH * 4u);
	if (EyeAtlasStagingRGBA.Num() != TotalBytes)
	{
		EyeAtlasStagingRGBA.SetNumZeroed(TotalBytes);
	}

	constexpr uint32 SlotRowBytes = Dim * 4u;
	constexpr uint32 AtlasRowBytes = AtlasW * 4u;
	uint8* DstBase = EyeAtlasStagingRGBA.GetData();

	for (uint32 s = 0; s < JAK_EYE_MAX_SLOTS; ++s)
	{
		if ((Mask & (1ULL << s)) == 0)
		{
			continue;
		}
		const uint32 Col = s % JAK_EYE_ATLAS_COLS;
		const uint32 Row = s / JAK_EYE_ATLAS_COLS;
		const uint8* Src = EyesShmPtr->rgba[s];
		for (uint32 y = 0; y < Dim; ++y)
		{
			uint8* Dst = DstBase + static_cast<SIZE_T>((Row * Dim + y) * AtlasRowBytes + Col * SlotRowBytes);
			FMemory::Memcpy(Dst, Src + static_cast<SIZE_T>(y) * SlotRowBytes, SlotRowBytes);
		}
	}

	JakBridgeEyeSlotAnim AnimCopy[JAK_EYE_MAX_SLOTS]{};
	FMemory::Memcpy(AnimCopy, EyesShmPtr->anim, sizeof(AnimCopy));

	// Re-check seqlock after copying; discard torn read and retry next tick.
	if (EyesShmPtr->seq.load(std::memory_order_acquire) != PubSeq)
	{
		return;
	}

	if (!LiveEyeAtlasTexture)
	{
		LiveEyeAtlasTexture = UTexture2D::CreateTransient(AtlasW, AtlasH, PF_R8G8B8A8, NAME_None);
		if (LiveEyeAtlasTexture)
		{
			LiveEyeAtlasTexture->Filter = TF_Bilinear;
			LiveEyeAtlasTexture->SRGB = true;
			LiveEyeAtlasTexture->AddressX = TA_Clamp;
			LiveEyeAtlasTexture->AddressY = TA_Clamp;
			LiveEyeAtlasTexture->NeverStream = true;
			LiveEyeAtlasTexture->UpdateResource();
		}
	}

	LastEyesSeq = PubSeq;
	ValidEyesMask = Mask;
	FMemory::Memcpy(LiveEyeSlotAnims, AnimCopy, sizeof(LiveEyeSlotAnims));

	if (LiveEyeAtlasTexture && LiveEyeAtlasTexture->GetResource())
	{
		FTextureResource* TexRes = LiveEyeAtlasTexture->GetResource();
		TArray<uint8> UploadCopy = EyeAtlasStagingRGBA;
		ENQUEUE_RENDER_COMMAND(UpdateJakLiveEyeAtlas)(
			[TexRes, Data = MoveTemp(UploadCopy), AtlasW, AtlasH](FRHICommandListImmediate& RHICmdList)
			{
				if (FRHITexture* RHI = TexRes ? TexRes->GetTexture2DRHI() : nullptr)
				{
					const FUpdateTextureRegion2D Region(0, 0, 0, 0, AtlasW, AtlasH);
					RHICmdList.UpdateTexture2D(RHI, 0, Region, AtlasW * 4u, Data.GetData());
				}
			});
	}
}

void UJakBridgeSubsystem::UpdateLiveCarTextures()
{
	if (!CarTexShmPtr || CarTexShmPtr->magic != JAK_BRIDGE_MAGIC || CarTexShmPtr->version != JAK_BRIDGE_VERSION)
	{
		return;
	}

	const uint64 PubGlobal = CarTexShmPtr->global_seq.load(std::memory_order_acquire);
	if (PubGlobal == 0 || PubGlobal == LastCarTexGlobalSeq)
	{
		return;
	}

	const uint32 Count = FMath::Min<uint32>(CarTexShmPtr->slot_count.load(std::memory_order_acquire), JAK_CARTEX_MAX_SLOTS);
	bool bAnyTorn = false;
	for (uint32 i = 0; i < Count; ++i)
	{
		const JakBridgeCarTexSlot& Slot = CarTexShmPtr->slots[i];
		const uint64 SlotSeq = Slot.seq.load(std::memory_order_acquire);
		// Seqlock: odd seq means writer is mid-update.
		if (SlotSeq == 0 || (SlotSeq & 1ULL) != 0 || SlotSeq == CarTexSlotLastSeq[i])
		{
			if ((SlotSeq & 1ULL) != 0)
			{
				bAnyTorn = true;
			}
			continue;
		}
		const uint32 W = Slot.width;
		const uint32 H = Slot.height;
		if (W == 0 || H == 0 || W > JAK_CARTEX_MAX_DIM || H > JAK_CARTEX_MAX_DIM)
		{
			continue;
		}
		char TexBuf[65] = {};
		char LvlBuf[33] = {};
		FMemory::Memcpy(TexBuf, Slot.tex_name, 63);
		FMemory::Memcpy(LvlBuf, Slot.level_name, 31);
		const int32 NumBytes = static_cast<int32>(W * H * 4u);
		TArray<uint8> PixelCopy;
		PixelCopy.SetNumUninitialized(NumBytes);
		FMemory::Memcpy(PixelCopy.GetData(), Slot.rgba, static_cast<SIZE_T>(NumBytes));

		// Verify seqlock stayed unchanged during copy.
		if (Slot.seq.load(std::memory_order_acquire) != SlotSeq)
		{
			bAnyTorn = true;
			continue;
		}

		const FString TexName = UTF8_TO_TCHAR(TexBuf);
		const FString LvlName = UTF8_TO_TCHAR(LvlBuf);
		if (TexName.IsEmpty())
		{
			continue;
		}

		const FString FullKey = FString::Printf(TEXT("%s:%s"), *LvlName, *TexName);
		if (!LvlName.IsEmpty())
		{
			bHasLiveCarPaintTex = true;
		}
		CarTexSlotLastSeq[i] = SlotSeq;

		TObjectPtr<UTexture2D>* Existing = LiveCarTextures.Find(FullKey);
		UTexture2D* Tex = Existing ? Existing->Get() : nullptr;
		if (!Tex || Tex->GetSizeX() != static_cast<int32>(W) || Tex->GetSizeY() != static_cast<int32>(H))
		{
			// Use NAME_None so resized/wrapped slots never collide on a reused UObject FName.
			Tex = UTexture2D::CreateTransient(static_cast<int32>(W), static_cast<int32>(H), PF_R8G8B8A8, NAME_None);
			if (Tex)
			{
				Tex->Filter = TF_Bilinear;
				Tex->SRGB = true;
				Tex->AddressX = TA_Wrap;
				Tex->AddressY = TA_Wrap;
				Tex->NeverStream = true;
				Tex->UpdateResource();
				LiveCarTextures.Add(FullKey, Tex);
				if (!LiveCarTexturesFallback.Contains(TexName))
				{
					LiveCarTexturesFallback.Add(TexName, Tex);
				}
			}
		}

		if (Tex && Tex->GetResource())
		{
			FTextureResource* TexRes = Tex->GetResource();
			ENQUEUE_RENDER_COMMAND(UpdateJakLiveCarTex)(
				[TexRes, Data = MoveTemp(PixelCopy), W, H](FRHICommandListImmediate& RHICmdList)
				{
					if (FRHITexture* RHI = TexRes ? TexRes->GetTexture2DRHI() : nullptr)
					{
						const FUpdateTextureRegion2D Region(0, 0, 0, 0, W, H);
						RHICmdList.UpdateTexture2D(RHI, 0, Region, W * 4u, Data.GetData());
					}
				});
		}
	}

	if (!bAnyTorn)
	{
		LastCarTexGlobalSeq = PubGlobal;
	}
}

UTexture2D* UJakBridgeSubsystem::FindLiveCarTexture(const FString& TexName, const FString& LevelName) const
{
	if (TexName.IsEmpty() || (LiveCarTextures.IsEmpty() && LiveCarTexturesFallback.IsEmpty()))
	{
		return nullptr;
	}
	const FString LowTex = TexName.ToLower();
	const FString LowLvl = LevelName.ToLower();
	if (!LowLvl.IsEmpty())
	{
		if (const TObjectPtr<UTexture2D>* Found = LiveCarTextures.Find(FString::Printf(TEXT("%s:%s"), *LowLvl, *LowTex)))
		{
			return Found->Get();
		}
	}
	if (const TObjectPtr<UTexture2D>* Fallback = LiveCarTexturesFallback.Find(LowTex))
	{
		return Fallback->Get();
	}
	return nullptr;
}
