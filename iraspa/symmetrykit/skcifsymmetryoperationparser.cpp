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

#include "skcifsymmetryoperationparser.h"
#include "skspacegroup.h"
#include <cmath>

// The operation as SKSpaceGroup::parseCifSymmetryOperation reads it (terms joined by signs, integer, fractional
// or decimal translations, a rotation part of determinant +-1), with its translation rounded to 24ths of the cell.
std::optional<SKSeitzIntegerMatrix> SKCIFSymmetryOperationParser::parse(const QString &xyz)
{
  const std::optional<SKSeitzMatrix> operation = SKSpaceGroup::parseCifSymmetryOperation(xyz);
  if (!operation)
  {
    return std::nullopt;
  }
  return SKSeitzIntegerMatrix(operation->rotation, double3::fract(operation->translation));
}

std::optional<std::vector<SKSeitzIntegerMatrix>> SKCIFSymmetryOperationParser::parseOperations(const std::vector<QString> &xyzStrings)
{
  std::vector<SKSeitzIntegerMatrix> operations;
  operations.reserve(xyzStrings.size());
  for (const QString &xyz : xyzStrings)
  {
    std::optional<SKSeitzIntegerMatrix> op = parse(xyz);
    if (!op)
    {
      return std::nullopt;
    }
    operations.push_back(*op);
  }
  return operations;
}
