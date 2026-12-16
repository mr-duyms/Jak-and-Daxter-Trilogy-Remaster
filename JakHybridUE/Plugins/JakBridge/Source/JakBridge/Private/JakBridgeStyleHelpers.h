#pragma once

#include "CoreMinimal.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/SlateFontInfo.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"

namespace JakStyleHelpers
{
	inline TSharedPtr<const FCompositeFont> GetOttselesqueCompositeFont()
	{
		static TSharedPtr<const FCompositeFont> CachedFont;
		static bool bSearched = false;
		if (!bSearched)
		{
			bSearched = true;
			const FString RootDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("..")));
			const FString FontsDir = FPaths::Combine(RootDir, TEXT("CustomOverrides"), TEXT("Fonts"));
			for (const TCHAR* Name : {
				TEXT("Ottselesque-Regular.otf"),
				TEXT("Ottselesque-Regular.ttf"),
				TEXT("Ottselesque.otf"),
				TEXT("Ottselesque.ttf") })
			{
				const FString Candidate = FPaths::Combine(FontsDir, Name);
				if (FPaths::FileExists(Candidate))
				{
					CachedFont = MakeShared<FStandaloneCompositeFont>(
						NAME_None,
						Candidate,
						EFontHinting::AutoLight,
						EFontLoadingPolicy::LazyLoad);
					break;
				}
			}
		}
		return CachedFont;
	}

	inline FSlateFontInfo GetMenuDisplayFont(float Size, bool bPreferOttselesque = true)
	{
		if (bPreferOttselesque)
		{
			if (TSharedPtr<const FCompositeFont> CustomFont = GetOttselesqueCompositeFont())
			{
				return FSlateFontInfo(CustomFont, Size, NAME_None);
			}
		}
		return FCoreStyle::GetDefaultFontStyle("Bold", static_cast<int32>(Size));
	}
}
