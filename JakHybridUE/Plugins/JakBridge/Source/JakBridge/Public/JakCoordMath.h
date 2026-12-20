#pragma once

#include "CoreMinimal.h"
#include "JakBridgeShared.h"

/**
 * Single authoritative coordinate conversion between OpenGOAL (RH Y-up, 4096 units = 1m)
 * and Unreal Engine 5 (LH Z-up, 100 cm = 1m), matching JakRemasterV2/tools/jak_math.py
 * and UE5 Interchange glTF import (UE.X = OG.X, UE.Y = OG.Z, UE.Z = OG.Y).
 */
namespace FJakCoordMath
{
	inline constexpr double GoalToUECm = JAK_GOAL_TO_UE_CM; // 100.0 / 4096.0
	inline constexpr double MaxValidGoalCoord = 1.0e8;     // ~24.4 km safely inside UE LWC OriginMax

	FORCEINLINE bool IsValidGoalPos(const float Pos[4])
	{
		if (!FMath::IsFinite(Pos[0]) || !FMath::IsFinite(Pos[1]) || !FMath::IsFinite(Pos[2]))
		{
			return false;
		}
		return FMath::Abs(static_cast<double>(Pos[0])) < MaxValidGoalCoord &&
		       FMath::Abs(static_cast<double>(Pos[1])) < MaxValidGoalCoord &&
		       FMath::Abs(static_cast<double>(Pos[2])) < MaxValidGoalCoord;
	}

	FORCEINLINE bool IsValidGoalMat(const JakMat4f& M)
	{
		for (int32 r = 0; r < 4; ++r)
		{
			for (int32 c = 0; c < 3; ++c)
			{
				if (!FMath::IsFinite(M.m[r][c]))
				{
					return false;
				}
			}
		}
		return IsValidGoalPos(M.m[3]);
	}

	FORCEINLINE bool IsNonZeroGoalMat(const JakMat4f& M)
	{
		if (!IsValidGoalMat(M))
		{
			return false;
		}
		for (int32 r = 0; r < 3; ++r)
		{
			const double LenSq =
				static_cast<double>(M.m[r][0]) * M.m[r][0] +
				static_cast<double>(M.m[r][1]) * M.m[r][1] +
				static_cast<double>(M.m[r][2]) * M.m[r][2];
			if (LenSq < 1e-6)
			{
				return false;
			}
		}
		return true;
	}

	FORCEINLINE FVector GoalPosToUE(const float Pos[4])
	{
		if (!IsValidGoalPos(Pos))
		{
			return FVector::ZeroVector;
		}
		return FVector(
			static_cast<double>(Pos[0]) * GoalToUECm,
			static_cast<double>(Pos[2]) * GoalToUECm,
			static_cast<double>(Pos[1]) * GoalToUECm);
	}

	FORCEINLINE FVector GoalDirToUE(const float Dir[3])
	{
		return FVector(
			static_cast<double>(Dir[0]),
			static_cast<double>(Dir[2]),
			static_cast<double>(Dir[1]));
	}

	/**
	 * Converts an OpenGOAL row-major 4x4 matrix into a full 4x4 UE5 FMatrix (preserving shear & non-uniform scale):
	 *   M_ue = P * M_og * P   where P swaps Y and Z; row 3 scaled by GoalToUECm.
	 */
	FORCEINLINE FMatrix GoalMat4ToUEMatrix(const JakMat4f& M)
	{
		if (!IsNonZeroGoalMat(M))
		{
			return FMatrix::Identity;
		}
		const FVector AxisX = GoalDirToUE(M.m[0]);
		const FVector AxisY = GoalDirToUE(M.m[2]); // OG Z -> UE Y
		const FVector AxisZ = GoalDirToUE(M.m[1]); // OG Y -> UE Z
		const FVector Origin = GoalPosToUE(M.m[3]);

		FMatrix Out = FMatrix::Identity;
		Out.SetAxes(&AxisX, &AxisY, &AxisZ, &Origin);
		return Out;
	}

