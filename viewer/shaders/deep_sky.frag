// The clouds, rain and snow of the deep planet as a volume of cells
// (deep_clouds.hpp): the way of each pixel's ray through them, from the eye
// to the ground or the sky, cell by cell.
//
// The cells are in grids of 128³ around the eye, each level's twice as large
// as the one before's, laid one over the other in `cells` (level k from
// z = 128·k): how dense, of what kind, and how much of the sun's and the
// sky's light reaches them. A ray goes through the finest while within it,
// two cells from its sides, then through the next. Each column of a grid
// (`columns`) has the lowest and highest of its cells that hold anything:
// the ray passes over the rest a column at a time, and goes cell by cell
// only where there is weather.
//
// Near the eye, the first kNearCells of the finest cells, the cells are too
// large to be seen as cells: there each blends into the next, and the ray
// goes through them in short steps. Else the eye in a cell, or by one,
// would see its sides as planes across the whole window.
//
// Each cell lets through exp(−σ·d) of the light behind it over the way d
// the ray goes in it (Beer–Lambert), σ its kind's most (`sigma`) times its
// density; so a thin edge is faint and a thick core hides what is behind it.
// What it sends to the eye is the light it scatters: the sun's that reaches
// it, more ahead of the sun, and the sky's. So the clouds are bright on
// their tops and sides to the sun and dark under, and darker the deeper
// they are. Rain and snow are lit by the sky alone. Far ones fade into the
// sky through the air as the ground does (deep_air.glsl).
in vec2 uv;
uniform sampler3D cells;
uniform sampler2D columns;
uniform sampler2D opaqueDepth;
uniform int levels;
uniform vec3 corner[7];     // of each grid's first cell, from the eye (m)
uniform float cellSize[7];  // m
uniform vec3 east[7];       // each grid's axes
uniform vec3 north[7];
uniform vec3 upAxis[7];
uniform float sigma[18];    // by kind (kSkySigma)
uniform vec3 camRight;
uniform vec3 camUp;
uniform vec3 camAhead;
uniform float tanHalf;      // of half the window's height's angle
uniform float aspect;
uniform float logFar;
uniform vec3 skyColor;
out vec4 finalColor;

const int kSide = 128;
const int kMostSteps = 600;  // a level's
const float kNearCells = 3.0;
const int kNearSteps = 24;
const int kRainKind = 16;
// The colour of each kind.
const vec3 kTint[18] = vec3[18](
    vec3(1.0), vec3(1.0), vec3(1.0), vec3(1.0), vec3(0.97), vec3(0.95), vec3(0.9), vec3(0.95), vec3(0.93),
    vec3(1.0), vec3(0.95), vec3(1.0), vec3(1.0), vec3(1.0), vec3(1.0), vec3(1.0),
    vec3(0.62, 0.65, 0.70),   // rain
    vec3(0.95, 0.96, 0.98));  // snow

vec3 sun_light;
vec3 sky_light;
float ahead;  // more of the sun's light scattered ahead of it
vec3 ray;     // the pixel's direction

/// What weather of a kind, reached by those shares of the sun's and the
/// sky's light, sends to the eye from t away.
vec3 light_of(int kind, float from_sun, float from_sky, float t) {
    vec3 light = kind >= kRainKind ? kTint[kind] * sky_light * (0.6 + 0.4 * from_sky)
                                   : kTint[kind] * (sun_light * from_sun * ahead + sky_light * (0.35 + 0.65 * from_sky));
    return through_air(light, ray, t, height_along(ray, t));
}

/// At p (in level 0's cells), each cell blending into the next's: σ, the
/// shares of the light, and the kind of the cell that gives the most σ.
float blended(vec3 p, out int kind, out float from_sun, out float from_sky) {
    vec3 q = p - 0.5;
    ivec3 c = ivec3(floor(q));
    vec3 f = q - vec3(c);
    float total = 0.0, most = 0.0;
    from_sun = 0.0;
    from_sky = 0.0;
    kind = 0;
    for (int i = 0; i < 8; ++i) {
        ivec3 o = ivec3(i & 1, (i >> 1) & 1, (i >> 2) & 1);
        ivec3 at = c + o;
        if (any(lessThan(at, ivec3(0))) || any(greaterThanEqual(at, ivec3(kSide)))) continue;
        vec4 v = texelFetch(cells, at, 0);
        int k = int(v.g * 255.0 + 0.5);
        vec3 w = mix(1.0 - f, f, vec3(o));
        float s = sigma[k] * v.r * w.x * w.y * w.z;
        total += s;
        from_sun += s * v.b;
        from_sky += s * v.a;
        if (s > most) {
            most = s;
            kind = k;
        }
    }
    if (total > 0.0) {
        from_sun /= total;
        from_sky /= total;
    }
    return total;
}

