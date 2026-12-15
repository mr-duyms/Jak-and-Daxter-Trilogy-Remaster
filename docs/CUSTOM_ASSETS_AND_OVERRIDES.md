# Custom Assets & Legal BYO-ISO Split

## Code-Only Public Distribution vs. Local Game Assets
This repository strictly contains **code, shaders, build scripts, and documentation**. It contains **no** Sony / Naughty Dog copyrighted ISOs, extracted `.DGO` / `.fr3` game archives, `.uasset` / `.umap` files, or third-party Marketplace plugins (`Water/`, `Content/`).

Every player builds the base game data legally on their own machine using their own PS2 ISO via **Setup.ps1** (or inside the **Setup & Overrides** drawer in `SJakTrilogyLauncher`).

## Custom Contributor Meshes & Textures (`CustomOverrides/`)
Contributors can share newly authored, 100%-original meshes, materials, and textures (for example remade Jak/Daxter hero rigs or custom environment props) without touching ISO-extracted Sony assets:

1. Import your original UE5 assets under a separate contributor content folder such as `/Game/CustomOverrides/...` (and distribute only contributor-owned files covered by [`CONTRIBUTOR_AGREEMENT.md`](../CONTRIBUTOR_AGREEMENT.md)).
2. Copy [`CustomOverrides/override_manifest.example.json`](../CustomOverrides/override_manifest.example.json) to `CustomOverrides/override_manifest.json` (gitignored locally so dev paths never pollute `main`).
3. Map any normalized OpenGOAL model key (`"eichar"`, `"sidekick"`, `"fishermans-boat"`, `"crate-wood"`, etc.) in `skeletal_overrides` or `static_overrides`:

```json
{
  "skeletal_overrides": {
    "eichar": "/Game/CustomOverrides/Characters/SK_Jak_Custom.SK_Jak_Custom"
  },
  "static_overrides": {
    "fishermans-boat": "/Game/CustomOverrides/Props/SM_Boat_Custom.SM_Boat_Custom"
  }
}
```

4. `AJakBridgeWorldManager::LoadCustomOverridesManifest()` gives entries in `CustomOverrides/override_manifest.json` priority over ISO-extracted assets during `ResolveModelMeshes()`, and `SJakTrilogyLauncher` lets you reload and inspect active override counts directly from the **Setup & Overrides** drawer (`[O]`).
