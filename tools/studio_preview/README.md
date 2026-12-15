# Ants Studio preview

This branch saves the animation baker, comparison viewer source, and native
preview overlay for Studio R9.11. It leaves the normal game build and maps alone.
The two companion archives contain the model inputs and the ready-to-run site.
Unpack both into the same parent directory to get one `Studio` folder. Keep it
outside the checkout. The Mac app archive is optional.

## View the models

Run this from the directory containing `Studio`, then visit
[the local viewer](http://localhost:8775/Art/index.html) or
[Treasure Eight](http://localhost:8775/Treasure-Eight.html).

```sh
python3 -m http.server 8775 --bind 127.0.0.1 --directory "Studio/Treasure Eight"
```

## Edit and rebuild

With `ants` and `Studio` side by side, run the following from the repository
root. Use Node 22 or later, npm, Python 3.10 or later, and Bash. Copy the
pipeline into the working folder before editing there, or edit the source
in Git and repeat the copy. Keep the model inputs outside version control.

```sh
export ANTS_SOURCE="$PWD"
cp -R tools/studio_preview/. ../Studio/sculpt/
cd ../Studio/sculpt
npm ci
bash actions/rebuild.sh
node actions/p91/check.mjs
```

The baker uses nine base rigs in `rig/out`. It adds the six classic roles'
actions, validates the new GLBs and bundles the viewer into the local site.
The three new roles keep their idle and walk loops. To edit the rig geometry
itself, install NumPy and run `python3 rig/build.py` before the bake.

For a native macOS preview, install the game's usual build dependencies
and Xcode command line tools. Continue from the same directory and shell.

```sh
bash actions/p91/native/build-preview.sh
node actions/p911/verify.mjs
open "actions/p91/native/Ants Studio Preview.app"
```

The native build applies the renderer changes in a separate build folder,
checks both levels of detail, and signs the local preview with an ad hoc
signature. The overlay targets the source revision on this branch. If you
change the game source, check the generated renderer files before reuse.
