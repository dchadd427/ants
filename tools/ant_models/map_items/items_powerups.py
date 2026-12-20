"""Sculpted Tactical Atelier hero class gear for map pickups 62 through 66."""
from __future__ import annotations

from typing import TYPE_CHECKING

try:
    from ..sculpted_powerups import load_sculpted_powerup_scene
except ImportError:
    from sculpted_powerups import load_sculpted_powerup_scene  # type: ignore

if TYPE_CHECKING:
    from ..mesh_core import SceneBuilder


def build_pu_comb() -> "SceneBuilder":
    """Combat Ant Power-Up (`62:pu_comb`): sculpted crossed leather/webbing X-bandolier with brass buckle & pouches."""
    return load_sculpted_powerup_scene("pu_comb")


def build_pu_thief() -> "SceneBuilder":
    """Thief Ant Power-Up (`63:pu_thief`): sculpted stitched golden-tan bandit bandana mask with side knot & flowing tails."""
    return load_sculpted_powerup_scene("pu_thief")


def build_pu_bomb() -> "SceneBuilder":
    """Bomber Ant Power-Up (`64:pu_bomb`): sculpted brass & leather aviator goggles framing an explosive charge & hemp fuse."""
    return load_sculpted_powerup_scene("pu_bomb")


def build_pu_swim() -> "SceneBuilder":
    """Swimmer Ant Power-Up (`65:pu_swim`): sculpted yellow-silicone & dark-rubber scuba mask with sea-glass lens & snorkel."""
    return load_sculpted_powerup_scene("pu_swim")


def build_pu_mason() -> "SceneBuilder":
    """Fire Ant Power-Up (`66:pu_mason`): sculpted fluted golden-lacquer firefighter helmet with raised crimson `'A'` crest."""
    return load_sculpted_powerup_scene("pu_mason")
