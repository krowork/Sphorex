in vec3 fragPosition;
uniform vec4 edgeColor;
out vec4 finalColor;
void main() { finalColor = vec4(through_air(edgeColor.rgb, fragPosition), edgeColor.a); }
