# Cliff falls and landing animation (#376)

A knock-off starts with raised arms. The shoulders circle in opposition, the legs pedal, and the head and feelers recoil. Short drops keep a shallow lean. Deep drops add a full somersault. The 0.40 s loop runs on the flight clock, so long falls repeat at the same speed.

## Model packs

The GLB loader keeps authored `fall` and `splat` clips and bakes missing ones into the usual pose texture. The compact rig pivots rigid legs at the hip. On the articulated rig, the ankle and foot targets inherit the knee motion before skinning. The Fire Ant has no separate feelers, so the helmet follows the head. Both LODs use the same timing. No pack, shader or simulation format changes are needed.

## Touchdown

One impact anchors the ant and kicks up dust and pebbles at the landing height. A 0.30 s squash and rebound leads back to normal movement or into the 3.15 s death sequence. The rebound fits inside the existing lay-down stage. The renderer recognizes a canyon drowning after a tracked drop as fatal. Ordinary drowning keeps its own animation.

## Verification

Run `test_gl3d_smoke --require-gl` with the standard pack. The CPU section also checks both LODs of all six playtest models. It measures limb and feeler displacement, the loop seam and neck compression. An in-memory clip rename checks that authored motion takes precedence. Live checks cover cliff and ramp drops, recovery, and a fatal fall from a moving deck.

Use `hyperrealism_preview --mode fall376` with the playtest models and photo assets for the 1920 ? 1080 proof. The first camera test exposed an inset bank where the launch point was already in the gorge. The fixture checks the rim and floor heights before capturing a staged knockback. Comparing both packs showed that a tighter elbow sweep hid a hand against the face. The final pose opens the forearms outward.
