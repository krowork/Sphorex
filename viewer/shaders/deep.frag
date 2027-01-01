// Opaque faces (mode 0), water (mode 1), the cells of the sky (mode 2:
// clouds, rain and snow, deep_clouds.hpp) and the streaks of the rain or
// snow around the eye (mode 3) of the deep planet.
//
// Depth: the distance from the eye on a logarithmic scale, so that a depth
// buffer of 24 bits keeps a part in a million from 5 cm to 10^8 m.
//
// Water is drawn after the rest, from both sides, blended. It is tested by
// hand against the depths of what was drawn (opaqueDepth), and lets through
// what is behind it as light through water does (Beer-Lambert): exp(-σ·d)
// over the way d from its face to what is behind it, σ being greater in the
// rivers and lakes than in the sea. Seen from under it, the
// eye's own water dims everything by the way to it (underwater), and so does
// the cloud the eye is in (haze). Its waves are a texture (water_waves()).
//
// The cells of the sky are tested against the ground drawn as if a cell of
// it nearer (groundCell): its cells grow with the distance, to kilometres
// thick from orbit, and their tops may be as much over the true ground,
// over the clouds.
//
// The faces of the clouds' blocks are blended over all, each of the colour
// and opacity of its genus (skyLook), lit by the sun on their tops and
// sides, by what the clouds towards the sun leave them. What the clouds
// shade is darker too, whichever way it faces: under a layer, the walls of
// the steps of its base and the faces under them are alike, or each step
// would be a dark patch by a light one. Near the eye they fade out, from
// kCloudClearM to kCloudWholeM, as blocks of tens of metres would stand as
// flat walls around it: what is near is the haze of the cloud around the
// eye (`haze`, which thickens as it nears one). The ground and the water
// get the sun that the clouds and the terrain leave them
// (deep_shadows.glsl).
//
// What is far fades into the sky of its direction through the air
// (deep_air.glsl), unless the eye is under the water. The ground does as at
// its true height: its chunk's top stands overGround over it, kilometres in
// the coarse cells seen from orbit, and the air thins out within that, or
// next to a finer chunk it would look of another tone. The sea's ice is at
// the sea's level in all of them.
//
// The snow of the season (`snowy`) lies on what looks up to the sky: not on
// what the mesh marks as sheltered (kShelteredMark, deep_mesh.hpp), nor on
// the materials of one's own. Each cell near the eye is covered a little
// sooner or later than those around it.
//
// In the corners of the ground less of the sky's light comes in: each vertex
// tells how much of what is around it is solid (Occlusion in deep_mesh.hpp).
// The sun's own light is its shadows' to take.
//
// Each writes too how far it is (seenDepth: as its depth, but of its true
// distance), blended as its colour is, so that the clouds count by their
// opacity over the ground behind them: what deep_blur.frag blurs by.
in vec3 rel;
in vec3 normal;
in vec3 laid;        // rel and normal, for the textures: of what falls, as where it was (deep.vert)
in vec3 laidNormal;
in vec3 up;
in float elevation;
in vec3 inCell;  // the columns and the layer of its chunk's grid (deep.vert)
flat in float cellSeed;
in float occluded;   // how much of what is around the corner hides the sky, 0 to 1 (deep_mesh.hpp)
flat in int marked;  // the contents, marked if sheltered (deep_mesh.hpp)
uniform int mode;
uniform vec3 skyColor;
uniform float logFar;       // log2(1 + farthest distance)
uniform vec4 underwater;    // water colour, and σ (1/m) if the eye is in water, else 0
uniform vec3 waterColor;
uniform float waterSigma;   // of the sea (1/m)
uniform float freshSigma;   // of rivers and lakes, murkier with what they carry (1/m)
uniform sampler2D opaqueDepth;
uniform vec2 screenSize;
uniform vec3 materialColors[121];  // where material_index() says (material_colors.hpp)
uniform vec3 eyeGrain;  // the eye's place modulo 4096 m: where the grain of the cells is fixed
uniform vec4 haze;       // colour of the cloud the eye is in, and its σ (1/m; 0 out of any)
uniform float groundCell;  // the ground's largest cells per metre from the eye (m/m)
flat in float overGround;  // how far the top of the chunk's ground stands over the true one (m; mode 0)
// The clouds by their contents less 32: of each genus (clouds::CloudGenus),
// then rain and snow; colour and opacity.
uniform vec4 skyLook[18];
// While one sky of clouds fades into the next (mode 2), the share of the
// depth of their cells (−log of what they let through) drawn: of the new
// sky's chunks that the last had not, how far the fade is; of the last's
// that the new has not, the rest. So where both have the same cloud, the
// two let through what it does, and the rest come and go.
uniform float depthShare;  // 1 for all others
// The textures of the materials (material_textures.hpp), by their number:
// each multiplies its colour by twice what it holds.
uniform sampler2DArray materialTextures;
// Of what falls (falling_cells.hpp): the share of the pixels it is drawn in,
// from one to another of an even pattern, so that where it was and where it
// goes are drawn in one or the other each, and never both nor none (0 and 0:
// all).
uniform vec2 drawnShare;
uniform float textureShare;  // how much of them is seen: less in fine cells (cell_tones.hpp)
uniform int ownTextures;  // the first of the materials from 128 on
uniform int textured;  // 0: none
uniform ivec3 leaves;    // the materials that are leaves, by bit
flat in float cellThick;
// How the ground is lit (theme.hpp's ThemeLight).
uniform vec2 skyLight;        // the light of the sky at night, and what the day adds
uniform float sunShare;       // of the sun's
uniform vec2 grainLight;      // of the darkest cell, and how much lighter one may be
uniform float overhangLight;  // what is left to a face that looks down
uniform float cornerLight;    // what is left of the sky's in the most occluded corner
uniform float plantsOnWalls;  // the share of the plants on the walls of their layer
layout(location = 0) out vec4 finalColor;
layout(location = 1) out vec4 seenDepth;

