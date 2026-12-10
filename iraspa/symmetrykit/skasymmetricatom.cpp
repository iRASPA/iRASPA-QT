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

#include "skasymmetricatom.h"
#include "skelement.h"
#include <atomic>

namespace
{
  // Atomic so that the counter stays well defined if drawing ever moves off the GUI thread; only
  // the change of value matters, never its ordering against the visibility flag itself.
  std::atomic<qint64> atomVisibilityGeneration{0};
}

qint64 skAtomVisibilityGeneration()
{
  return atomVisibilityGeneration.load(std::memory_order_relaxed);
}

void skInvalidateAtomVisibilityGeneration()
{
  atomVisibilityGeneration.fetch_add(1, std::memory_order_relaxed);
}

// Element 0 means 'not identified', as it does in every parser and in
// iRASPA-Cocoa. Callers that want an actual carbon ask for one by name.
SKAsymmetricAtom::SKAsymmetricAtom()
{

}

SKAsymmetricAtom::SKAsymmetricAtom(QString displayName, int elementIdentifier): _displayName(displayName), _elementIdentifier(elementIdentifier)
{
  // an identifier past the table of elements has no symbol to read (it was read past the end of the table)
  if (_elementIdentifier < 0 || _elementIdentifier >= qint64(PredefinedElements::predefinedElements.size())) _elementIdentifier = 0;
  _uniqueForceFieldName = PredefinedElements::predefinedElements[_elementIdentifier]._chemicalSymbol;
}

SKAsymmetricAtom::SKAsymmetricAtom(QString displayName, int elementIdentifier, double occupancy): _displayName(displayName), _elementIdentifier(elementIdentifier), _occupancy(occupancy)
{
  // an identifier past the table of elements has no symbol to read (it was read past the end of the table)
  if (_elementIdentifier < 0 || _elementIdentifier >= qint64(PredefinedElements::predefinedElements.size())) _elementIdentifier = 0;
  _uniqueForceFieldName = PredefinedElements::predefinedElements[_elementIdentifier]._chemicalSymbol;
}

SKAsymmetricAtom::SKAsymmetricAtom(const SKAsymmetricAtom &asymmetricAtom)
{
  _versionNumber = asymmetricAtom._versionNumber;
  _asymmetricIndex = asymmetricAtom._asymmetricIndex;
  _displayName = asymmetricAtom._displayName;
  _position = asymmetricAtom._position;
  _charge = asymmetricAtom._charge;
  _hybridization = asymmetricAtom._hybridization;
  _uniqueForceFieldName = asymmetricAtom._uniqueForceFieldName;
  _elementIdentifier = asymmetricAtom._elementIdentifier;
  _color = asymmetricAtom._color;
  _colorOverride = asymmetricAtom._colorOverride;
  _drawRadius = asymmetricAtom._drawRadius;

  _bondDistanceCriteria = asymmetricAtom._bondDistanceCriteria;
  _potentialParameters = asymmetricAtom._potentialParameters;
  _tag = asymmetricAtom._tag;
  _symmetryType = asymmetricAtom._symmetryType;
  _displacement = asymmetricAtom._displacement;
  _isFixed = asymmetricAtom._isFixed;
  _isVisible = asymmetricAtom._isVisible;
  _isVisibleEnabled = asymmetricAtom._isVisibleEnabled;

  _serialNumber = asymmetricAtom._serialNumber;
  _remotenessIndicator = asymmetricAtom._remotenessIndicator;
  _branchDesignator = asymmetricAtom._branchDesignator;
  _asymetricID = asymmetricAtom._asymetricID;
  _alternateLocationIndicator = asymmetricAtom._alternateLocationIndicator;
  _residueName = asymmetricAtom._residueName;
  _chainIdentifier = asymmetricAtom._chainIdentifier;
  _residueSequenceNumber = asymmetricAtom._residueSequenceNumber;
  _codeForInsertionOfResidues = asymmetricAtom._codeForInsertionOfResidues;
  _occupancy = asymmetricAtom._occupancy;
  _temperaturefactor = asymmetricAtom._temperaturefactor;
  _segmentIdentifier = asymmetricAtom._segmentIdentifier;

  _ligandAtom = asymmetricAtom._ligandAtom;
  _backBoneAtom = asymmetricAtom._backBoneAtom;
  _fractional = asymmetricAtom._fractional;
  _solvent = asymmetricAtom._solvent;

  _copies = std::vector<std::shared_ptr<SKAtomCopy>>{};
}

SKAsymmetricAtom::~SKAsymmetricAtom()
{
}

void SKAsymmetricAtom::toggleVisibility()
{
  _isVisible = !_isVisible;
  skInvalidateAtomVisibilityGeneration();
}

QDataStream &operator<<(QDataStream& stream, const std::vector<std::shared_ptr<SKAtomCopy>>& val)
{
  stream << static_cast<int32_t>(val.size());
  for(const std::shared_ptr<SKAtomCopy>& singleVal : val)
    stream << singleVal;
  return stream;
}

QDataStream &operator>>(QDataStream& stream, std::vector<std::shared_ptr<SKAtomCopy>>& val)
{
  int32_t vecSize;
  val.clear();
  stream >> vecSize;
  val.reserve(vecSize);

  while(vecSize--)
  {
    std::shared_ptr<SKAtomCopy> tempVal = std::make_shared<SKAtomCopy>();
    stream >> tempVal;
    val.push_back(tempVal);
  }
  return stream;
}

