#include "JakBridgeSubsystem.h"
#include "JakBridgeModule.h"

#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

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
	return true;
}

FString UJakBridgeSubsystem::GetGameCliName(EJakGameId Game)
{
	switch (Game)
	{
		case EJakGameId::Jak2: return TEXT("jak2");
		case EJakGameId::Jak3: return TEXT("jak3");
		default:               return TEXT("jak1");
	}
}

static FString ResolveGameDataDir(const FString& RootDir, const FString& CliName)
{
	// 1. Explicit environment variable override
	const FString EnvRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("JAK_DATA_ROOT"));
	if (!EnvRoot.IsEmpty())
	{
		const FString EnvPerGame = FPaths::Combine(EnvRoot, CliName, TEXT("data"));
		if (FPaths::DirectoryExists(EnvPerGame))
		{
			return EnvPerGame;
		}
		if (FPaths::DirectoryExists(EnvRoot))
		{
			return EnvRoot;
		}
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
			if (RootObj->TryGetStringField(KeyPerGame, ConfiguredDir) && !ConfiguredDir.IsEmpty() && FPaths::DirectoryExists(ConfiguredDir))
			{
				return ConfiguredDir;
			}
		}
	}

	// 3. Repo-local gamedata/<game>/data created by Setup.ps1
	const FString RepoGameData = FPaths::Combine(RootDir, TEXT("gamedata"), CliName, TEXT("data"));
	if (FPaths::DirectoryExists(RepoGameData))
	{
		return RepoGameData;
	}

	// 4. Fallback to the standard OpenGOAL launcher active/<game>/data under the user's Documents folder
	return FPaths::Combine(FPlatformProcess::UserDir(), TEXT("active"), CliName, TEXT("data"));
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

	const FString RootDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("..")));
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
		UE_LOG(LogJakBridge, Error, TEXT("Missing gk.exe at %s"), *GkExe);
		return false;
	}

	FString Params = FString::Printf(
		TEXT("--ue-bridge -g %s --proj-path \"%s\" --config-path \"%s\" -- -boot -fakeiso -debug"),
		*CliName,
		*ProjDir,
		*ConfigDir);
	if (ActiveGameId == EJakGameId::Jak1 && !StartLevel.IsEmpty())
	{
		Params += FString::Printf(TEXT(" -level %s"), *StartLevel);
	}

	UE_LOG(LogJakBridge, Log, TEXT("Launching OpenGOAL headless: %s %s"), *GkExe, *Params);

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

	if (!GkProcHandle.IsValid())
	{
		UE_LOG(LogJakBridge, Error, TEXT("Failed to launch gk.exe"));
		return false;
	}

	bWeSpawnedGk = true;
	UE_LOG(LogJakBridge, Log, TEXT("Launched gk.exe (pid=%u)"), ChildPid);
	return true;
}

void UJakBridgeSubsystem::CloseSharedMemory()
{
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
	CloseSharedMemory();
}

void UJakBridgeSubsystem::SendSetTimeOfDay(float Hour, bool bLock)
{
	if (!ShmPtr)
	{
		return;
	}
	ShmPtr->input.cmd_type = 2;
	if (!bLock)
	{
		std::snprintf(ShmPtr->input.cmd_arg, sizeof(ShmPtr->input.cmd_arg), "auto");
	}
	else
	{
		const float ClampedHour = FMath::Clamp(Hour, 0.0f, 23.99f);
		std::snprintf(ShmPtr->input.cmd_arg, sizeof(ShmPtr->input.cmd_arg), "%.2f,lock", ClampedHour);
	}
	std::atomic_thread_fence(std::memory_order_release);
	ShmPtr->input.cmd_seq += 1;
}

void UJakBridgeSubsystem::SendTeleportMeters(float X, float Y, float Z)
{
	if (!ShmPtr)
	{
		return;
	}
	ShmPtr->input.cmd_type = 3;
	std::snprintf(ShmPtr->input.cmd_arg, sizeof(ShmPtr->input.cmd_arg), "%.2f,%.2f,%.2f", X, Y, Z);
	std::atomic_thread_fence(std::memory_order_release);
	ShmPtr->input.cmd_seq += 1;
}

void UJakBridgeSubsystem::SendDevRefillAndOrbs()
{
	if (!ShmPtr)
	{
		return;
	}
	ShmPtr->input.cmd_type = 4;
	std::snprintf(ShmPtr->input.cmd_arg, sizeof(ShmPtr->input.cmd_arg), "1");
	std::atomic_thread_fence(std::memory_order_release);
	ShmPtr->input.cmd_seq += 1;
}

void UJakBridgeSubsystem::SendContinueWarp(const FString& ContinueName)
{
	if (!ShmPtr || ContinueName.IsEmpty())
	{
		return;
	}
	ShmPtr->input.cmd_type = 5;
	auto AnsiName = StringCast<ANSICHAR>(*ContinueName);
	std::snprintf(ShmPtr->input.cmd_arg, sizeof(ShmPtr->input.cmd_arg), "%s", AnsiName.Get());
	std::atomic_thread_fence(std::memory_order_release);
	ShmPtr->input.cmd_seq += 1;
}

