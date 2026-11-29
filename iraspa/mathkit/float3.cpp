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

#include "float3.h"

float3 float3::normalise()
{
  float magnitude = sqrt((x * x) + (y * y) + (z * z)) ;

  if (magnitude != 0)
  {
    x /= magnitude;
    y /= magnitude;
    z /= magnitude;
  }
  return *this;
}

float3 float3::fract()
{
  // the same form as double3::fract: x - floor(x), with 1.0f (the rounding of a tiny negative x plus one)
  // wrapped to 0.0f
  float3 s(x - std::floor(x), y - std::floor(y), z - std::floor(z));
  if (s.x >= 1.0f) s.x = 0.0f;
  if (s.y >= 1.0f) s.y = 0.0f;
  if (s.z >= 1.0f) s.z = 0.0f;
  return s;
}

std::ostream& operator<<(std::ostream& out, const float3& vec) // output
{
  out << vec.x;
  out << vec.y;
  out << vec.z;
  return out;
}

