// Static geometry, with the three deck origins supplied in one uniform. Each deck is 4 x 3 tiles (#400).
// Material IDs: riverbed, sandstone, timber, black iron, rivets, pier stone.
constexpr char kCanyonVs[] = R"GLSL(
layout(location=0) in vec3 position;
layout(location=1) in vec3 surface;
uniform mat4 u_viewProj;
uniform vec3 u_decks;
out vec3 world;
out vec3 local;
flat out vec2 material;
void main() {
    local = position;
    world = position;
    if (surface.z >= 0.) world.x += u_decks[int(surface.z)];
    material = surface.xy;
    gl_Position = u_viewProj * vec4(world,1.);
}
)GLSL";

constexpr char kCanyonFs[] = R"GLSL(
in vec3 world;
in vec3 local;
flat in vec2 material;
uniform sampler2DArray u_photo;
uniform sampler2D u_fog;
uniform int u_photos;
uniform int u_fogEnabled;
uniform vec3 u_decks;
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
void main() {
    int m=int(material.x);
    vec2 uv=local.xz+vec2(0.,local.y);
    vec3 plate=u_photos!=0 ? texture(u_photo,vec3(uv*.36,m==0?1.:0.)).rgb : vec3(.42);
    float grit=.56+dot(plate,vec3(.38))+.14*noise(uv*72.);
    vec3 c;
    if (m==0) {
        vec2 p=world.xz;
        float silt=noise(p*3.)+.35*noise(p*13.);
        float d=abs(p.x-22.-1.52*sin(.53*p.y)-.58*sin(p.y*1.18)-.46*silt);
        c=mix(vec3(.024,.021,.045),vec3(.094,.076,.099),silt*.76)*grit;
        c=mix(c,vec3(.033,.132,.156)*(.74+.38*noise(p*vec2(10,49))),1.-smoothstep(.67,.84,d));
        c+=vec3(.16,.2,.19)*(1.-smoothstep(.0,.09,abs(d-.74)))*silt;
        c*=.36+.64*smoothstep(0.,3.8,5.-abs(p.x-22.));
        for(int i=0;i<3;++i) {
            vec2 q=abs(p-vec2(u_decks[i]+2.36,8.96+float(i)*10.))-vec2(1.98,1.46);
            c*=.15+.85*smoothstep(-.14,.28,max(q.x,q.y));
        }
    } else if (m==1) {
        vec2 rock=vec2(world.x+.71*world.z,world.y);
        float chips=noise(rock*vec2(7.,3.))+noise(rock*21.)*.31;
        float y=world.y+.13*noise(rock*1.4)+.054*chips;
        float seam=fract(6.*y);
        float bed=noise(vec2(y*4.,2.))*.63+.37*hash(vec2(floor(y*6.),2.));
        float joint=noise(rock*vec2(3.,.56)+chips*.34);
        float crack=smoothstep(.14,.32,joint);
        c=mix(vec3(.19,.028,.018),vec3(1.,.37,.086),bed);
        c*=grit*(.56+.44*smoothstep(.0,.24,seam))*(.51+.49*crack);
        c*=.54+.53*chips+.21*sin(y*143.);
        c=mix(vec3(.021,.017,.036),c,.04+.96*smoothstep(.0,4.25,world.y));
    } else if (m==2) {
        float grain=noise(uv*vec2(3.,63.));
        c=vec3(.59,.29,.10)*grit*(.56+.65*grain+.19*sin(uv.y*171.+grain*4.));
    } else if (m==3) c=vec3(.096,.105,.12)*grit;
    else if (m==4) c=vec3(.98,.71,.32);
    else c=vec3(.53,.41,.29)*grit;
    if (u_fogEnabled!=0) c*=texture(u_fog,world.xz/vec2(44,36)).r;
    fragColor=vec4(c*material.y,1.);
}
)GLSL";

struct CanyonVertex { float x, y, z, kind, shade, lane; };

