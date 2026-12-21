// VOLCANO.LVL (#418). The canyon geometry (canyon_3d.inc) re-skinned as a molten caldera with basalt cliffs and
// iron decks, plus four jagged vent cones. A second, dynamic pass draws the telegraph rings and lava pools.
// Material IDs: 0 magma floor, 1 basalt cliff, 2 deck treads, 3 black iron, 4 glowing rivets, 5 pier basalt,
// 6 cone basalt, 7 crater magma.
constexpr char kVolcanoVs[] = R"GLSL(
layout(location=0) in vec3 position;
layout(location=1) in vec3 surface;
uniform mat4 u_viewProj;
uniform vec3 u_decks;
out vec3 world;
flat out vec2 material;
void main() {
    world = position;
    if (surface.z >= 0.) world.x += u_decks[int(surface.z)];
    material = surface.xy;
    gl_Position = u_viewProj * vec4(world,1.);
}
)GLSL";

constexpr char kVolcanoFsHead[] = R"GLSL(
in vec3 world;
flat in vec2 material;
uniform sampler2D u_fog;
uniform int u_fogEnabled;
uniform float u_time;
uniform vec4 u_vents[4];
out vec4 fragColor;
float hash(vec2 p) {
    vec3 q = fract(p.xyx * .1031);
    q += dot(q,q.yzx+33.33);
    return fract((q.x+q.y)*q.z);
}
float noise(vec2 p) {
    vec2 i=floor(p), f=fract(p);
    f=f*f*(3.-2.*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),
               mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);
}
float fbm(vec2 p) {
    float v=0., a=.5;
    for (int i=0;i<4;++i) { v+=a*noise(p); p=mat2(.8,.6,-.6,.8)*p*2.03+vec2(3.1,7.7); a*=.5; }
    return v;
}
// Incandescent ramp: dark crimson -> orange -> yellow -> white-hot (HDR above 1).
vec3 molten(float t) {
    t=clamp(t,0.,1.);
    vec3 c=mix(vec3(.16,.012,.004),vec3(1.05,.16,.012),smoothstep(0.,.35,t));
    c=mix(c,vec3(2.3,.78,.09),smoothstep(.3,.68,t));
    return mix(c,vec3(3.4,2.4,1.05),smoothstep(.66,1.,t));
}
// Voronoi edge distance (0 on a cell border) of crust plates.
float plates(vec2 p, out float id) {
    vec2 ip=floor(p), fp=fract(p);
    float d1=8., d2=8.;
    id=0.;
    for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
        vec2 o=vec2(x,y);
        vec2 h=vec2(hash(ip+o),hash(ip+o+17.3));
        vec2 r=o+.12+.76*h-fp;
        float d=dot(r,r);
        if (d<d1) { d2=d1; d1=d; id=hash(ip+o+5.1); } else if (d<d2) d2=d;
    }
    return sqrt(d2)-sqrt(d1);
}
float ventHeat(vec2 p, out float dist) {
    float h=0.;
    dist=99.;
    for (int i=0;i<4;++i) {
        float d=length(p-u_vents[i].xy);
        if (d<dist) { dist=d; h=u_vents[i].z; }
    }
    return h;
}
)GLSL";

