// The far stars: an equirectangular map of the sky, read once per pixel.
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