// The corners of the cells are darkened whole up to here, and not from here on
// (m): farther the cells are larger, and so would their shade be.
const float kCornersM = 120.0, kCornersEndM = 300.0;
const float kSnowSlope = 0.45, kSnowFlat = 0.75;  // the snow slides off what is steeper, and lies whole from here
const float kLeafSnow = 0.75;   // of it that stays on the leaves
const float kCloudClearM = 15.0;
const float kCloudWholeM = 150.0;

// Where the colour of a cell's material is: the library's (terrain::DeepMaterial)
// by their number, those from 128 on after them, and the last for the rest.
const int kLibraryColors = 88;
int material_index(int contents) {
    return contents < 128 ? min(contents, kLibraryColors - 1) : min(contents - 128 + kLibraryColors, 120);
}

// The colours of the seasons (seasons.hpp, whose season_shares() this is): a
// row of materialColors for each, and the waves of the temperature of each
// place, by its longitude and the sine of its latitude.
uniform int seasonal;            // 0: one colour all the year
uniform sampler2D seasonColors;  // spring, summer, autumn, winter
uniform sampler2D seasonWaves;   // mean, cosine and sine (deg C), and rain (mm a day)
uniform sampler2D seasonHeights; // of the relief, over the sea (m)
uniform vec2 yearTurn;           // the cosine and the sine of the turn of the year
uniform float lapse;             // deg C a metre
const float SUMMER_C = 14.0, WINTER_C = 4.0;
const float SUMMER_SWING = 0.5, WINTER_SWING = 0.6;
const float NO_SEASONS_C = 1.5, SEASONS_C = 4.0;
const float THICK_M = 100.0;  // in thinner cells their tops are the ground's height
/// The wave of a place, its mean at the height of the ground there: of thick
/// cells, height_in_cell() (seasons.hpp).
vec4 season_wave(vec3 place, float height) {
    vec2 at = vec2(atan(place.y, place.x) / 6.28318530718, 0.5 + 0.5 * place.z);
    float row = 0.5 / float(textureSize(seasonWaves, 0).y);  // not over a pole to the other
    at.y = clamp(at.y, row, 1.0 - row);
    vec4 wave = textureLod(seasonWaves, at, 0.0);
    if (cellThick > THICK_M) {
        float relief = textureLod(seasonHeights, at, 0.0).r;
        height = clamp(relief, height - 0.5 * cellThick, height + 0.5 * cellThick);
    }
    wave.x -= lapse * max(height, 0.0);
    return wave;
}
/// Of spring, summer, autumn and winter; what is left to 1, of none.
vec4 season_shares(vec4 wave) {
    float mean = wave.x;
    float swing = max(length(wave.yz), 1e-3);
    float now = mean + dot(wave.yz, yearTurn);
    float rising = (wave.z * yearTurn.x - wave.y * yearTurn.y) / swing;
    float summerC = min(SUMMER_C, mean + SUMMER_SWING * swing);
    float winterC = min(WINTER_C, summerC - WINTER_SWING * swing);
    float warmth = (now - winterC) / (summerC - winterC);
    float summer = smoothstep(0.5, 1.0, warmth), winter = 1.0 - smoothstep(0.0, 0.5, warmth);
    float between = 1.0 - summer - winter;
    float spring = smoothstep(-0.4, 0.4, rising);
    return smoothstep(NO_SEASONS_C, SEASONS_C, swing) * vec4(between * spring, summer, between * (1.0 - spring), winter);
}
// The snow of the season (seasons.hpp, whose snowpack_mm() and snow_cover()
// these are).
uniform int snowy;      // 0: none
uniform vec3 snowRule;  // the snow temperature (deg C), the melt (mm per degree-day) and the year (days)
const float FIRN_YEARS = 10.0, BARE_MM = 2.0, WHOLE_MM = 25.0;
const float PI = 3.14159265359;
const int kShelteredMark = 168;
const int kSnow = 11;  // terrain::DeepMaterial::Snow
const int kSeaIce = 42;     // terrain::DeepMaterial::SeaIce
/// Melted from the start of the thaw to `to`, over the melt of a radian of the year.
float melted(float to, float thaw, float swing, float over) {
    return swing * (sin(to) + sin(thaw)) + over * (to + thaw);
}
float snowpack_mm(vec4 wave) {
    float swing = max(length(wave.yz), 1e-3);
    float theta = atan(wave.y * yearTurn.y - wave.z * yearTurn.x, dot(wave.yz, yearTurn));
    float over = wave.x - snowRule.x;
    float thaw = acos(clamp(-over / swing, -1.0, 1.0));
    float days = snowRule.z / (2.0 * PI);
    float frost = 2.0 * (PI - thaw);
    float gain = max(wave.w, 0.0) * days * frost;
    if (gain <= 0.0) return 0.0;
    float melt = snowRule.y * days;
    float left = max(0.0, gain - melt * melted(thaw, thaw, swing, over));
    float firn = FIRN_YEARS * left;
    if (abs(theta) < thaw) return firn + max(0.0, gain - melt * melted(theta, thaw, swing, over));
    float since = theta >= 0.0 ? theta - thaw : theta + 2.0 * PI - thaw;
    return firn + left + (gain - left) * since / frost;
}
vec3 material_color(int m, vec4 shares) {
    if (seasonal == 0) return materialColors[m];
    vec3 color = (1.0 - dot(shares, vec4(1.0))) * materialColors[m];
    for (int s = 0; s < 4; ++s) color += shares[s] * texelFetch(seasonColors, ivec2(m, s), 0).rgb;
    return color;
}

