#include "renderer.hpp"

#include "atmosphere.hpp"
#include "gl_calls.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace sphorex::viewer {

namespace {

// Minimal GLSL 330 program: one colour per cell, Lambert lighting and a tiny
// depth bias that pushes faces back so the edge lines drawn on top of them do
// not z-fight. Three lights:
//  * headlight (lightMode 0): two-sided, from the camera, for inspecting cells;
//  * star (lightMode 1): a distant light along sunDir. Day and night follow the
//    position on the sphere (a soft terminator stands in for the star's disc),
//    and within the day side each face is shaded by its own normal and, from
//    the surface camera, by what rises between it and the star (cast_shadows());
//  * daily mean (lightMode 2): the star's irradiance averaged over one turn of
//    the planet, which depends only on the latitude and on the star's
//    declination (sunDir.z) and distance (fluxScale). Faces are shaded a little
//    by their tilt from the vertical so the relief stays readable.
// The colours are texels of a texture, one per cell, so that recolouring the
// planet sends one colour per cell; each vertex has its cell's index.
constexpr const char* kVertexShader = R"(#version 330
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec4 vertexNormal;
layout(location = 2) in float vertexCell;
uniform mat4 mvp;
uniform sampler2D cellColors;
out vec3 fragPosition;
out vec3 fragNormal;
out vec4 fragColor;
void main() {
    fragPosition = vertexPosition;
    fragNormal = vertexNormal.xyz;
    int cell = int(vertexCell);
    int width = textureSize(cellColors, 0).x;
    fragColor = texelFetch(cellColors, ivec2(cell % width, cell / width), 0);
    gl_Position = mvp * vec4(vertexPosition, 1.0);
    gl_Position.z += 2.0e-4 * gl_Position.w;
}
)";

// The lights and the air, for all the programs: light(position, normal, lit) is what a face
// there gets, where `lit` is the share of the star that nothing hides from it;
// sky(dir), the colour of the sky towards there; and through_air(color,
// position), what is left of a colour seen from afar (as Atmosphere::depth()).
// The air takes the light of the faces and gives that of the sky behind them
// instead, the blue first, so that what is far fades into it.
constexpr const char* kLightCode = R"(
uniform vec3 viewPos;
uniform vec3 sunDir;
uniform int lightMode;
uniform float fluxScale;
const float PI = 3.14159265358979;
const vec3 NIGHT = vec3(0.13, 0.14, 0.20);
const vec3 STARLIGHT = vec3(1.0, 0.97, 0.90);
uniform float air;  // from 0 = none to 1
uniform vec3 skyZenith;
uniform vec3 skyHorizon;
uniform vec3 skyGlow;
uniform float skylightStrength;
uniform float horizonDip;  // see Atmosphere::horizon_dip()
uniform vec3 airShell;  // floor, thickness, extinction: see Atmosphere
const vec3 AIR_COLORS = vec3(0.75, 0.95, 1.30);  // extinction of each over the mean
uniform vec4 moonBall;   // centre and radius of the moon (radius 0 = none)
uniform float starAngle; // angular radius of the star's disc
// As sphorex::star::disc_seen(): the share of a disc of angular radius
// `light` that a disc of radius `blocker`, `d` from its centre, leaves seen.
float disc_seen(float light, float blocker, float d) {
    if (blocker <= 0.0 || d >= light + blocker) return 1.0;
    if (d <= blocker - light) return 0.0;
    float a2 = light * light, b2 = blocker * blocker;
    if (d <= light - blocker) return 1.0 - b2 / a2;
    float ca = clamp((d * d + a2 - b2) / (2.0 * d * light), -1.0, 1.0);
    float cb = clamp((d * d + b2 - a2) / (2.0 * d * blocker), -1.0, 1.0);
    float k = (-d + light + blocker) * (d + light - blocker) * (d - light + blocker) * (d + light + blocker);
    float covered = a2 * acos(ca) + b2 * acos(cb) - 0.5 * sqrt(max(k, 0.0));
    return clamp(1.0 - covered / (PI * a2), 0.0, 1.0);
}
float angle_between(vec3 a, vec3 b) { return atan(length(cross(a, b)), dot(a, b)); }
// Share of the star that the moon leaves seen from a point: its shadow.
float past_moon(vec3 position) {
    if (moonBall.w <= 0.0) return 1.0;
    vec3 to_moon = moonBall.xyz - position;
    vec3 l = normalize(sunDir);
    if (dot(to_moon, l) <= 0.0) return 1.0;
    float far = length(to_moon);
    return disc_seen(starAngle, asin(min(moonBall.w / far, 1.0)), angle_between(to_moon / far, l));
}
vec3 sky(vec3 dir) {
    float height = max(dot(dir, normalize(viewPos)) + horizonDip, 0.0);
    float towards = 0.5 + 0.5 * dot(dir, normalize(sunDir));
    return mix(skyZenith, skyHorizon, exp(-4.5 * height)) + skyGlow * exp(-5.0 * height) * pow(towards, 6.0);
}
vec3 through_air(vec3 color, vec3 position) {
    if (air <= 0.0) return color;
    vec3 way = position - viewPos;
    float far = length(way);
    float h0 = (length(viewPos) - airShell.x) / airShell.y, h1 = (length(position) - airShell.x) / airShell.y;
    float rise = h1 - h0;
    float density = abs(rise) < 1.0e-3 ? exp(-h0) : (exp(-h0) - exp(-h1)) / rise;
    return mix(sky(way / max(far, 1.0e-9)), color, exp(-air * airShell.z * density * far * AIR_COLORS));
}
vec3 light(vec3 position, vec3 n, float lit) {
    if (lightMode == 2) {
        vec3 up = normalize(position);
        float sin_phi = up.z;
        float cos_phi = sqrt(max(0.0, 1.0 - sin_phi * sin_phi));
        float sin_d = clamp(normalize(sunDir).z, -1.0, 1.0);
        float cos_d = sqrt(max(0.0, 1.0 - sin_d * sin_d));
        // Half-length of the day h0, with cos h0 = -tan(phi) tan(delta).
        float x = -sin_phi * sin_d;
        float y = cos_phi * cos_d;
        float h0 = x <= -y ? PI : (x >= y ? 0.0 : acos(clamp(x / y, -1.0, 1.0)));
        // Relative to the equator at an equinox at the mean distance (= 1).
        float q = max(0.0, fluxScale * (h0 * sin_phi * sin_d + y * sin(h0)));
        float relief = 0.8 + 0.2 * max(dot(n, up), 0.0);
        return NIGHT + STARLIGHT * (0.9 * q) * relief;  // linear: seasons stay visible
    }
    if (lightMode == 1) {
        vec3 l = normalize(sunDir);
        float day = smoothstep(-0.04, 0.04, dot(normalize(position), l));
        float diffuse = max(dot(n, l), 0.0);
        // What the star does not reach gets the light of the sky: from orbit a
        // constant; through the air, its colour, more the more of it the face looks at.
        vec3 skylight = 0.15 * skylightStrength * (skyZenith + skyHorizon) * (0.7 + 0.3 * dot(n, normalize(position)));
        day *= past_moon(position);  // in the moon's shadow, an eclipse
        return NIGHT + mix(STARLIGHT * 0.12 * day, skylight, air) + STARLIGHT * (0.88 * diffuse * lit * day);
    }
    return vec3(0.28 + 0.72 * abs(dot(n, normalize(viewPos - position))));
}
)";

constexpr const char* kFragmentShader = R"(
in vec3 fragPosition;
in vec3 fragNormal;
in vec4 fragColor;
out vec4 finalColor;
uniform float shadows;  // from 0 = none to 1
uniform sampler2DShadow shadowMap;  // a box beside the other
uniform sampler2D cloudMap;         // what the clouds let through, the same
uniform mat4 shadowClips[SHADOW_BOXES];
uniform float shadowTexels[SHADOW_BOXES];

// Share of the star seen from a point, by the finest box that it is in.
float star_seen(vec3 position, vec3 n) {
    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
    vec2 cloud_texel = 1.0 / vec2(textureSize(cloudMap, 0));
    float margin = 1.0 - 8.0 * texel.y;
    for (int i = 0; i < SHADOW_BOXES; ++i) {
        // From a little over the face, so that it casts none on itself.
        vec3 at = (shadowClips[i] * vec4(position + 2.5 * shadowTexels[i] * n, 1.0)).xyz;
        // Past its far side it lacks some of what casts on the point.
        if (max(abs(at.x), abs(at.y)) > margin || at.z > 1.0) continue;
        at = 0.5 * at + 0.5;
        at.x = (at.x + float(i)) / float(SHADOW_BOXES);
        float seen = 0.0;
        for (int x = -1; x <= 1; ++x) {
            for (int y = -1; y <= 1; ++y) {
                vec2 around = vec2(x, y);
                seen += textureLod(shadowMap, vec3(at.xy + around * texel, at.z), 0.0) *
                        textureLod(cloudMap, at.xy + around * cloud_texel, 0.0).r;
            }
        }
        return seen / 9.0;
    }
    return 1.0;
}

void main() {
    vec3 n = normalize(fragNormal);
    float lit = shadows > 0.0 && lightMode == 1 && dot(n, sunDir) > 0.0 ? mix(1.0, star_seen(fragPosition, n), shadows) : 1.0;
    finalColor = vec4(through_air(fragColor.rgb * light(fragPosition, n, lit), fragPosition), fragColor.a);
}
)";

// From the star only the depths count. With kEdgeVertexShader.
constexpr const char* kShadowFragmentShader = R"(#version 330
void main() {}
)";

/// Where the shader of the faces looks for the shadows: the colours are in the first.
constexpr int kShadowSlot = 1;
constexpr int kCloudShadowSlot = 2;
constexpr int kStarSlot = 3;

