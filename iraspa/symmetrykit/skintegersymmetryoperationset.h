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

#include <unordered_set>
#include <vector>
#include "skseitzintegermatrix.h"
#include "skdefinitions.h"
#include "skasymmetricunit.h"

struct SKIntegerSymmetryOperationSet
{
  std::unordered_set<SKSeitzIntegerMatrix> operations;
  Centring centring = Centring::primitive;

  SKIntegerSymmetryOperationSet();
  SKIntegerSymmetryOperationSet(std::unordered_set<SKSeitzIntegerMatrix> operations);
  SKIntegerSymmetryOperationSet(std::vector<SKSeitzIntegerMatrix> operations);

  inline size_t size() {return operations.size();}
  SKIntegerSymmetryOperationSet fullSeitzMatrices();

  std::vector<std::tuple<double3, int, double>> symmetrize(double3x3 lattice, const std::vector<std::tuple<double3, int, double>> &atoms, double symmetryPrecision);
  std::vector<std::tuple<double3, int, double>> asymmetricAtoms(const SKAsymmetricUnit &asymmetricUnit, const std::vector<std::tuple<double3, int, double>> &atoms, double3x3 lattice, bool allowPartialOccupancies, double symmetryPrecision);
  // the asymmetric atoms in the asymmetric unit of the setting with this Hall number
  std::vector<std::tuple<double3, int, double>> asymmetricAtoms(int HallNumber, const std::vector<std::tuple<double3, int, double>> &atoms, double3x3 lattice, bool allowPartialOccupancies, double symmetryPrecision);
};