constexpr char kVolcanoFsMain[] = R"GLSL(
void main() {
    int m=int(material.x);
    vec3 c=vec3(0.), e=vec3(0.);
    float top=3.912;
    if (m==0) {
        // Floating crust plates over a slowly convecting magma sea.
        vec2 p=world.xz;
        vec2 flow=vec2(.35*sin(u_time*.05+p.y*.11), u_time*.045)+.6*vec2(fbm(p*.25+u_time*.02),fbm(p*.25+9.-u_time*.02));
        float id, id2;
        vec2 wp=p+.55*vec2(fbm(p*.7+3.),fbm(p*.7+8.));
        float big=plates(wp*.46+flow,id);
        float small=plates(wp*1.3+flow*1.6+id*3.,id2);
        float centre=1.-smoothstep(1.,7.,abs(p.x-22.-.9*sin(p.y*.31)));
        float pulse=.86+.14*sin(u_time*.9+fbm(p*.3)*7.);
        float wv=noise(p*.8+id*7.);
        float w=(.022+.055*centre)*(.3+1.2*wv);
        float gap=1.-smoothstep(w*.3,w,big);
        float sub=(1.-smoothstep(0.,.012+.02*wv,small))*(1.-gap)*smoothstep(.3,.7,noise(p*2.+id2*4.));
        float glowEdge=1.-smoothstep(w,w*4.5,big);
        float river=centre*smoothstep(.62,.86,fbm(p*.45-flow*.7));
        float heat=clamp(max(max(gap*(.7+.3*centre),river),sub*.5)*pulse,0.,1.);
        vec3 crust=mix(vec3(.008,.006,.006),vec3(.036,.029,.026),id2)*(.55+.7*noise(p*13.))*(.8+.4*fbm(p*5.+id));
        float vein=1.-smoothstep(0.,.022,abs(fbm(p*3.4+flow*2.+id*5.)-.5));
        c=crust*(1.-heat);
        e=molten(.30+.52*heat*(.85+.3*fbm(p*2.+u_time*.15)))*heat;
        e+=vec3(.62,.07,.01)*glowEdge*(1.-heat)*.55+vec3(.45,.04,.005)*vein*(1.-heat)*.22;
    } else if (m==1) {
        // Columnar basalt: vertical joints, horizontal entablature bands, magma seeping from the deep cracks.
        vec2 rock=vec2(world.z*2.3+world.x*.55,world.y);
        float col=abs(fract(rock.x+.25*noise(rock*vec2(.6,2.)))-.5);
        float joint=smoothstep(.0,.08,col);
        float band=noise(vec2(world.y*3.2,world.z*.4));
        float chips=noise(rock*vec2(6.,9.))*.6+noise(rock*23.)*.4;
        c=mix(vec3(.072,.062,.060),vec3(.182,.161,.148),chips)*(.45+.55*joint)*(.8+.35*band);
        c=mix(c,vec3(.11,.045,.025),smoothstep(.7,.95,noise(rock*vec2(1.,3.)+4.))*.5);
        float depth=1.-smoothstep(0.,3.4,world.y);
        float crack=(1.-smoothstep(0.,.025,col))*smoothstep(.45,.8,noise(vec2(rock.x*.7,world.y*1.3)+11.));
        float pulse=.75+.25*sin(u_time*1.3+rock.x*2.);
        e=molten(.45+.4*depth)*crack*(.25+.95*depth)*pulse;
        e+=vec3(.9,.2,.03)*pow(depth,2.6)*.55;
        c*=1.+depth*.4;
)GLSL";

constexpr char kVolcanoFsTail[] = R"GLSL(
    } else if (m==2) {
        // Riveted iron treads, scorched dark, the plate seams lit from below.
        vec2 uv=world.xz;
        float grain=noise(uv*vec2(4.,40.));
        c=vec3(.085,.08,.082)*(.65+.5*grain)*(.8+.3*noise(uv*13.));
        c=mix(c,vec3(.16,.07,.035),smoothstep(.62,.9,noise(uv*2.3))*.6);
        float under=smoothstep(top-.06,top-.24,world.y);
        e=vec3(1.3,.38,.06)*under*.75;
    } else if (m==3) {
        float under=smoothstep(top-.02,top-.5,world.y);
        c=vec3(.045,.043,.048)*(.75+.4*noise(world.xz*17.+world.y*9.));
        e=vec3(1.5,.42,.07)*under*(.7+.3*sin(u_time*2.3+world.x));
    } else if (m==4) {
        c=vec3(.2);
        e=vec3(2.2,.95,.28)*(.85+.15*sin(u_time*4.+world.x*3.));
    } else if (m==5) {
        c=vec3(.05,.046,.045)*(.7+.5*noise(world.xz*11.));
    } else {
        float dist;
        float h=ventHeat(world.xz,dist);
        float y=world.y-top;
        if (m==6) {
            // Jagged basalt cone; lava rivulets glow down its flanks and brighten while a vent is warning.
            vec2 d=world.xz;
            vec2 q=vec2(d.x*2.1+d.y*1.3, y*3.);
            float rough=noise(q*2.)*.6+noise(q*7.)*.4;
            c=mix(vec3(.010,.009,.010),vec3(.055,.048,.045),rough)*(.65+.5*smoothstep(.0,.3,noise(q*.7)));
            float riv=abs(fbm(vec2(d.x+d.y*.7,d.y-d.x*.7)*1.6+vec2(0.,y*.25))-.5);
            float flowline=(1.-smoothstep(.0,.035,riv))*smoothstep(.15,1.,y/1.55);
            float hot=.35+.65*h;
            e=molten(.4+.5*h)*flowline*hot*(.6+.4*sin(u_time*2.+y*4.));
            e+=vec3(1.4,.32,.04)*smoothstep(1.2,1.55,y)*(.25+.75*h);
            c*=1.-flowline*.6;
        } else {
            float boil=fbm(world.xz*6.+vec2(0.,-u_time*.8));
            c=vec3(.02);
            e=molten(.62+.3*boil+.25*h)*(1.2+1.3*h);
        }
    }
    float f=1.;
    if (u_fogEnabled!=0) f=texture(u_fog,world.xz/vec2(44,36)).r;
    fragColor=vec4((c*material.y+e)*f,1.);
}
)GLSL";