// The tones of the cells (cell_tones.hpp): near the eye each cell multiplies its
// material's colour by one of kToneRows, and the ground leans to one side or
// the other of it in patches some metres wide (`patches`), by what the row after them
// says. Both are 1 on average and fade into it: the tones where a cell is
// hardly a pixel or is far, the patches farther.
uniform sampler2D materialTones;
uniform float toneShare;  // how strong the tones are: less in coarse cells
const int kToneRows = 12;
const float kToneM = 100.0, kToneEndM = 250.0;    // whole up to here, and gone from here
const float kPatchesM = 150.0, kPatchesEndM = 600.0;
const float kPatchesCubeM = 128.0;  // the side of `patches`: 4096 m are a whole number of them, as eyeGrain wraps
uniform sampler3D patches;
uint mix_bits(uvec3 v) {
    uint h = v.x * 0x8DA6B343u ^ v.y * 0xD8163841u ^ v.z * 0xCB1AB31Fu;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return h ^ (h >> 15);
}
/// What a material's colour is multiplied by, in a cell of these bits and a
/// patch this far to a side.
vec3 material_tone(int m, uint bits, float share, float patched) {
    vec3 tone = vec3(1.0);
    if (share > 0.0) tone = mix(tone, texelFetch(materialTones, ivec2(m, int(bits % uint(kToneRows))), 0).rgb, share);
    if (patched != 0.0) tone *= 1.0 + patched * texelFetch(materialTones, ivec2(m, kToneRows), 0).rgb;
    return tone;
}

float hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }

// The texture of a material where the eye sees it, 1 where it is too far to
// tell, and how solid it is there. It stays where it is on the ground as the eye moves, and is read once.
//
// A top's is laid flat along the axis of the world nearest to the up. Aslant
// to that axis it would be stretched, up to 1.7 times: a matrix undoes it,
// I + g gT / (w (1 + w)), of the up's part along the axis, w, and the rest of
// it, g.
//
// A wall's stands upright: down it goes the height, and across it the place
// on the sea's sphere under it (eyeFoot), by the axis of the world that
// changes most along the wall. Both are scaled to the metres along the face.
//
// The axes, the matrix and the scales go by steadyUp, the same for all the
// picture and from one frame to the next: by the up at each pixel, which in
// floats comes and goes by half a metre on the ground as the eye moves, they
// would change along lines on it that would jump with it. It follows the eye
// every some 20 km; the pattern may then change, once.
//
// The scales and the matrix go in steps of 1 / kScaleSteps, so that the
// 4096 m the places wrap by stay a whole number of tiles.
uniform vec3 eyeFoot;     // the point of the sea's sphere under the eye, modulo 4096 m
uniform vec3 steadyUp;    // the up near the eye
uniform float eyeTall;    // the eye's height over the sea, modulo 4096 m
uniform float footScale;  // metres on that sphere per metre across at the eye's height
const float kTileM = 2.0;       // metres across a texture (4096 of them a whole number of times)
const float kScaleSteps = 16.0;
const float kTextureM = 60.0;   // whole up to here
const float kTextureEndM = 150.0;  // gone from here
// `tile` is the metres across it, a power of 2 up to 256 for the same reason,
// and it fades out from `whole` metres away to `gone`. It is moved by `drift`
// (in textures), on a wall down it by the first of its two, and a top's is
// carried so many metres along the ground.
vec3 relDx, relDy;  // how laid changes from a pixel to the next: main() takes them, out of any branch
vec4 material_texture(int material, vec3 n, float flatness, float dist, float tile, float whole, float gone,
                      vec2 drift, vec3 carried) {
    vec3 dx = relDx, dy = relDy;
    float share = 1.0 - smoothstep(whole, gone, dist);
    if (textured == 0 || share <= 0.0) return vec4(1.0);
    bool top = abs(flatness) > 0.95;
    vec3 across = cross(steadyUp, n);  // along the wall, as long as the sine of its slope
    float steep = max(length(across), 0.1);
    vec3 a = abs(top ? steadyUp : across / steep);
    // Of two axes as near, always the first: a wall at 45 degrees to both
    // would else take now one, now the other, by the last bit of its normal.
    vec3 b = a * vec3(1.0002, 1.0001, 1.0);
    vec3 axis = b.x >= b.y && b.x >= b.z ? vec3(1.0, 0.0, 0.0) : b.y >= b.z ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
    vec2 at, atDx, atDy;
    if (top) {
        vec3 p = eyeGrain + laid - carried;
        vec2 g;
        if (axis.x > 0.0) { at = p.yz; atDx = dx.yz; atDy = dy.yz; g = steadyUp.yz; }
        else if (axis.y > 0.0) { at = p.xz; atDx = dx.xz; atDy = dy.xz; g = steadyUp.xz; }
        else { at = p.xy; atDx = dx.xy; atDy = dy.xy; g = steadyUp.xy; }
        float w = dot(a, axis);
        vec3 m = round(kScaleSteps * vec3(g * g, g.x * g.y) / (w * (1.0 + w))) / kScaleSteps;
        mat2 unstretched = mat2(1.0 + m.x, m.z, m.z, 1.0 + m.y);
        at = unstretched * at;
        atDx = unstretched * atDx;
        atDy = unstretched * atDy;
    } else {
        vec2 scale = round(kScaleSteps / vec2(dot(a, axis), steep)) / kScaleSteps;
        vec3 level = (axis - dot(axis, eyeUp) * eyeUp) * footScale;  // of what lies across, its part along the axis
        at = (vec2(dot(eyeFoot, axis), eyeTall) + vec2(dot(laid, level), dot(laid, eyeUp))) * scale;
        atDx = vec2(dot(dx, level), dot(dx, eyeUp)) * scale;
        atDy = vec2(dot(dy, level), dot(dy, eyeUp)) * scale;
    }
    vec2 moved = at / tile + (top ? drift : vec2(0.0, drift.x));
    vec4 texel = textureGrad(materialTextures, vec3(moved, float(material)), atDx / tile, atDy / tile);
    return mix(vec4(1.0), vec4(2.0 * texel.rgb, texel.a), share);
}

