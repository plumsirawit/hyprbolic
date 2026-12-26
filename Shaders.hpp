#pragma once

// The shaders are part of the binary, so the plugin works no matter where it's installed.
//
// Coordinates: pixels with y pointing down, which is what gl_FragCoord is in Hyprland's framebuffers.
// See Hyperbolic.hpp for an explanation of the maths.

namespace Shaders {
    // Draws the rectangle u_rect. The four corners come from gl_VertexID, so there is no vertex buffer.
    inline constexpr const char* VERTEX = R"GLSL(#version 300 es
precision highp float;

uniform vec4 u_rect;       // x1, y1, x2, y2
uniform vec2 u_resolution;

void main() {
    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    vec2 pos    = mix(u_rect.xy, u_rect.zw, corner);
    gl_Position = vec4(pos / u_resolution * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

    // Shared by both fragment shaders
    inline constexpr const char* FRAGMENT_COMMON = R"GLSL(#version 300 es
precision highp float;

uniform vec2  u_resolution;
uniform float u_radius;     // of the disk
uniform float u_lambda;     // 1 = Poincaré disk, 0 = Klein disk
uniform mat3  u_fromView;   // moves a point of the view to where we want to look at it
uniform vec2  u_cellSize;   // half size of a tile in the Klein disk
uniform vec2  u_tileSize;   // the same without the gap
uniform float u_rounding;
uniform vec4  u_bgColor;
uniform sampler2D u_texture;

out vec4 fragColor;

// position in the disk, the edge of the disk is at length 1
vec2 diskPosition() {
    return (gl_FragCoord.xy - u_resolution * 0.5) / u_radius;
}

// disk -> hyperboloid
vec3 unproject(vec2 p) {
    float r2 = min(dot(p, p), 0.99999);
    float z  = (r2 * u_lambda + sqrt(1.0 + r2 * u_lambda * u_lambda - r2)) / (1.0 - r2);
    return vec3(p * (z + u_lambda), z);
}

float roundedBox(vec2 p, vec2 halfSize, float radius) {
    vec2 q = abs(p) - halfSize + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}
)GLSL";

    // One workspace
    inline constexpr const char* FRAGMENT_TILE = R"GLSL(
uniform float u_borderSize;
uniform vec4  u_borderColor; // not premultiplied

void main() {
    // Seen from its own center, a tile is a normal rectangle in the Klein disk.
    vec3  local = u_fromView * unproject(diskPosition());
    vec2  klein = local.xy / local.z;

    // distance to the edge. `pixel` is the size of a screen pixel in the same unit, for antialiasing.
    float dist  = roundedBox(klein, u_tileSize, u_rounding);
    float pixel = max(length(vec2(dFdx(dist), dFdy(dist))), 1e-7);
    float alpha = clamp(0.5 - dist / pixel, 0.0, 1.0);

    // Tiles get tiny towards the edge of the disk. The texture has mipmaps for that, prefer slightly sharper ones.
    vec3  color  = texture(u_texture, klein / u_tileSize * 0.5 + 0.5, -0.5).rgb;
    float border = u_borderSize > 0.0 ? clamp(0.5 + (dist + u_borderSize) / pixel, 0.0, 1.0) * u_borderColor.a : 0.0;

    // Cover the whole cell including the gap, so that nothing of the empty tile below is visible
    float cell  = roundedBox(klein, u_cellSize, 0.0);
    float cover = clamp(0.5 - cell / max(length(vec2(dFdx(cell), dFdy(cell))), 1e-7), 0.0, 1.0);

    fragColor = vec4(mix(u_bgColor.rgb, mix(color, u_borderColor.rgb, border), alpha) * cover, cover);
}
)GLSL";

    // The infinitely many empty tiles behind the workspaces
    inline constexpr const char* FRAGMENT_BACKGROUND = R"GLSL(
uniform vec2  u_stepX;   // cosh, sinh of the width of a tile
uniform vec2  u_stepY;   // and of the height
uniform float u_opacity;
uniform vec4  u_outlineColor;   // not premultiplied
uniform float u_outlineSize;    // in pixels

void main() {
    vec2  disk = diskPosition();
    float r    = length(disk);

    if (r >= 1.0) {
        fragColor = u_bgColor;
        return;
    }

    vec3 view = unproject(disk);

    // Walk over to the tile this pixel is on: as long as we're not on the center tile, move the whole plane by one tile.
    // right and down are the first two columns of the matrix that got us there.
    vec3 p     = u_fromView * view;
    vec3 right = u_fromView[0];
    vec3 down  = u_fromView[1];
    for (int i = 0; i < 48; ++i) {
        if (abs(p.x) > u_cellSize.x * p.z) {
            float s = p.x > 0.0 ? -u_stepX.y : u_stepX.y;
            mat2  m = mat2(u_stepX.x, s, s, u_stepX.x);
            p.xz     = m * p.xz;
            right.xz = m * right.xz;
            down.xz  = m * down.xz;
        } else if (abs(p.y) > u_cellSize.y * p.z) {
            float s = p.y > 0.0 ? -u_stepY.y : u_stepY.y;
            mat2  m = mat2(u_stepY.x, s, s, u_stepY.x);
            p.yz     = m * p.yz;
            right.yz = m * right.yz;
            down.yz  = m * down.yz;
        } else
            break;
    }

    vec2 klein = p.xy / p.z;
    // Depending on the way we took, we may see it upside down. See upright() in Hyperbolic.hpp.
    if (right.x + down.y - 0.01 * (right.y - down.x) < 0.0)
        klein = -klein;

    // The size of a pixel on the tile. Analytic, as derivatives are garbage where one tile ends and the next one starts.
    // z + lambda is by how much the projection shrinks things at this point.
    float k2    = min(dot(klein, klein), 0.99);
    float pixel = (view.z + u_lambda) / u_radius * (1.0 - k2);
    float lod   = log2(pixel / sqrt(1.0 - k2) * float(textureSize(u_texture, 0).x) / (2.0 * u_tileSize.x)) - 0.5;
    vec3  color = textureLod(u_texture, klein / u_tileSize * 0.5 + 0.5, max(lod, 0.0)).rgb;

    float dist   = roundedBox(klein, u_tileSize, u_rounding) / pixel;
    float inside = clamp(0.5 - dist, 0.0, 1.0);
    float small  = smoothstep(0.1, 0.6, pixel / u_tileSize.y);
    color        = mix(u_bgColor.rgb, color, u_opacity);
    // Makes the tiles visible, even if the wallpaper looks like the background
    color        = mix(color, u_outlineColor.rgb, clamp(0.5 + dist + u_outlineSize, 0.0, 1.0) * u_outlineColor.a * (1.0 - small));
    // Too small to see the gaps: use the average, instead of flickering
    vec2  filled = u_tileSize / u_cellSize;
    inside       = mix(inside, filled.x * filled.y, small);
    // and the edge of the disk itself
    float rim    = clamp((1.0 - r) * u_radius, 0.0, 1.0);

    fragColor = vec4(mix(u_bgColor.rgb, color, inside * rim), 1.0);
}
)GLSL";
}
