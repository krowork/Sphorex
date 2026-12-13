#version 330
// The sky: one triangle over the whole window.
uniform vec3 ahead;
uniform vec3 right;  // as long as from the middle of the window to its side, at a distance of 1
uniform vec3 above;  // the same, to its top
out vec3 fragDirection;
void main() {
    vec2 at = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    fragDirection = ahead + at.x * right + at.y * above;
    gl_Position = vec4(at, 0.0, 1.0);
}