inline const char* volcano_fs() {
    static const std::string source = std::string(kVolcanoFsHead) + kVolcanoFsMain + kVolcanoFsTail;
    return source.c_str();
}

// Telegraph rings and lava pools: one ground quad per vent, in tile-space around the target patch.
// mode 0 = warning (p = countdown 0..1), 1 = erupting (p = 0..1), 2 = molten pool (p = age 0..1), 3 = cooling.
constexpr char kLavaFxVs[] = R"GLSL(
layout(location=0) in vec3 position;
layout(location=1) in vec4 info;
layout(location=2) in float seed;
uniform mat4 u_viewProj;
out vec2 local;
out vec3 world;
flat out vec3 params;
void main() {
    local=info.xy;
    params=vec3(info.z, info.w, seed);
    world=position;
    gl_Position=u_viewProj*vec4(position,1.);
}
)GLSL";

constexpr char kLavaFxFsHead[] = R"GLSL(
in vec2 local;
in vec3 world;
flat in vec3 params;
uniform float u_time;
uniform sampler2D u_fog;
uniform int u_fogEnabled;
out vec4 fragColor;
float hash(vec2 p) {
    vec3 q=fract(p.xyx*.1031);
    q+=dot(q,q.yzx+33.33);
    return fract((q.x+q.y)*q.z);
}
float noise(vec2 p) {
    vec2 i=floor(p), f=fract(p);
    f=f*f*(3.-2.*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);
}
float fbm(vec2 p) {
    float v=0., a=.5;
    for (int i=0;i<4;++i) { v+=a*noise(p); p=mat2(.8,.6,-.6,.8)*p*2.03+vec2(3.1,7.7); a*=.5; }
    return v;
}
vec3 molten(float t) {
    t=clamp(t,0.,1.);
    vec3 c=mix(vec3(.16,.012,.004),vec3(1.05,.16,.012),smoothstep(0.,.35,t));
    c=mix(c,vec3(2.3,.78,.09),smoothstep(.3,.68,t));
    return mix(c,vec3(3.4,2.4,1.05),smoothstep(.66,1.,t));
}
// Rounded-square distance: 1.0 on the border of the 3x3 patch (corners slightly rounded).
float patchDist(vec2 l) {
    vec2 a=abs(l)/1.5;
    return pow(pow(a.x,6.)+pow(a.y,6.),1./6.);
}
float crustCells(vec2 p) {
    vec2 ip=floor(p), fp=fract(p);
    float d1=8., d2=8.;
    for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
        vec2 o=vec2(x,y);
        vec2 r=o+.15+.7*vec2(hash(ip+o),hash(ip+o+9.7))-fp;
        float d=dot(r,r);
        if (d<d1) { d2=d1; d1=d; } else if (d<d2) d2=d;
    }
    return sqrt(d2)-sqrt(d1);
}
)GLSL";

