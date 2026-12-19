// The stage stays level under the entire allied formation and curves away behind it.
// A regular 192 x 96 grid needs no mesh uploads or match terrain state.
constexpr const char* kPodiumVs = R"GLSL(
uniform mat4 u_viewProj;
out vec3 world;
void main() {
    int cell = gl_VertexID / 6;
    int i = gl_VertexID % 6;
    vec2 corner = vec2(i==1 || i==2 || i==4, i==2 || i==4 || i==5);
    vec2 p = (vec2(cell%192,cell/192)+corner)*0.375-vec2(36,24);
    float rim = smoothstep(4.25,10.0,max(max(-p.y,p.y-3.0),abs(p.x)*0.41));
    float y = rim*(-0.42+0.28*sin(p.x*0.73+p.y*0.31)+0.16*cos(p.y*1.24));
    y += smoothstep(8.0,18.0,-p.y)*(0.8+0.38*sin(p.x*0.48+p.y*0.36));
    world = vec3(p.x,y-0.003,p.y);
    gl_Position = u_viewProj*vec4(world,1.0);
}
)GLSL";

constexpr const char* kPodiumFs = R"GLSL(
in vec3 world;
out vec4 fragColor;
uniform sampler2DArray u_albedo, u_normal, u_rh;
uniform sampler2D u_garden;
uniform sampler2DShadow u_shadow;
uniform mat4 u_lightVP;
uniform vec3 u_eye, u_key, u_sun, u_sky, u_mist;
uniform int u_hasPhoto, u_hasGarden, u_hasShadow;
uniform float u_texel;

float visibility() {
    vec4 q = u_lightVP*vec4(world,1.0);
    vec3 p = q.xyz/q.w*0.5+0.5;
    if (u_hasShadow==0 || any(greaterThan(abs(p-0.5),vec3(0.499)))) return 1.0;
    p.z -= 0.00065;
    vec2 d = vec2(u_texel*1.15,0);
    return 0.18+0.205*(texture(u_shadow,p+d.xyy)+texture(u_shadow,p-d.xyy)
                      +texture(u_shadow,p+d.yxy)+texture(u_shadow,p-d.yxy));
}
void main() {
    vec2 p = world.xz;
    vec2 uv = p*0.32 + vec2(0.23,0.52);
    vec3 soil = vec3(uv,0.0);
    vec3 turf = vec3(mat2(0.8,0.6,-0.6,0.8)*uv*0.76,2.0);
    float patchiness = sin(p.x*2.3+p.y)*0.24+cos(p.y*3.2-p.x*0.9)*0.31;
    float r = length(p*vec2(0.74,1.0))+patchiness;
    float grass = smoothstep(1.2,3.7,r);
    vec3 base = mix(vec3(0.32,0.165,0.065),vec3(0.135,0.245,0.047),grass);
    vec3 normal = vec3(0,0,1);
    float rough = 0.8;
    if (u_hasPhoto!=0) {
        vec2 a = texture(u_rh,soil).rg;
        vec2 b = texture(u_rh,turf).rg;
        grass = smoothstep(1.6,3.1,r+1.65*(b.y-a.y));
        vec3 dirt = texture(u_albedo,soil).rgb*vec3(0.72,0.55,0.38);
        vec3 leaves = texture(u_albedo,turf).rgb*vec3(0.94,1.42,0.66);
        base = mix(dirt,leaves,grass)*(0.68+0.68*mix(a.y,b.y,grass));
        rough = clamp(mix(a.x,b.x,grass),0.35,1.0);
        vec3 nt = texture(u_normal,turf).xyz*2.0-1.0;
        nt.xy = mat2(0.8,-0.6,0.6,0.8)*nt.xy;
        normal = mix(texture(u_normal,soil).xyz*2.0-1.0,nt,grass);
    }
    vec3 face = normalize(cross(dFdx(world),dFdy(world)));
    vec3 N = normalize(face*sign(face.y)*max(normal.z,0.4)+vec3(normal.x,0,-normal.y));
    vec3 V = normalize(u_eye-world);
    vec3 L = normalize(u_key);
    float gloss = 2.0/pow(rough,4.0);
    float spec = 0.035*(gloss+2.0)*0.125*pow(max(dot(N,normalize(L+V)),0.0),gloss);
    vec3 light = u_sun*max(dot(N,L),0.0)*visibility();
    vec3 color = base*(u_sky*0.38+light*0.41)+spec*light;
    if (u_hasGarden!=0) {
        vec3 R = reflect(-V,N);
        vec2 st = vec2(atan(R.z,R.x)*0.159155+0.5,acos(clamp(R.y,-1.0,1.0))*0.31831);
        vec3 env = textureLod(u_garden,st,rough*4.0).rgb;
        color += env/(1.0+env*0.4)*(base*0.21+0.025);
    }
    float haze = smoothstep(3.5,19.0,-p.y);
    fragColor = vec4(mix(color,u_mist*vec3(0.60,0.79,0.48),haze*0.62),1.0-smoothstep(15.0,23.5,-p.y));
}
)GLSL";
