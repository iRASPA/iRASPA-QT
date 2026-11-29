/********************************************************************************************************************
    iRASPA: GPU-accelated visualisation software for materials scientists
    Copyright (c) 2016-2021 David Dubbeldam, Sofia Calero, Thijs J.H. Vlugt.
    D.Dubbeldam@uva.nl            https://www.uva.nl/en/profile/d/u/d.dubbeldam/d.dubbeldam.html
    S.Calero@tue.nl               https://www.tue.nl/en/research/researchers/sofia-calero/
    t.j.h.vlugt@tudelft.nl        http://homepage.tudelft.nl/v9k6y

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
 ********************************************************************************************************************/

#include "openglblockingpocketshader.h"
#include <QDebug>
#include <iostream>
#include "glgeterror.h"
#include "rkimposters.h"
#include "spheregeometry.h"
#include "opengluniformstringliterals.h"

OpenGLBlockingPocketShader::OpenGLBlockingPocketShader()
{
}

void OpenGLBlockingPocketShader::setRenderStructures(std::vector<std::vector<std::shared_ptr<RKRenderObject>>> structures)
{
  deleteBuffers();
  _renderStructures = structures;
  generateBuffers();
}

void OpenGLBlockingPocketShader::paintGLTransparent(GLuint structureUniformBuffer, int sceneIndex, int movieIndex)
{
  glEnable(GL_CULL_FACE);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glDepthMask(GL_FALSE);

  glUseProgram(_program);
  check_gl_error();

  size_t index = 0;
  for(size_t i=0;i<_renderStructures.size();i++)
  {
    for(size_t j=0;j<_renderStructures[i].size();j++)
    {
      if (!matchesRenderStructure(sceneIndex, movieIndex, i, j))
      {
        index++;
        continue;
      }
      if (RKRenderBlockingPocketsSource* source = dynamic_cast<RKRenderBlockingPocketsSource*>(_renderStructures[i][j].get()))
      {
        if(source->drawBlockingPockets() && _renderStructures[i][j]->isVisible() && _numberOfIndices[i][j]>0 && _numberOfDrawnAtoms[i][j]>0)
        {
          glBindBufferRange(GL_UNIFORM_BUFFER, 1, structureUniformBuffer, GLintptr(index * sizeof(RKStructureUniforms)), sizeof(RKStructureUniforms));

          glBindVertexArray(_vertexArrayObject[i][j]);
          check_gl_error();

          glCullFace(GL_FRONT);
          glDrawElementsInstanced(GL_TRIANGLE_STRIP, static_cast<GLsizei>(_numberOfIndices[i][j]), GL_UNSIGNED_SHORT, nullptr, static_cast<GLsizei>(_numberOfDrawnAtoms[i][j]));
          check_gl_error();

          glCullFace(GL_BACK);
          glDrawElementsInstanced(GL_TRIANGLE_STRIP, static_cast<GLsizei>(_numberOfIndices[i][j]), GL_UNSIGNED_SHORT, nullptr, static_cast<GLsizei>(_numberOfDrawnAtoms[i][j]));
          check_gl_error();

          glBindVertexArray(0);
        }
      }
      index++;
    }
  }
  glUseProgram(0);

  glDisable(GL_BLEND);
  glDepthMask(GL_TRUE);
}

void OpenGLBlockingPocketShader::deleteBuffers()
{
  for(size_t i=0;i<_renderStructures.size();i++)
  {
    int size = static_cast<GLsizei>(_renderStructures[i].size());
    glDeleteBuffers(size, _vertexBuffer[i].data());
    glDeleteBuffers(size, _indexBuffer[i].data());
    glDeleteBuffers(size, _instancePositionBuffer[i].data());
    glDeleteVertexArrays(size, _vertexArrayObject[i].data());
  }
}

void OpenGLBlockingPocketShader::generateBuffers()
{
  _numberOfDrawnAtoms.resize(_renderStructures.size());
  _numberOfIndices.resize(_renderStructures.size());

  _vertexBuffer.resize(_renderStructures.size());
  _indexBuffer.resize(_renderStructures.size());
  _instancePositionBuffer.resize(_renderStructures.size());
  _vertexArrayObject.resize(_renderStructures.size());

  for(size_t i=0;i<_renderStructures.size();i++)
  {
    _numberOfDrawnAtoms[i].resize(_renderStructures[i].size());
    _numberOfIndices[i].resize(_renderStructures[i].size());

    _vertexBuffer[i].resize(_renderStructures[i].size());
    _indexBuffer[i].resize(_renderStructures[i].size());
    _instancePositionBuffer[i].resize(_renderStructures[i].size());
    _vertexArrayObject[i].resize(_renderStructures[i].size());
  }

  for(size_t i=0;i<_renderStructures.size();i++)
  {
    int size = static_cast<GLsizei>(_renderStructures[i].size());
    glGenBuffers(size, _vertexBuffer[i].data());
    glGenBuffers(size, _indexBuffer[i].data());
    glGenBuffers(size, _instancePositionBuffer[i].data());
    glGenVertexArrays(size, _vertexArrayObject[i].data());
  }
}