constexpr char kLavaFxFsMain[] = R"GLSL(
void main() {
    float mode=params.x, p=params.y, seed=params.z;
    vec2 l=local;
    float ang=atan(l.y,l.x);
    float d=patchDist(l);
    vec3 col=vec3(0.);
    float alpha=0.;
    if (mode<1.5) {
        // Telegraph: scorching ground, glowing ember cracks, a bright border and a countdown ring that closes in.
        float w=mode<.5?p:1.;
        float rate=mix(3.,11.,w*w);
        float pulse=.55+.45*sin(u_time*rate);
        float inside=1.-smoothstep(.96,1.03,d);
        float cracks=1.-smoothstep(.0,.035+.03*w,abs(fbm(l*2.2+seed)-.5));
        float border=exp(-pow((d-1.0)/.045,2.));
        float ringR=mix(1.0,.08,w);
        float ring=exp(-pow((d-ringR)/.05,2.))*(mode<.5?1.:0.);
        vec3 hot=mix(vec3(1.9,.28,.03),vec3(2.6,1.3,.35),w);
        col=hot*(border*(.8+.6*pulse)+ring*1.6+cracks*inside*(.25+.9*w)*pulse);
        col+=vec3(1.2,.16,.02)*inside*(.10+.25*w)*pulse;
        col+=vec3(.9,.12,.01)*exp(-pow(max(d-1.,0.)/.25,2.))*.35*pulse;
        alpha=inside*(.18+.3*w);
        if (mode>.5) { col*=1.35; alpha=inside*.38; }
    } else {
        // Molten pool: a splash front spreads out, bubbles rise and pop, crust plates creep in from the rim.
        float cool=mode>2.5?p:0.;
        float age=mode>2.5?1.:p;
        float grow=smoothstep(0.,.08,age);
        float wob=.10*(fbm(vec2(ang*1.6,seed)+u_time*.05)-.5)+.06*sin(ang*5.+seed);
        float edgeR=mix(.35,1.11,grow)+wob;
        float inside=1.-smoothstep(edgeR-.05,edgeR+.02,d);
        if (inside<.003) discard;
        vec2 q=l*1.4+vec2(seed*3.1,seed*1.7);
        vec2 flow=vec2(fbm(q*.8+u_time*.12),fbm(q*.8+7.-u_time*.1))*.7;
        float body=fbm(q*1.6+flow+u_time*.07);
        float rim=smoothstep(edgeR-.55,edgeR-.02,d);
        float heat=clamp(.46-.36*rim+.6*(body-.5)+.22*smoothstep(.55,.8,fbm(q*3.1-flow)),0.,1.);
        // Bubbles: a cell grid, each with its own rise/pop cycle.
        vec2 bq=l*2.3+seed;
        vec2 bc=floor(bq), bf=fract(bq)-.5;
        float bh=hash(bc);
        float cyc=fract(u_time*(.45+.5*bh)+bh*7.);
        float br=.08+.26*cyc;
        float bd=length(bf-.18*vec2(hash(bc+3.),hash(bc+5.))+.09);
        float dome=(1.-smoothstep(br-.03,br,bd))*step(.35,bh)*(1.-rim);
        float popRing=exp(-pow((bd-br)/.025,2.))*step(.85,cyc)*step(.35,bh);
        heat=mix(heat,heat*.5,dome*(1.-cyc));
        heat+=popRing*.5+dome*.12*smoothstep(.0,.3,bd/br);
        // Cooling crust: plates from the rim inward as the pool ages, black skin with hot seams.
        float crustAmt=clamp(.34+rim*smoothstep(.05,.7,age)*1.2+cool*1.2+smoothstep(.45,1.,age)*.4,0.,1.);
        float cells=crustCells(l*2.6+seed*1.3);
        float plate=smoothstep(.05,.12,cells)*smoothstep(1.-crustAmt,1.-crustAmt+.25,fbm(l*1.9+seed+3.));
        float fade=1.-cool;
        vec3 lava=molten(heat*(1.-.55*cool))*(.36-.2*cool);
        vec3 crust=mix(vec3(.02,.016,.015),vec3(.075,.06,.055),noise(l*21.))+molten(.3)*(1.-smoothstep(.0,.05,cells))*.6*fade;
        col=mix(lava,crust,plate);
        col+=vec3(1.,.25,.03)*exp(-pow((d-edgeR)/.08,2.))*.5*fade;
        alpha=inside*mix(1.,.0,smoothstep(.55,1.,cool));
        col*=alpha;
    }
    if (u_fogEnabled!=0) col*=texture(u_fog,world.xz/vec2(44,36)).r;
    fragColor=vec4(col,alpha);
}
)GLSL";

