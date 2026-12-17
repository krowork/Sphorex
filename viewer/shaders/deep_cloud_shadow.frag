#version 330
// The shadows of the deep planet's clouds, as the sun sees them: a map
// across its rays around the eye (DeepRenderer::draw_cloud_shadow()). Each
// texel is one of its rays, from the sea's level (or some way back along
// it) up past the clouds, through the cells of the sky as deep_sky.frag
// goes through them: in the finest grid that holds the point, a column at
// a time where it is empty and cell by cell where there is weather.
//
// It keeps the share of the sun's light that the cells let through on that
// ray (Beer–Lambert, σ by kind times the density), and the heights of the
// lowest and the highest cells that take any of it: a point of the ground
// over these is in the sun, under them in the shadow (deep.frag).
in vec2 uv;
uniform sampler3D cells;
uniform sampler2D columns;
uniform int levels;
uniform vec3 corner[7];     // of each grid's first cell, from the eye (m)
uniform float cellSize[7];  // m
uniform vec3 east[7];       // each grid's axes
uniform vec3 north[7];
uniform vec3 upAxis[7];
uniform float sigma[18];    // by kind (kSkySigma)
uniform vec3 mapCenter;     // from the eye (m)
uniform vec3 mapU;          // half the map across, each way (m)
uniform vec3 mapV;
uniform vec3 sunDir;
uniform vec3 eyeUp;
uniform float eyeHeight;    // over the sea (m)
uniform float seaRadius;    // m
uniform float ceiling;      // no weather over this height (m); the heights kept are shares of it
uniform float backReach;    // the rays start at most this far back from the map (m)
out vec4 finalColor;

const int kSide = 128;
const int kMostSteps = 700;
const float kOpaque = 7.0;  // optical depth past which nothing is let through

vec3 safe(vec3 d) { return mix(d, sign(d) * 1e-9 + vec3(1e-12), lessThan(abs(d), vec3(1e-9))); }

vec3 in_cells(vec3 v, int k) { return vec3(dot(v, east[k]), dot(v, north[k]), dot(v, upAxis[k])) / cellSize[k]; }

/// Over the sea, of a point from the eye, on the curved planet.
float height_of(vec3 p) {
    float up = dot(p, eyeUp);
    vec3 side = p - up * eyeUp;
    return eyeHeight + up + dot(side, side) / (2.0 * seaRadius);
}

/// The finest grid that holds the point two cells from its sides, or -1.
int level_of(vec3 p) {
    for (int k = 0; k < levels; ++k) {
        vec3 q = in_cells(p - corner[k], k);
        if (all(greaterThanEqual(q, vec3(2.0))) && all(lessThan(q, vec3(float(kSide - 2))))) return k;
    }
    return -1;
}

void main() {
    vec3 start = mapCenter + (uv.x * 2.0 - 1.0) * mapU + (uv.y * 2.0 - 1.0) * mapV;
    float rise = dot(sunDir, eyeUp);
    // From the sea's level on its ray, or as far back as it is worth.
    float back = clamp(height_of(start) / max(rise, 1e-3), 0.0, backReach);
    vec3 from = start - sunDir * back;

    float depth = 0.0;
    float lowest_m = ceiling, highest_m = 0.0;
    float t = 0.0;
    for (int i = 0; i < kMostSteps && depth < kOpaque; ++i) {
        vec3 p = from + sunDir * t;
        if (height_of(p) > ceiling) break;
        int k = level_of(p);
        if (k < 0) break;
        vec3 o = in_cells(p - corner[k], k);
        vec3 d = safe(in_cells(sunDir, k));
        ivec3 c = ivec3(floor(o));
        vec3 next = (vec3(c) + step(0.0, d) - o) / d;  // m to the cell's sides
        float eps = 0.01 * cellSize[k];
        float out_of_column = max(min(next.x, next.y), eps);
        vec2 held = texelFetch(columns, ivec2(c.x, c.y + kSide * k), 0).rg * 255.0;
        float low = floor(held.r + 0.5), high = floor(held.g + 0.5);
        if (high <= low) {  // an empty column
            t += out_of_column;
            continue;
        }
        if (float(c.z) < low || float(c.z) >= high) {
            // Under its weather: to where the ray meets it in the column, if it does.
            float meet = (d.z > 0.0 && float(c.z) < low) ? (low - o.z) / d.z : 1e30;
            t += max(min(meet, out_of_column), eps);
            continue;
        }
        float leave = max(min(out_of_column, next.z), eps);
        vec4 v = texelFetch(cells, ivec3(c.x, c.y, c.z + kSide * k), 0);
        if (v.r > 0.0) {
            int kind = int(v.g * 255.0 + 0.5);
            float s = sigma[kind] * v.r;
            if (s > 0.0) {
                depth += s * leave;
                float h = height_of(p);
                lowest_m = min(lowest_m, h);
                highest_m = max(highest_m, h);
            }
        }
        t += leave;
    }
    if (highest_m < lowest_m) lowest_m = highest_m = 0.0;
    finalColor = vec4(exp(-depth), clamp(lowest_m / ceiling, 0.0, 1.0), clamp(highest_m / ceiling, 0.0, 1.0), 1.0);
}