QDataStream &operator<<(QDataStream &stream, const std::shared_ptr<SKAsymmetricAtom> &asymmetricAtom)
{
  stream << asymmetricAtom->_versionNumber;
  stream << asymmetricAtom->_asymmetricIndex;
  stream << asymmetricAtom->_displayName;
  stream << asymmetricAtom->_position;
  stream << asymmetricAtom->_charge;
  stream << static_cast<typename std::underlying_type<SKAsymmetricAtom::Hybridization>::type>(asymmetricAtom->_hybridization);
  stream << asymmetricAtom->_uniqueForceFieldName;
  stream << asymmetricAtom->_elementIdentifier;
  stream << asymmetricAtom->_color;
  stream << asymmetricAtom->_drawRadius;

  stream << asymmetricAtom->_bondDistanceCriteria;
  stream << asymmetricAtom->_potentialParameters;
  stream << asymmetricAtom->_tag;
  stream << asymmetricAtom->_isFixed;
  stream << asymmetricAtom->_isVisible;
  stream << asymmetricAtom->_isVisibleEnabled;

  stream << asymmetricAtom->_serialNumber;
  stream << asymmetricAtom->_remotenessIndicator;
  stream << asymmetricAtom->_branchDesignator;
  stream << asymmetricAtom->_asymetricID;
  stream << asymmetricAtom->_alternateLocationIndicator;
  stream << asymmetricAtom->_residueName;
  stream << asymmetricAtom->_chainIdentifier;
  stream << asymmetricAtom->_residueSequenceNumber;
  stream << asymmetricAtom->_codeForInsertionOfResidues;
  stream << asymmetricAtom->_occupancy;
  stream << asymmetricAtom->_temperaturefactor;
  stream << asymmetricAtom->_segmentIdentifier;

  stream << asymmetricAtom->_ligandAtom;
  stream << asymmetricAtom->_backBoneAtom;
  stream << asymmetricAtom->_fractional;
  stream << asymmetricAtom->_solvent;

  stream << asymmetricAtom->_copies;

  stream << asymmetricAtom->_colorOverride.has_value();
  if(asymmetricAtom->_colorOverride.has_value())
  {
    stream << *asymmetricAtom->_colorOverride;
  }
  return stream;
}

QDataStream &operator>>(QDataStream &stream, std::shared_ptr<SKAsymmetricAtom> &asymmetricAtom)
{
  qint64 versionNumber;
  stream >> versionNumber;
  if(versionNumber > asymmetricAtom->_versionNumber)
  {
    throw InvalidArchiveVersionException(__FILE__, __LINE__, "SKAsymmetricAtom");
  }

  stream >> asymmetricAtom->_asymmetricIndex;
  stream >> asymmetricAtom->_displayName;
  stream >> asymmetricAtom->_position;
  stream >> asymmetricAtom->_charge;
  if(versionNumber >= 2)
  {
    qint64 hybridization;
    stream >> hybridization;
    asymmetricAtom->_hybridization = SKAsymmetricAtom::Hybridization(hybridization);
  }
  stream >> asymmetricAtom->_uniqueForceFieldName;
  stream >> asymmetricAtom->_elementIdentifier;
  stream >> asymmetricAtom->_color;
  stream >> asymmetricAtom->_drawRadius;

  stream >> asymmetricAtom->_bondDistanceCriteria;
  stream >> asymmetricAtom->_potentialParameters;
  stream >> asymmetricAtom->_tag;
  stream >> asymmetricAtom->_isFixed;
  stream >> asymmetricAtom->_isVisible;
  stream >> asymmetricAtom->_isVisibleEnabled;

  stream >> asymmetricAtom->_serialNumber;
  stream >> asymmetricAtom->_remotenessIndicator;
  stream >> asymmetricAtom->_branchDesignator;
  stream >> asymmetricAtom->_asymetricID;
  stream >> asymmetricAtom->_alternateLocationIndicator;
  stream >> asymmetricAtom->_residueName;
  stream >> asymmetricAtom->_chainIdentifier;
  stream >> asymmetricAtom->_residueSequenceNumber;
  stream >> asymmetricAtom->_codeForInsertionOfResidues;
  stream >> asymmetricAtom->_occupancy;
  stream >> asymmetricAtom->_temperaturefactor;
  stream >> asymmetricAtom->_segmentIdentifier;

  stream >> asymmetricAtom->_ligandAtom;
  stream >> asymmetricAtom->_backBoneAtom;
  stream >> asymmetricAtom->_fractional;
  stream >> asymmetricAtom->_solvent;

  stream >> asymmetricAtom->_copies;

  asymmetricAtom->_colorOverride = std::nullopt;
  if(versionNumber >= 3)
  {
    bool hasColorOverride;
    stream >> hasColorOverride;
    if(hasColorOverride)
    {
      QColor colorOverride;
      stream >> colorOverride;
      asymmetricAtom->_colorOverride = colorOverride;
    }
  }

  for(const std::shared_ptr<SKAtomCopy> &atom: asymmetricAtom->_copies)
  {
    atom->_parent = asymmetricAtom;
  }
  return stream;
}
