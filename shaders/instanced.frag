#version 450
layout(set = 0, binding = 0) uniform Camera {
    mat4 viewProj;
    vec4 sunDir;
} cam;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vColor;
layout(location = 2) in float vDepth;
layout(location = 0) out vec4 outColor;

void main() {
    float ndl = max(dot(normalize(vNormal), normalize(cam.sunDir.xyz)), 0.0);
    vec3 lit = vColor * (0.35 + 0.65 * ndl);
    // Aerial perspective: far rows fade toward sky colour so
    // depth layers separate instead of one flat texture.
    float fog = clamp((vDepth - 1600.0) / 4200.0, 0.0, 1.0) * 0.38;
    lit = mix(lit, vec3(0.45, 0.62, 0.78), fog);
    outColor = vec4(lit, 1.0);
}
