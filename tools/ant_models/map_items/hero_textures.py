"""Deterministic TREASURE food and meadow surfaces. No image or font dependencies."""
from __future__ import annotations

try:
    import numpy as np
except ImportError:
    np = None

HERO_SIZES = {
    "pizza_tube": 256,
    "potted_meat": 512,
    "pizza_hero": 256,
    "hero_organic": 256,
}

# UV sub-boxes `(u0, u1, v0, v1)` inside the 256px hero atlases (with edge-clamp gutters).
PIZZA_ATLAS_BOXES = {
    "crust": (0.024, 0.476, 0.024, 0.476),
    "cheese": (0.524, 0.976, 0.024, 0.476),
    "sauce": (0.024, 0.476, 0.524, 0.976),
    "pepperoni": (0.524, 0.976, 0.524, 0.976),
}
ORGANIC_ATLAS_BOXES = {
    "meat": (0.024, 0.476, 0.012, 0.988),
    "clover": (0.524, 0.976, 0.012, 0.988),
}


def atlas_uv(uv, box):
    """Map normalized [0, 1]^2 UVs monotonically into an atlas sub-box `(u0, u1, v0, v1)`."""
    u0, u1, v0, v1 = box
    arr = np.asarray(uv, dtype=np.float32)
    u = u0 + (u1 - u0) * np.clip(arr[:, 0], 0.0, 1.0)
    v = v0 + (v1 - v0) * np.clip(arr[:, 1], 0.0, 1.0)
    return np.column_stack((u, v)).astype(np.float32)


def _mix(a, b, coverage):
    return np.asarray(a) + (np.asarray(b) - a) * coverage[..., None]


