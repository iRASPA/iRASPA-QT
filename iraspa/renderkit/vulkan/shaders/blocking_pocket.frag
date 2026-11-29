#version 450
#extension GL_GOOGLE_include_directive : require
#include "uniforms.glsl"

layout(location = 0) in vec3 inN;
layout(location = 1) in vec3 inL;
layout(location = 2) in vec3 inV;
layout(location = 3) in vec4 inModelPosition;

layout(location = 0) out vec4 vFragColor;

void main()
{
  if (clippedByUnitCellPlanes(inModelPosition))
  {
    discard;
  }

  vec3 N = normalize(inN);
  vec3 V = normalize(inV);

  vec3 normal = gl_FrontFacing ? N : -N;
  LightingTerms lighting = accumulateLighting(normal, V, vec4(-inV, 1.0), structureUniforms.blockingPocketShininess);

  vec3 ambient = lightUniforms.sceneAmbient.xyz * structureUniforms.blockingPocketAmbient.xyz;
  vec3 diffuse = lighting.diffuse * structureUniforms.blockingPocketDiffuse.xyz;
  vec3 specular = lighting.specular * structureUniforms.blockingPocketSpecular.xyz;

  vec4 color = vec4(ambient + diffuse + specular, 1.0);
  if (structureUniforms.blockingPocketHDR != 0)
  {
    vec4 vLdrColor = 1.0 - exp2(-color * structureUniforms.blockingPocketHDRExposure);
    vLdrColor.a = 1.0;
    color = vLdrColor;
  }

  vFragColor = structureUniforms.blockingPocketOpacity * vec4(color.xyz, 1.0);
}