	/**
	 * Safely decomposes a 4x4 UE FMatrix (possibly containing shear or negative det) into a proper FTransform.
	 */
	FORCEINLINE FTransform UEMatrixToSafeTransform(const FMatrix& Mat)
	{
		const FVector RowX(Mat.M[0][0], Mat.M[0][1], Mat.M[0][2]);
		const FVector RowY(Mat.M[1][0], Mat.M[1][1], Mat.M[1][2]);
		const FVector RowZ(Mat.M[2][0], Mat.M[2][1], Mat.M[2][2]);
		const FVector Loc(Mat.M[3][0], Mat.M[3][1], Mat.M[3][2]);

		if (!RowX.ContainsNaN() && !RowY.ContainsNaN() && !RowZ.ContainsNaN() && !Loc.ContainsNaN())
		{
			const double Sx = RowX.Size();
			const double Sy = RowY.Size();
			double Sz = RowZ.Size();
			if (Sx > 1e-4 && Sy > 1e-4 && Sz > 1e-4)
			{
				const FVector Ux = RowX / Sx;
				FVector Uy = RowY - Ux * FVector::DotProduct(RowY, Ux);
				const double UyLenSq = Uy.SizeSquared();
				Uy = (UyLenSq > 1e-8) ? (Uy / FMath::Sqrt(UyLenSq)) : FVector::RightVector;

				FVector Uz = RowZ - Ux * FVector::DotProduct(RowZ, Ux) - Uy * FVector::DotProduct(RowZ, Uy);
				const double UzLenSq = Uz.SizeSquared();
				Uz = (UzLenSq > 1e-8) ? (Uz / FMath::Sqrt(UzLenSq)) : FVector::CrossProduct(Ux, Uy).GetSafeNormal();

				const double Det = FVector::DotProduct(FVector::CrossProduct(Ux, Uy), Uz);
				if (Det < 0.0)
				{
					Uz = -Uz;
					Sz = -Sz;
				}

				FMatrix RotMat = FMatrix::Identity;
				RotMat.SetAxes(&Ux, &Uy, &Uz, &FVector::ZeroVector);
				FQuat Quat(RotMat);
				Quat.Normalize();
				return FTransform(Quat, Loc, FVector(Sx, Sy, Sz));
			}
			return FTransform(FQuat::Identity, Loc, FVector::OneVector);
		}
		return FTransform::Identity;
	}

	/**
	 * Converts an OpenGOAL row-major 4x4 bone.transform matrix into a UE5 world FTransform.
	 */
	FORCEINLINE FTransform GoalMat4ToUETransform(const JakMat4f& M)
	{
		return UEMatrixToSafeTransform(GoalMat4ToUEMatrix(M));
	}

	/**
	 * Converts OpenGOAL *math-camera* into UE5 camera Location, Rotation, and Horizontal FOV.
	 * Verified via shm_probe: inv_camera_rot row[2] points along +view (dot(cam->jak, row2) = +0.962),
	 * row[1] points camera Up, row[0] points camera Right.
	 */
	FORCEINLINE void GoalCameraToUE(
		const JakBridgeCamera& Cam,
		FVector& OutLocation,
		FRotator& OutRotation,
		float& OutHorizFovDeg)
	{
		OutLocation = GoalPosToUE(Cam.pos);

		const FVector CamFwd = GoalDirToUE(Cam.inv_camera_rot[2]).GetSafeNormal();
		const FVector CamUp  = GoalDirToUE(Cam.inv_camera_rot[1]).GetSafeNormal();

		if (!CamFwd.IsNearlyZero() && !CamUp.IsNearlyZero())
		{
			OutRotation = FRotationMatrix::MakeFromXZ(CamFwd, CamUp).Rotator();
		}
		else
		{
			OutRotation = FRotator::ZeroRotator;
		}

		if (Cam.x_ratio > 0.05f && Cam.x_ratio < 5.0f)
		{
			OutHorizFovDeg = FMath::Clamp(
				FMath::RadiansToDegrees(2.0f * FMath::Atan(Cam.x_ratio)), 20.0f, 120.0f);
		}
		else
		{
			OutHorizFovDeg = (Cam.fov_deg > 1.0f && Cam.fov_deg < 170.0f) ? Cam.fov_deg : 64.0f;
		}
	}

	/**
	 * Jak 1's `racer` bone 3 (`racer` joint) carries a fixed Maya bind rotation
	 * q_gltf=(0.5,-0.5,-0.5,0.5) where Bone3_X=-Up, Bone3_Y=-Right, Bone3_Z=+Forward.
	 * Un-rotates it into an upright UE5 bike frame (+X=Right, +Y=Forward, +Z=Up) at the same world origin.
	 */
	FORCEINLINE FTransform RacerBone3ToUprightBikeXf(const FTransform& Bone3Xf)
	{
		const FQuat Q = Bone3Xf.GetRotation();
		const FVector BikeRight = -Q.GetAxisY();
		const FVector BikeFwd   =  Q.GetAxisZ();
		const FVector BikeUp    = -Q.GetAxisX();
		FMatrix M = FMatrix::Identity;
		M.SetAxes(&BikeRight, &BikeFwd, &BikeUp);
		return FTransform(M.ToQuat().GetNormalized(), Bone3Xf.GetLocation(), FVector::OneVector);
	}
}