void OpenGLBlockingPocketShader::reloadData()
{
  initializeVertexArrayObject();
}

void OpenGLBlockingPocketShader::initializeVertexArrayObject()
{
  SphereGeometry sphere = SphereGeometry(1.0, 41);

  for(size_t i=0;i<_renderStructures.size();i++)
  {
    for(size_t j=0;j<_renderStructures[i].size();j++)
    {
      if (RKRenderBlockingPocketsSource* object = dynamic_cast<RKRenderBlockingPocketsSource*>(_renderStructures[i][j].get()))
      {
        glBindVertexArray(_vertexArrayObject[i][j]);
        check_gl_error();

        std::vector<RKInPerInstanceAttributesAtoms> atomData = object->renderBlockingPockets();
        _numberOfDrawnAtoms[i][j] = atomData.size();
        _numberOfIndices[i][j] = sphere.indices().size();

        glBindBuffer(GL_ARRAY_BUFFER, _vertexBuffer[i][j]);
        check_gl_error();

        if(sphere.vertices().size()>0)
        {
          glBufferData(GL_ARRAY_BUFFER, sphere.vertices().size() * sizeof(RKVertex), sphere.vertices().data(), GL_DYNAMIC_DRAW);
        }
        check_gl_error();

        glVertexAttribPointer(_vertexPositionAttributeLocation, 4, GL_FLOAT, GL_FALSE, sizeof(RKVertex), (GLvoid *)offsetof(RKVertex,position));
        check_gl_error();
        glVertexAttribPointer(_vertexNormalAttributeLocation, 4, GL_FLOAT, GL_FALSE, sizeof(RKVertex), (GLvoid *)offsetof(RKVertex,normal));
        check_gl_error();

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, _indexBuffer[i][j]);
        check_gl_error();
        if(sphere.indices().size()>0)
        {
          glBufferData(GL_ELEMENT_ARRAY_BUFFER, sphere.indices().size() * sizeof(GLshort), sphere.indices().data(), GL_DYNAMIC_DRAW);
        }
        check_gl_error();

        glBindBuffer(GL_ARRAY_BUFFER, _instancePositionBuffer[i][j]);
        check_gl_error();
        if(_numberOfDrawnAtoms[i][j]>0)
        {
          glBufferData(GL_ARRAY_BUFFER, _numberOfDrawnAtoms[i][j]*sizeof(RKInPerInstanceAttributesAtoms), atomData.data(), GL_DYNAMIC_DRAW);
        }
        check_gl_error();

        glVertexAttribPointer(_instancePositionAttributeLocation, 4, GL_FLOAT, GL_FALSE, sizeof(RKInPerInstanceAttributesAtoms), (GLvoid *)offsetof(RKInPerInstanceAttributesAtoms,position));
        check_gl_error();
        glVertexAttribDivisor(_instancePositionAttributeLocation, 1);
        check_gl_error();

        glVertexAttribPointer(_instanceScaleAttributeLocation, 4, GL_FLOAT, GL_FALSE, sizeof(RKInPerInstanceAttributesAtoms), (GLvoid *)offsetof(RKInPerInstanceAttributesAtoms,scale));
        check_gl_error();
        glVertexAttribDivisor(_instanceScaleAttributeLocation, 1);
        check_gl_error();

        glEnableVertexAttribArray(_vertexPositionAttributeLocation);
        glEnableVertexAttribArray(_vertexNormalAttributeLocation);
        glEnableVertexAttribArray(_instancePositionAttributeLocation);
        glEnableVertexAttribArray(_instanceScaleAttributeLocation);
        check_gl_error();

        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindVertexArray(0);
      }
    }
  }
}

