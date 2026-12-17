#version 330
// The sun of the deep planet, in the sky where nothing was drawn: its disc
// and its glow, over the sky's colour before the clouds are drawn over
// them (deep_sky.frag), so that they hide it as they hide the ground.
//
// The disc is the star's as seen from the planet, though never less than a
// pixel and a half across; its edge is smoothed over a pixel. Around it a
// glow, as the eye sees around a bright light, wide and faint by day, and
// redder and dimmer the lower the sun. Under the horizon of the sea's ball
// (as seen from the eye's height) nothing is drawn: there the ground hides
// it, if the chunks drawn reach that far, and else the planet would.
in vec2 uv;
uniform sampler2D opaqueDepth;
uniform vec3 camRight;
uniform vec3 camUp;
uniform vec3 camAhead;
uniform float tanHalf;   // of half the window's height's angle
uniform float aspect;
uniform float pixel;     // the angle of a pixel (rad)
uniform vec3 sunDir;
uniform float sunAngle;  // angular radius of its disc (rad)
uniform vec3 eyeUp;
uniform float horizon;   // sine of the horizon's height (under 0 over the sea)
out vec4 finalColor;

void main() {
    if (texture(opaqueDepth, uv).r < 1.0) discard;  // the ground is there
    vec3 dir = normalize(camAhead + (uv.x * 2.0 - 1.0) * tanHalf * aspect * camRight + (uv.y * 2.0 - 1.0) * tanHalf * camUp);
    // Under the horizon the planet is there.
    if (dot(dir, eyeUp) < horizon) discard;

    float height = dot(sunDir, eyeUp) - horizon;  // of the sun over the horizon
    float radius = max(sunAngle, 0.75 * pixel);
    // Its share over the horizon, its colour (the air reddens it when low),
    // and how bright it is.
    float risen = smoothstep(-radius, radius, height);
    float low = exp(-max(height, 0.0) / 0.08);
    vec3 color = mix(vec3(1.0), vec3(1.0, 0.55, 0.25), low);
    float strength = risen;
    if (strength <= 0.0) discard;

    float angle = atan(length(cross(dir, sunDir)), dot(dir, sunDir));
    float disc = 1.0 - smoothstep(radius - 0.5 * pixel, radius + 0.5 * pixel, angle);
    float glow = 0.55 * exp(-angle / (3.0 * radius + 2.0 * pixel)) + 0.18 * exp(-angle / 0.12);
    glow *= 1.0 - 0.5 * low;
    // The disc hides the sky behind it; the glow is added to it.
    float a = disc * strength;
    finalColor = vec4(color * (a + glow * (1.0 - disc) * strength), a);
}
