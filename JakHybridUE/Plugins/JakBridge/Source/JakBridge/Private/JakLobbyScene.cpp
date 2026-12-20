#include "JakLobbyScene.h"
#include "JakBridgeModule.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryReader.h"

#include <cstring>

void FJakLobbySceneData::Reset()
{
	GameId = EJakGameId::Jak1;
	SampleFps = 30.0f;
	TimeOfDay = 10.5f;
	bPingPongLoop = true;
	ActiveLevels.Empty();
	Frames.Empty();
	EyeValidMask = 0;
	EyeAtlasRGBA.Empty();
	CarTextures.Empty();
}

void FJakLobbySceneData::BuildFrameSlot(double PlayTimeSec, uint64 FrameSeq, double SimTimeSec, JakBridgeFrameSlot& OutSlot) const
{
	if (Frames.IsEmpty())
	{
		return;
	}

	const int32 NumFrames = Frames.Num();
	const double SafeFps = FMath::Max(1.0, static_cast<double>(SampleFps));
	int32 Idx = 0;
	if (NumFrames > 1)
	{
		const int64 RawIdx = FMath::FloorToInt64(FMath::Max(0.0, PlayTimeSec) * SafeFps);
		if (bPingPongLoop)
		{
			const int64 Cycle = static_cast<int64>(NumFrames - 1) * 2;
			const int64 Mod = RawIdx % Cycle;
			Idx = static_cast<int32>((Mod < NumFrames) ? Mod : (Cycle - Mod));
		}
		else
		{
			Idx = static_cast<int32>(RawIdx % NumFrames);
		}
	}
	Idx = FMath::Clamp(Idx, 0, NumFrames - 1);

	const FJakLobbyRecordedFrame& Rec = Frames[Idx];

	OutSlot.frame_seq = FrameSeq;
	OutSlot.sim_time_sec = SimTimeSec;
	OutSlot.camera = Rec.Camera;

	FMemory::Memzero(&OutSlot.world, sizeof(JakBridgeWorldState));
	OutSlot.world.time_of_day = TimeOfDay;
	OutSlot.world.active_game_id = static_cast<uint8>(GameId);
	OutSlot.world.master_mode = JAK_MODE_GAME;
	OutSlot.world.progress_screen = -1;
	OutSlot.world.health = 3.0f;
	OutSlot.world.health_max = 3.0f;

	const uint8 LvlCount = static_cast<uint8>(FMath::Min(ActiveLevels.Num(), static_cast<int32>(JAK_BRIDGE_MAX_LEVELS)));
	OutSlot.world.active_level_count = LvlCount;
	for (uint8 i = 0; i < LvlCount; ++i)
	{
		auto Ansi = StringCast<ANSICHAR>(*ActiveLevels[i]);
		FCStringAnsi::Strncpy(OutSlot.world.active_levels[i], Ansi.Get(), sizeof(OutSlot.world.active_levels[i]) - 1);
	}
	FMemory::Memcpy(OutSlot.world.jak_pos, Rec.JakPos, sizeof(Rec.JakPos));

	const uint32 NumActors = FMath::Min<uint32>(static_cast<uint32>(Rec.Actors.Num()), JAK_BRIDGE_MAX_ACTORS);
	OutSlot.actor_count = NumActors;
	if (NumActors > 0)
	{
		FMemory::Memcpy(OutSlot.actors, Rec.Actors.GetData(), static_cast<SIZE_T>(NumActors) * sizeof(JakBridgeActor));
	}

	const uint32 NumBones = FMath::Min<uint32>(static_cast<uint32>(Rec.BonePool.Num()), JAK_BRIDGE_MAX_BONES);
	OutSlot.bone_pool_used = NumBones;
	if (NumBones > 0)
	{
		FMemory::Memcpy(OutSlot.bone_pool, Rec.BonePool.GetData(), static_cast<SIZE_T>(NumBones) * sizeof(JakMat4f));
	}

	const uint32 NumSkin = FMath::Min<uint32>(static_cast<uint32>(Rec.SkinPool.Num()), JAK_BRIDGE_MAX_BONES);
	if (NumSkin > 0)
	{
		FMemory::Memcpy(OutSlot.skin_pool, Rec.SkinPool.GetData(), static_cast<SIZE_T>(NumSkin) * sizeof(JakMat4f));
	}

	OutSlot.sprite_count = 0;
	OutSlot._pad = 0;
}

