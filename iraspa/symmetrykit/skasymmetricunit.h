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

#pragma once

#include <tuple>
#include <optional>
#include "mathkit.h"

struct SKAsymmetricUnit
{
  std::pair<int,int> a;
  std::pair<int,int> b;
  std::pair<int,int> c;

  SKAsymmetricUnit();
  SKAsymmetricUnit(std::pair<int,int>  p1, std::pair<int,int> p2, std::pair<int,int> p3): a(p1), b(p2), c(p3) {};

  SKAsymmetricUnit(const SKAsymmetricUnit& t)
  {
    this->a = t.a;
    this->b = t.b;
    this->c = t.c;
  }

  SKAsymmetricUnit& operator=(const SKAsymmetricUnit &other)
  {
    this->a = other.a;
    this->b = other.b;
    this->c = other.c;
    return *this;
  }

  // The image of 'point' (shifted by whole cells along each axis) that lies in the unit, if there is one. The unit
  // may extend outside [0, 1) (141 settings do, e.g. z in [-1/2, 0]), so this image, not the point wrapped into the
  // cell, is the representative. Closed bounds are widened by 'tolerance' so that round-off at a special position
  // (-1e-17 for 0) does not put a whole orbit outside; open bounds stay exact.
  std::optional<double3> imageInside(double3 point, double tolerance = 1e-8) const;
  bool contains(double3 point, double tolerance = 1e-8) const { return imageInside(point, tolerance).has_value(); }

  // Note: the unit is stored as an axis-aligned box in 1/48ths. For settings whose asymmetric unit is bounded by
  // diagonal planes this box encloses the unit, so a point inside the box need not be the unique representative.

private:
  std::optional<double> coordinateInside(double point, std::pair<int,int> range, double tolerance) const;
};
