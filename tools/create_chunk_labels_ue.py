"""Create/update UE 5.9 PrimaryAssetLabel assets for modular chapter chunks.

Places one PrimaryAssetLabel inside each root directory with
bLabelAssetsInMyDirectory=True and Rules.bApplyRecursively=True so UE 5.9
AssetManager/IoStore splits Jak II (chunk 2), Jak 3 (chunk 3), and Jak X
(chunk 4) cleanly out of Core + Jak 1 (chunk 0).

Run headlessly via:
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript -script=tools/create_chunk_labels_ue.py -unattended -nop4 -nosplash -NullRHI
"""

import unreal

LABEL_SPECS = [
    ("/Game/Maps", "PAL_Chunk0_Maps", 0, 20),
    ("/Game/Sandover", "PAL_Chunk0_Sandover", 0, 20),
    ("/Game/Characters", "PAL_Chunk0_Characters", 0, 20),
    ("/Game/Authentic", "PAL_Chunk0_Authentic", 0, 20),
    ("/Game/MercActors", "PAL_Chunk0_MercActors", 0, 20),
    ("/Game/NPCs", "PAL_Chunk0_NPCs", 0, 20),
    ("/Game/Props", "PAL_Chunk0_Props", 0, 20),
    ("/Game/RiggedProps", "PAL_Chunk0_RiggedProps", 0, 20),
    ("/Game/Collectables", "PAL_Chunk0_Collectables", 0, 20),
    ("/Game/FoliageKit", "PAL_Chunk0_FoliageKit", 0, 20),
    ("/Game/AzielArts_Material", "PAL_Chunk0_AzielArts", 0, 20),
    ("/Game/MWLandscapeAutoMaterial", "PAL_Chunk0_MWLandscape", 0, 20),
    ("/Game/UI", "PAL_Chunk0_UI", 0, 20),
    ("/Game/Vehicles", "PAL_Chunk0_Vehicles", 0, 20),
    ("/Game/Jak2", "PAL_Chunk2_Jak2", 2, 10),
    ("/Game/Jak3", "PAL_Chunk3_Jak3", 3, 10),
    ("/Game/JakX", "PAL_Chunk4_JakX", 4, 10),
]


def main():
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    eal = unreal.EditorAssetLibrary

    # Clean up unused /Game/ChunkLabels from earlier draft if present
    if eal.does_directory_exist("/Game/ChunkLabels"):
        eal.delete_directory("/Game/ChunkLabels")

    created = 0
    for folder, name, chunk_id, priority in LABEL_SPECS:
        if not eal.does_directory_exist(folder):
            unreal.log_warning(f"[ChunkLabels] Skipping missing dir: {folder}")
            continue

        full_path = f"{folder}/{name}"
        if eal.does_asset_exist(full_path):
            asset = eal.load_asset(full_path)
            if not isinstance(asset, unreal.PrimaryAssetLabel):
                raise RuntimeError(f"Existing asset is not PrimaryAssetLabel: {full_path}")
        else:
            factory = unreal.DataAssetFactory()
            factory.set_editor_property("data_asset_class", unreal.PrimaryAssetLabel)
            asset = asset_tools.create_asset(name, folder, unreal.PrimaryAssetLabel, factory)
            if asset is None:
                raise RuntimeError(f"Failed to create PrimaryAssetLabel: {full_path}")

        rules = unreal.PrimaryAssetRules()
        rules.set_editor_property("priority", priority)
        rules.set_editor_property("chunk_id", chunk_id)
        rules.set_editor_property("apply_recursively", True)
        rules.set_editor_property("cook_rule", unreal.PrimaryAssetCookRule.ALWAYS_COOK)

        asset.set_editor_property("rules", rules)
        asset.set_editor_property("label_assets_in_my_directory", True)
        asset.set_editor_property("is_runtime_label", False)

        if not eal.save_loaded_asset(asset, only_if_is_dirty=False):
            raise RuntimeError(f"Failed to save PrimaryAssetLabel: {full_path}")

        saved_rules = asset.get_editor_property("rules")
        unreal.log(
            f"[ChunkLabels] OK {full_path}: chunk_id={saved_rules.get_editor_property('chunk_id')} "
            f"priority={saved_rules.get_editor_property('priority')} "
            f"in_dir={asset.get_editor_property('label_assets_in_my_directory')}"
        )
        created += 1

    unreal.log(f"[ChunkLabels] DONE: saved {created} PrimaryAssetLabel assets.")


if __name__ == "__main__":
    main()