// The clouds and the rain: each instance is a CloudFace, whose geometry comes
// from the corners of its column's triangle (three texels per column) and the
// radii of the shells. Tessellated as the planet's cells (sphorex/mesh_builder)
// to follow its curve, and wound counter-clockwise seen from outside the cell
// (see cloud_indices()). Many layers of them cover each pixel, so the light is
// worked out per vertex.
constexpr const char* kCloudVertexShader = R"(
layout(location = 0) in float faceColumn;
layout(location = 1) in vec4 faceColor;
layout(location = 2) in vec4 faceShells;  // side, first, end, streaks
layout(location = 3) in vec4 faceBefore;  // the colour it fades from
uniform mat4 mvp;
uniform sampler2D corners;
uniform float radii[MAX_BOUNDARIES];
uniform int segments;  // per edge
uniform int part;      // CloudPart
uniform float fade;    // from 0 = before to 1
uniform float density; // of the faces: 1 = with the opacity of their colours
uniform float leastOpacity;  // the faces under it are left out
uniform float colorShare;    // of the faces' colour (the rain's is left out on the surface)
out vec4 fragColor;
// The streaks of the rain and the snow on its walls (see kCloudFragmentShader).
out vec3 fragPosition;
out vec2 streakPlace;     // in tiles of the texture, across and down
out float streakOpacity;  // 0 = none
out float streakTile;     // height of a tile
out vec3 streakLight;
flat out int streakKind;  // 0 = none, 1 = rain, 2 = snow

vec3 corner(int i) {
    int column = int(faceColumn);
    int columns = textureSize(corners, 0).x / 3;
    return texelFetch(corners, ivec2(3 * (column % columns) + i, column / columns), 0).xyz;
}

void main() {
    ivec3 face = ivec3(faceShells.xyz);
    vec3 position, normal;
    int streaks = int(faceShells.w);
    streakKind = 0;
    streakOpacity = 0.0;
    streakPlace = vec2(0.0);
    streakTile = 1.0;
    if (part == 0) {  // a wall
        vec3 p = corner((face.x + 1) % 3), q = corner((face.x + 2) % 3);
        int s = gl_VertexID / 2;
        float radius = radii[gl_VertexID % 2 == 1 ? face.z : face.y];
        position = normalize(float(segments - s) * p + float(s) * q) * radius;
        normal = normalize(cross(q, p));
        if (streaks > 0) {
            streakKind = streaks >= 128 ? 2 : 1;
            streakOpacity = float(streaks % 128) / 127.0;
            // Tiles of STREAK_TILE_SHELLS of the lowest cell, as wide as half that.
            streakTile = STREAK_TILE_SHELLS * (radii[face.y + 1] - radii[face.y]);
            float along = acos(clamp(dot(normalize(p), normalize(q)), -1.0, 1.0)) * radius * float(s) / float(segments);
            streakPlace = vec2(along / (0.5 * streakTile), -radius / streakTile);
        }
    } else {  // the top or the bottom
        ivec2 at = ivec2(gl_VertexID / (segments + 1), gl_VertexID % (segments + 1));
        vec3 dir = normalize(float(segments - at.x - at.y) * corner(0) + float(at.x) * corner(1) +
                             float(at.y) * corner(2));
        float radius = radii[part == 1 ? face.z : face.y];
        normal = part == 1 ? dir : -dir;
        position = dir * radius;
    }
    // What goes through fades by a constant factor, not the alpha: where one
    // face gives way to another, at another height, both together are then as
    // opaque as a single one that stays.
    float before = max(1.0 - faceBefore.a, 1.0e-3), now = max(1.0 - faceColor.a, 1.0e-3);
    vec3 lit = light(position, normal, 1.0);
    vec3 color = mix(faceBefore.rgb, faceColor.rgb, fade) * lit;
    fragColor = vec4(through_air(color, position),
                     colorShare * (1.0 - pow(pow(before, 1.0 - fade) * pow(now, fade), density)));
    fragPosition = position;
    // The drops are lit from above, whichever way the wall faces.
    streakLight = streaks > 0 ? light(position, normalize(position), 1.0) : lit;
    // They come and go with the face: one that is there has some colour.
    streakOpacity *= mix(faceBefore.a > 0.0 ? 1.0 : 0.0, faceColor.a > 0.0 ? 1.0 : 0.0, fade);
    gl_Position = fragColor.a < leastOpacity ? vec4(2.0, 2.0, 2.0, 1.0) : mvp * vec4(position, 1.0);
    gl_Position.z += 2.0e-4 * gl_Position.w;
}
)";

// The streaks: an animated texture of rain or snow (frames one under the
// other), over the colour of the face, on both sides of the rain's walls; the
// faces themselves only from the front. Those of faces too far to be told
// apart go away.
constexpr const char* kCloudFragmentShader = R"(
in vec4 fragColor;
in vec3 fragPosition;
in vec2 streakPlace;
in float streakOpacity;
in float streakTile;
in vec3 streakLight;
flat in int streakKind;
uniform sampler2D rainMap;
uniform sampler2D snowMap;
uniform int rainFrames;
uniform int snowFrames;
uniform float streakTime;  // seconds
uniform float streakShare; // of the streaks: none from orbit, all on the surface
out vec4 finalColor;
void main() {
    if (streakKind == 0) {
        finalColor = fragColor;
        return;
    }
    vec4 face = gl_FrontFacing ? fragColor : vec4(fragColor.rgb, 0.0);
    float near = smoothstep(STREAK_LEAST_SIZE, 2.0 * STREAK_LEAST_SIZE, streakTile / distance(viewPos, fragPosition));
    int frames = streakKind == 1 ? rainFrames : snowFrames;
    float opacity = streakOpacity * near * streakShare;
    if (opacity <= 0.0 || frames <= 0) {
        finalColor = face;
        return;
    }
    int frame = int(streakTime * STREAK_FPS) % frames;
    vec2 at = vec2(streakPlace.x, (float(frame) + fract(streakPlace.y)) / float(frames));
    // The steps of fract() and of the frames are not edges of the picture.
    vec2 scale = vec2(1.0, 1.0 / float(frames));
    vec2 dx = dFdx(streakPlace) * scale, dy = dFdy(streakPlace) * scale;
    vec4 drop = streakKind == 1 ? textureGrad(rainMap, at, dx, dy) : textureGrad(snowMap, at, dx, dy);
    float a = drop.a * opacity;
    vec3 color = through_air(drop.rgb * streakLight, fragPosition);
    float alpha = a + face.a * (1.0 - a);
    finalColor = vec4((color * a + face.rgb * face.a * (1.0 - a)) / max(alpha, 1.0e-4), alpha);
}
)";

// The puffs of the clouds around a camera on the surface: each instance is a
// CloudPuff, drawn as a square that faces the eye, in which a ball is lit by
// the star from its side and fades to its rim. Seen from the side it is as
// high as its half height; from below, as round as it is wide.
constexpr const char* kPuffVertexShader = R"(
layout(location = 0) in vec4 puffBall;    // centre, radius
layout(location = 1) in float puffHalf;   // half height
layout(location = 2) in vec4 puffColor;
uniform mat4 mvp;
uniform float fade;  // from 0 = none to 1
out vec4 fragColor;
out vec2 fragAt;     // in the square, from -1 to 1
out vec3 fragRight;
out vec3 fragUp;
out vec3 fragToward;  // from the ball to the eye
out vec3 fragCenter;
void main() {
    vec2 corners[4] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    int index[6] = int[](0, 1, 2, 0, 2, 3);
    vec2 at = corners[index[gl_VertexID]];
    vec3 center = puffBall.xyz;
    vec3 toward = normalize(viewPos - center);
    vec3 local_up = normalize(center);
    vec3 right = cross(local_up, toward);
    right = length(right) < 1.0e-4 ? normalize(cross(vec3(0.0, 0.0, 1.0), toward)) : normalize(right);
    vec3 up = cross(toward, right);
    // How much of its height shows: all from the side, its width from below.
    float upright = abs(dot(toward, local_up));
    float high = mix(puffHalf, puffBall.w, upright);
    vec3 position = center + right * (at.x * puffBall.w) + up * (at.y * high);
    fragAt = at;
    fragRight = right;
    fragUp = up;
    fragToward = toward;
    fragCenter = center;
    fragColor = vec4(puffColor.rgb, puffColor.a * fade);
    gl_Position = mvp * vec4(position, 1.0);
}
)";

constexpr const char* kPuffFragmentShader = R"(
in vec4 fragColor;
in vec2 fragAt;
in vec3 fragRight;
in vec3 fragUp;
in vec3 fragToward;
in vec3 fragCenter;
out vec4 finalColor;
// A little noise, so that the rims are not circles.
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
void main() {
    float d2 = dot(fragAt, fragAt);
    float wobble = 0.15 * (hash(floor(fragCenter.xy * 4.0e4)) - 0.5) * sin(6.0 * atan(fragAt.y, fragAt.x) + 13.0 * hash(fragCenter.yz));
    float rim = 1.0 + wobble;
    if (d2 >= rim * rim) discard;
    float r2 = d2 / (rim * rim);
    vec3 n = normalize(fragAt.x * fragRight + fragAt.y * fragUp + sqrt(max(1.0 - r2, 0.0)) * fragToward);
    // A cloud scatters the light of its sunlit top through itself: its shaded
    // side is grey, not dark.
    vec3 lit = mix(light(fragCenter, n, 1.0), light(fragCenter, normalize(fragCenter), 1.0), 0.6);
    // Thick at the middle, nothing at the rim.
    float opacity = fragColor.a * pow(1.0 - r2, 1.5);
    finalColor = vec4(through_air(fragColor.rgb * lit, fragCenter), opacity);
}
)";

