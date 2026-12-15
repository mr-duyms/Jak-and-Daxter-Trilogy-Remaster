"""Fix stretched textures across Jak 2 & Jak 3 Authentic imports (TA_CLAMP -> TA_WRAP).

Strictly scopes edits to /Game/Jak2/Authentic and /Game/Jak3/Authentic; never modifies
Jak 1 (/Game/Sandover, /Game/Authentic) or UI textures, and saves dirty packages once.
"""
from __future__ import annotations

import unreal


def main():
    eal = unreal.EditorAssetLibrary
    updated = 0
    scanned = 0
    for root in ("/Game/Jak3/Authentic", "/Game/Jak2/Authentic"):
        if not eal.does_directory_exist(root):
            continue
        assets = list(eal.list_assets(root, recursive=True, include_folder=False) or [])
        for ap in assets:
            obj = eal.load_asset(ap.split(".")[0])
            if not isinstance(obj, unreal.Texture2D):
                continue
            scanned += 1
            ax = obj.get_editor_property("address_x")
            ay = obj.get_editor_property("address_y")
            if ax != unreal.TextureAddress.TA_WRAP or ay != unreal.TextureAddress.TA_WRAP:
                obj.set_editor_property("address_x", unreal.TextureAddress.TA_WRAP)
                obj.set_editor_property("address_y", unreal.TextureAddress.TA_WRAP)
                updated += 1
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"[FixTrilogyWrap] Scanned={scanned}, UpdatedToWrap={updated}")


if __name__ == "__main__":
    main()