// The waves of the water, 1 on average: its texture at three sizes, so that
// none is seen to repeat. The larger reach farther. Each drifts its own way
// (wave_drift(), material_textures.hpp).
const int kWater = 1;  // terrain::DeepMaterial::Water
const vec3 kWavesM = vec3(4.0, 32.0, 256.0);  // metres across each
const vec3 kWavesFar = vec3(1.0, 8.0, 16.0);  // times as far as the other textures
const float kCrestLight = 0.8;  // of the sky's in a crest twice as light, over any bottom
uniform vec3 wavesAlong, wavesAcross;  // how far each has drifted, in textures
vec3 water_waves(vec3 n, float flatness, float dist) {
    vec3 waves = vec3(1.0);
    for (int i = 0; i < 3; ++i) {
        waves *= material_texture(kWater, n, flatness, dist, kWavesM[i], kWavesFar[i] * kTextureM,
                                  kWavesFar[i] * kTextureEndM, vec2(wavesAlong[i], wavesAcross[i]), vec3(0.0)).rgb;
    }
    return waves;
}

// The waves of a river, which run with it. As the water does not run alike
// all over, what it carries would be drawn out more and more: each size is
// carried for a period (kRiverS, material_textures.hpp) and begins again,
// twice over, half a period apart, each unseen as it begins. Between the two
// they would be fainter: their mean is made as strong as one.
const float kFlowLean = 1.0 / 3.0;  // of the normal, for each m/s (deep_mesh.hpp)
const float kStillFlow = 0.05, kRunningFlow = 0.2;  // m/s: from the sea's waves to a river's
const vec3 kRiverS = vec3(3.0, 6.0, 12.0);
uniform vec3 riverPhase;
vec3 river_waves(vec3 n, float dist, vec3 flow) {
    vec3 waves = vec3(1.0);
    for (int i = 0; i < 3; ++i) {
        float whole = kWavesFar[i] * kTextureM, gone = kWavesFar[i] * kTextureEndM;
        float first = riverPhase[i], second = fract(first + 0.5);
        float share = 1.0 - abs(2.0 * first - 1.0);
        vec3 path = flow * kRiverS[i];
        vec3 a = material_texture(kWater, n, 1.0, dist, kWavesM[i], whole, gone, vec2(0.5, 0.25), path * (first - 0.5)).rgb;
        vec3 b = material_texture(kWater, n, 1.0, dist, kWavesM[i], whole, gone, vec2(0.0), path * (second - 0.5)).rgb;
        waves *= 1.0 + (mix(b, a, share) - 1.0) / length(vec2(share, 1.0 - share));
    }
    return waves;
}

