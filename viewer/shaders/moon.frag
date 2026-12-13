// The moon: over the whole window, as the sky, it finds where the ray of each
// pixel meets the ball of the moon and lights that point from where the star
// really is, so that its phases, its size and its place in the sky are the
// true ones from wherever the camera is. Its depth is that of the point, so
// what is nearer hides it. Lit as the Moon's dust is (Lommel-Seeliger:
// mu0 / (mu0 + mu), which leaves the full moon as bright at its edge as at its
// centre); by the planet's own light where the star does not reach (planet
// shine); dimmed by the planet's shadow, but for the red light that the
// planet's air bends into it. Its markings are fixed to it, so one face
// looks at the planet, rocking as it librates.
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