/// What draw_cloud_faces() draws at once, as the shader knows it.
enum CloudPart { kCloudWalls = 0, kCloudTops = 1, kCloudBottoms = 2 };

/// The streaks of the rain and the snow on its walls: a tile of their
/// texture is this many cells high (of the lowest one), and half as wide.
constexpr double kStreakTileShells = 2.0;
/// Frames per second of their animation (those of the GIFs).
constexpr double kStreakFps = 25.0;
/// Those of tiles that look lower than this (rad) are not drawn.
constexpr double kStreakLeastSize = 0.004;
constexpr int kRainSlot = 4;
constexpr int kSnowSlot = 5;

/// Clouds seen denser than their colours hide what is behind their faces from
/// this opacity on.
constexpr float kHidingOpacity = 0.6f;

/// The triangles of a wall, then those of a top and then those of a bottom,
/// with k segments per edge. Vertices of a wall: 2s + (0 inner, 1 outer), s
/// along it. Of a cap: (k + 1)i + j, towards the corners b and c.
std::vector<std::uint16_t> cloud_indices(int k) {
    std::vector<std::uint16_t> indices;
    auto triangle = [&](int a, int b, int c) {
        for (const int v : {a, b, c}) indices.push_back(static_cast<std::uint16_t>(v));
    };
    for (int s = 0; s < k; ++s) {
        triangle(2 * s, 2 * s + 2, 2 * s + 3);
        triangle(2 * s, 2 * s + 3, 2 * s + 1);
    }
    for (const bool top : {true, false}) {
        auto cap = [&](int a, int b, int c) { top ? triangle(a, b, c) : triangle(a, c, b); };
        for (int i = 0; i < k; ++i) {
            for (int j = 0; i + j < k; ++j) {
                const int v = (k + 1) * i + j, next = v + k + 1;
                cap(v, next, v + 1);
                if (i + j + 1 < k) cap(next, next + 1, v + 1);
            }
        }
    }
    return indices;
}

constexpr const char* kEdgeVertexShader = R"(#version 330
in vec3 vertexPosition;
uniform mat4 mvp;
out vec3 fragPosition;
void main() {
    fragPosition = vertexPosition;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

constexpr const char* kEdgeFragmentShader = R"(
in vec3 fragPosition;
uniform vec4 edgeColor;
out vec4 finalColor;
void main() { finalColor = vec4(through_air(edgeColor.rgb, fragPosition), edgeColor.a); }
)";

// The sky: one triangle over the whole window.
constexpr const char* kSkyVertexShader = R"(#version 330
uniform vec3 ahead;
uniform vec3 right;  // as long as from the middle of the window to its side, at a distance of 1
uniform vec3 above;  // the same, to its top
out vec3 fragDirection;
void main() {
    vec2 at = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    fragDirection = ahead + at.x * right + at.y * above;
    gl_Position = vec4(at, 0.0, 1.0);
}
)";

// The far stars: an equirectangular map of the sky, read once per pixel.
constexpr const char* kSkyFragmentShader = R"(
in vec3 fragDirection;
uniform sampler2D starMap;
uniform float stars;      // brightness, 0 = none
uniform vec3 starAxes[3];  // the scene's axes among the stars
out vec4 finalColor;
const float TAU = 6.28318530718;
vec3 starlight(vec3 dir) {
    vec3 d = dir.x * starAxes[0] + dir.y * starAxes[1] + dir.z * starAxes[2];
    float u = 0.5 - atan(d.y, d.x) / TAU;  // the map's right ascension grows to the left
    float v = 0.5 - asin(clamp(d.z, -1.0, 1.0)) / (0.5 * TAU);
    // Across the seam u jumps by 1: of two readings of it, the one that does
    // not jump here sets the detail, else a line of the blurriest one shows.
    float u2 = fract(u + 0.5) - 0.5;
    if (fwidth(u2) < fwidth(u) - 1.0e-6) u = u2;
    return texture(starMap, vec2(u, v)).rgb;
}
void main() {
    vec3 dir = normalize(fragDirection);
    vec3 color = vec3(0.0);
    if (air > 0.0) color = air * sky(dir);
    // The sky's light hides them: by day none, at dusk the brightest.
    if (stars > 0.0) color += stars * starlight(dir) * exp(-30.0 * dot(color, vec3(0.30, 0.59, 0.11)));
    // A little noise, less than a step of the colours: else the dark sky would show bands.
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
    finalColor = vec4(color + noise / 255.0, stars > 0.0 ? 1.0 : air);
}
)";

// The moon: over the whole window, as the sky, it finds where the ray of each
// pixel meets the ball of the moon and lights that point from where the star
// really is, so that its phases, its size and its place in the sky are the
// true ones from wherever the camera is. Its depth is that of the point, so
// what is nearer hides it. Lit as the Moon's dust is (Lommel-Seeliger:
// μ₀ / (μ₀ + μ), which leaves the full moon as bright at its edge as at its
// centre); by the planet's own light where the star does not reach (planet
// shine); dimmed by the planet's shadow, but for the red light that the
// planet's air bends into it. Its markings are fixed to it, so one face
// looks at the planet, rocking as it librates.
constexpr const char* kMoonFragmentShader = R"(
in vec3 fragDirection;
uniform mat4 mvp;
uniform vec3 moonAxes[3];
uniform float moonAlbedo;
uniform float planetRadius;
out vec4 finalColor;
const float PLANET_ALBEDO = 0.3;
const vec3 BENT_LIGHT = vec3(0.012, 0.0035, 0.001);  // of the starlight, red: the planet's sunsets
float hash(vec3 p) {
    p = fract(p * 0.3183099 + 0.1);
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float value_noise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y),
               f.z);
}
// Darker plains (maria) among brighter highlands, around the mean albedo.
float markings(vec3 n) {
    float f = 0.55 * value_noise(2.2 * n + 3.1) + 0.3 * value_noise(5.3 * n) + 0.15 * value_noise(13.0 * n);
    return mix(0.62, 1.18, smoothstep(0.38, 0.62, f));
}
// What a point of the dust sends towards v, lit from l, as a share of what a white Lambert disc would.
float dust(vec3 n, vec3 l, vec3 v) {
    float mu0 = dot(n, l), mu = max(dot(n, v), 0.0);
    return mu0 > 0.0 ? 2.0 * mu0 / (mu0 + mu + 1.0e-6) : 0.0;
}
void main() {
    vec3 dir = normalize(fragDirection);
    vec3 to_centre = moonBall.xyz - viewPos;
    float far = length(to_centre);
    // How far the pixel is from the edge of the disc, for a smooth one.
    float off = angle_between(dir, to_centre / far) - asin(min(moonBall.w / far, 1.0));
    float coverage = clamp(0.5 - off / max(fwidth(off), 1.0e-7), 0.0, 1.0);
    if (coverage <= 0.0) discard;
    float along = dot(to_centre, dir);
    float t = along - sqrt(max(moonBall.w * moonBall.w - (far * far - along * along), 0.0));
    if (t <= 0.0) discard;
    vec3 p = viewPos + t * dir;
    vec3 n = normalize(p - moonBall.xyz);
    vec3 l = normalize(sunDir);
    float albedo = moonAlbedo * markings(vec3(dot(n, moonAxes[0]), dot(n, moonAxes[1]), dot(n, moonAxes[2])));
    float d = length(p);
    vec3 to_planet = -p / d;
    float lit = disc_seen(starAngle, asin(min(planetRadius / d, 1.0)), angle_between(to_planet, l));
    // The planet's light: its lit share seen from here, as a Lambert ball's.
    float phase_angle = angle_between(l, -to_planet);
    float planet_phase = (sin(phase_angle) + (PI - phase_angle) * cos(phase_angle)) / PI;
    float shine = (2.0 / 3.0) * PLANET_ALBEDO * planet_phase * (planetRadius / d) * (planetRadius / d);
    float from_star = dust(n, l, -dir);
    vec3 light = STARLIGHT * (from_star * lit + dust(n, to_planet, -dir) * shine) + BENT_LIGHT * from_star * (1.0 - lit);
    // Radiance to the screen's colours, as the planet's are.
    vec3 color = pow(albedo * light, vec3(1.0 / 2.2));
    if (air > 0.0) color += air * sky(dir);
    vec4 clip = mvp * vec4(p, 1.0);
    gl_FragDepth = min(0.5 + 0.5 * clip.z / clip.w, 0.9999995);  // past the far plane: just before it
    finalColor = vec4(color, coverage);
}
)";

/// Vertex of the cells' triangles, as kVertexShader takes it.
struct FaceVertex {
    float x, y, z;
    std::uint32_t normal;  ///< 10 bits per coordinate (GL_INT_2_10_10_10_REV)
    float cell;            ///< index of its cell (a float, as raylib's attributes)
};
static_assert(sizeof(FaceVertex) == 20);
constexpr int kPackedNormal = 0x8D9F;  // GL_INT_2_10_10_10_REV, which rlgl does not name

std::uint32_t pack_normal(const float* n) {
    std::uint32_t packed = 0;
    for (int k = 0; k < 3; ++k) {
        const auto x = static_cast<std::int32_t>(std::lround(std::clamp(n[k], -1.0f, 1.0f) * 511.0f));
        packed |= (static_cast<std::uint32_t>(x) & 0x3FFu) << (10 * k);
    }
    return packed;
}

/// The triangles are culled in this many blocks, of at least so many each.
constexpr std::size_t kFaceBlocks = 1536;
constexpr std::size_t kMinBlockTriangles = 64;

Matrix world_to_clip() { return MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()); }

/// From a matrix by columns, as raylib names its elements.
Matrix to_matrix(const std::array<float, 16>& m) {
    return {m[0], m[4], m[8], m[12], m[1], m[5], m[9], m[13], m[2], m[6], m[10], m[14], m[3], m[7], m[11], m[15]};
}

