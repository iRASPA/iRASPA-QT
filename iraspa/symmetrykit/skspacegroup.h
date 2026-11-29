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

#include <vector>
#include <array>
#include <QString>
#include <optional>
#include "skpointsymmetryset.h"
#include "sksymmetryoperationset.h"
#include "skspacegroupsetting.h"
#include "skrotationalchangeofbasis.h"
#include "skspacegroupdatabase.h"
#include "sksymmetrycell.h"
#include "skseitzmatrix.h"
#include "skpointgroup.h"
#include "skdefinitions.h"

class SKSpaceGroup
{
public:
  struct FoundSpaceGroupInfo
  {
     int HallNumber;
     double3 origin;
     SKSymmetryCell cell;
     SKRotationalChangeOfBasis changeOfBasis;
     double3x3 transformationMatrix;
     double3x3 rotationMatrix;
     std::vector<std::tuple<double3, int, double>> atoms;
     std::vector<std::tuple<double3, int, double>> asymmetricAtoms;
     double symmetryPrecision;  // the precision the group was found at: the requested one, or a shrunken one
  };

  struct FoundNiggliCellInfo
  {
     int HallNumber;
     SKSymmetryCell cell;
     std::vector<std::tuple<double3, int, double>> atoms;
  };

  struct FoundPrimitiveCellInfo
  {
     SKSymmetryCell cell;
     std::vector<std::tuple<double3, int, double>> atoms;
  };

  SKSpaceGroup(int HallNumber, std::optional<std::vector<SKSeitzIntegerMatrix>> cifSymmetryOperations = std::nullopt);
  std::vector<double3> listOfSymmetricPositions(double3 pos);
  const SKSpaceGroupSetting &spaceGroupSetting() const {return _spaceGroupSetting;}
  const std::optional<std::vector<SKSeitzIntegerMatrix>> &cifSymmetryOperations() const {return _cifSymmetryOperations;}
  void setCifSymmetryOperations(const std::optional<std::vector<SKSeitzIntegerMatrix>> &operations) {_cifSymmetryOperations = operations;}

  static bool symmetryOperationsMatch(const std::vector<SKSeitzIntegerMatrix> &lhs, const std::vector<SKSeitzIntegerMatrix> &rhs);
  static std::optional<int> identifyHallNumber(const std::vector<SKSeitzIntegerMatrix> &operations, const std::vector<int> &candidateHallNumbers);
  static std::vector<int> candidateHallNumbers(int spaceGroupITNumber, std::optional<int> declaredHallNumber = std::nullopt, std::optional<QString> declaredHMSymbol = std::nullopt);

  static std::vector<QString> latticeTranslationStrings(int HallNumber);
  static QString inversionCenterString(int HallNumber);
  static std::optional<int> HallNumberFromHMString(QString inputString);
  static std::optional<int> HallNumberFromSpaceGroupNumber(int);
  static std::optional<int> HallNumber(QString inputString);
  static std::optional<SKSeitzMatrix> parseCifSymmetryOperation(QString expression);
  static Centring centringFromHMString(QString hmString);
  static std::optional<int> HallNumberFromSymmetryOperations(const std::vector<SKSeitzMatrix> &operations, double3x3 lattice, Centring centering,
                                                             std::optional<int> internationalNumber = std::nullopt, double symmetryPrecision = 1e-2);
  static std::optional<FoundPrimitiveCellInfo> SKFindPrimitive(double3x3 unitCell, const std::vector<std::tuple<double3, int, double>> &atoms, bool allowPartialOccupancies, double symmetryPrecision = 1e-2);
  static std::optional<FoundNiggliCellInfo> findNiggliCell(double3x3 unitCell, const std::vector<std::tuple<double3, int, double> > &atoms, bool allowPartialOccupancies, double symmetryPrecision = 1e-2);
  static std::optional<SKPointGroup> findPointGroupAtPrecision(double3x3 unitCell, const std::vector<std::tuple<double3, int, double> > &atoms, bool allowPartialOccupancies, double symmetryPrecision);
  static std::optional<FoundSpaceGroupInfo> findSpaceGroupAtPrecision(double3x3 unitCell, const std::vector<std::tuple<double3, int, double> > &atoms, bool allowPartialOccupancies, double symmetryPrecision);
  static std::optional<SKPointGroup> findPointGroup(double3x3 unitCell, const std::vector<std::tuple<double3, int, double> > &atoms, bool allowPartialOccupancies, double symmetryPrecision = 1e-2);
  static std::optional<FoundSpaceGroupInfo> findSpaceGroup(double3x3 unitCell, const std::vector<std::tuple<double3, int, double> > &atoms, bool allowPartialOccupancies, double symmetryPrecision = 1e-2);

  static SKSymmetryOperationSet findSpaceGroupSymmetry(double3x3 unitCell, const std::vector<std::tuple<double3, int, double>> &reducedAtoms, const std::vector<std::tuple<double3, int, double>> &atoms, SKPointSymmetrySet latticeSymmetries, bool allowPartialOccupancies, double symmetryPrecision = 1e-2);
  static std::optional<std::pair<double3, SKRotationalChangeOfBasis>> matchSpaceGroup(int HallNumber, double3x3 lattice, Centring entering, const std::vector<SKSeitzMatrix> &seitzMatrices, double symmetryPrecision = 1e-2, bool fractionalPrecision = false);
  static std::optional<double3> getOriginShift(int HallNumber, Centring centering, SKRotationalChangeOfBasis changeOfBasis, const std::vector<SKSeitzMatrix> &seitzMatrices, const double3x3 &metric, double symmetryPrecision);
  /// With the precision as a tolerance on the fractional translations (operations as listed in a file).
  static std::optional<double3> getOriginShift(int HallNumber, Centring centering, SKRotationalChangeOfBasis changeOfBasis, const std::vector<SKSeitzMatrix> &seitzMatrices, double symmetryPrecision = 1e-2)
  {
    return getOriginShift(HallNumber, centering, changeOfBasis, seitzMatrices, double3x3::identity(), symmetryPrecision);
  }
private:
  SKSpaceGroupSetting _spaceGroupSetting = SKSpaceGroupDataBase::spaceGroupData[1];
  std::optional<std::vector<SKSeitzIntegerMatrix>> _cifSymmetryOperations = std::nullopt;
  
  static bool matchSpacegroup(QString spaceSearchGroupString, QString storedSpaceGroupString);

  friend QDataStream &operator<<(QDataStream &, const SKSpaceGroup &);
  friend QDataStream &operator>>(QDataStream &, SKSpaceGroup &);
};