inline const char* lava_fx_fs() {
    static const std::string source = std::string(kLavaFxFsHead) + kLavaFxFsMain;
    return source.c_str();
}

struct LavaFxVertex { float x, y, z, u, v, mode, progress, seed; };

// Jagged basalt vent cones with a sunken crater (world-space, static).
void append_volcano_cones(std::vector<CanyonVertex>& mesh) {
    constexpr float top = 3.912f;
    constexpr float H = kVolcanoConeHeight;
    constexpr int kSeg = 40, kRing = 12;
    for (const auto& v : sim::MapHazardSystem::volcano_vents()) {
        const float cx = static_cast<float>(v.cone.x) + 1.0f;
        const float cz = static_cast<float>(v.cone.y) + 1.0f;
        const float seed = cx * 1.7f + cz * 0.31f;
        // Profile: t = 0 base .. 1 rim, then the crater wall down to the crater floor.
        auto point = [&](int s, int r) {
            const float a = 6.2831853f * static_cast<float>(s % kSeg) / static_cast<float>(kSeg);
            const float jag = 1.0f + 0.10f * std::sin(a * 5.0f + seed) + 0.06f * std::sin(a * 11.0f + seed * 2.3f) +
                              0.04f * std::sin(a * 23.0f + seed * 0.7f);
            float rad, y;
            if (r <= kRing) {
                const float t = static_cast<float>(r) / static_cast<float>(kRing);
                rad = (1.68f - 1.16f * std::pow(t, 0.72f)) * jag;
                y = H * (1.0f - std::pow(1.0f - t, 1.6f)) + 0.05f * std::sin(a * 7.0f + t * 9.0f + seed) * t;
            } else {
                const float t = static_cast<float>(r - kRing) / 3.0f;
                rad = (0.52f - 0.30f * t) * jag;
                y = H - 0.42f * t;
            }
            return std::array<float, 3>{cx + std::cos(a) * rad, top + y, cz + std::sin(a) * rad};
        };
        auto shade = [](const std::array<float, 3>& a, const std::array<float, 3>& b, const std::array<float, 3>& c) {
            const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
            const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
            float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz) + 1e-6f;
            nx /= len; ny /= len; nz /= len;
            if (ny < 0.0f) { nx = -nx; ny = -ny; nz = -nz; }
            const float lit = nx * -0.45f + ny * 0.78f + nz * 0.43f;
            return 0.38f + 0.72f * std::max(lit, 0.0f);
        };
        for (int r = 0; r < kRing + 3; ++r) {
            const float kind = r < kRing ? 6.0f : 7.0f;
            for (int s = 0; s < kSeg; ++s) {
                const auto a = point(s, r), b = point(s + 1, r), c = point(s, r + 1), d = point(s + 1, r + 1);
                const float sh = r >= kRing ? 1.0f : shade(a, b, c);
                for (const auto* q : {&a, &b, &c, &c, &b, &d})
                    mesh.push_back({(*q)[0], (*q)[1], (*q)[2], kind, sh, -1.0f});
            }
        }
        const auto floor_c = std::array<float, 3>{cx, top + H - 0.42f, cz};
        for (int s = 0; s < kSeg; ++s) {
            const auto a = point(s, kRing + 3), b = point(s + 1, kRing + 3);
            for (const auto* q : {&a, &b, &floor_c})
                mesh.push_back({(*q)[0], (*q)[1], (*q)[2], 7.0f, 1.0f, -1.0f});
        }
    }
}

