# Backyard scorecard (#372)

The 3D results and Match Stats pages reuse the menu's cedar, moss, slate and brass textures. The banner stops before the first action button. Team colors identify names and rank plates, and the winner's score lines up with the standings. The live podium keeps its original camera and open space.

The baseline put both allied names above the score and called tied leaders winners. The new layout separates names from the score and uses the existing tie check for the title, subtitle and first-place plaque. The check still excludes quitters and respects 187 standing. Food points remain under Economy in All stats. Waiting, room navigation, Watch and the local exit use the existing controls.

## Verification

Use the Release client with the 3D model pack, RAMPDEMO.LVL, `--hyperrealism --scorecard --frames 60` and a screenshot destination outside the checkout. The allied result was checked at 1280×720, 1920×1080, 2560×1440 and 3840×2160. The model-backed scorecard suite also covers solo, allied, 187, room, honors, replay and stats views. The layout sweep includes narrow and ultrawide canvases and checks that actions stay clear of the banner.

GCC and Clang passed conversion, signedness and overlength-string checks. No mutation spec targets these files.