/// Makes a texture the one that the shaders' only sampler reads.
void use_texture(unsigned int texture) {
    rlActiveTextureSlot(0);  // where a sampler that is not set looks
    rlEnableTexture(texture);
}

/// Calls draw(first, count) for the ranges of the blocks in sight, joining
/// those that follow each other.
template <class Blocks, class GetRange, class Draw>
void draw_in_sight(const Blocks& blocks, const std::vector<bool>& in_sight, GetRange&& range, Draw&& draw) {
    int first = 0, count = 0;
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        if (!in_sight[i]) continue;
        const auto [block_first, block_count] = range(blocks[i]);
        if (count > 0 && block_first != first + count) {
            draw(first, count);
            count = 0;
        }
        if (count == 0) first = block_first;
        count += block_count;
    }
    if (count > 0) draw(first, count);
}

template <class Blocks>
std::vector<bool> blocks_in_sight(const Blocks& blocks, const View& view) {
    std::vector<bool> in_sight(blocks.size());
    for (std::size_t i = 0; i < blocks.size(); ++i) in_sight[i] = view.sees(blocks[i].patch);
    return in_sight;
}

template <class Blocks>
std::vector<bool> blocks_casting(const Blocks& blocks, const ShadowBox& box) {
    std::vector<bool> casting(blocks.size());
    for (std::size_t i = 0; i < blocks.size(); ++i) casting[i] = box.casts(blocks[i].patch);
    return casting;
}

/// Cells per row of the texture of their colours, and columns per row of the
/// texture of their corners: within the size every GPU allows.
constexpr int kCellsPerRow = 2048;
constexpr int kColumnsPerRow = 1024;
static_assert(kMaxVisibleCells < (1u << 24));  // an index is exact as a float

int rows(std::size_t count, int per_row) {
    const auto width = static_cast<std::size_t>(per_row);
    return std::max(1, static_cast<int>((count + width - 1) / width));
}

/// Sets the first texels of an RGBA8 texture kCellsPerRow wide.
void update_texels(unsigned int texture, const std::vector<Rgba>& colors) {
    const int full = static_cast<int>(colors.size() / kCellsPerRow);
    const int rest = static_cast<int>(colors.size() % kCellsPerRow);
    constexpr int format = RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    if (full > 0) rlUpdateTexture(texture, 0, 0, kCellsPerRow, full, format, colors.data());
    if (rest > 0) {
        const Rgba* last_row = &colors[colors.size() - static_cast<std::size_t>(rest)];
        rlUpdateTexture(texture, 0, full, rest, 1, format, last_row);
    }
}

}  // namespace

void SceneRenderer::LitShader::load(const char* vertex_code, const char* fragment_code) {
    shader = LoadShaderFromMemory(vertex_code, fragment_code);
    view_pos_loc = GetShaderLocation(shader, "viewPos");
    sun_dir_loc = GetShaderLocation(shader, "sunDir");
    light_mode_loc = GetShaderLocation(shader, "lightMode");
    flux_scale_loc = GetShaderLocation(shader, "fluxScale");
    air_loc = GetShaderLocation(shader, "air");
    sky_zenith_loc = GetShaderLocation(shader, "skyZenith");
    sky_horizon_loc = GetShaderLocation(shader, "skyHorizon");
    sky_glow_loc = GetShaderLocation(shader, "skyGlow");
    horizon_dip_loc = GetShaderLocation(shader, "horizonDip");
    skylight_loc = GetShaderLocation(shader, "skylightStrength");
    air_shell_loc = GetShaderLocation(shader, "airShell");
    moon_ball_loc = GetShaderLocation(shader, "moonBall");
    star_angle_loc = GetShaderLocation(shader, "starAngle");
}

namespace {

/// The colours of the sky over an eye at `eye` (scene frame), as the shaders draw it.
SkyColors sky_over(const Vec3& eye, const Lighting& lighting, const Atmosphere& atmosphere) {
    const Vec3 up = eye.normalized();
    SkyColors sky = lighting.mode == Lighting::Mode::DailyMean
                        ? daily_mean_sky_colors(up.z, lighting.star_direction.z, lighting.flux_scale)
                        : sky_colors(dot(up, lighting.star_direction) + atmosphere.horizon_dip(eye.length()),
                                     lighting.air_look);
    if (lighting.mode == Lighting::Mode::Star) {  // in the moon's shadow the sky darkens too
        sky.zenith = sky.zenith * lighting.starlight;
        sky.horizon = sky.horizon * lighting.starlight;
        sky.glow = sky.glow * lighting.starlight;
    }
    return sky;
}

}  // namespace

void SceneRenderer::LitShader::set(const Camera3D& camera, const Lighting& lighting, const Atmosphere& atmosphere) const {
    const float view_pos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader, view_pos_loc, view_pos, SHADER_UNIFORM_VEC3);
    const int mode = static_cast<int>(lighting.mode);
    SetShaderValue(shader, light_mode_loc, &mode, SHADER_UNIFORM_INT);
    const float sun[3] = {static_cast<float>(lighting.star_direction.x), static_cast<float>(lighting.star_direction.y),
                          static_cast<float>(lighting.star_direction.z)};
    SetShaderValue(shader, sun_dir_loc, sun, SHADER_UNIFORM_VEC3);
    const float flux_scale = static_cast<float>(lighting.flux_scale);
    SetShaderValue(shader, flux_scale_loc, &flux_scale, SHADER_UNIFORM_FLOAT);
    const Lighting::MoonLook& moon = lighting.moon;
    const bool moon_shown = lighting.mode == Lighting::Mode::Star && moon.radius > 0.0;
    const float ball[4] = {static_cast<float>(moon.centre.x), static_cast<float>(moon.centre.y),
                           static_cast<float>(moon.centre.z), moon_shown ? static_cast<float>(moon.radius) : 0.0f};
    SetShaderValue(shader, moon_ball_loc, ball, SHADER_UNIFORM_VEC4);
    const float star_angle = static_cast<float>(lighting.star_angle);
    SetShaderValue(shader, star_angle_loc, &star_angle, SHADER_UNIFORM_FLOAT);

    const float air = static_cast<float>(lighting.air);
    SetShaderValue(shader, air_loc, &air, SHADER_UNIFORM_FLOAT);
    if (lighting.air <= 0.0) return;
    auto set_vec3 = [&](int location, const Vec3& v) {
        const float values[3] = {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
        SetShaderValue(shader, location, values, SHADER_UNIFORM_VEC3);
    };
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    const float horizon_dip = static_cast<float>(atmosphere.horizon_dip(eye.length()));
    SetShaderValue(shader, horizon_dip_loc, &horizon_dip, SHADER_UNIFORM_FLOAT);
    const float skylight = static_cast<float>(lighting.air_look.skylight);
    SetShaderValue(shader, skylight_loc, &skylight, SHADER_UNIFORM_FLOAT);
    const SkyColors sky = sky_over(eye, lighting, atmosphere);
    set_vec3(sky_zenith_loc, sky.zenith);
    set_vec3(sky_horizon_loc, sky.horizon);
    set_vec3(sky_glow_loc, sky.glow);
    set_vec3(air_shell_loc, {atmosphere.floor, atmosphere.thickness, atmosphere.extinction});
}

void SceneRenderer::Buffer::release() {
    if (array != 0) rlUnloadVertexArray(array);
    if (buffer != 0) rlUnloadVertexBuffer(buffer);
    array = buffer = 0;
}

