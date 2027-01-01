#version 450
layout(set = 0, binding = 0) uniform Camera {
    mat4 viewProj;
    vec4 sunDir;
} cam;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    float ndl = max(dot(normalize(vNormal), normalize(cam.sunDir.xyz)), 0.0);
    vec3 lit = vColor * (0.35 + 0.65 * ndl);
    outColor = vec4(lit, 1.0);
}