void main() {
    relDx = dFdx(laid);
    relDy = dFdy(laid);
    vec3 cellsWide = fwidth(inCell);  // cells in a pixel
    if (drawnShare.y > 0.0) {
        float at = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))));
        if (at < drawnShare.x || at >= drawnShare.y) discard;
    }
    // The mark of what is sheltered, off the library's materials.
    bool sheltered = mode == 0 && marked >= kShelteredMark;
    int contents = sheltered ? marked - kShelteredMark : marked;
    float dist = length(rel);
    vec3 view = rel / max(dist, 1e-6);
    // A cell of the ground up or down is longer along a slanting ray.
    float tested = mode == 2 ? max(0.0, dist - groundCell * dist / max(abs(dot(view, up)), 0.25)) : dist;
    float depth = log2(1.0 + tested) / logFar;
    gl_FragDepth = depth;
    vec3 n = normalize(normal);
    vec4 texel = vec4(1.0);
    bool bared = false;  // the side of a layer of plants, of soil more than of them
    bool leaf = false;
    if (mode == 0) {
        leaf = contents < 96 && (leaves[contents / 32] >> (contents % 32) & 1) != 0;
        int m = material_index(contents);
        float flatness = dot(n, up);
        bared = flatness < 0.45 && m >= 5 && m <= 10;
        // Past the last texture, the last: a smooth one.
        int layer = bared ? 3 : m < kLibraryColors ? m : ownTextures + m - kLibraryColors;
        vec3 lain = normalize(laidNormal);
        texel = material_texture(layer, lain, dot(lain, up), dist, kTileM, kTextureM, kTextureEndM, vec2(0.0), vec3(0.0));
    } else if (mode == 1) {
        // A river's top leans with its flow (deep_mesh.hpp), but is level.
        float flatness = dot(n, up);
        vec3 flow = vec3(0.0);
        if (flatness > 0.6) {
            flow = (n / flatness - up) / kFlowLean;
            n = up;
            flatness = 1.0;
        }
        float running = smoothstep(kStillFlow, kRunningFlow, length(flow));
        vec3 waves = vec3(1.0);
        if (running < 1.0) waves = water_waves(n, flatness, dist);
        if (running > 0.0) waves = mix(waves, river_waves(n, dist, flow), running);
        texel.rgb = waves;
    }
    // Day from the sun 6° under the horizon to 2° over it (deep_daylight());
    // its own light while it is over it.
    float day = smoothstep(-0.105, 0.035, dot(up, sunDir));
    float risen = smoothstep(-0.01, 0.02, dot(up, sunDir));
    float direct = max(dot(n, sunDir), 0.0) * risen;  // over the clouds
    float lit = mode <= 1 ? sun_through(rel, elevation, sunLight) * (direct > 0.0 || mode == 1 ? terrain_lit(rel, n, true) : 1.0)
              : mode == 2 ? sun_through(rel, elevation, sunLight)
                          : sunLight;
    float sun = direct * lit;                       // under them
    float sky = skyLight.x + skyLight.y * day;  // light of the sky
    vec3 color;
    float alpha = 1.0;
    if (mode >= 2) {
        vec4 look = skyLook[clamp(contents - 32, 0, 17)];
        if (contents >= 48) {
            color = look.rgb * (0.3 + 0.55 * day);  // rain and snow: lit by the sky
        } else {
            float under = mix(0.82, 1.0, lit);  // shaded by the clouds towards the sun
            color = min(look.rgb * (0.5 + 0.3 * day + 0.5 * direct * lit) * under, vec3(1.0));
        }
        alpha = mode == 3 ? min(1.0, 3.0 * look.a) : look.a;  // the streaks of what falls are thin
        if (mode == 2 && contents < 48) alpha *= smoothstep(kCloudClearM, kCloudWholeM, dist);
    } else if (mode == 0) {
        float flatness = dot(n, up);
        vec3 place = eyeGrain + laid;
        float chance = hash(floor(place - 0.01 * laidNormal) + vec3(contents));
        float toned = (1.0 - smoothstep(kToneM, kToneEndM, dist)) *
                      (1.0 - smoothstep(0.35, 0.9, max(cellsWide.x, max(cellsWide.y, cellsWide.z))));
        float patched = 1.0 - smoothstep(kPatchesM, kPatchesEndM, dist);
        uint bits = 0u;
        if (toned > 0.0) {
            uvec3 cell = uvec3(ivec3(floor(inCell)) + ivec3(64, 64, 0));
            bits = mix_bits(uvec3(cell.x | cell.y << 8, cell.z, uint(cellSeed)));
            // How light each is, by cells too; farther, by metres.
            chance = mix(chance, float(bits >> 16) / 65535.0, toned);
        }
        if (patched > 0.0) patched *= 2.0 * textureLod(patches, place / kPatchesCubeM, 0.0).r - 1.0;
        float grain = grainLight.x + grainLight.y * chance;
        // The colour of the material (terrain::DeepMaterial); the sides of a
        // layer of plants show the soil they grow in.
        int m = material_index(contents);
        bool snows = snowy != 0 && !sheltered && contents < 128 && flatness > kSnowSlope;
        vec4 wave = seasonal != 0 || snows ? season_wave(normalize(up), elevation) : vec4(0.0);
        vec4 shares = seasonal != 0 ? season_shares(wave) : vec4(0.0);
        vec3 base = material_color(m, shares);
        base *= mix(vec3(1.0), texel.rgb, textureShare) * material_tone(m, bits, toned * toneShare, patched);
        if (snows) {
            // Each cell by its own chance near the eye; as one from afar.
            float uneven = mix(0.4 + 1.2 * chance, 1.0, smoothstep(kTextureM, kTextureEndM, dist));
            float cover = smoothstep(BARE_MM, WHOLE_MM, snowpack_mm(wave) * uneven);
            cover *= smoothstep(kSnowSlope, kSnowFlat, flatness) * (leaf ? kLeafSnow : 1.0);
            base = mix(base, material_color(kSnow, shares), cover);
        }
        if (bared) base = mix(material_color(3, shares) * material_tone(3, bits, toned * toneShare, patched), base, plantsOnWalls);
        if (flatness < -0.7) base *= overhangLight;
        float corner = occluded * (1.0 - smoothstep(kCornersM, kCornersEndM, dist));
        color = base * grain * (sky * mix(1.0, cornerLight, corner) + sunShare * sun);
    } else {
        float behind = texture(opaqueDepth, gl_FragCoord.xy / screenSize).r;
        if (depth > behind) discard;
        float far = exp2(behind * logFar) - 1.0;
        float path = max(far - dist, 0.0);
        vec3 facing = gl_FrontFacing ? n : -n;
        float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(-view, facing), 0.0), 5.0);
        vec3 deep = waterColor * (sky + 0.6 * day * (0.4 + 0.6 * lit));
        if (underwater.w > 0.0) {
            // From under the water: its top, lit from over it.
            color = mix(deep, skyColor, 0.5) * texel.rgb;
            alpha = 0.5;
        } else {
            // Fresh from a little over the sea's level up.
            float sigma = mix(waterSigma, freshSigma, smoothstep(1.0, 4.0, elevation));
            alpha = 1.0 - exp(-sigma * path);
            vec3 glint = vec3(pow(max(dot(reflect(view, facing), sunDir), 0.0), 200.0)) * day * lit * 4.0;
            // The crests take the sky's light, and show over a shallow bottom too.
            float crest = min(kCrestLight * max(texel.g - 1.0, 0.0), 1.0);
            alpha = max(alpha, fresnel);
            float whole = alpha + crest * (1.0 - alpha);
            color = mix(deep, skyColor, fresnel) * texel.rgb;
            color = mix(color, skyColor, crest * (1.0 - alpha) / max(whole, 1e-3)) + glint;
            alpha = clamp(whole + glint.r, 0.0, 1.0);
        }
    }
    if (underwater.w > 0.0) {
        float through = exp(-underwater.w * dist);
        color = mix(underwater.rgb, color, through);
        if (mode == 1) alpha = mix(1.0, alpha, through);
    } else {
        color = through_air(color, view, dist, mode == 0 && contents != kSeaIce ? elevation - overGround : elevation);
    }
    if (haze.w > 0.0) {
        float through = exp(-haze.w * dist);
        color = mix(haze.rgb, color, through);
        if (mode != 0) alpha = mix(1.0, alpha, through);
    }
    if (mode == 2) alpha = 1.0 - pow(1.0 - alpha, max(depthShare, 1e-3));
    finalColor = vec4(color, alpha);
    seenDepth = vec4(vec3(log2(1.0 + dist) / logFar), alpha);
}
