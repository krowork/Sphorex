#version 330
// What the deep planet draws over the whole window (deep_background.frag,
// deep_rays.frag): one triangle over it, of no vertices of its own.
out vec2 uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