// Basalt cliff walls hanging from the rounded rim contour (volcano_rim.hpp) down to the magma, with columnar
// relief that bulges out into the caldera as it drops; both sides, sampled every 1/8 tile.
void append_volcano_walls(std::vector<CanyonVertex>& mesh) {
    constexpr float top = 3.912f;
    constexpr int kSteps = 36 * 8, kLevels = 14;
    std::vector<float> rim(kSteps + 1);
    for (int s = 0; s <= kSteps; ++s) rim[static_cast<size_t>(s)] = volcano_rim_x(static_cast<float>(s) / 8.0f);
    for (int side : {0, 1}) {
        const float sign = side ? -1.0f : 1.0f;
        auto at = [&](int s, int level) {
            const float z = static_cast<float>(s) / 8.0f;
            const float t = static_cast<float>(level) / static_cast<float>(kLevels);
            const float seed = z * 3.7f + static_cast<float>(side) * 19.0f;
            const float relief = 1.15f + 0.30f * std::sin(seed) + 0.16f * std::sin(seed * 2.9f) +
                                 0.10f * std::sin(41.0f * t + seed * 0.43f) + 0.07f * std::sin(z * 23.0f);
            const float out = relief * std::pow(t, 1.25f) + 0.04f * std::sin(z * 17.0f + t * 8.0f) * t;
            const float x0 = rim[static_cast<size_t>(s)];
            const float x = side ? 44.0f - x0 : x0;
            const float shade = 0.82f + 0.18f * std::sin(z * 9.0f + static_cast<float>(level));
            return CanyonVertex{x + sign * out, top * (1.0f - t), z, 1.0f, shade, -1.0f};
        };
        for (int level = 0; level < kLevels; ++level) {
            for (int s = 0; s < kSteps; ++s) {
                const auto a = at(s, level), b = at(s + 1, level), c = at(s, level + 1), d = at(s + 1, level + 1);
                mesh.insert(mesh.end(), {a, b, c, c, b, d});
            }
        }
    }
}

std::vector<CanyonVertex> volcano_mesh() {
    auto mesh = canyon_mesh(false);
    append_volcano_walls(mesh);
    append_volcano_cones(mesh);
    return mesh;
}

// One quad per vent that is warning, erupting, molten or cooling; the quad covers the 3x3 patch with a margin.
void build_lava_fx(const sim::Grid& grid, float tick_frac, std::vector<LavaFxVertex>& out) {
    out.clear();
    const auto& hz = grid.hazards();
    for (size_t i = 0; i < hz.vent_count(); ++i) {
        const auto& s = hz.vent(i);
        float mode;
        switch (s.phase) {
            case sim::HazardPhase::Warning: mode = 0.0f; break;
            case sim::HazardPhase::Erupting: mode = 1.0f; break;
            case sim::HazardPhase::ActiveLava: mode = 2.0f; break;
            case sim::HazardPhase::Cooling: mode = 3.0f; break;
            default: continue;
        }
        const float len = static_cast<float>(std::max(1, s.phase_length));
        const float p = std::clamp((static_cast<float>(s.phase_tick) + tick_frac) / len, 0.0f, 1.0f);
        const float cx = static_cast<float>(s.target.x) + 0.5f;
        const float cz = static_cast<float>(s.target.y) + 0.5f;
        constexpr float ext = 2.1f;
        const float y = 3.912f + 0.012f + 0.001f * static_cast<float>(i);
        const float seed = static_cast<float>((s.eruption * 7u + static_cast<uint32_t>(i) * 3u) % 17u);
        auto vert = [&](float u, float v) { return LavaFxVertex{cx + u, y, cz + v, u, v, mode, p, seed}; };
        const LavaFxVertex a = vert(-ext, -ext), b = vert(ext, -ext), c = vert(-ext, ext), d = vert(ext, ext);
        for (const auto& q : {a, b, c, c, b, d}) out.push_back(q);
    }
}