SceneRenderer::SceneRenderer() {
    const std::string lit = std::string("#version 330\n") + kLightCode;
    const std::string boxes = "#define SHADOW_BOXES " + std::to_string(kShadowBoxes) + "\n";
    face_shader_.load(kVertexShader, (lit + boxes + kFragmentShader).c_str());
    shadows_loc_ = GetShaderLocation(face_shader_.shader, "shadows");
    shadow_clips_loc_ = GetShaderLocation(face_shader_.shader, "shadowClips");
    shadow_texels_loc_ = GetShaderLocation(face_shader_.shader, "shadowTexels");
    // Even without shadows: samplers of two kinds cannot look at the same slot.
    SetShaderValue(face_shader_.shader, GetShaderLocation(face_shader_.shader, "shadowMap"), &kShadowSlot,
                   SHADER_UNIFORM_INT);
    SetShaderValue(face_shader_.shader, GetShaderLocation(face_shader_.shader, "cloudMap"), &kCloudShadowSlot,
                   SHADER_UNIFORM_INT);
    shadow_shader_ = LoadShaderFromMemory(kEdgeVertexShader, kShadowFragmentShader);
    std::string cloud_code = lit + kCloudVertexShader;
    const std::string max_boundaries = "MAX_BOUNDARIES";
    cloud_code.replace(cloud_code.find(max_boundaries), max_boundaries.size(), std::to_string(kMaxShells + 1));
    auto define = [](const char* name, double value) {
        return std::string("#define ") + name + " " + std::to_string(value) + "\n";
    };
    const std::string streak_defines = define("STREAK_TILE_SHELLS", kStreakTileShells) +
                                       define("STREAK_FPS", kStreakFps) +
                                       define("STREAK_LEAST_SIZE", kStreakLeastSize);
    cloud_code.insert(cloud_code.find('\n') + 1, streak_defines);
    std::string cloud_fragment = lit + kCloudFragmentShader;
    cloud_fragment.insert(cloud_fragment.find('\n') + 1, streak_defines);
    cloud_shader_.load(cloud_code.c_str(), cloud_fragment.c_str());
    segments_loc_ = GetShaderLocation(cloud_shader_.shader, "segments");
    part_loc_ = GetShaderLocation(cloud_shader_.shader, "part");
    radii_loc_ = GetShaderLocation(cloud_shader_.shader, "radii");
    fade_loc_ = GetShaderLocation(cloud_shader_.shader, "fade");
    density_loc_ = GetShaderLocation(cloud_shader_.shader, "density");
    least_opacity_loc_ = GetShaderLocation(cloud_shader_.shader, "leastOpacity");
    color_share_loc_ = GetShaderLocation(cloud_shader_.shader, "colorShare");
    streak_share_loc_ = GetShaderLocation(cloud_shader_.shader, "streakShare");
    streak_time_loc_ = GetShaderLocation(cloud_shader_.shader, "streakTime");
    rain_frames_loc_ = GetShaderLocation(cloud_shader_.shader, "rainFrames");
    snow_frames_loc_ = GetShaderLocation(cloud_shader_.shader, "snowFrames");
    SetShaderValue(cloud_shader_.shader, GetShaderLocation(cloud_shader_.shader, "rainMap"), &kRainSlot, SHADER_UNIFORM_INT);
    SetShaderValue(cloud_shader_.shader, GetShaderLocation(cloud_shader_.shader, "snowMap"), &kSnowSlot, SHADER_UNIFORM_INT);
    puff_shader_.load((lit + kPuffVertexShader).c_str(), (lit + kPuffFragmentShader).c_str());
    puff_fade_loc_ = GetShaderLocation(puff_shader_.shader, "fade");
    edge_shader_.load(kEdgeVertexShader, (lit + kEdgeFragmentShader).c_str());
    edge_color_loc_ = GetShaderLocation(edge_shader_.shader, "edgeColor");
    sky_shader_.load(kSkyVertexShader, (lit + kSkyFragmentShader).c_str());
    ahead_loc_ = GetShaderLocation(sky_shader_.shader, "ahead");
    right_loc_ = GetShaderLocation(sky_shader_.shader, "right");
    above_loc_ = GetShaderLocation(sky_shader_.shader, "above");
    stars_loc_ = GetShaderLocation(sky_shader_.shader, "stars");
    star_axes_loc_ = GetShaderLocation(sky_shader_.shader, "starAxes");
    SetShaderValue(sky_shader_.shader, GetShaderLocation(sky_shader_.shader, "starMap"), &kStarSlot, SHADER_UNIFORM_INT);
    moon_shader_.load(kSkyVertexShader, (lit + kMoonFragmentShader).c_str());
    moon_ahead_loc_ = GetShaderLocation(moon_shader_.shader, "ahead");
    moon_right_loc_ = GetShaderLocation(moon_shader_.shader, "right");
    moon_above_loc_ = GetShaderLocation(moon_shader_.shader, "above");
    moon_mvp_loc_ = GetShaderLocation(moon_shader_.shader, "mvp");
    moon_axes_loc_ = GetShaderLocation(moon_shader_.shader, "moonAxes");
    moon_albedo_loc_ = GetShaderLocation(moon_shader_.shader, "moonAlbedo");
    planet_radius_loc_ = GetShaderLocation(moon_shader_.shader, "planetRadius");
    sky_array_ = rlLoadVertexArray();
}

SceneRenderer::~SceneRenderer() {
    for (CloudBuffers* clouds : {&clouds_, &rain_, &high_, &local_clouds_, &local_rain_, &local_high_}) {
        clouds->caps.release();
        clouds->walls.release();
    }
    for (Buffer* buffer : {&faces_, &edges_, &puffs_}) buffer->release();
    columns_grid_.release();
    local_grid_.release();
    rlUnloadTexture(color_texture_);
    shadow_map_.release();
    UnloadShader(shadow_shader_);
    for (Texture2D* t : {&stars_, &rain_streaks_.texture, &snow_streaks_.texture}) {
        if (t->id != 0) UnloadTexture(*t);
    }
    rlUnloadVertexArray(sky_array_);
    UnloadShader(sky_shader_.shader);
    UnloadShader(moon_shader_.shader);
    UnloadShader(edge_shader_.shader);
    UnloadShader(cloud_shader_.shader);
    UnloadShader(puff_shader_.shader);
    UnloadShader(face_shader_.shader);
}

