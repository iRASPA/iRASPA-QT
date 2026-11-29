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

#include "sktransformationmatrix.h"

class SKIntegerChangeOfBasis
{
public:
  // the identity (the matrices used to be left zero beside determinants of one)
  SKIntegerChangeOfBasis(): _changeOfBasis(int3(1,0,0), int3(0,1,0), int3(0,0,1)), _inverseChangeOfBasis(int3(1,0,0), int3(0,1,0), int3(0,0,1)) {;}
  SKIntegerChangeOfBasis(SKTransformationMatrix inversionTransformation);  
  SKIntegerChangeOfBasis inverse();
  SKTransformationMatrix operator * (const SKTransformationMatrix& b) const;
  double3 operator * (const double3& b) const;
  int3 operator * (const int3& b) const;
private:
  SKTransformationMatrix _changeOfBasis;
  SKTransformationMatrix _inverseChangeOfBasis;
  int _changeOfBasisDeterminant=1;
  int _inverseChangeOfBasisDeterminant=1;
};

