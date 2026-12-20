#pragma once

#include "CoreMinimal.h"
#include "JakBridgeShared.h"
#include "JakBridgeSubsystem.h"

struct FJakLobbyRecordedFrame
{
	JakBridgeCamera Camera{};
	float JakPos[4] = {};
	TArray<JakBridgeActor> Actors;
	TArray<JakMat4f> BonePool;
	TArray<JakMat4f> SkinPool;
};

struct FJakLobbyCarTexSnapshot
{
	FString LevelName;
	FString TexName;
	uint32 Width = 0;
	uint32 Height = 0;
	TArray<uint8> RGBA;
};

struct FJakLobbySceneData
{
	static constexpr uint32 Magic = 0x4A4C4253u; // "JLBS"
	static constexpr uint32 Version = 1u;

	EJakGameId GameId = EJakGameId::Jak1;
	float SampleFps = 30.0f;
	float TimeOfDay = 10.5f;
	bool bPingPongLoop = true;
	TArray<FString> ActiveLevels;
	TArray<FJakLobbyRecordedFrame> Frames;

	uint64 EyeValidMask = 0;
	TArray<uint8> EyeAtlasRGBA;
	TArray<FJakLobbyCarTexSnapshot> CarTextures;

	bool IsValid() const { return Frames.Num() > 0 && ActiveLevels.Num() > 0; }
	void Reset();
	void BuildFrameSlot(double PlayTimeSec, uint64 FrameSeq, double SimTimeSec, JakBridgeFrameSlot& OutSlot) const;
};

namespace JakLobbySceneIO
{
	FString GetLobbySceneDir(EJakGameId Game);
	FString GetLobbySceneFilePath(EJakGameId Game);
	FString GetLobbyMusicFilePath(EJakGameId Game);

	bool ShouldKeepActorForLobby(EJakGameId Game, const FString& ModelName);
	bool SaveLobbyScene(const FJakLobbySceneData& Scene, const FString& FilePath);
	bool LoadLobbyScene(const FString& FilePath, FJakLobbySceneData& OutScene);
	bool LoadLobbyMusicWavPcm(const FString& FilePath, FJakLobbyMusicData& OutMusic);
}
