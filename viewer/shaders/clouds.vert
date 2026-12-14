// The clouds and the rain: each instance is a CloudFace, whose geometry comes
// from the corners of its column's triangle (three texels per column) and the
// radii of the shells. Tessellated as the planet's cells (sphorex/mesh_builder)
// to follow its curve, and wound counter-clockwise seen from outside the cell
// (see cloud_indices()). Many layers of them cover each pixel, so the light is
// worked out per vertex.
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
uniform float leastOpacity;  // over 0: the faces under it are left out, those over it hide (see `hiding`)
uniform float colorShare;    // of the faces' colour (the rain's is left out on the surface)
uniform float capRadius;     // over 0: that of all the tops and bottoms, as for the shadows
uniform float sheen;         // of the star on the clouds, from 0 = none to 1 (sun_sheen())
out vec4 fragColor;
// The streaks of the rain and the snow on its walls (see clouds.frag).
out vec3 fragPosition;
out vec2 streakPlace;     // in tiles of the texture, across and down
out float streakOpacity;  // 0 = none
out float streakTile;     // height of a tile
out vec3 streakLight;
flat out int streakKind;  // 0 = none, 1 = rain, 2 = snow
// Share of its pixels the face is drawn in, from 0 to 1 = all (see clouds.frag).
flat out float hiding;

vec3 corner(int i) {
    int column = int(faceColumn);
    int columns = textureSize(corners, 0).x / 3;
    return texelFetch(corners, ivec2(3 * (column % columns) + i, column / columns), 0).xyz;
}

// How much brighter the star makes a cloud than its plain light: tops
// turned to it mirror it back towards the sky, and seen towards the star its
// thin edges glow with what they scatter forwards (a silver lining). From 0
// up; `through` is what the cloud lets through.
float sun_sheen(vec3 position, vec3 normal, float through) {
    if (sheen <= 0.0 || lightMode != 1) return 0.0;
    vec3 l = normalize(sunDir);
    float day = smoothstep(-0.04, 0.04, dot(normalize(position), l)) * past_moon(position);
    float facing = max(dot(normal, l), 0.0);
    // Henyey-Greenstein, 0 aside or behind and 1 straight towards the star.
    const float g = CLOUD_FORWARD_G;
    float towards = dot(normalize(position - viewPos), l);
    float phase = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * towards, 1.5);
    float side = (1.0 - g * g) / pow(1.0 + g * g, 1.5);
    float forward = clamp((phase - side) / ((1.0 + g) / ((1.0 - g) * (1.0 - g)) - side), 0.0, 1.0);
    return sheen * day * (CLOUD_SUN_SHEEN * facing * facing + CLOUD_SILVER_LINING * forward * through);
}

void main() {
    ivec3 face = ivec3(faceShells.xyz);
    vec3 position, normal;
    int streaks = int(faceShells.w);
    streakKind = 0;
    streakOpacity = 0.0;
    streakPlace = vec2(0.0);
    streakTile = 1.0;
    // How thick the face is, over a top (CLOUD_WALL_SHARE): at this vertex,
    // and where it is thickest, which says whether the face is drawn at all.
    float share = 1.0, faceShare = 1.0;
    if (part == 0) {  // a wall
        vec3 p = corner((face.x + 1) % 3), q = corner((face.x + 2) % 3);
        int s = gl_VertexID / 2;
        float radius = radii[gl_VertexID % 2 == 1 ? face.z : face.y];
        position = normalize(float(segments - s) * p + float(s) * q) * radius;
        // Lit nearly as the top: the light the cloud scatters shows no edges.
        // (Not from the camera: that light shows the faces turned to it.)
        normal = normalize(cross(q, p));
        if (lightMode != 0) normal = normalize(mix(normal, normalize(position), CLOUD_RADIAL_LIGHT));
        faceShare = CLOUD_WALL_SHARE;
        share = faceShare * (gl_VertexID % 2 == 1 ? CLOUD_WALL_TOP_SHARE : 1.0);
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
        float radius = capRadius > 0.0 ? capRadius : radii[part == 1 ? face.z : face.y];
        normal = part == 1 ? dir : -dir;
        position = dir * radius;
    }
    // What goes through fades by a constant factor, not the alpha: where one
    // face gives way to another, at another height, both together are then as
    // opaque as a single one that stays.
    float before = max(1.0 - faceBefore.a, 1.0e-3), now = max(1.0 - faceColor.a, 1.0e-3);
    vec3 lit = light(position, normal, 1.0);
    vec3 own = mix(faceBefore.rgb, faceColor.rgb, fade);
    vec3 color = own * lit;
    float through = pow(before, 1.0 - fade) * pow(now, fade);
    float opacity = colorShare * (1.0 - pow(through, density * share));
    // What the star adds to it: its colour towards white, and as it is
    // translucent, less of what is behind it.
    float glow = sun_sheen(position, normal, through);
    color = min(color + glow * own * STARLIGHT, vec3(1.0));
    opacity = min(opacity * (1.0 + glow), 1.0);
    fragColor = vec4(through_air(color, position), opacity);
    // Left out as a whole, never one vertex of it: its triangles would be torn.
    float faceOpacity = colorShare * (1.0 - pow(through, density * faceShare));
    fragPosition = position;
    // The drops are lit from above, whichever way the wall faces.
    streakLight = streaks > 0 ? light(position, normalize(position), 1.0) : lit;
    // They come and go with the face: one that is there has some colour.
    streakOpacity *= mix(faceBefore.a > 0.0 ? 1.0 : 0.0, faceColor.a > 0.0 ? 1.0 : 0.0, fade);
    // Where it leaves some out, those a little over leastOpacity are drawn
    // in some of their pixels, more the more opaque they are.
    hiding = leastOpacity > 0.0 ? clamp((faceOpacity - leastOpacity) / CLOUD_HIDING_RAMP + 0.5, 0.0, 1.0) : 1.0;
    gl_Position = hiding <= 0.0 ? vec4(2.0, 2.0, 2.0, 1.0) : mvp * vec4(position, 1.0);
    gl_Position.z += 2.0e-4 * gl_Position.w;
}
