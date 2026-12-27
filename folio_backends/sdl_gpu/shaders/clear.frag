#version 450
// Empties a part of the layer. The scissor says which part.
layout(location = 0) out vec4 fragColor;
void main() { fragColor = vec4(0.0); }
