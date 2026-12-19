// Shared by desktop land and the PBR mound skirt.
R"GLSL(
#if !defined(ANTS_WEBGL)
float soilHash(vec2 p) {
    vec2 q = fract(p * vec2(0.1031,0.1030));
    q += dot(q,q.yx+33.33);
    return fract((q.x+q.y)*q.x);
}
float soilNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f*f*(3.0-2.0*f);
#if defined(TERRAIN_HYPER_PHOTO_FAST) && !defined(ANTS_MACOS_GL)
    return textureLod(u_detailLut, vec3((i + f + 64.5) / 2048.0, 0.0), 0.0).r;
#else
    return mix(mix(soilHash(i),soilHash(i+vec2(1,0)),f.x),
               mix(soilHash(i+vec2(0,1)),soilHash(i+1.0),f.x),f.y);
#endif
}
float bankMoisture(float aboveWater, float wet, float pores) {
    float rise = aboveWater + 0.016*(pores-0.5);
    return smoothstep(0.20,0.62,wet)*(1.0-smoothstep(0.0,0.118,rise));
}
vec3 gardenSoil(vec2 p, vec3 mineral, float height, out vec3 tone) {
    vec2 warp = vec2(soilNoise(p*0.18+3.1),soilNoise(p*0.18+11.7))-0.5;
    float silt = soilNoise((p+warp*2.2)*0.12)*0.55 + soilNoise((p-warp)*0.31)*0.45;
    float humus = smoothstep(0.32,0.76,soilNoise((p+warp*1.8)*0.44+19.1));
    float mulch = smoothstep(0.66,0.89,soilNoise(p*8.2+warp*2.6));
    tone = mix(vec3(0.73,0.74,0.72),vec3(1.13,1.10,1.03),silt);
    tone *= mix(vec3(1.0),vec3(0.67,0.65,0.61),humus);
    tone *= mix(vec3(1.0),vec3(0.60,0.56,0.50),mulch*0.74);
    return mineral*vec3(1.20,1.24,1.19)*tone*mix(0.72,1.08,smoothstep(0.18,0.84,height));
}
#endif
)GLSL"
