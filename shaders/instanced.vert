#version 450
// P3 instanced building box: one draw for up to 20k instances.
layout(location = 0) in vec3 inPos;        // unit box corner 0..1
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 instPos;      // world position (m)
layout(location = 3) in vec3 instScale;    // world size (m)
layout(location = 4) in uint instSeed;     // colour seed

layout(set = 0, binding = 0) uniform Camera {
    mat4 viewProj;
    vec4 sunDir;  // xyz normalized
} cam;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec3 vColor;

vec3 palette(uint seed) {
    // Deterministic modern-city palette from the instance seed.
    uint h = seed * 2654435761u;
    float r = float((h >> 16) & 255u) / 255.0;
    float g = float((h >> 8) & 255u) / 255.0;
    float b = float(h & 255u) / 255.0;
    return mix(vec3(0.55, 0.58, 0.62), vec3(r, g, b), 0.35);
}

void main() {
    vec3 world = instPos + inPos * instScale;
    gl_Position = cam.viewProj * vec4(world, 1.0);
    vNormal = inNormal;
    vColor = palette(instSeed);
}
