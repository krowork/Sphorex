#version 330
// A puff of an explosion: a ball of fire or dust, thinner towards its edge.
// Of its way through it, from the eye, only what is in front of the scene
// shows: what is nearer hides it, and what stands in it goes into it little by
// little, without an edge.
in vec3 rel;
in vec2 corner;
flat in float radius;
flat in vec4 tint;
uniform sampler2D opaqueDepth;  // deep.frag's: log2(1 + d) / logFar
uniform float logFar;
out vec4 finalColor;  // premultiplied

void main() {
    float out2 = dot(corner, corner);
    if (out2 >= 1.0) discard;
    float behind = exp2(texelFetch(opaqueDepth, ivec2(gl_FragCoord.xy), 0).r * logFar) - 1.0;
    float dist = length(rel);
    float deep = radius * sqrt(1.0 - out2);  // half its way through the ball
    float from = max(0.0, dist - deep);
    float shown = clamp((min(behind, dist + deep) - from) / max(2.0 * deep, 1e-3), 0.0, 1.0);
    float alpha = tint.a * (1.0 - sqrt(out2)) * shown;
    finalColor = vec4(tint.rgb * alpha, alpha);
}