void SceneRenderer::upload(const Scene& scene) {
    upload_faces(scene);
    rlUnloadTexture(color_texture_);
    color_count_ = scene.colors.size();
    color_texture_ = rlLoadTexture(nullptr, kCellsPerRow, rows(color_count_, kCellsPerRow),
                                   RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    update_colors(scene);
    upload_columns(scene);
}

void SceneRenderer::upload_faces(const Scene& scene) {
    faces_.release();
    face_blocks_.clear();
    highest_ = 0.0;
    opaque_radius_ = opaque_radius(scene);
    if (scene.positions.empty()) return;

    std::vector<FaceVertex> vertices;
    vertices.reserve(scene.triangle_count() * 3);
    for (std::size_t c = 0; c < scene.cells.size(); ++c) {
        const SceneCell& cell = scene.cells[c];
        const std::size_t first = 3 * cell.first_triangle;
        for (std::size_t v = first; v < first + 3 * cell.triangle_count; ++v) {
            const float* p = &scene.positions[3 * v];
            vertices.push_back({p[0], p[1], p[2], pack_normal(&scene.normals[3 * v]), static_cast<float>(c)});
        }
    }
    const std::size_t step = 3 * std::max(kMinBlockTriangles, scene.triangle_count() / kFaceBlocks + 1);
    for (std::size_t first = 0; first < vertices.size(); first += step) {
        const std::size_t count = std::min(step, vertices.size() - first);
        const Patch patch = point_patch(std::span(scene.positions).subspan(3 * first, 3 * count));
        face_blocks_.push_back({patch, {static_cast<int>(first), static_cast<int>(count)}});
        highest_ = std::max(highest_, patch.highest);
    }

    faces_.array = rlLoadVertexArray();
    rlEnableVertexArray(faces_.array);
    constexpr int stride = sizeof(FaceVertex);
    faces_.buffer = rlLoadVertexBuffer(vertices.data(), static_cast<int>(vertices.size()) * stride, false);
    rlSetVertexAttribute(0, 3, RL_FLOAT, false, stride, offsetof(FaceVertex, x));
    rlSetVertexAttribute(1, 4, kPackedNormal, true, stride, offsetof(FaceVertex, normal));
    rlSetVertexAttribute(2, 1, RL_FLOAT, false, stride, offsetof(FaceVertex, cell));
    for (unsigned int location = 0; location < 3; ++location) rlEnableVertexAttribute(location);
    rlDisableVertexArray();
}

void SceneRenderer::update_colors(const Scene& scene) {
    if (scene.colors.size() != color_count_) return;  // not the uploaded cells
    update_texels(color_texture_, scene.colors);
}

void SceneRenderer::CloudGrid::set_cells(std::span<const std::array<Vec3, 3>> cells) {
    rlUnloadTexture(corners);
    corners = 0;
    cones.clear();
    if (cells.empty()) return;
    const int height = rows(cells.size(), kColumnsPerRow);
    std::vector<float> texels;  // rgba; GPUs pad rgb
    texels.reserve(static_cast<std::size_t>(height) * kColumnsPerRow * 12);
    for (const std::array<Vec3, 3>& cell : cells) {
        for (const Vec3& corner : cell) {
            const Vec3 unit = corner.normalized();
            for (const double x : {unit.x, unit.y, unit.z, 0.0}) texels.push_back(static_cast<float>(x));
        }
    }
    texels.resize(static_cast<std::size_t>(height) * kColumnsPerRow * 12);
    corners = rlLoadTexture(texels.data(), 3 * kColumnsPerRow, height, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
    const std::size_t block_cells = cloud_block_columns(cells.size());
    std::vector<float> points;
    for (std::size_t first = 0; first < cells.size(); first += block_cells) {
        points.clear();
        for (std::size_t c = first; c < std::min(first + block_cells, cells.size()); ++c) {
            for (std::size_t i = 0; i < 12; ++i) {
                if (i % 4 != 3) points.push_back(texels[12 * c + i]);
            }
        }
        const Patch patch = point_patch(points);
        cones.push_back({patch.direction, patch.angle});
    }
}

void SceneRenderer::CloudGrid::set_segments(int k) {
    if (k == segments) return;
    segments = k;
    if (indices != 0) rlUnloadVertexBuffer(indices);
    const std::vector<std::uint16_t> list = cloud_indices(k);
    indices = rlLoadVertexBufferElement(list.data(), static_cast<int>(list.size() * sizeof(std::uint16_t)), false);
}

void SceneRenderer::CloudGrid::release() {
    rlUnloadTexture(corners);
    corners = 0;
    if (indices != 0) rlUnloadVertexBuffer(indices);
    indices = 0;
    segments = 0;
    cones.clear();
}

void SceneRenderer::upload_columns(const Scene& scene) {
    radii_.clear();
    if (!scene.planet) {
        columns_grid_.set_cells({});
        return;
    }
    const auto& columns = scene.planet->columns();
    std::vector<std::array<Vec3, 3>> cells;
    cells.reserve(columns.size());
    for (const terrain::Column& column : columns) {
        const SphericalTri& t = column.surface.tri;
        cells.push_back({t.a, t.b, t.c});
    }
    columns_grid_.set_cells(cells);
    const RadialLayers& layers = scene.planet->grid().layers();
    for (std::uint32_t s = 0; s <= layers.num_shells(); ++s) radii_.push_back(static_cast<float>(layers.boundary(s)));
}

void SceneRenderer::upload_clouds(const CloudLayer& layer) {
    columns_grid_.set_segments(std::max(1, layer.tessellation));
    upload_cloud_faces(layer, columns_grid_, clouds_);
    upload_cloud_faces(layer.rain, columns_grid_, rain_);
    upload_cloud_faces(layer.high, columns_grid_, high_);
    // The local sky's cells are small: flat enough.
    if (layer.local.sky != local_sky_) {
        local_sky_ = layer.local.sky;
        local_grid_.set_cells(local_sky_ ? std::span(local_sky_->corners) : std::span<const std::array<Vec3, 3>>{});
    }
    local_grid_.set_segments(1);
    upload_cloud_faces(layer.local, local_grid_, local_clouds_);
    upload_cloud_faces(layer.local.rain, local_grid_, local_rain_);
    upload_cloud_faces(layer.local.high, local_grid_, local_high_);
    puffs_.release();
    puff_count_ = static_cast<int>(layer.local.puffs.size());
    if (puff_count_ > 0) {
        puffs_.array = rlLoadVertexArray();
        rlEnableVertexArray(puffs_.array);
        puffs_.buffer = rlLoadVertexBuffer(layer.local.puffs.data(),
                                           static_cast<int>(layer.local.puffs.size() * sizeof(CloudPuff)), false);
        constexpr int kStride = sizeof(CloudPuff);
        rlSetVertexAttribute(0, 4, RL_FLOAT, false, kStride, 0);
        rlSetVertexAttribute(1, 1, RL_FLOAT, false, kStride, 4 * sizeof(float));
        rlSetVertexAttribute(2, 4, RL_UNSIGNED_BYTE, true, kStride, 5 * sizeof(float));
        for (unsigned int location = 0; location < 3; ++location) {
            rlEnableVertexAttribute(location);
            rlSetVertexAttributeDivisor(location, 1);
        }
        rlDisableVertexArray();
    }
}

void SceneRenderer::draw_puffs(const Matrix& clip, double fade) const {
    if (puff_count_ == 0) return;
    rlEnableShader(puff_shader_.shader.id);
    rlSetUniformMatrix(puff_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], clip);
    const auto faded = static_cast<float>(fade);
    rlSetUniform(puff_fade_loc_, &faded, RL_SHADER_UNIFORM_FLOAT, 1);
    rlDisableBackfaceCulling();
    rlEnableVertexArray(puffs_.array);
    rlDrawVertexArrayInstanced(0, 6, puff_count_);
    rlDisableVertexArray();
    rlEnableBackfaceCulling();
    rlDisableShader();
}

void SceneRenderer::upload_cloud_faces(const CloudFaces& faces, const CloudGrid& grid, CloudBuffers& buffers) const {
    auto upload = [&](const std::vector<CloudFace>& from, Buffer& to) {
        to.release();
        if (from.empty()) return;
        to.array = rlLoadVertexArray();
        rlEnableVertexArray(to.array);
        rlEnableVertexBufferElement(grid.indices);  // the vertex array keeps it
        to.buffer = rlLoadVertexBuffer(from.data(), static_cast<int>(from.size() * sizeof(CloudFace)), false);
        for (unsigned int location = 0; location < 4; ++location) {
            rlEnableVertexAttribute(location);
            rlSetVertexAttributeDivisor(location, 1);
        }
        rlDisableVertexArray();
    };
    upload(faces.caps, buffers.caps);
    upload(faces.walls, buffers.walls);
    buffers.blocks.clear();
    CloudFaces::Block before;
    for (std::size_t b = 0; b < faces.blocks.size() && b < grid.cones.size(); ++b) {
        const CloudFaces::Block& block = faces.blocks[b];
        auto range = [](std::uint32_t first, std::uint32_t end) {
            return Range{static_cast<int>(first), static_cast<int>(end - first)};
        };
        if (block.first < block.end) {
            const auto& [direction, angle] = grid.cones[b];
            buffers.blocks.push_back({cone_patch(direction, angle, radii_[block.first], radii_[block.end]),
                                      range(before.caps_end, block.caps_end),
                                      range(before.walls_end, block.walls_end), block.end - block.first});
        }
        before = block;
    }
}

void SceneRenderer::upload_edges(const SceneEdges& edges) {
    edges_.release();
    edge_blocks_.clear();
    exposed_edge_blocks_ = 0;
    if (edges.points.empty()) return;
    std::vector<float> positions;
    positions.reserve(edges.points.size() * 3);
    for (const Vec3& p : edges.points) {
        for (const double x : {p.x, p.y, p.z}) positions.push_back(static_cast<float>(x));
    }
    auto add_blocks = [&](std::size_t first, std::size_t end) {
        constexpr std::size_t kPoints = 2 * 256;
        for (; first < end; first += kPoints) {
            const std::size_t count = std::min(kPoints, end - first);
            edge_blocks_.push_back({point_patch(std::span(positions).subspan(3 * first, 3 * count)),
                                    {static_cast<int>(first), static_cast<int>(count)}});
        }
    };
    add_blocks(0, edges.exposed);
    exposed_edge_blocks_ = edge_blocks_.size();
    add_blocks(edges.exposed, edges.points.size());

    edges_.array = rlLoadVertexArray();
    rlEnableVertexArray(edges_.array);
    edges_.buffer = rlLoadVertexBuffer(positions.data(), static_cast<int>(positions.size() * sizeof(float)), false);
    const auto location = static_cast<unsigned int>(edge_shader_.shader.locs[SHADER_LOC_VERTEX_POSITION]);
    rlSetVertexAttribute(location, 3, RL_FLOAT, false, 0, 0);
    rlEnableVertexAttribute(location);
    rlDisableVertexArray();
}

void SceneRenderer::draw_edges(const Camera3D& camera, Color color, bool faces, const Lighting& lighting) {
    if (edges_.array == 0) return;
    rlDrawRenderBatchActive();  // what is batched goes under them
    const Vector4 rgba = ColorNormalize(color);
    edge_shader_.set(camera, lighting, atmosphere(lighting));
    SetShaderValue(edge_shader_.shader, edge_color_loc_, &rgba, SHADER_UNIFORM_VEC4);
    rlEnableShader(edge_shader_.shader.id);
    rlSetUniformMatrix(edge_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], world_to_clip());
    rlEnableVertexArray(edges_.array);
    rlDisableColorBlend();  // blending on several samples per pixel costs far more than the lines
    View seen = view(camera);
    if (!faces) seen.opaque_radius = 0.0;  // nothing hides the far side
    const auto blocks = std::span(edge_blocks_).first(faces ? exposed_edge_blocks_ : edge_blocks_.size());
    draw_in_sight(blocks, blocks_in_sight(blocks, seen), [](const Block& b) { return b.vertices; }, draw_line_array);
    rlEnableColorBlend();
    rlDisableVertexArray();
    rlDisableShader();
}

View SceneRenderer::view(const Camera3D& camera) const {
    const float16 clip = MatrixToFloatV(world_to_clip());
    // From within the cells the near ones do not hide the others.
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    return View(eye, clip.v, outside(camera) ? opaque_radius_ : 0.0);
}

bool SceneRenderer::outside(const Camera3D& camera) const {
    // The nearest are clipped, which would open the cells right before the camera.
    return Vector3Length(camera.position) > highest_ + 2.0 * rlGetCullDistanceNear();
}

