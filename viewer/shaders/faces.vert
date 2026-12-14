#version 330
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
// planet sends one colour per cell; each vertex has its cell's index and,
// over it (from bit 20), how many cells of water there are from its cell
// down to the ground (SceneCell::water_shells).
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec4 vertexNormal;
layout(location = 2) in float vertexCell;
uniform mat4 mvp;
uniform sampler2D cellColors;
out vec3 fragPosition;
out vec3 fragNormal;
out vec4 fragColor;
out float fragWaterShells;
void main() {
    fragPosition = vertexPosition;
    fragNormal = vertexNormal.xyz;
    int bits = int(vertexCell);
    int cell = bits & 0xFFFFF;
    fragWaterShells = float(bits >> 20);
    int width = textureSize(cellColors, 0).x;
    fragColor = texelFetch(cellColors, ivec2(cell % width, cell / width), 0);
    gl_Position = mvp * vec4(vertexPosition, 1.0);
    gl_Position.z += 2.0e-4 * gl_Position.w;
}
