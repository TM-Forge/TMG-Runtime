#version 450
layout(location = 0) in vec2 inCorner;
layout(location = 1) in vec4 inRect;
layout(location = 2) in vec4 inUV;
layout(location = 3) in vec4 inParams;
layout(location = 4) in vec4 inColor;

layout(push_constant) uniform PushConstants {
  vec2 canvasSize;
} pc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;

void main() {
  vec2 pos = inRect.xy + inCorner * inRect.zw;
  vUV = mix(inUV.xy, inUV.zw, inCorner);
  vec2 center = inRect.xy + inRect.zw * 0.5;
  pos = (pos - center) * inParams.y;
  float rad = inParams.x * 3.14159265 / 180.0;
  float c = cos(rad);
  float s = sin(rad);
  pos = vec2(pos.x * c - pos.y * s, pos.x * s + pos.y * c) + center;
  float px = (pos.x / pc.canvasSize.x) * 2.0 - 1.0;
  float py = 1.0 - (pos.y / pc.canvasSize.y) * 2.0;
  gl_Position = vec4(px, py, 0.0, 1.0);
  vColor = vec4(inColor.rgb, inColor.a * inParams.z);
}