void OpenGLBlockingPocketShader::loadShader(void)
{
  GLuint vertexShader;
  GLuint fragmentShader;

  vertexShader=compileShaderOfType(GL_VERTEX_SHADER,OpenGLBlockingPocketShader::_vertexShaderSource.c_str());
  fragmentShader=compileShaderOfType(GL_FRAGMENT_SHADER,OpenGLBlockingPocketShader::_fragmentShaderSource.c_str());

  if (0 != vertexShader && 0 != fragmentShader)
  {
    _program = glCreateProgram();
    check_gl_error();

    glAttachShader(_program, vertexShader);
    check_gl_error();
    glAttachShader(_program, fragmentShader);
    check_gl_error();

    glBindFragDataLocation(_program, 0, "vFragColor");

    linkProgram(_program);

    _vertexNormalAttributeLocation = glGetAttribLocation(_program, "vertexNormal");
    _vertexPositionAttributeLocation = glGetAttribLocation(_program, "vertexPosition");
    _instancePositionAttributeLocation = glGetAttribLocation(_program, "instancePosition");
    _instanceScaleAttributeLocation = glGetAttribLocation(_program, "instanceScale");

    if (_vertexNormalAttributeLocation < 0) qDebug() << "Shader did not contain the 'vertexNormal' attribute.";
    if (_vertexPositionAttributeLocation < 0) qDebug() << "Shader did not contain the 'vertexPosition' attribute.";
    if (_instancePositionAttributeLocation < 0) qDebug() << "Shader did not contain the 'instancePosition' attribute.";
    if (_instanceScaleAttributeLocation < 0) qDebug() << "Shader did not contain the 'instanceScale' attribute.";

    glDeleteShader(vertexShader);
    check_gl_error();
    glDeleteShader(fragmentShader);
    check_gl_error();
  }
}

const std::string OpenGLBlockingPocketShader::_vertexShaderSource =
OpenGLUniformStringLiterals::OpenGLVersionStringLiteral +
OpenGLUniformStringLiterals::OpenGLFrameUniformBlockStringLiteral +
OpenGLUniformStringLiterals::OpenGLStructureUniformBlockStringLiteral +
OpenGLUniformStringLiterals::OpenGLLightUniformBlockStringLiteral +
std::string(R"foo(
in vec4 vertexPosition;
in vec4 vertexNormal;

in vec4 instancePosition;
in vec4 instanceScale;

out VS_OUT
{
  smooth vec3 N;
  smooth vec3 L;
  smooth vec3 V;
  smooth vec4 modelPosition;
} vs_out;

void main(void)
{
  vec4 pos = vec4((instanceScale * vertexPosition + instancePosition).xyz, 1.0);
  vs_out.modelPosition = pos;

  vs_out.N = (frameUniforms.normalMatrix * structureUniforms.modelMatrix * vec4(vertexNormal.xyz, 0.0)).xyz;

  vec4 P = frameUniforms.viewMatrix * structureUniforms.modelMatrix * pos;
  vs_out.L = (lightUniforms.lights[0].position - P * lightUniforms.lights[0].position.w).xyz;
  vs_out.V = -P.xyz;

  gl_Position = frameUniforms.mvpMatrix * structureUniforms.modelMatrix * pos;
}
)foo");

const std::string OpenGLBlockingPocketShader::_fragmentShaderSource =
OpenGLUniformStringLiterals::OpenGLVersionStringLiteral +
OpenGLUniformStringLiterals::OpenGLFrameUniformBlockStringLiteral +
OpenGLUniformStringLiterals::OpenGLStructureUniformBlockStringLiteral +
OpenGLUniformStringLiterals::OpenGLLightUniformBlockStringLiteral +
std::string(R"foo(
in VS_OUT
{
  smooth vec3 N;
  smooth vec3 L;
  smooth vec3 V;
  smooth vec4 modelPosition;
} fs_in;

out vec4 vFragColor;

void main(void)
{
  if (dot(structureUniforms.clipPlaneLeft, fs_in.modelPosition) < 0.0) discard;
  if (dot(structureUniforms.clipPlaneRight, fs_in.modelPosition) < 0.0) discard;
  if (dot(structureUniforms.clipPlaneTop, fs_in.modelPosition) < 0.0) discard;
  if (dot(structureUniforms.clipPlaneBottom, fs_in.modelPosition) < 0.0) discard;
  if (dot(structureUniforms.clipPlaneFront, fs_in.modelPosition) < 0.0) discard;
  if (dot(structureUniforms.clipPlaneBack, fs_in.modelPosition) < 0.0) discard;

  vec3 N = normalize(fs_in.N);
  vec3 V = normalize(fs_in.V);

  vec3 normal = gl_FrontFacing ? N : -N;
  LightingTerms lighting = accumulateLighting(normal, V, vec4(-fs_in.V, 1.0), structureUniforms.blockingPocketShininess);

  vec3 ambient = lightUniforms.sceneAmbient.xyz * structureUniforms.blockingPocketAmbient.xyz;
  vec3 diffuse = lighting.diffuse * structureUniforms.blockingPocketDiffuse.xyz;
  vec3 specular = lighting.specular * structureUniforms.blockingPocketSpecular.xyz;

  vec4 color = vec4(ambient + diffuse + specular, 1.0);
  if (structureUniforms.blockingPocketHDR)
  {
    vec4 vLdrColor = 1.0 - exp2(-color * structureUniforms.blockingPocketHDRExposure);
    vLdrColor.a = 1.0;
    color = vLdrColor;
  }

  vFragColor = structureUniforms.blockingPocketOpacity * vec4(color.xyz, 1.0);
}
)foo");