namespace JakLobbySceneIO
{
	FString GetLobbySceneDir(EJakGameId Game)
	{
		return FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("LobbyScenes"), UJakBridgeSubsystem::GetGameCliName(Game)));
	}

	FString GetLobbySceneFilePath(EJakGameId Game)
	{
		return FPaths::Combine(GetLobbySceneDir(Game), TEXT("scene.jaklobby"));
	}

	FString GetLobbyMusicFilePath(EJakGameId Game)
	{
		return FPaths::Combine(GetLobbySceneDir(Game), TEXT("music.wav"));
	}

	bool ShouldKeepActorForLobby(EJakGameId Game, const FString& ModelName)
	{
		const FString Low = ModelName.ToLower();
		if (Low.IsEmpty())
		{
			return false;
		}
		if (Game == EJakGameId::Jak1)
		{
			return Low.StartsWith(TEXT("eichar")) ||
				Low.StartsWith(TEXT("sidekick")) ||
				Low.StartsWith(TEXT("windmill-sail")) ||
				Low.StartsWith(TEXT("sagesail")) ||
				Low.StartsWith(TEXT("hutlamp")) ||
				Low.StartsWith(TEXT("water-anim"));
		}
		if (Game == EJakGameId::Jak2 || Game == EJakGameId::Jak3)
		{
			return Low.StartsWith(TEXT("jakb")) ||
				Low.StartsWith(TEXT("daxter"));
		}
		if (Game == EJakGameId::JakX)
		{
			return Low.StartsWith(TEXT("falcon")) ||
				Low.StartsWith(TEXT("gun")) ||
				Low.StartsWith(TEXT("wheel")) ||
				Low.StartsWith(TEXT("tire")) ||
				Low.StartsWith(TEXT("rim")) ||
				Low.StartsWith(TEXT("garage-")) ||
				Low.StartsWith(TEXT("side-")) ||
				Low.StartsWith(TEXT("jakxlogo")) ||
				Low.StartsWith(TEXT("combat-racing"));
		}
		return false;
	}

	static void SerializeScene(FArchive& Ar, FJakLobbySceneData& Scene)
	{
		uint8 GameU8 = static_cast<uint8>(Scene.GameId);
		Ar << GameU8;
		if (Ar.IsLoading())
		{
			Scene.GameId = static_cast<EJakGameId>(GameU8);
		}
		Ar << Scene.SampleFps;
		Ar << Scene.TimeOfDay;
		uint8 PingPongU8 = Scene.bPingPongLoop ? 1u : 0u;
		Ar << PingPongU8;
		if (Ar.IsLoading())
		{
			Scene.bPingPongLoop = (PingPongU8 != 0);
		}
		Ar << Scene.ActiveLevels;

		int32 FrameCount = Scene.Frames.Num();
		Ar << FrameCount;
		if (Ar.IsLoading())
		{
			FrameCount = FMath::Clamp(FrameCount, 0, 1200);
			Scene.Frames.SetNum(FrameCount);
		}
		for (int32 f = 0; f < FrameCount; ++f)
		{
			FJakLobbyRecordedFrame& Rec = Scene.Frames[f];
			Ar.Serialize(&Rec.Camera, sizeof(JakBridgeCamera));
			Ar.Serialize(Rec.JakPos, sizeof(Rec.JakPos));

			int32 ActorCount = Rec.Actors.Num();
			Ar << ActorCount;
			if (Ar.IsLoading())
			{
				ActorCount = FMath::Clamp(ActorCount, 0, static_cast<int32>(JAK_BRIDGE_MAX_ACTORS));
				Rec.Actors.SetNumUninitialized(ActorCount);
			}
			if (ActorCount > 0)
			{
				Ar.Serialize(Rec.Actors.GetData(), static_cast<int64>(ActorCount) * sizeof(JakBridgeActor));
			}

			int32 BoneCount = Rec.BonePool.Num();
			Ar << BoneCount;
			if (Ar.IsLoading())
			{
				BoneCount = FMath::Clamp(BoneCount, 0, static_cast<int32>(JAK_BRIDGE_MAX_BONES));
				Rec.BonePool.SetNumUninitialized(BoneCount);
			}
			if (BoneCount > 0)
			{
				Ar.Serialize(Rec.BonePool.GetData(), static_cast<int64>(BoneCount) * sizeof(JakMat4f));
			}

			int32 SkinCount = Rec.SkinPool.Num();
			Ar << SkinCount;
			if (Ar.IsLoading())
			{
				SkinCount = FMath::Clamp(SkinCount, 0, static_cast<int32>(JAK_BRIDGE_MAX_BONES));
				Rec.SkinPool.SetNumUninitialized(SkinCount);
			}
			if (SkinCount > 0)
			{
				Ar.Serialize(Rec.SkinPool.GetData(), static_cast<int64>(SkinCount) * sizeof(JakMat4f));
			}
		}

		Ar << Scene.EyeValidMask;
		int32 EyeBytes = Scene.EyeAtlasRGBA.Num();
		Ar << EyeBytes;
		if (Ar.IsLoading())
		{
			EyeBytes = FMath::Clamp(EyeBytes, 0, 16 * 1024 * 1024);
			Scene.EyeAtlasRGBA.SetNumUninitialized(EyeBytes);
		}
		if (EyeBytes > 0)
		{
			Ar.Serialize(Scene.EyeAtlasRGBA.GetData(), EyeBytes);
		}

		int32 CarTexCount = Scene.CarTextures.Num();
		Ar << CarTexCount;
		if (Ar.IsLoading())
		{
			CarTexCount = FMath::Clamp(CarTexCount, 0, static_cast<int32>(JAK_CARTEX_MAX_SLOTS));
			Scene.CarTextures.SetNum(CarTexCount);
		}
		for (int32 i = 0; i < CarTexCount; ++i)
		{
			FJakLobbyCarTexSnapshot& Tex = Scene.CarTextures[i];
			Ar << Tex.LevelName;
			Ar << Tex.TexName;
			Ar << Tex.Width;
			Ar << Tex.Height;
			int32 TexBytes = Tex.RGBA.Num();
			Ar << TexBytes;
			if (Ar.IsLoading())
			{
				TexBytes = FMath::Clamp(TexBytes, 0, static_cast<int32>(JAK_CARTEX_MAX_DIM * JAK_CARTEX_MAX_DIM * 4));
				Tex.RGBA.SetNumUninitialized(TexBytes);
			}
			if (TexBytes > 0)
			{
				Ar.Serialize(Tex.RGBA.GetData(), TexBytes);
			}
		}
	}

	bool SaveLobbyScene(const FJakLobbySceneData& Scene, const FString& FilePath)
	{
		if (!Scene.IsValid())
		{
			UE_LOG(LogJakBridge, Warning, TEXT("[LobbyScene] Refusing to save invalid empty scene to %s"), *FilePath);
			return false;
		}

		FBufferArchive Ar;
		uint32 Magic = FJakLobbySceneData::Magic;
		uint32 Version = FJakLobbySceneData::Version;
		Ar << Magic;
		Ar << Version;

		FJakLobbySceneData& MutableScene = const_cast<FJakLobbySceneData&>(Scene);
		SerializeScene(Ar, MutableScene);

		const FString Dir = FPaths::GetPath(FilePath);
		IFileManager::Get().MakeDirectory(*Dir, true);
		const FString TmpPath = FilePath + TEXT(".tmp");
		if (!FFileHelper::SaveArrayToFile(Ar, *TmpPath))
		{
			UE_LOG(LogJakBridge, Error, TEXT("[LobbyScene] Failed to write temp file: %s"), *TmpPath);
			return false;
		}
		if (!IFileManager::Get().Move(*FilePath, *TmpPath, true, true))
		{
			IFileManager::Get().Delete(*TmpPath, false, true);
			UE_LOG(LogJakBridge, Error, TEXT("[LobbyScene] Failed to move temp file into place: %s"), *FilePath);
			return false;
		}
		UE_LOG(LogJakBridge, Log, TEXT("[LobbyScene] Saved %s (%d frames, %d car textures, %.2f MB)"),
			*FilePath, Scene.Frames.Num(), Scene.CarTextures.Num(), Ar.Num() / (1024.0 * 1024.0));
		return true;
	}

	bool LoadLobbyScene(const FString& FilePath, FJakLobbySceneData& OutScene)
	{
		OutScene.Reset();
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *FilePath) || Bytes.Num() < 16)
		{
			return false;
		}

		FMemoryReader Ar(Bytes, true);
		uint32 Magic = 0;
		uint32 Version = 0;
		Ar << Magic;
		Ar << Version;
		if (Magic != FJakLobbySceneData::Magic || Version != FJakLobbySceneData::Version)
		{
			UE_LOG(LogJakBridge, Warning, TEXT("[LobbyScene] Header mismatch in %s (magic=0x%X ver=%u)"), *FilePath, Magic, Version);
			return false;
		}

		SerializeScene(Ar, OutScene);
		if (Ar.IsError() || !OutScene.IsValid())
		{
			UE_LOG(LogJakBridge, Warning, TEXT("[LobbyScene] Failed to parse %s"), *FilePath);
			OutScene.Reset();
			return false;
		}
		return true;
	}

	bool LoadLobbyMusicWavPcm(const FString& FilePath, FJakLobbyMusicData& OutMusic)
	{
		OutMusic.SampleRate = 48000;
		OutMusic.NumChannels = 2;
		OutMusic.PcmBytes.Empty();

		TArray<uint8> FileBytes;
		if (!FFileHelper::LoadFileToArray(FileBytes, *FilePath) || FileBytes.Num() < 44)
		{
			return false;
		}

		const uint8* Data = FileBytes.GetData();
		const int32 Size = FileBytes.Num();
		if (FMemory::Memcmp(Data, "RIFF", 4) != 0 || FMemory::Memcmp(Data + 8, "WAVE", 4) != 0)
		{
			return false;
		}

		bool bGotFmt = false;
		bool bGotData = false;
		uint16 AudioFormat = 0;
		uint16 BitsPerSample = 0;
		int32 Offset = 12;
		while (Offset + 8 <= Size)
		{
			const uint8* ChunkId = Data + Offset;
			uint32 ChunkSize = 0;
			FMemory::Memcpy(&ChunkSize, Data + Offset + 4, 4);
			Offset += 8;
			if (Offset + static_cast<int64>(ChunkSize) > Size)
			{
				break;
			}
			if (FMemory::Memcmp(ChunkId, "fmt ", 4) == 0 && ChunkSize >= 16)
			{
				FMemory::Memcpy(&AudioFormat, Data + Offset, 2);
				FMemory::Memcpy(&OutMusic.NumChannels, Data + Offset + 2, 2);
				FMemory::Memcpy(&OutMusic.SampleRate, Data + Offset + 4, 4);
				FMemory::Memcpy(&BitsPerSample, Data + Offset + 14, 2);
				bGotFmt = true;
			}
			else if (FMemory::Memcmp(ChunkId, "data", 4) == 0 && ChunkSize > 0)
			{
				OutMusic.PcmBytes.SetNumUninitialized(static_cast<int32>(ChunkSize));
				FMemory::Memcpy(OutMusic.PcmBytes.GetData(), Data + Offset, ChunkSize);
				bGotData = true;
			}
			Offset += static_cast<int32>(ChunkSize);
			if (ChunkSize & 1)
			{
				Offset += 1;
			}
		}

		if (!bGotFmt || !bGotData || AudioFormat != 1 || BitsPerSample != 16 || OutMusic.NumChannels == 0 || OutMusic.SampleRate == 0)
		{
			OutMusic.PcmBytes.Empty();
			return false;
		}

		// Gently normalize quiet PS2 captures so all four lobby locations play at a consistent volume
		const int32 NumSamples = OutMusic.PcmBytes.Num() / 2;
		int16* Samples = reinterpret_cast<int16*>(OutMusic.PcmBytes.GetData());
		int32 Peak = 0;
		for (int32 i = 0; i < NumSamples; ++i)
		{
			const int32 AbsVal = FMath::Abs(static_cast<int32>(Samples[i]));
			if (AbsVal > Peak)
			{
				Peak = AbsVal;
			}
		}
		if (Peak >= 128 && Peak < 14000)
		{
			const float Gain = FMath::Min(8.0f, 14000.0f / static_cast<float>(Peak));
			for (int32 i = 0; i < NumSamples; ++i)
			{
				Samples[i] = static_cast<int16>(FMath::Clamp(FMath::RoundToInt(Samples[i] * Gain), -32767, 32767));
			}
		}
		return true;
	}
}
