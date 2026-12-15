import unreal

eal = unreal.EditorAssetLibrary
level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)

ocean_mat = eal.load_asset("/Game/Sandover/M_SandoverOcean")
level_sub.load_level("/Game/Maps/L_Sandover_Hybrid")
updated = 0
for a in list(actor_sub.get_all_level_actors() or []):
    if "OceanGrid" in a.get_actor_label() and isinstance(a, unreal.StaticMeshActor):
        if ocean_mat:
            a.static_mesh_component.set_material(0, ocean_mat)
            updated += 1
ok = level_sub.save_current_level()
unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
print("SYNC_SANDOVER_OK:", ok, "OceanGrid updated:", updated)
