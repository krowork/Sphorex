// The streaks: an animated texture of rain or snow (frames one under the
// other), over the colour of the face, on both sides of the rain's walls; the
// faces themselves only from the front. Those of faces too far to be told
// apart go away.
in vec4 fragColor;
in vec3 fragPosition;
in vec2 streakPlace;
in float streakOpacity;
in float streakTile;
in vec3 streakLight;
flat in int streakKind;
flat in float hiding;
uniform sampler2D rainMap;
uniform sampler2D snowMap;
uniform int rainFrames;
uniform int snowFrames;
uniform float streakTime;  // seconds
uniform float streakShare; // of the streaks: none from orbit, all on the surface
out vec4 finalColor;

// Threshold of this pixel in a 4 × 4 Bayer matrix, in (0, 1): the same
// pixels each frame, so a share of them that changes slowly does not flicker.
float bayer(vec2 pixel) {
    ivec2 p = ivec2(pixel) % 4;
    const int m[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return (float(m[4 * p.y + p.x]) + 0.5) / 16.0;
}

void main() {
    if (hiding < 1.0 && bayer(gl_FragCoord.xy) >= hiding) discard;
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