// `banks` = false leaves out the per-row mesa blocks (VOLCANO.LVL draws its own rounded walls, #418).
std::vector<CanyonVertex> canyon_mesh(bool banks = true) {
    using Deck = sim::MovingPlatform;
    std::vector<CanyonVertex> mesh;
    mesh.reserve(56000);
    float lane = -1.0f;
    auto box = [&](float x, float y, float z, float w, float h, float d, int kind, float light) {
        // Oblique camera looks due north. Only the top and south faces
        // have area on screen, including on the underside crossbeams.
        auto face = [&](float y0, float z0, float shade) {
            for (int corner : {0, 1, 2, 2, 1, 3}) {
                mesh.push_back({x + ((corner & 1) ? w : 0.0f), (corner & 2) ? y + h : y0,
                                (corner & 2) ? z + d : z0, static_cast<float>(kind), shade, lane});
            }
        };
        face(y + h, z, light);
        if (h > 0.0f) face(y, z + d, light * 0.63f);
    };
    constexpr float top = 3.912f;
    box(12, 0, 0, 20, 0, 36, 0, 1);
    for (int r = 0; banks && r < 36; ++r) {
        const float z = static_cast<float>(r);
        const float edge = static_cast<float>(Deck::bank(r));
        for (int side : {0, 1}) {
            const float x = side ? 44 - edge : 0;
            box(x, 0, z, edge, top - .008f, 1, 1, 1);
            // Narrow rock spurs below the sheer lip expose the flanks
            // even when looking straight along the axis of the gorge.
            const float sign = side ? -1.0f : 1.0f;
            const float rim = side ? x : edge;
            auto flank = [&](int step, int level) {
                const float t = static_cast<float>(level) / 12.0f;
                const float dz = static_cast<float>(step) / 8.0f;
                const float seed = (z+dz)*4.2f + static_cast<float>(side)*15.0f;
                const float relief = 1.48f + .24f*std::sin(seed) + .13f*std::sin(seed*2.7f)
                                     + .16f*std::sin(37.0f*t+seed*.37f);
                return CanyonVertex{rim + sign * (.025f + relief * t), top*(1-t), z + dz,
                                    1, 1, -1};
            };
            for (int k = 0; k < 12; ++k) {
                for (int j = 0; j < 8; ++j) {
                    const auto a = flank(j, k);
                    const auto b = flank(j+1, k);
                    const auto c = flank(j, k+1);
                    const auto d = flank(j+1, k+1);
                    mesh.insert(mesh.end(), {a,b,c,c,b,d});
                    if (j == 7) {
                        auto left = b, right = d;
                        left.x = right.x = rim;
                        mesh.insert(mesh.end(), {left,b,right,right,b,d});
                    }
                }
            }
            const float lip = side ? x : edge - .12f;
            box(lip, top-.12f, z, .12f, .15f, 1, 1, 1.35f);
        }
    }
    for (int i = 0; i < 3; ++i) {
        const float z = 7 + static_cast<float>(i)*10;
        lane = -1;
        for (float x : {16.0f, 27.0f}) {
            for (float dz : {-.22f, 3.0f}) {
                box(x, top, z+dz, 1, .14f, .22f, 5, 1);
                for (float dx : {.04f,.78f}) {
                    box(x+dx, top, z+dz, .18f, .39f, .2f, 3, 1);
                    box(x+dx, top+.39f, z+dz, .18f, .045f, .2f, 4, 1);
                }
            }
        }
        lane = static_cast<float>(i);
        box(.08f, top-.39f, z+.06f, 3.84f, .25f, 2.9f, 3, .68f);
        for (int j = 0; j < 13; ++j) {
            const float dz = static_cast<float>(j)*.2305f;
            const float value = .84f+.07f*static_cast<float>((j*7)%5);
            box(.01f, top-.165f, z+dz, 3.98f, .165f, .208f, 2, value);
        }
        for (float x : {.16f, 3.68f}) {
            box(x, top-.48f, z-.02f, .16f, .51f, 3.04f, 3, 1);
            for (float dz : {.09f,.80f,2.10f,2.85f})
                box(x+.045f, top+.03f, z+dz, .07f, .025f, .07f, 4, 1);
        }
        for (float dz : {-.03f,2.94f}) {
            box(.02f, top-.24f, z+dz, 3.96f, .31f, .09f, 2, .88f);
            for (float x : {.10f,1.95f,3.73f}) {
                box(x, top-.32f, z+dz-.01f, .17f, .405f, .12f, 3, 1);
                box(x+.05f, top-.11f, z+dz+.11f, .07f, .07f, .02f, 4, 1);
            }
        }
    }
    return mesh;
}