vec3 safe(vec3 d) { return mix(d, sign(d) * 1e-9 + vec3(1e-12), lessThan(abs(d), vec3(1e-9))); }

vec3 in_cells(vec3 v, int k) { return vec3(dot(v, east[k]), dot(v, north[k]), dot(v, upAxis[k])) / cellSize[k]; }

void main() {
    vec3 dir = normalize(camAhead + (uv.x * 2.0 - 1.0) * tanHalf * aspect * camRight + (uv.y * 2.0 - 1.0) * tanHalf * camUp);
    ray = dir;
    float depth = texture(opaqueDepth, uv).r;
    float far = exp2(depth * logFar) - 1.0;

    // As deep.frag's: day, and the sun's own light while it is up.
    float day = smoothstep(-0.105, 0.035, dot(eyeUp, sunDir));
    float risen = smoothstep(-0.01, 0.02, dot(eyeUp, sunDir));
    sun_light = vec3(1.0, 0.96, 0.9) * risen * 0.95;
    sky_light = skyColor * 0.9 + vec3(0.05) * day;
    ahead = 0.85 + 0.9 * pow(max(dot(dir, sunDir), 0.0), 8.0);

    float through_all = 1.0;
    vec3 color = vec3(0.0);

    // Near the eye: the cells blending into each other.
    float t = min(kNearCells * cellSize[0], far);
    {
        vec3 o = in_cells(-corner[0], 0);
        vec3 d = in_cells(dir, 0);
        float dt = t / float(kNearSteps);
        for (int i = 0; i < kNearSteps && through_all > 0.02; ++i) {
            float tm = (float(i) + 0.5) * dt;
            int kind;
            float from_sun, from_sky;
            float s = blended(o + d * tm, kind, from_sun, from_sky);
            if (s <= 0.0) continue;
            float a = 1.0 - exp(-s * dt);
            color += through_all * a * light_of(kind, from_sun, from_sky, tm);
            through_all *= 1.0 - a;
        }
    }

    for (int k = 0; k < levels && through_all > 0.02 && t < far; ++k) {
        vec3 o = in_cells(-corner[k], k);
        vec3 d = safe(in_cells(dir, k));
        // Within it two cells from its sides.
        vec3 exits = (mix(vec3(2.0), vec3(float(kSide - 2)), step(0.0, d)) - o) / d;
        float end = min(min(min(exits.x, exits.y), exits.z), far);
        for (int step_ = 0; step_ < kMostSteps && t < end && through_all > 0.02; ++step_) {
            float eps = 0.01 + t * 2e-6;
            vec3 p = o + d * (t + eps);
            ivec3 c = clamp(ivec3(floor(p)), ivec3(0), ivec3(kSide - 1));
            vec3 next = (vec3(c) + step(0.0, d) - o) / d;
            float out_of_column = min(next.x, next.y);
            vec2 held = texelFetch(columns, ivec2(c.x, c.y + kSide * k), 0).rg * 255.0;
            float lowest = floor(held.r + 0.5), highest = floor(held.g + 0.5);
            if (highest <= lowest) {  // an empty column
                t = max(out_of_column, t + eps);
                continue;
            }
            if (float(c.z) < lowest || float(c.z) >= highest) {
                // Under or over its weather: to where the ray meets it in
                // the column, if it does.
                float meet = (d.z > 0.0 && float(c.z) < lowest) ? (lowest - o.z) / d.z
                           : (d.z < 0.0 && float(c.z) >= highest) ? (highest - o.z) / d.z
                           : 1e30;
                t = max(min(meet, out_of_column), t + eps);
                continue;
            }
            float leave = max(min(min(out_of_column, next.z), end), t + eps);
            vec4 v = texelFetch(cells, ivec3(c.x, c.y, c.z + kSide * k), 0);
            if (v.r > 0.0) {
                int kind = int(v.g * 255.0 + 0.5);
                float a = 1.0 - exp(-sigma[kind] * v.r * (leave - t));
                color += through_all * a * light_of(kind, v.b, v.a, t);
                through_all *= 1.0 - a;
            }
            t = leave;
        }
        t = max(t, end);
    }
    finalColor = vec4(color, 1.0 - through_all);
}
