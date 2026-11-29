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

#include "skintegersymmetryoperationset.h"
#include "sksymmetrycell.h"
#include "skspacegroup.h"

SKIntegerSymmetryOperationSet::SKIntegerSymmetryOperationSet()
{

}

SKIntegerSymmetryOperationSet::SKIntegerSymmetryOperationSet(std::unordered_set<SKSeitzIntegerMatrix> operations)
{
  this->operations = operations;
  this->centring = Centring::primitive;
}

SKIntegerSymmetryOperationSet::SKIntegerSymmetryOperationSet(std::vector<SKSeitzIntegerMatrix> operations)
{
  this->operations = std::unordered_set<SKSeitzIntegerMatrix>(operations.begin(),operations.end());
  this->centring = Centring::primitive;
}

// A set holds all of its operations already (the setting's version of this decodes the whole group from the
// database); this returned an empty set
SKIntegerSymmetryOperationSet SKIntegerSymmetryOperationSet::fullSeitzMatrices()
{
  return *this;
}

std::vector<std::tuple<double3, int, double>>  SKIntegerSymmetryOperationSet::symmetrize(double3x3 lattice, const std::vector<std::tuple<double3, int, double>> &atoms, double symmetryPrecision = 1e-2)
{
  std::vector<std::tuple<double3, int, double>> symmetrizedAtoms{};
  symmetrizedAtoms.reserve(atoms.size());

  for(size_t i=0;i<atoms.size();i++)
  {
    SKRotationMatrix averageRotation = SKRotationMatrix::zero;
    double3 averageTranslation = double3(0.0,0.0,0.0);
    int count = 0;

    for(const SKSeitzIntegerMatrix& operation: this->operations)
    {
      double3 translation = double3(double(operation.translation.x)/24.0, double(operation.translation.y)/24.0, double(operation.translation.z)/24.0);
      double3 position = operation.rotation * std::get<0>(atoms[i]) + translation;

      if(SKSymmetryCell::isOverlap(position, std::get<0>(atoms[i]), lattice, symmetryPrecision))
      {
        averageRotation = averageRotation + operation.rotation;
        averageTranslation += translation - double3::rint(position - std::get<0>(atoms[i]));
        count = count + 1;
      }
    }

    // no operation maps the atom onto itself (an empty set: a group holds the identity, which always does), so
    // there is nothing to average and the atom stays as it is; the division gave NaN coordinates
    if(count == 0)
    {
      symmetrizedAtoms.push_back(atoms[i]);
      continue;
    }

    double3x3 averagedRotation = double3x3(averageRotation.int3x3) / double(count);
    double3 averagedTranslation = double3(double(averageTranslation.x), double(averageTranslation.y), double(averageTranslation.z)) / double(count);

    // wrapped into the cell: an atom at 0.9999 on a site at the origin is averaged to 1.0, outside [0, 1)
    std::tuple<double3, int, double> symmetrizedAtom = std::make_tuple(double3::fract(averagedRotation * std::get<0>(atoms[i]) + averagedTranslation), std::get<1>(atoms[i]), std::get<2>(atoms[i]));
    symmetrizedAtoms.push_back(symmetrizedAtom);
  }

  return symmetrizedAtoms;
}

std::vector<std::tuple<double3, int, double>> SKIntegerSymmetryOperationSet::asymmetricAtoms(int HallNumber, const std::vector<std::tuple<double3, int, double>> &atoms, double3x3 lattice, bool allowPartialOccupancies, double symmetryPrecision = 1e-2)
{
  return asymmetricAtoms(SKSpaceGroup(HallNumber).spaceGroupSetting().asymmetricUnit(), atoms, lattice, allowPartialOccupancies, symmetryPrecision);
}

std::vector<std::tuple<double3, int, double>> SKIntegerSymmetryOperationSet::asymmetricAtoms(const SKAsymmetricUnit &asymmetricUnit, const std::vector<std::tuple<double3, int, double>> &atoms, double3x3 lattice, [[maybe_unused]] bool allowPartialOccupancies, double symmetryPrecision)
{
  std::vector<std::tuple<double3,int,double,int>> atomData{};
  std::transform(atoms.begin(), atoms.end(), std::back_inserter(atomData),
            [](const std::tuple<double3, int, double> &atom) {return std::make_tuple(std::get<0>(atom),std::get<1>(atom),std::get<2>(atom),-1);});

  if(atoms.empty()) return {};

  std::vector<std::tuple<double3, int, double>> asymmetricAtoms = {};

  // the images of an atom under the operations, the same whichever asymmetric atom they are compared with
  std::vector<double3> orbit;
  orbit.reserve(this->operations.size());

  // loop over all atoms. An atom is tagged when it is reached and never before, so the loop runs on from a new
  // asymmetric atom; it used to start over from the first atom, to skip past all the tagged ones again.
  for(size_t i=0;i<atoms.size();i++)
  {
    orbit.clear();
    for(const SKSeitzIntegerMatrix& operation: this->operations)
    {
      orbit.push_back(operation.rotation * std::get<0>(atomData[i]) + double3(double(operation.translation.x)/24.0, double(operation.translation.y)/24.0, double(operation.translation.z)/24.0));
    }

    // loop over all current asymmetric atoms, and see if one of the symmetry-copies matches with an asymmetric atom
    for(size_t j=0;j<asymmetricAtoms.size();j++)
    {
      // an atom is a copy of an asymmetric atom only when the types agree. Partial occupancies let the symmetry
      // search treat a site shared by several elements as one site, but each element on it still needs its own
      // representative, or the others vanish from the asymmetric unit
      if(std::get<1>(atomData[i]) == std::get<1>(asymmetricAtoms[j]))
      {
        for(const double3& position: orbit)
        {
          if(SKSymmetryCell::isOverlap(position, std::get<0>(asymmetricAtoms[j]), lattice, symmetryPrecision))
          {
            // overlap and of the same type: the atom is therefore a copy of the asymmetric atom 'j'
            std::get<3>(atomData[i]) = int(j);
            break;
          }
        }
      }
      // tagged: the remaining asymmetric atoms are not to retag it
      if(std::get<3>(atomData[i]) != -1) break;
    }

    // not typed yet
    if(std::get<3>(atomData[i]) == -1)
    {
      asymmetricAtoms.push_back(std::make_tuple(std::get<0>(atomData[i]), std::get<1>(atomData[i]), std::get<2>(atomData[i])));
      std::get<3>(atomData[i]) = int(asymmetricAtoms.size() - 1);
    }
  }

  // move each representative to the image of its orbit that lies in the asymmetric unit of the setting (the
  // containment test was repaired: open bounds at 1, images below -1/2)
  for(size_t i=0;i<asymmetricAtoms.size();i++)
  {
    for(const SKSeitzIntegerMatrix& operation: operations)
    {
      double3 position = operation.rotation * std::get<0>(asymmetricAtoms[i]) + double3(double(operation.translation.x)/24.0, double(operation.translation.y)/24.0, double(operation.translation.z)/24.0);

      // the image inside the unit itself: wrapping it into [0, 1) moved it back out for the units that extend
      // beyond the cell
      if(const std::optional<double3> image = asymmetricUnit.imageInside(position))
      {
        std::get<0>(asymmetricAtoms[i]) = *image;
        break;
      }
    }
  }

  return asymmetricAtoms;
}
