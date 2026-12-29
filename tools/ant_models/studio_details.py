"""Fit Studio eye closures, clear mask windows and baked sponge after simplification."""
import numpy as np
from PIL import Image, ImageDraw

if __package__:
    from .combat_neck_stocky import _view
else:
    from combat_neck_stocky import _view


def seat_lids(doc, binary):
    # The runtime interpolates from the first Blink key. A hidden zero-scale
    # lid must already be at the eye, otherwise it grows out of the neck.
    blink = next(a for a in doc["animations"] if a["name"] == "Blink")
    centers = {}
    for channel in blink["channels"]:
        target = channel["target"]
        node = doc["nodes"][target["node"]]
        if not node["name"].startswith("Closing lid "):
            continue
        output = blink["samplers"][channel["sampler"]]["output"]
        keys = _view(doc, binary, output)
        if target["path"] != "translation":
            continue
        center = keys[np.argmax(keys[:, 1])]
        centers[node["name"]] = center
        keys[np.all(keys == 0, axis=1)] = center
        acc = doc["accessors"][output]
        if "min" in acc:
            acc.update(min=keys.min(0).tolist(), max=keys.max(0).tolist())

    # Contract the entire eye stack toward its own socket. A Y-only
    # squash leaves the full-width ivory and glint poking through the lid.
    for channel in blink["channels"]:
        target = channel["target"]
        name = doc["nodes"][target["node"]]["name"]
        if not name.startswith(("Iris.", "Ivory.", "Pupil.", "Small highlight")):
            continue
        output = blink["samplers"][channel["sampler"]]["output"]
        keys = _view(doc, binary, output)
        if target["path"] == "scale":
            keys[:, [0, 2]] = .65 + .35 * keys[:, 1:2]
        elif target["path"] == "translation":
            left = name.endswith(".L") or name == "Small highlight.001"
            center = centers["Closing lid 0" if left else "Closing lid 1"]
            keys[:, [0, 2]] = .35 * keys[:, 1:2] / center[1] * center[[0, 2]]
        acc = doc["accessors"][output]
        if "min" in acc:
            acc.update(min=keys.min(0).tolist(), max=keys.max(0).tolist())


def clear_mask(doc, binary):
    # Only the lens is glass. The silicone skirt and snorkel share their finish.
    glass = next(m for m in doc["materials"] if m["name"] == "dive_mask_glass")
    glass["pbrMetallicRoughness"]["baseColorFactor"][3] = .08

    # The original window sits 0.10 ahead of the eyes. Shorten the deep
    # skirt, moving the bezel and lens together, leaving the rear strap
    # and separate mouthpiece in place.
    mask = next(n for n in doc["nodes"] if n.get("extras", {}).get("kit") == "Mask")
    positions = {part["attributes"]["POSITION"] for part in doc["meshes"][mask["mesh"]]["primitives"]}
    for index in positions:
        xyz = _view(doc, binary, index)
        if xyz[:, 1].max() < .49:
            continue
        xyz[:, 2] -= .085 * np.clip((xyz[:, 2] - .15) / .15, 0, 1)
        doc["accessors"][index].update(min=xyz.min(0).tolist(), max=xyz.max(0).tolist())


def porous_crust(image):
    """Retain the baked variation and add small toasted pits at runtime resolution."""
    rng = np.random.default_rng(382)
    draw = ImageDraw.Draw(image)
    for x, y in rng.random((int(image.width * image.height * .014), 2)) * image.size:
        radius = rng.choice([.5, 1., 1.5], p=[.7, .25, .05])
        draw.ellipse((x-radius, y-radius, x+radius, y+radius), (113, 54, 14))
    return image


def sponge(doc, binary, stage):
    # The intact loaf is turned on the map. Work across its short axis
    # so that the baked crown follows it, including the exposed filling.
    angle = (.39, 0., 0.)[stage - 1]
    across = np.array([np.sin(angle), 0., np.cos(angle)])
    for part in doc["meshes"][0]["primitives"]:
        mat = doc["materials"][part["material"]]
        name = mat["name"]
        mr = mat["pbrMetallicRoughness"]
        attrs = part["attributes"]
        pos, normal, color = (_view(doc, binary, attrs[k])
                              for k in ("POSITION", "NORMAL", "COLOR_0"))
        y = pos[:, 1]
        width = pos @ across
        if name == "Vanilla whip" and stage == 1:
            # Bring the three injection plugs up through the crown.
            pos += (.045 + .85 * width[:, None]) * across
            y[:] = .295 + 3.2 * (y - .011) - .7 * width
            normal[:, 1] /= 3.2
        else:
            height = 1.28 - 8.0 * width**2
            normal[:, 1] /= height
            normal += (16.0 * width * y * normal[:, 1])[:, None] * across
            y *= height
        normal /= np.maximum(np.linalg.norm(normal, axis=1, keepdims=True), 1e-6)
        doc["accessors"][attrs["POSITION"]].update(min=pos.min(0).tolist(), max=pos.max(0).tolist())
        if name == "Vanilla whip":
            continue
        mr.pop("metallicRoughnessTexture", None)
        mr.update(roughnessFactor=.96, metallicFactor=0.)
        mat.pop("extensions", None)
        if name == "Butter gold sponge":
            toast = np.maximum(np.clip((y - .15) / .14, 0, 1), np.clip(1 - y / .05, 0, 1))
            color[:, :3] *= np.array([1., .64, .29]) - toast[:, None] * [.20, .32, .22]
        elif name == "Golden base":
            mr["baseColorFactor"] = [.64, .28, .055, 1.]
        elif name == "Open crumb":
            mr["baseColorFactor"] = [1., .72, .36, 1.]