void SceneRenderer::ShadowMap::load() {
    if (tried) return;
    tried = true;
    depths = rlLoadTextureDepth(kShadowBoxes * kTexels, kTexels, false);
    const unsigned int cloud_depths = rlLoadTextureDepth(kShadowBoxes * kCloudTexels, kCloudTexels, false);
    clouds = rlLoadTexture(nullptr, kShadowBoxes * kCloudTexels, kCloudTexels, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    if (depths != 0) compare_depths(depths);
    rlTextureParameters(clouds, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
    rlTextureParameters(clouds, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);

    framebuffer = rlLoadFramebuffer();
    rlEnableFramebuffer(framebuffer);
    draw_only_depths();
    rlFramebufferAttach(framebuffer, depths, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    usable = depths != 0 && rlFramebufferComplete(framebuffer);

    cloud_framebuffer = rlLoadFramebuffer();
    rlFramebufferAttach(cloud_framebuffer, clouds, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(cloud_framebuffer, cloud_depths, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    usable = usable && clouds != 0 && cloud_depths != 0 && rlFramebufferComplete(cloud_framebuffer);
    rlDisableFramebuffer();
}

void SceneRenderer::ShadowMap::release() {
    // With their depths.
    if (framebuffer != 0) rlUnloadFramebuffer(framebuffer);
    if (cloud_framebuffer != 0) rlUnloadFramebuffer(cloud_framebuffer);
    rlUnloadTexture(clouds);
}

void SceneRenderer::cast_shadows(const Vec3& eye, double eye_height, const Vec3& star_direction, bool clouds,
                                 double fade) {
    shadow_map_.load();
    if (!shadow_map_.usable || faces_.array == 0) return;
    constexpr int kTexels = ShadowMap::kTexels;
    shadow_boxes_ = shadow_boxes(eye, eye_height, star_direction, opaque_radius_, highest_, kTexels);
    rlDrawRenderBatchActive();
    rlEnableFramebuffer(shadow_map_.framebuffer);
    rlEnableDepthTest();
    rlClearScreenBuffers();
    rlEnableShader(shadow_shader_.id);
    rlEnableVertexArray(faces_.array);
    for (int i = 0; i < kShadowBoxes; ++i) {
        const ShadowBox& box = shadow_boxes_[static_cast<std::size_t>(i)];
        rlViewport(i * kTexels, 0, kTexels, kTexels);
        rlSetUniformMatrix(shadow_shader_.locs[SHADER_LOC_MATRIX_MVP], to_matrix(box.clip));
        draw_in_sight(face_blocks_, blocks_casting(face_blocks_, box), [](const Block& b) { return b.vertices; },
                      [](int first, int count) { rlDrawVertexArray(first, count); });
    }
    rlDisableVertexArray();
    rlDisableShader();

    rlEnableFramebuffer(shadow_map_.cloud_framebuffer);
    rlClearColor(255, 255, 255, 255);  // all goes through
    rlClearScreenBuffers();
    if (clouds && columns_grid_.corners != 0 &&
        (!clouds_.blocks.empty() || !high_.blocks.empty() || !local_clouds_.blocks.empty())) {
        cast_cloud_shadows(fade);
    }
    rlDisableDepthTest();
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
}

void SceneRenderer::cast_cloud_shadows(double fade) const {
    // Against the depths of the faces: the clouds behind them cast nothing on them.
    constexpr int kTexels = ShadowMap::kTexels, kCloudTexels = ShadowMap::kCloudTexels;
    constexpr int kDepthBit = 0x100;  // GL_DEPTH_BUFFER_BIT, which rlgl does not name
    rlBindFramebuffer(RL_READ_FRAMEBUFFER, shadow_map_.framebuffer);
    rlBlitFramebuffer(0, 0, kShadowBoxes * kTexels, kTexels, 0, 0, kShadowBoxes * kCloudTexels, kCloudTexels, kDepthBit);
    rlEnableFramebuffer(shadow_map_.cloud_framebuffer);
    rlDisableDepthMask();
    // Each takes its share of what those before it let through.
    rlSetBlendFactors(RL_ZERO, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM);
    for (int i = 0; i < kShadowBoxes; ++i) {
        const ShadowBox& box = shadow_boxes_[static_cast<std::size_t>(i)];
        rlViewport(i * kCloudTexels, 0, kCloudTexels, kCloudTexels);
        begin_cloud_faces(to_matrix(box.clip), fade, 0.0);
        // Wherever it is day the star is over the clouds.
        const Vec3 far_away = box.star * (2.0 * static_cast<double>(radii_.back()));
        for (const CloudBuffers* layer : {&high_, &clouds_}) {
            draw_cloud_faces(columns_grid_, *layer, blocks_casting(layer->blocks, box), far_away, false);
        }
        if (local_grid_.corners != 0) {
            for (const CloudBuffers* layer : {&local_high_, &local_clouds_}) {
                draw_cloud_faces(local_grid_, *layer, blocks_casting(layer->blocks, box), far_away, false);
            }
        }
        end_cloud_faces();
    }
    EndBlendMode();
    rlEnableDepthMask();
}

void SceneRenderer::set_shadows(double strength) const {
    const float shadows = shadow_map_.usable ? static_cast<float>(strength) : 0.0f;
    rlSetUniform(shadows_loc_, &shadows, RL_SHADER_UNIFORM_FLOAT, 1);
    if (shadows <= 0.0f) return;
    std::array<Matrix, kShadowBoxes> clips;
    std::array<float, kShadowBoxes> texels{};
    for (std::size_t i = 0; i < clips.size(); ++i) {
        clips[i] = to_matrix(shadow_boxes_[i].clip);
        texels[i] = static_cast<float>(shadow_boxes_[i].texel);
    }
    rlSetUniformMatrices(shadow_clips_loc_, clips.data(), kShadowBoxes);
    rlSetUniform(shadow_texels_loc_, texels.data(), RL_SHADER_UNIFORM_FLOAT, kShadowBoxes);
    rlActiveTextureSlot(kShadowSlot);
    rlEnableTexture(shadow_map_.depths);
    rlActiveTextureSlot(kCloudShadowSlot);
    rlEnableTexture(shadow_map_.clouds);
}

bool SceneRenderer::load_stars(const char* path) {
    if (!FileExists(path)) return false;
    Texture2D stars = LoadTexture(path);
    if (stars.id == 0) return false;
    // From afar each pixel takes in several of the map: a blend of them, not one.
    GenTextureMipmaps(&stars);
    SetTextureFilter(stars, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(stars, TEXTURE_WRAP_REPEAT);
    if (stars_.id != 0) UnloadTexture(stars_);
    stars_ = stars;
    return true;
}

bool SceneRenderer::Streaks::load(const char* path) {
    if (!FileExists(path)) return false;
    int count = 0;
    Image image = LoadImageAnim(path, &count);  // the frames one under the other
    if (image.data == nullptr || count <= 0) return false;
    Texture2D loaded = LoadTextureFromImage(image);
    UnloadImage(image);
    if (loaded.id == 0) return false;
    // From afar each pixel takes in several of the tile: a blend of them, not one.
    GenTextureMipmaps(&loaded);
    SetTextureFilter(loaded, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(loaded, TEXTURE_WRAP_REPEAT);
    if (texture.id != 0) UnloadTexture(texture);
    texture = loaded;
    frames = count;
    return true;
}

bool SceneRenderer::load_streaks(const char* rain, const char* snow) {
    const bool both = rain_streaks_.load(rain);
    return snow_streaks_.load(snow) && both;
}

double SceneRenderer::stars_seen(const Camera3D& camera, const Lighting& lighting) const {
    if (!has_stars() || lighting.stars <= 0.0) return 0.0;
    if (lighting.air <= 0.0) return 1.0;
    // As the sky shader dims them, by the light of the sky overhead.
    const Vec3 eye{camera.position.x, camera.position.y, camera.position.z};
    const Vec3 zenith = sky_over(eye, lighting, atmosphere(lighting)).zenith * lighting.air;
    return std::exp(-30.0 * dot(zenith, Vec3{0.30, 0.59, 0.11}));
}

void SceneRenderer::draw_sky(const Camera3D& camera, const Lighting& lighting) const {
    const float stars = has_stars() ? static_cast<float>(lighting.stars) : 0.0f;
    if (lighting.air <= 0.0 && stars <= 0.0f) return;
    rlDrawRenderBatchActive();  // what is batched goes under it
    sky_shader_.set(camera, lighting, atmosphere(lighting));
    set_window_directions(sky_shader_.shader, ahead_loc_, right_loc_, above_loc_);
    SetShaderValue(sky_shader_.shader, stars_loc_, &stars, SHADER_UNIFORM_FLOAT);
    std::array<float, 9> axes{};
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3& a = lighting.axes_among_stars[i];
        axes[3 * i] = static_cast<float>(a.x);
        axes[3 * i + 1] = static_cast<float>(a.y);
        axes[3 * i + 2] = static_cast<float>(a.z);
    }
    SetShaderValueV(sky_shader_.shader, star_axes_loc_, axes.data(), SHADER_UNIFORM_VEC3, 3);
    rlEnableShader(sky_shader_.shader.id);
    rlDisableDepthTest();
    rlDisableDepthMask();
    if (stars > 0.0f) {
        rlActiveTextureSlot(kStarSlot);
        rlEnableTexture(stars_.id);
    }
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    if (stars > 0.0f) {
        rlDisableTexture();
        rlActiveTextureSlot(0);
    }
    rlEnableDepthMask();
    rlEnableDepthTest();
    rlDisableShader();
}

void SceneRenderer::set_window_directions(const Shader& shader, int ahead_loc, int right_loc, int above_loc) {
    const Matrix world = rlGetMatrixModelview(), lens = rlGetMatrixProjection();
    const Vector3 ahead{-world.m2, -world.m6, -world.m10};
    const Vector3 right = Vector3Scale({world.m0, world.m4, world.m8}, 1.0f / lens.m0);
    const Vector3 above = Vector3Scale({world.m1, world.m5, world.m9}, 1.0f / lens.m5);
    SetShaderValue(shader, ahead_loc, &ahead, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, right_loc, &right, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader, above_loc, &above, SHADER_UNIFORM_VEC3);
}

void SceneRenderer::draw_moon(const Camera3D& camera, const Lighting& lighting) const {
    const Lighting::MoonLook& moon = lighting.moon;
    if (lighting.mode != Lighting::Mode::Star || moon.radius <= 0.0) return;
    rlDrawRenderBatchActive();
    moon_shader_.set(camera, lighting, atmosphere(lighting));
    set_window_directions(moon_shader_.shader, moon_ahead_loc_, moon_right_loc_, moon_above_loc_);
    rlEnableShader(moon_shader_.shader.id);
    rlSetUniformMatrix(moon_mvp_loc_, world_to_clip());
    std::array<float, 9> axes{};
    for (std::size_t i = 0; i < 3; ++i) {
        axes[3 * i] = static_cast<float>(moon.axes[i].x);
        axes[3 * i + 1] = static_cast<float>(moon.axes[i].y);
        axes[3 * i + 2] = static_cast<float>(moon.axes[i].z);
    }
    SetShaderValueV(moon_shader_.shader, moon_axes_loc_, axes.data(), SHADER_UNIFORM_VEC3, 3);
    const float albedo = static_cast<float>(moon.albedo);
    SetShaderValue(moon_shader_.shader, moon_albedo_loc_, &albedo, SHADER_UNIFORM_FLOAT);
    const float planet_radius = static_cast<float>(moon.planet_radius);
    SetShaderValue(moon_shader_.shader, planet_radius_loc_, &planet_radius, SHADER_UNIFORM_FLOAT);
    rlEnableVertexArray(sky_array_);
    rlDrawVertexArray(0, 3);
    rlDisableVertexArray();
    rlDisableShader();
}

void SceneRenderer::draw_faces(const Camera3D& camera, const Lighting& lighting) {
    if (faces_.array == 0) return;
    face_shader_.set(camera, lighting, atmosphere(lighting));
    rlEnableShader(face_shader_.shader.id);
    rlSetUniformMatrix(face_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], world_to_clip());
    set_shadows(lighting.shadows);
    use_texture(color_texture_);
    rlEnableVertexArray(faces_.array);
    // What is drawn is closed, cut away or not: its back faces only show from within.
    if (!outside(camera)) rlDisableBackfaceCulling();
    rlDisableColorBlend();  // they are opaque
    draw_in_sight(face_blocks_, blocks_in_sight(face_blocks_, view(camera)), [](const Block& b) { return b.vertices; },
                  [](int first, int count) { rlDrawVertexArray(first, count); });
    rlEnableColorBlend();
    rlEnableBackfaceCulling();
    rlDisableVertexArray();
    rlDisableTexture();
    rlDisableShader();
}

void SceneRenderer::begin_cloud_faces(const Matrix& clip, double fade, double streak_seconds) const {
    rlEnableShader(cloud_shader_.shader.id);
    rlSetUniformMatrix(cloud_shader_.shader.locs[SHADER_LOC_MATRIX_MVP], clip);
    const auto faded = static_cast<float>(fade);
    rlSetUniform(fade_loc_, &faded, RL_SHADER_UNIFORM_FLOAT, 1);
    constexpr float kAsColored = 1.0f;
    rlSetUniform(density_loc_, &kAsColored, RL_SHADER_UNIFORM_FLOAT, 1);
    // The faces' colours and no streaks, unless draw_clouds() says otherwise.
    constexpr float kAll = 1.0f, kNone = 0.0f;
    rlSetUniform(color_share_loc_, &kAll, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(streak_share_loc_, &kNone, RL_SHADER_UNIFORM_FLOAT, 1);
    // Whole loops of the animations go away, to keep the time precise.
    const auto loop = static_cast<double>(std::max(1, rain_streaks_.frames * snow_streaks_.frames)) / kStreakFps;
    const auto time = static_cast<float>(std::fmod(streak_seconds, loop));
    rlSetUniform(streak_time_loc_, &time, RL_SHADER_UNIFORM_FLOAT, 1);
    rlSetUniform(rain_frames_loc_, &rain_streaks_.frames, RL_SHADER_UNIFORM_INT, 1);
    rlSetUniform(snow_frames_loc_, &snow_streaks_.frames, RL_SHADER_UNIFORM_INT, 1);
    for (const auto& [slot, streaks] : {std::pair{kRainSlot, &rain_streaks_}, std::pair{kSnowSlot, &snow_streaks_}}) {
        if (streaks->texture.id == 0) continue;
        rlActiveTextureSlot(slot);
        rlEnableTexture(streaks->texture.id);
    }
    rlSetUniform(radii_loc_, radii_.data(), RL_SHADER_UNIFORM_FLOAT, static_cast<int>(radii_.size()));
}

void SceneRenderer::end_cloud_faces() const {
    for (const int slot : {kRainSlot, kSnowSlot}) {
        rlActiveTextureSlot(slot);
        rlDisableTexture();
    }
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableShader();
}

void SceneRenderer::draw_both(const CloudBuffers& columns, const CloudBuffers& local, const View& seen,
                              bool both_sides) const {
    // The puffs stand for the clouds, not for the rain.
    const bool puffed = puff_count_ > 0 && &local != &local_rain_;
    if (!puffed) draw_cloud_faces(columns_grid_, columns, blocks_in_sight(columns.blocks, seen), seen.eye, both_sides);
    if (local_grid_.corners != 0 && !puffed) {
        draw_cloud_faces(local_grid_, local, blocks_in_sight(local.blocks, seen), seen.eye, both_sides);
    }
}

void SceneRenderer::draw_cloud_faces(const CloudGrid& grid, const CloudBuffers& buffers, std::vector<bool> in_sight,
                                     const Vec3& eye, bool both_sides) const {
    if (buffers.blocks.empty() || grid.corners == 0) return;
    rlSetUniform(segments_loc_, &grid.segments, RL_SHADER_UNIFORM_INT, 1);
    use_texture(grid.corners);
    const int wall_indices = 6 * grid.segments, cap_indices = 3 * grid.segments * grid.segments;
    auto draw = [&](const Buffer& buffer, int part, int first_index, int indices, auto&& range) {
        if (buffer.array == 0) return;
        rlSetUniform(part_loc_, &part, RL_SHADER_UNIFORM_INT, 1);
        rlEnableVertexArray(buffer.array);
        rlEnableVertexBuffer(buffer.buffer);
        draw_in_sight(buffers.blocks, in_sight, range, [&](int first, int count) {
            // OpenGL 3.3 always draws from the first instance: move the attributes instead.
            constexpr int stride = sizeof(CloudFace);
            const int start = first * stride;
            constexpr int color = offsetof(CloudFace, color), side = offsetof(CloudFace, side);
            constexpr int before = offsetof(CloudFace, before);
            rlSetVertexAttribute(0, 1, RL_FLOAT, false, stride, start);  // column
            rlSetVertexAttribute(1, 4, RL_UNSIGNED_BYTE, true, stride, start + color);
            rlSetVertexAttribute(2, 4, RL_UNSIGNED_BYTE, false, stride, start + side);
            rlSetVertexAttribute(3, 4, RL_UNSIGNED_BYTE, true, stride, start + before);
            rlDrawVertexArrayElementsInstanced(first_index, indices, nullptr, count);
        });
    };
    auto caps = [](const CloudBuffers::Block& b) { return b.caps; };
    // Over all the shells, the camera sees no cloud from below.
    if (eye.length() < static_cast<double>(radii_.back())) {
        draw(buffers.caps, kCloudBottoms, wall_indices + cap_indices, cap_indices, caps);
    }
    draw(buffers.caps, kCloudTops, wall_indices, cap_indices, caps);
    if (both_sides) rlDisableBackfaceCulling();  // their streaks; the shader leaves out the backs of the faces
    draw(buffers.walls, kCloudWalls, 0, wall_indices, [](const CloudBuffers::Block& b) { return b.walls; });
    if (both_sides) rlEnableBackfaceCulling();
    rlDisableVertexBuffer();
    rlDisableVertexArray();
}

void SceneRenderer::draw_clouds(const Camera3D& camera, const Lighting& lighting, bool clouds, bool rain,
                                double fade, double streak_seconds, double density, double surface) {
    const bool puffs = clouds && puff_count_ > 0;
    const bool high = clouds && (!high_.blocks.empty() || !local_high_.blocks.empty());
    clouds = clouds && (!clouds_.blocks.empty() || !local_clouds_.blocks.empty());
    rain = rain && (!rain_.blocks.empty() || !local_rain_.blocks.empty());
    if (columns_grid_.corners == 0 || (!clouds && !rain && !high)) return;
    rlDrawRenderBatchActive();  // what is batched must be in the depth buffer first
    cloud_shader_.set(camera, lighting, atmosphere(lighting));
    // The voxels are closed, so only their front faces (one layer of cloud
    // per cell); translucent: tested against the depth but not written into it.
    rlEnableBackfaceCulling();
    rlDisableDepthMask();
    BeginBlendMode(BLEND_ALPHA);
    begin_cloud_faces(world_to_clip(), fade, streak_seconds);
    const View seen = view(camera);
    auto draw_density = [&](double times) {
        const auto value = static_cast<float>(times);
        rlSetUniform(density_loc_, &value, RL_SHADER_UNIFORM_FLOAT, 1);
    };
    // From orbit the rain is a colour; on the surface, only its streaks.
    auto shares = [&](double color, double streaks) {
        const auto c = static_cast<float>(color), s = static_cast<float>(streaks);
        rlSetUniform(color_share_loc_, &c, RL_SHADER_UNIFORM_FLOAT, 1);
        rlSetUniform(streak_share_loc_, &s, RL_SHADER_UNIFORM_FLOAT, 1);
    };
    auto draw_rain = [&] {
        if (!rain) return;
        shares(1.0 - surface, surface);
        draw_density(1.0);
        draw_both(rain_, local_rain_, seen, true);
    };
    // The rain falls under the clouds, so from outside they are over it, and
    // from below it is before them.
    const bool from_outside = seen.eye.length() >= static_cast<double>(radii_.back());
    // The high clouds are over the others, thin: never thicker than one face each.
    auto draw_high = [&] {
        if (!high) return;
        shares(1.0, 0.0);
        draw_density(1.0);
        draw_both(high_, local_high_, seen, false);
    };
    if (from_outside) draw_rain();
    if (!from_outside) draw_high();
    if (clouds) {
        shares(1.0, 0.0);
        draw_density(density);
        if (density > 1.0) {
            // The faces are in no order: the far ones would show over the near
            // ones. First, the depths of those that hide what is behind.
            auto leave_out = [&](float under) {
                rlSetUniform(least_opacity_loc_, &under, RL_SHADER_UNIFORM_FLOAT, 1);
            };
            leave_out(kHidingOpacity);
            rlColorMask(false, false, false, false);
            rlEnableDepthMask();
            draw_both(clouds_, local_clouds_, seen, false);
            rlDisableDepthMask();
            rlColorMask(true, true, true, true);
            leave_out(0.0f);
        }
        draw_both(clouds_, local_clouds_, seen, false);
    }
    if (from_outside) draw_high();
    if (puffs) {  // over the clouds farther away, under the rain before them
        end_cloud_faces();
        puff_shader_.set(camera, lighting, atmosphere(lighting));
        draw_puffs(world_to_clip(), 1.0);
        cloud_shader_.set(camera, lighting, atmosphere(lighting));
        begin_cloud_faces(world_to_clip(), fade, streak_seconds);
    }
    if (!from_outside) draw_rain();
    end_cloud_faces();
    EndBlendMode();
    rlEnableDepthMask();
}

void draw_segments(const std::vector<Vec3>& points, Color color) {
    // rlVertex3f flushes the batch by itself when it fills up.
    rlBegin(RL_LINES);
    rlColor4ub(color.r, color.g, color.b, color.a);
    for (std::size_t i = 0; i + 1 < points.size(); i += 2) {
        rlVertex3f(static_cast<float>(points[i].x), static_cast<float>(points[i].y),
                   static_cast<float>(points[i].z));
        rlVertex3f(static_cast<float>(points[i + 1].x), static_cast<float>(points[i + 1].y),
                   static_cast<float>(points[i + 1].z));
    }
    rlEnd();
}

}  // namespace sphorex::viewer
