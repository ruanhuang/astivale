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
layout(location = 2) out float vDepth;
layout(location = 3) out vec3 vLocal;      // unit-box coords
layout(location = 4) flat out uint vSeed;
layout(location = 5) out float vScaleY;    // building height m

vec3 palette(uint seed) {
    // Curated modern-city facades (muted, low saturation) picked
    // by seed hash, with a slight per-building value variation.
    // Random RGB read as confetti on the emulator screenshot;
    // a fixed palette reads as a city and keeps the modern
    // identity. Seed 7 is reserved for the ground slab.
    if (seed == 7u) return vec3(0.22, 0.26, 0.24);  // dark backdrop ground
    if (seed == 8u) return vec3(0.80, 0.72, 0.50);  // warm founding plot (bright vs dark backdrop, CI 53262396824 town still merged)
    if (seed == 9u) return vec3(0.68, 0.74, 0.58);  // district-1 plot (cooler, bright)
    if (seed == 10u) return vec3(0.31, 0.35, 0.30);  // alt superblock ground
    if (seed == 11u) return vec3(0.16, 0.17, 0.18);  // avenue-edge ground
    if (seed == 12u) return vec3(0.14, 0.24, 0.26);  // 8u plot border ring
    if (seed == 13u) return vec3(0.72, 0.63, 0.43);  // 8v founding checker alt
    if (seed == 14u) return vec3(0.22, 0.46, 0.27);  // 8y street tree canopy
    if (seed == 15u) return vec3(0.56, 0.65, 0.48);  // 8aa district checker alt
    if (seed == 16u) return vec3(0.34, 0.29, 0.21);  // 8ba building drop shadow
    if (seed == 17u) return vec3(0.42, 0.44, 0.46);  // 8be rooftop plant room
    if (seed == 18u) return vec3(0.95, 0.85, 0.55);  // 8bh street lamp
    if (seed == 19u) return vec3(0.78, 0.80, 0.84);  // 8bj parked car silver
    if (seed == 20u) return vec3(0.62, 0.20, 0.18);  // 8bj parked car red
    if (seed == 21u) return vec3(0.18, 0.32, 0.55);  // 8bj parked car blue
    if (seed == 22u) return vec3(0.16, 0.17, 0.19);  // 8bj parked car black
    if (seed == 0xffffffffu) return vec3(1.0, 0.72, 0.25);  // placement ghost
    if (seed == 0xfffffffeu) return vec3(0.85, 0.2, 0.16);  // blocked preview
    if (seed == 0xfffffffd) return vec3(0.13, 0.13, 0.15);  // asphalt road
    // Backdrop flag (bit 31, sentinels above matched
    // first): decorative city desaturates toward grey-blue
    // and darkens so the playable town dominates the frame
    // (ADR 0025; foreground confetti in CI 53238610721).
    bool backdrop = (seed & 0x80000000u) != 0u;
    // Slice 8r: projected houses (bit 30, backdrop clear)
    // get varied muted warm facades instead of one flat
    // sentinel colour that merged with the tan plot.
    if (!backdrop && (seed & 0x40000000u) != 0u) {
        uint ph = (seed & 0x3fffffffu) * 2654435761u;
        vec3 warm[6] = vec3[6](
            vec3(0.88, 0.74, 0.54), vec3(0.82, 0.66, 0.50),
            vec3(0.76, 0.60, 0.46), vec3(0.84, 0.72, 0.60),
            vec3(0.70, 0.58, 0.44), vec3(0.90, 0.80, 0.62));
        float pv = 0.90 + float((ph >> 16) & 31u) / 31.0 * 0.10;
        return warm[(ph >> 24) % 6u] * pv;
    }
    uint h = (seed & 0x7fffffffu) * 2654435761u;
    vec3 facades[8] = vec3[8](
        vec3(0.82, 0.80, 0.76),  // warm white
        vec3(0.76, 0.68, 0.56),  // sand
        vec3(0.68, 0.48, 0.40),  // muted terracotta
        vec3(0.46, 0.54, 0.62),  // slate blue
        vec3(0.54, 0.62, 0.54),  // sage
        vec3(0.62, 0.42, 0.38),  // brick
        vec3(0.64, 0.66, 0.68),  // concrete
        vec3(0.44, 0.58, 0.58)   // teal grey
    );
    vec3 base = facades[(h >> 24) & 7u];
    float vary = 0.92 + float((h >> 16) & 31u) / 31.0 * 0.08;
    vec3 col = base * vary;
    if (backdrop) {
        float lum = dot(col, vec3(0.299, 0.587, 0.114));
        // 2027-01-02 screenshot: 0.62/0.78 still let the
        // backdrop slab dominate the founding town, so
        // push backdrop near-monochrome and darker; the
        // height/roof lightening below also skips backdrop
        // seeds or it washes this treatment back out.
        col = mix(col, vec3(lum) * vec3(0.88, 0.94, 1.06), 0.92);  // 8q: seed shot CI 53305099467 still flat carpet
        col *= 0.50;  // 8aj: backdrop still dominated top half at 0.62 (8ai verdict)
    } else {
        // Player buildings (slice 8j): saturation push so
        // owned facades pop against the desaturated
        // backdrop carpet in founding screenshots.
        float lum = dot(col, vec3(0.299, 0.587, 0.114));
        col = clamp(mix(vec3(lum), col, 1.4), 0.0, 1.0);  // 8q
    }
    return col;
}