void UJakBridgeSubsystem::RestartBridge()
{
	const EJakGameId Game = ActiveGameId;
	const FString Level = LastStartLevel;
	StopBridge();
	GkRestartCount = 0;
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
		ShmPtr->input.flags = JAK_INPUT_UE_CONNECTED | (((SynthButtons & JAK_BTN_START) != 0) ? JAK_INPUT_ALLOW_START : 0u);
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
		ShmPtr->input.flags = JAK_INPUT_UE_CONNECTED | JAK_INPUT_ALLOW_START;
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
		ShmPtr->input.flags = JAK_INPUT_UE_CONNECTED | (bMenuPaused ? JAK_INPUT_PAUSE_SIM : JAK_INPUT_NEUTRAL_PAD);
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

	const bool bGoalMenuOpen = bHasCurrFrame &&
		(CurrFrame.world.progress_active != 0 || CurrFrame.world.master_mode == JAK_MODE_PROGRESS);
	const bool bInCutscene = bHasCurrFrame && (CurrFrame.camera.is_cutscene != 0);
	const uint32 OutFlags = JAK_INPUT_UE_CONNECTED | ((bGoalMenuOpen || bInCutscene) ? JAK_INPUT_ALLOW_START : 0u);

	uint16 Buttons = 0;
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
			// OpenGOAL Save/Load Ring: zero mouse leakage, clean keyboard nav & Escape/Tab to close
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
			if (PC->IsInputKeyDown(EKeys::Escape) || PC->IsInputKeyDown(EKeys::Tab) || PC->IsInputKeyDown(EKeys::Gamepad_Special_Right))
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
			if (bInCutscene)
			{
				if (PC->IsInputKeyDown(EKeys::Gamepad_Special_Right))
					Buttons |= JAK_BTN_START;
				if (PC->IsInputKeyDown(EKeys::SpaceBar) || PC->IsInputKeyDown(EKeys::Enter))
					Buttons |= JAK_BTN_TRIANGLE;
			}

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
	std::atomic_thread_fence(std::memory_order_release);
	ShmPtr->input.input_seq.fetch_add(1, std::memory_order_release);
}

bool UJakBridgeSubsystem::ReadLatestSlotLockFree()
{
	if (!ShmPtr || ShmPtr->gk_ready == 0)
	{
		return false;
	}

	uint32 Pub = ShmPtr->published_slot.load(std::memory_order_acquire);
	if (Pub >= JAK_BRIDGE_RING_SLOTS)
	{
		return false;
	}

	ShmPtr->ue_reading_slot.store(Pub, std::memory_order_release);
	std::atomic_thread_fence(std::memory_order_acquire);

	const uint32 Pub2 = ShmPtr->published_slot.load(std::memory_order_acquire);
	if (Pub2 != Pub && Pub2 < JAK_BRIDGE_RING_SLOTS)
	{
		ShmPtr->ue_reading_slot.store(Pub2, std::memory_order_release);
		std::atomic_thread_fence(std::memory_order_acquire);
		Pub = Pub2;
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

void UJakBridgeSubsystem::Tick(float DeltaTime)
{
	if (!bBridgeActive)
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (bWeSpawnedGk && GkProcHandle.IsValid() && !FPlatformProcess::IsProcRunning(GkProcHandle))
	{
		FPlatformProcess::CloseProc(GkProcHandle);
		if (ShmPtr)
		{
			ShmPtr->gk_ready = 0;
			ShmPtr->input.flags &= ~JAK_INPUT_REQUEST_SHUTDOWN;
		}
		if (GkRestartCount < 3 && (Now - LastRestartAttemptTime) > 1.5)
		{
			GkRestartCount++;
			LastRestartAttemptTime = Now;
			UE_LOG(LogJakBridge, Warning, TEXT("gk.exe exited unexpectedly; auto-restarting (%d/3)..."), GkRestartCount);
			LaunchOpenGoalProcess(LastStartLevel);
		}
	}

	SmoothedUEDeltaTime = FMath::Lerp(SmoothedUEDeltaTime, static_cast<double>(FMath::Max(DeltaTime, 1e-4f)), 0.15);

	PollAndWriteInput(DeltaTime);

	const bool bGotNew = ReadLatestSlotLockFree();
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

	// Only sub-frame interpolate when UE5 is running strictly faster than 60Hz (~> 66 FPS)
	// and frames are sequential; otherwise snap to CurrFrame (1.0f) to prevent backward-snap jitter.
	const bool bSequential = bHasCurrFrame && bHasPrevFrame && (PrevFrame.frame_seq + 1 == CurrFrame.frame_seq);
	const bool bFasterThanSim = (SmoothedUEDeltaTime < (1.0 / 66.0));
	if (bSequential && bFasterThanSim)
	{
		const float Computed = FMath::Clamp(static_cast<float>((Now - LastNewFrameWallTime) * 60.0), 0.0f, 1.0f);
		InterpAlpha = bGotNew ? Computed : FMath::Max(InterpAlpha, Computed);
	}
	else
	{
		InterpAlpha = 1.0f;
	}
}