def _print(tx, family, size):
    """Screen print on brushed stock. Integrate ink coverage before computing normals."""
    from .food_textures import _blit_text

    tube = family == "pizza_tube"
    n = max(512, size)
    y, x = np.indices((n, n), dtype=float) / n
    brush = tx._tile_noise(n, 12, 242, 211)
    grain = tx._tile_noise(n, 173, 181, 214)
    blot = tx._tile_noise(n, 34, 32, 215)
    edge = np.minimum(x, 1 - x)
    wear = tx._smoothstep(.61, .91, .48 * grain + .52 * blot) * np.exp(-edge * 26)
    ink = np.zeros_like(x)
    if tube:
        folds = np.zeros_like(x)
        for a, b, slope, width in ((.12,.17,.67,.014), (.23,.08,-.81,.009),
                                   (.15,.81,-.74,.012), (.85,.16,-.63,.011),
                                   (.8,.88,.78,.016), (.58,.06,.63,.009),
                                   (.52,.97,-.8,.013), (.93,.62,-.48,.009)):
            d = (x - a + slope * (y - b) + .008 * (blot - .5)) / width
            folds += d * np.exp(-d*d - ((y - b) / .20)**2)
        rgb = _mix([.025,.10,.43], [.16,.38,.94], .29 + .23*brush + .24*blot + .62*folds)
        height = .46 + .48*folds + .045*brush
        # Shear the entire printed composition, including type and illustration.
        v = y + .09*(x - .5)
        d = np.hypot(np.maximum(abs(x-.5)-.39, 0), np.maximum(abs(v-.5)-.26, 0)*.58)
        ink = (d < .079).astype(float)
        badge = _mix([1,.70,.08], [1,.95,.55], .24*blot + .68*np.sin(np.pi*v)**4)
        badge[abs(d-.061)<.005] = [.88,.38,.025]
        rgb = _mix(rgb, badge, ink)
        # Crust at upper left, cheese stretching toward the pointed lower right.
        u, w = (x-.08)/.275, (v-.17)/.66
        tri = np.minimum.reduce([w + .48*u-.46, .87+.11*w-u, .46+.55*u-w])
        rgb[tri>-.023] = [.35,.085,.015]
        rgb[tri>0] = [.86,.16,.025]
        cheese = (tri > .043+.025*(grain-.5)) | (np.hypot((u-.59)*2,w-.765)<.059)
        rgb[cheese] = _mix([1,.95,.57], [.89,.42,.035], grain**2)[cheese]
        crust = tx._sdf_segment(u,w,.09,.407,.806,.059)
        rgb[crust<.093] = [.35,.11,.02]
        rgb[crust<.077] = _mix([1,.82,.36],[.71,.28,.04],np.clip(7*crust+.34*grain,0,1))[crust<.077]
        for a,b in ((.697,.274),(.423,.485),(.75,.674)):
            r = np.hypot(u-a, 1.35*(w-b))
            rgb[r<.132] = [.55,.036,.01]
            rgb[r<.111] = _mix([.79,.02,.008],[1,.39,.08],grain)[r<.111]
            rgb[(abs(r-.09)<.012)&(w<b)] = [1,.65,.23]
        for a,b,k in ((.642,.48,1),(.567,.34,-1),(.844,.49,-1)):
            leaf = abs(u-a+k*(w-b)*.65)
            mask = leaf + 8*(w-b)**2 < .043
            rgb[mask] = [.1,.38,.015]
            rgb[mask & (leaf<.012)] = [.65,.8,.12]
        lines = [("PIZZA!",.65,.389,.072,.31,[.81,.028,.008]),
                 ("IN A TUBE",.65,.695,.043,.161,[.025,.066,.20])]
        metal = np.where(ink, .14+.10*brush, .60+.24*brush)
        rough = np.where(ink, .22+.12*blot, .24+.14*brush)
    else:
        v = y
        rib = np.cos(56*np.pi*y)
        rgb = _mix([.025,.083,.25],[.16,.4,.78],.32+.31*brush+.25*blot+.052*rib)
        height = .44+.056*brush+.021*rib-.08*wear
        ribbon = (y>.756)&(y<.946)
        rgb[ribbon] = [.71,.035,.067]
        ink[ribbon] = 1
        gold = [.99,.795,.32]
        for cy in (.043,.067,.739,.756,.946,.966):
            rgb[abs(y-cy)<.005] = gold
        a = np.arctan2(y-.157,(x-.5)*3)
        r = np.hypot(y-.157,(x-.5)*3)
        rgb[r<.076+.006*np.cos(16*a)] = gold
        rgb[r<.059] = [.64,.027,.054]
        rgb[r<.029+.014*np.cos(5*a)] = gold
        for sign in (-1,1):
            for i in range(6):
                dx = (x-.5)*sign-.038-i*.012
                rgb[np.hypot(dx*3, y-.18+i*.007+dx*2)<.013] = gold
        lines = [("POTTED",.5,.352,.081,.194,[1,.99,.93]),
                 ("MEAT",.5,.599,.093,.209,[1,.99,.93]),
                 ("NET WT 3 OZ",.5,.85,.03,.093,[1,.92,.65])]
        metal = .58+.22*brush
        rough = .26+.14*brush
    for word,cx,cy,cw,ch,color in lines:
        mask = _blit_text(np.zeros_like(x), word, cx=cx, cy=cy, char_w=cw, char_h=ch,
                          spacing=1.23, bold=int(ch>.18))
        yy = np.clip((v*n).astype(int),0,n-1)
        xx = np.clip(((x + (.075 if tube else 0)*(v-cy))*n).astype(int),0,n-1)
        face = mask[yy,xx]
        shadow = np.roll(face, (max(1,int(.04*ch*n)),2), axis=(0,1))
        rgb = _mix(_mix(rgb,[.06,.035,.11],shadow),color,face)
        ink = np.maximum(ink, np.maximum(shadow,face))
        height += .024*face
    if not tube:
        metal -= .34*ink
        rough += .11*wear
    rgb = _mix(rgb,[.68,.57,.39],wear)
    def resolve(field):
        if size == n:
            return field
        if n % size:
            return field[np.ix_((np.arange(size)*n//size), (np.arange(size)*n//size))]
        return field.reshape(size,n//size,size,n//size,*field.shape[2:]).mean((1,3))
    return (*map(resolve,(rgb,height,rough,metal)), 3.8)


def _organic(tx, family, size):
    step = tx._smoothstep
    def noise(cells, seed):
        return tx._tile_noise(size, cells, cells, seed)
    y,x = np.indices((size,size)) / size
    grain = noise(163,391)
    fine = noise(83,392)
    cloud = noise(8,393)
    wx = x + .056*(cloud-.5) + .016*(noise(32,394)-.5)
    wy = y + .056*(noise(9,395)-.5) + .016*(noise(31,396)-.5)
    def warp(field):
        return tx._sample_periodic_bilinear(field, wx*size, wy*size)

    if family == "clover_leaf":
        s = abs(2*x-1)
        phase = y - .38*s + .14*s*s + .012*(cloud-.5)
        vein = np.maximum(0,np.cos(18*np.pi*phase))**16
        fork = np.maximum(0,np.cos(45*np.pi*(phase-.12*s+.012*noise(21,313))))**9
        rib = np.exp(-(s/(.026-.017*y))**2)
        vascular = .68*rib+.38*vein*(1-s)+.13*fork
        arc = abs(y-.67+.25*s**1.4+.068*(fine-.5)+.031*(grain-.5))
        mark = (1-step(.045,.075,arc))*(1-step(.67,.94,s))
        rgb = _mix([.042,.195,.065],[.35,.61,.14],.43*cloud+.23*fine+.27*y-.24*s**3)
        rgb = _mix(rgb,[.82,.90,.49],mark*(.64+.24*grain))
        rgb += vascular[...,None]*[.35,.27,.1]
        return rgb,.42+.31*vascular+.08*grain,.42+.18*fine+.12*grain,None,3.2

    if family in ("pizza_crust","pizza_cheese"):
        dome = 1-warp(tx._tile_pores(size,13,317))
        bubbles = 1-warp(tx._tile_pores(size,33,318))
        relief = .44*dome+.31*bubbles+.25*cloud
        if family == "pizza_crust":
            brown = step(.25,.68,relief+.12*(fine-.5))
            char = step(.75,.9,.57*bubbles+.32*brown+.11*grain)
            rgb = _mix([1,.86,.57],[.76,.323,.056],brown)
            rgb = _mix(rgb,[.19,.064,.024],char)
            rough = .84+.10*fine-brown*(.36-.06*fine)
            return rgb,.84*relief+.12*grain-.09*char,rough,None,4.6
        crown = step(.53,.736,relief+.08*(fine-.5))
        rgb = _mix([1,.941,.703],[1,.656,.11],.63*cloud+.37*dome)
        rgb = _mix(rgb,[.59,.216,.04],crown)
        return rgb,.93*relief+.045*grain,.20+.16*fine+crown*(.38-.02*fine),None,3.6

    pulp = warp(noise(25,311))
    if family == "pizza_sauce":
        herb = step(.824,.902,tx._tile_noise(size,71,47,398))
        rgb = _mix([.96,.223,.039],[.49,.012,.024],.65*pulp+.35*fine)
        rgb = _mix(rgb,[.074,.28,.028],herb)
        rough = .14+.14*cloud
        return rgb,.35*pulp+.16*fine+.12*herb,rough+herb*(.56-rough),None,3.2

    fat = step(.735,.882,.72*noise(48,319)+.28*fine)
    spice = step(.87,.95,noise(108,320))
    if family == "pizza_pepperoni":
        r = 2*np.hypot(x-.5,y-.5)
        rim = step(.75,.891,r+.067*(pulp-.5))
        oil = 1-step(.31,.56,r+.12*(cloud-.5))
        fold = np.cos(39*np.arctan2(y-.5,x-.5)+5*pulp)
        rgb = _mix([.54,.024,.018],[.965,.244,.068],.48*pulp+.26*fine+.26*cloud)
        rgb = _mix(rgb,[.995,.77,.54],fat*.89)
        rgb = _mix(rgb,[.214,.036,.012],rim*(.86-.13*fold))
        h = .37+.23*pulp+.12*fine+.13*fat+.19*rim*fold+.06*grain
        h += oil*(.54-h)*.74
        rough = .32+.10*fine-.16*oil+rim*(.30+.06*fine)
        strength = 4.4
    else:
        coarse = warp(tx._tile_voronoi_f1_f2(size,19,355)[1])
        mince = warp(tx._tile_voronoi_f1_f2(size,46,356)[1])
        chunk = .36*coarse+.30*mince+.22*pulp+.12*grain
        rgb = _mix([.682,.265,.211],[1,.735,.651],chunk+.12*cloud)
        rgb = _mix(rgb,[1,.877,.741],fat)
        h = .68*chunk+.11*grain+.085*fat
        rough = .24+.14*fine+.40*step(.21,.57,chunk)
        strength = 4.8
    return _mix(rgb,[.195,.072,.033],spice),h-.067*spice,rough,None,strength


def _resample_tile(arr, out_h, out_w):
    """Deterministic bilinear resample for packing full-res surfaces into atlas tiles."""
    in_h, in_w = arr.shape[:2]
    if in_h == out_h and in_w == out_w:
        return arr
    ys = np.linspace(0.0, in_h - 1.0, out_h, dtype=np.float64)
    xs = np.linspace(0.0, in_w - 1.0, out_w, dtype=np.float64)
    y0 = np.floor(ys).astype(np.int32)
    x0 = np.floor(xs).astype(np.int32)
    y1 = np.minimum(y0 + 1, in_h - 1)
    x1 = np.minimum(x0 + 1, in_w - 1)
    fy = (ys - y0)[:, None]
    fx = (xs - x0)[None, :]
    if arr.ndim == 3:
        fy = fy[:, :, None]
        fx = fx[:, :, None]
    a = arr.astype(np.float64)
    top = a[y0[:, None], x0[None, :]] * (1.0 - fx) + a[y0[:, None], x1[None, :]] * fx
    bot = a[y1[:, None], x0[None, :]] * (1.0 - fx) + a[y1[:, None], x1[None, :]] * fx
    return top * (1.0 - fy) + bot * fy


def _padded_tile(tx, surface, src_size, tile_h, tile_w, pad_y, pad_x):
    """Build one organic surface's RGB, pre-computed normal RGB, and roughness with edge-clamped gutters."""
    rgb, h, rough, _metal, strength = _organic(tx, surface, src_size)
    nrm = tx._height_to_normal_rgb(h, strength).astype(np.float64) / 255.0
    in_h, in_w = max(4, tile_h - 2 * pad_y), max(4, tile_w - 2 * pad_x)
    rgb_t = np.pad(_resample_tile(np.clip(rgb, 0.0, 1.0), in_h, in_w),
                   ((pad_y, pad_y), (pad_x, pad_x), (0, 0)), mode="edge")
    nrm_t = np.pad(_resample_tile(nrm, in_h, in_w),
                   ((pad_y, pad_y), (pad_x, pad_x), (0, 0)), mode="edge")
    rgh_t = np.pad(_resample_tile(np.clip(rough, 0.08, 0.96), in_h, in_w),
                   ((pad_y, pad_y), (pad_x, pad_x)), mode="edge")
    return rgb_t, nrm_t, rgh_t


def _build_atlas(tx, family, size):
    """Assemble multi-surface hero atlas (2x2 for `pizza_hero`, 2x1 for `hero_organic`) to save GPU VRAM."""
    half = size // 2
    pad = max(2, size // 64)
    rgb = np.zeros((size, size, 3), dtype=np.float64)
    nrm = np.zeros((size, size, 3), dtype=np.float64)
    rgh = np.zeros((size, size), dtype=np.float64)
    if family == "pizza_hero":
        quads = (
            ("pizza_crust", 0, half, 0, half),
            ("pizza_cheese", 0, half, half, size),
            ("pizza_sauce", half, size, 0, half),
            ("pizza_pepperoni", half, size, half, size),
        )
        for surf, y0, y1, x0, x1 in quads:
            rt, nt, gt = _padded_tile(tx, surf, max(128, half), y1 - y0, x1 - x0, pad, pad)
            rgb[y0:y1, x0:x1] = rt
            nrm[y0:y1, x0:x1] = nt
            rgh[y0:y1, x0:x1] = gt
    else:
        pad_y = max(1, size // 128)
        for surf, x0, x1 in (("potted_meat_loaf", 0, half), ("clover_leaf", half, size)):
            rt, nt, gt = _padded_tile(tx, surf, size, size, x1 - x0, pad_y, pad)
            rgb[:, x0:x1] = rt
            nrm[:, x0:x1] = nt
            rgh[:, x0:x1] = gt
    nrm_u8 = np.clip(nrm * 255.0 + 0.5, 0.0, 255.0).astype(np.uint8)
    return tx.TexturePack(
        family,
        size,
        tx._rgb_to_png(rgb),
        tx._encode_png_rgb(nrm_u8),
        tx._mr_to_rgb_png(rgh, None),
    )


def build_hero_pack(family, size):
    try:
        from .. import textures as tx
    except ImportError:
        import textures as tx
    if family in ("pizza_hero", "hero_organic"):
        return _build_atlas(tx, family, size)
    builder = _print if family in ("pizza_tube", "potted_meat") else _organic
    rgb, h, rough, metal, strength = builder(tx, family, size)
    return tx.TexturePack(family, size, tx._rgb_to_png(rgb),
                          tx._encode_png_rgb(tx._height_to_normal_rgb(h, strength)),
                          tx._mr_to_rgb_png(rough, metal))
