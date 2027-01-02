#version 450
layout(set = 0, binding = 0) uniform Camera {
    mat4 viewProj;
    vec4 sunDir;
} cam;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vColor;
layout(location = 2) in float vDepth;
layout(location = 3) in vec3 vLocal;
layout(location = 4) flat in uint vSeed;
layout(location = 5) in float vScaleY;
layout(location = 0) out vec4 outColor;

void main() {
    float ndl = max(dot(normalize(vNormal), normalize(cam.sunDir.xyz)), 0.0);
    vec3 lit = vColor * (0.25 + 0.75 * ndl);  // facade contrast
    // Slice 8z window bands: side faces of real buildings
    // (not ground/tree seeds 7..15, not road/ghost
    // sentinels) get a dark window grid -- one band per
    // 3.2 m floor, six bays across -- so facades read as
    // modern buildings instead of flat boxes at attract
    // distance. Presentation only.
    bool building = !(vSeed >= 7u && vSeed <= 15u) &&
                    vSeed < 0xffffff00u;
    if (building && abs(vNormal.y) < 0.5 && vScaleY > 3.0) {
        float u = abs(vNormal.x) > 0.5 ? vLocal.z : vLocal.x;
        float fx = fract(u * 6.0);
        float fy = fract(vLocal.y * (vScaleY / 3.2));
        if (fx > 0.18 && fx < 0.82 && fy > 0.28 && fy < 0.78)
            lit = mix(lit, vec3(0.13, 0.19, 0.27), 0.72);
    }
    // Slice 8ad base ambient occlusion: building sides
    // darken toward the ground contact line and lighten
    // slightly at the parapet, so boxes sit on the plot
    // instead of floating in one flat carpet tone.
    if (building && abs(vNormal.y) < 0.5 && vScaleY > 3.0) {
        float ao = mix(0.62, 1.0, smoothstep(0.0, 0.22, vLocal.y));
        ao *= mix(1.0, 1.06, smoothstep(0.9, 1.0, vLocal.y));
        lit *= ao;
    }
    // Aerial perspective: far rows fade toward sky colour so
    // depth layers separate instead of one flat texture.
    float fog = clamp((vDepth - 2200.0) / 4200.0, 0.0, 1.0) * 0.18;  // was washing the city grey-blue (run 53149619575)
    lit = mix(lit, vec3(0.45, 0.62, 0.78), fog);
    outColor = vec4(lit, 1.0);
}
