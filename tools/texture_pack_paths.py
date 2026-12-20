"""Canonical path resolver for the unified ``TextureUpgradePack/`` layout.

Consolidates the legacy ``JakTextureTool/`` and ``Textures_For_AI_Upscale*/``
directories under one per-game hierarchy while falling back to legacy paths
only if a checkout has not yet been migrated.
"""
from __future__ import annotations

from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
PACK_ROOT = REPO_ROOT / "TextureUpgradePack"


def resolve_pack_dir(preferred: Path, legacy: Path) -> Path:
    """Return ``preferred`` unless only ``legacy`` currently exists on disk."""
    if preferred.exists():
        return preferred
    if legacy.exists():
        return legacy
    return preferred


JAK1_DIR = PACK_ROOT / "Jak1"
JAK2_DIR = PACK_ROOT / "Jak2"
JAK3_DIR = PACK_ROOT / "Jak3"
JAKX_DIR = PACK_ROOT / "JakX"

JAK1_CHARS_DIR = resolve_pack_dir(
    PACK_ROOT / "Jak1" / "Characters_And_Mobs",
    REPO_ROOT / "JakTextureTool" / "CharacterNanoPipeline",
)
JAK1_WORLD_DIR = resolve_pack_dir(
    PACK_ROOT / "Jak1" / "World_Textures",
    REPO_ROOT / "Textures_For_AI_Upscale",
)
JAK1_OUTFIT_TOOL_DIR = resolve_pack_dir(
    PACK_ROOT / "Jak1" / "Jak1_Outfit_Tool",
    REPO_ROOT / "JakTextureTool",
)

JAK2_CHARS_DIR = resolve_pack_dir(
    PACK_ROOT / "Jak2" / "Characters_And_Mobs",
    REPO_ROOT / "JakTextureTool" / "CharacterNanoPipeline_Jak2",
)
JAK2_WORLD_DIR = resolve_pack_dir(
    PACK_ROOT / "Jak2" / "World_Textures",
    REPO_ROOT / "Textures_For_AI_Upscale_Jak2",
)

JAK3_CHARS_DIR = resolve_pack_dir(
    PACK_ROOT / "Jak3" / "Characters_And_Mobs",
    REPO_ROOT / "JakTextureTool" / "CharacterNanoPipeline_Jak3",
)
JAK3_WORLD_DIR = resolve_pack_dir(
    PACK_ROOT / "Jak3" / "World_Textures",
    REPO_ROOT / "Textures_For_AI_Upscale_Jak3",
)

JAKX_CHARS_DIR = resolve_pack_dir(
    PACK_ROOT / "JakX" / "Characters_And_Drivers",
    REPO_ROOT / "JakTextureTool" / "CharacterNanoPipeline_JakX",
)
JAKX_WORLD_DIR = resolve_pack_dir(
    PACK_ROOT / "JakX" / "World_And_Vehicle_Textures",
    REPO_ROOT / "Textures_For_AI_Upscale_JakX",
)

EYES_PACK_DIR = resolve_pack_dir(
    PACK_ROOT / "Shared" / "EyesUpgradePack",
    REPO_ROOT / "JakTextureTool" / "EyesUpgradePack",
)
MESH_EXPERIMENT_DIR = resolve_pack_dir(
    PACK_ROOT / "_Internal" / "JakMeshExperiment",
    REPO_ROOT / "JakTextureTool" / "JakMeshExperiment",
)