void main() {
    vec3 world = instPos + inPos * instScale;
    gl_Position = cam.viewProj * vec4(world, 1.0);
    vDepth = gl_Position.w;
    vNormal = inNormal;
    vLocal = inPos;
    vSeed = instSeed;
    vScaleY = instScale.y;
    vColor = palette(instSeed);
    // Taller buildings slightly lighter/cooler so downtown
    // separates from low suburbs (height tint, presentation).
    if ((instSeed & 0x80000000u) == 0u && instSeed != 7u && instSeed != 8u && instSeed != 9u && instSeed != 10u && instSeed != 11u && instSeed != 12u && instSeed != 13u && instSeed != 14u && instSeed != 15u && instSeed != 16u && instSeed != 17u && instSeed != 18u && instSeed != 19u && instSeed != 20u && instSeed != 21u && instSeed != 22u && instSeed != 19u && instSeed != 20u && instSeed != 21u && instSeed != 22u && instSeed != 0xfffffffd && (instSeed & 0x40000000u) == 0u) {
        float ht = clamp(instScale.y / 220.0, 0.0, 1.0);
        vColor = mix(vColor, vec3(0.78, 0.84, 0.90), ht * 0.35);
    }
    // Roofs darker than facades so blocks read from above;
    // tall roofs lighten toward sky so downtown separates
    // from the low roof plane instead of merging with it.
    // Projected houses (bit 30) DO get the dark roof:
    // their warm facade matches the tan founding plot, so
    // without a dark top they merge into the ground plane
    // at centred framing (CI 53264650192 screenshot).
    if (inNormal.y > 0.5 && (instSeed & 0x80000000u) == 0u && instSeed != 7u && instSeed != 8u && instSeed != 9u && instSeed != 10u && instSeed != 11u && instSeed != 12u && instSeed != 13u && instSeed != 14u && instSeed != 15u && instSeed != 16u && instSeed != 17u && instSeed != 18u && instSeed != 0xfffffffd) {
        float ht = clamp(instScale.y / 220.0, 0.0, 1.0);
        // Slice 8t: from above, roofs are most of what
        // reads. Projected houses get a darker brown roof;
        // player buildings keep the lighter slate roof, so
        // owned vs projected separates at founding framing.
        if ((instSeed & 0x40000000u) != 0u) {
            vColor = mix(vColor, vec3(0.24, 0.20, 0.17), 0.55);
        } else {
            vColor = mix(vColor, vec3(0.30, 0.31, 0.34), 0.45);
        }
        vColor = mix(vColor, vec3(0.72, 0.78, 0.86), ht * 0.55);
    }
}
