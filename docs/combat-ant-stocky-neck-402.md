# Combat Ant stocky neck (#402)

**TL;DR** The hyperreal Combat Ant held his heavy head high and forward on a narrow `Cervical collar`, which read as a thin, long neck. A GLB patch tool now drops the head 10 cm onto the shoulders, thickens the collar and eases the harness straps clear of the head, for both LODs and every clip. The procedural (repo-built) Combat Ant already tucks its head between the shoulders and is unchanged.

## What was wrong

The studio-sculpted `ant_combat_lod0.glb` / `ant_combat_lod1.glb` in the hyperreal `ants_3d.pack` hang the whole head rig off one static node, `Combat neck seat`:

```
Combat neck seat            (static, never animated)
  Neck pivot                (every clip animates its rotation: Idle, Walk, Attack, Hit, Carry, Fall ...)
    Move_face               (head shell, eyes, eyelids, mandibles, feelers)
    Cervical collar         (team-colored throat column)
```

The head hull sat 4.4 cm clear of the harness and well above the shoulder line, with a narrow collar (0.22 m wide against a 0.49 m head) bridging the gap.

## The fix

`tools/ant_models/combat_neck_stocky.py` patches the two Combat GLBs in place. Textures, rig and all 19 clips are untouched.

| Change | Value |
|---|---|
| `Combat neck seat` translation | `(0, 0.091, 0.012)` to `(0, -0.009, 0.012)` (head 10 cm lower, same depth) |
| `Cervical collar` vertices | 2.05x wider, 1.30x taller, 1.10x deeper about its centroid, plus a backward shear toward the lower end so the column buries into the chest instead of jutting out in front of the harness (POSITION, NORMAL and TANGENT updated, indices unchanged) |
| Harness straps | vertices that would enter the head's swept volume are eased outward (radial, smooth 5 cm falloff, 4 mm margin; largest offset 2.4 cm on LOD0) |

Because only the static seat moves, head, eyelids, mandibles and feelers stay rigid in every clip and the Neck pivot head-tilt and blink compose exactly as before. The patch carries `extras.stocky_neck_402` on the collar node and is idempotent.

Lowering the head straight down was chosen over also pulling it back: a rearward shift drives the rear of the head into the shoulder straps whenever the head yaws in Idle or Attack (up to 5.7 cm), while a pure drop stays within about 1 cm of clean.

## Verification

`python -m tools.ant_models.combat_neck_stocky --verify --src-pack <dir>` samples the Neck pivot rotation keys of every clip and reports the smallest clearance (meters, negative means interpenetration) between the head hull and the harness / shoulder plates.

| | Straps (LOD0) | Straps (LOD1) | Shoulder plates |
|---|---:|---:|---:|
| Before | +0.044 | +0.076 | +0.109 |
| After | +0.004 | +0.025 | +0.063 |

No pose of any clip (Idle, Walk, Blink, Attack, Hit, Harvest, CantGo, Enter, Hatch, BlownBack, BlownUp, Stunned, Drown, CarryWalk, CarryIdle, Death1-4) interpenetrates. Scorecard podium ants use the same GLBs. The in-game before/after was captured on the scorecard podium at 8K and cropped to 1080p.

## Usage

```
# repack the combat entries of an existing hyperreal pack directory
python -m tools.ant_models.combat_neck_stocky --src-pack <pack dir> --out <new pack dir>
# patch one GLB
python -m tools.ant_models.combat_neck_stocky --glb ant_combat_lod0.glb --out patched.glb
```

The repack rewrites only `ants_3d.pack` and `manifest_3d.json` (Combat entries and the pack digest); other packs are hard-linked or copied. Load the result with `--models-dir <new pack dir>`. The strap relief needs `scipy` at tool time only; `tests.scripts.test_combat_neck_stocky` skips those cases without it.

## Procedural pack

`tools/ant_models/ant_combat.py` builds the CI and installer Combat Ant with a 0.154 x 0.110 x 0.150 `neck_collar` superellipsoid and the head sunk between the pauldrons, so it never showed a thin neck and needs no change.
