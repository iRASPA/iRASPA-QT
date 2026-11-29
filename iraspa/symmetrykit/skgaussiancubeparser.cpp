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

#include "skgaussiancubeparser.h"
#include <QDebug>
#include <QString>
#include <QtGlobal>
#if (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
  #include <QRegExp>
#else
  #include <QRegularExpression>
#endif
#include <cmath>
#include <algorithm>
#include <qmath.h>
#include <limits>
#include "symmetrykitprotocols.h"
#include "skasymmetricatom.h"
#include "skelement.h"

SKGaussianCubeParser::SKGaussianCubeParser(QUrl url, bool proteinOnlyAsymmetricUnitCell, bool asMolecule, CharacterSet charactersToBeSkipped): SKParser(),
  _scanner(url, charactersToBeSkipped), _proteinOnlyAsymmetricUnitCell(proteinOnlyAsymmetricUnitCell),_asMolecule(asMolecule), _frame(std::make_shared<SKStructure>()), _spaceGroupHallNumber(1)
{
  _frame->kind = SKStructure::Kind::GaussianCubeVolume;
  _frame->displayName = _scanner.displayName();
  _frame->drawUnitCell = true;
}

void SKGaussianCubeParser::startParsing() noexcept(false)
{
  int3 dimensions;
  bool succes = false;
  double3x3 unitCell{};
  double3x3 inverseUnitCell{};

  QString scannedLine;
  QStringList termsScannedLined{};

  double3 conversionFactor = double3(1.0,1.0,1.0);
  double bohrToAngstrom = 0.529177249;

  // skip first two lines
  _scanner.scanLine(scannedLine);
  _scanner.scanLine(scannedLine);

  // read number of atoms and origin
  _scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), scannedLine);
  #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), QString::SkipEmptyParts);
  #elif (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), Qt::SkipEmptyParts);
  #else
    termsScannedLined = scannedLine.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
  #endif
  if(termsScannedLined.isEmpty()) {throw std::runtime_error("Empty line in cube file (missing number of atoms and origin)");}

  int numberOfAtoms = termsScannedLined[0].toInt(&succes);
  double3 origin = double3(0.0, 0.0, 0.0);
  if(termsScannedLined.size()>=4)
  {
    double originX = termsScannedLined[1].toDouble(&succes);
    double originY = termsScannedLined[2].toDouble(&succes);
    double originZ = termsScannedLined[3].toDouble(&succes);
    origin = double3(originX, originY, originZ);
  }

  // read first lattice vector
  _scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), scannedLine);
  #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), QString::SkipEmptyParts);
  #elif (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), Qt::SkipEmptyParts);
  #else
    termsScannedLined = scannedLine.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
  #endif
  if(termsScannedLined.size()<3) {throw std::runtime_error("Missing first lattice vector");}

  succes = false;
  double dx = termsScannedLined[0].toInt(&succes);
  if(!succes) {throw std::runtime_error("Could not read x-dimension");}
  dimensions.x = fabs(dx);
  conversionFactor.x = dx < 0.0 ? 1.0 : bohrToAngstrom;

  succes = false;
  unitCell.ax = conversionFactor.x * dimensions.x * termsScannedLined[1].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the x-coordinate of first lattice vector");}

  succes = false;
  unitCell.ay = conversionFactor.x * dimensions.x * termsScannedLined[2].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the y-coordinate of first lattice vector");}

  succes = false;
  unitCell.az = conversionFactor.x * dimensions.x * termsScannedLined[3].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the z-coordinate of first lattice vector");}

  // read second lattice vector
  _scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), scannedLine);
  #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), QString::SkipEmptyParts);
  #elif (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), Qt::SkipEmptyParts);
  #else
    termsScannedLined = scannedLine.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
  #endif
  if(termsScannedLined.size()<3) {throw std::runtime_error("Missing second lattice vector");}

  succes = false;
  double dy = termsScannedLined[0].toInt(&succes);
  if(!succes) {throw std::runtime_error("Could not read x-dimension");}
  dimensions.y = fabs(dy);
  conversionFactor.y = dy < 0.0 ? 1.0 : bohrToAngstrom;

  succes = false;
  unitCell.bx = conversionFactor.y * dimensions.y * termsScannedLined[1].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the x-coordinate of first lattice vector");}

  succes = false;
  unitCell.by = conversionFactor.y * dimensions.y * termsScannedLined[2].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the y-coordinate of first lattice vector");}

  succes = false;
  unitCell.bz = conversionFactor.y * dimensions.y * termsScannedLined[3].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the z-coordinate of first lattice vector");}

  // read third lattice vector
  _scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), scannedLine);
  #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), QString::SkipEmptyParts);
  #elif (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), Qt::SkipEmptyParts);
  #else
    termsScannedLined = scannedLine.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
  #endif
  if(termsScannedLined.size()<3) {throw std::runtime_error("Missing third lattice vector");}

  succes = false;
  double dz = termsScannedLined[0].toInt(&succes);
  if(!succes) {throw std::runtime_error("Could not read x-dimension");}
  dimensions.z = fabs(dz);
  conversionFactor.z = dz < 0.0 ? 1.0 : bohrToAngstrom;

  succes = false;
  unitCell.cx = conversionFactor.z * dimensions.z * termsScannedLined[1].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the x-coordinate of first lattice vector");}

  succes = false;
  unitCell.cy = conversionFactor.z * dimensions.z * termsScannedLined[2].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the y-coordinate of first lattice vector");}

  succes = false;
  unitCell.cz = conversionFactor.z * dimensions.z * termsScannedLined[3].toDouble(&succes);
  if(!succes) {throw std::runtime_error("Count not parse the z-coordinate of first lattice vector");}

  // Create the unit cell
  _frame->cell = std::make_shared<SKCell>(unitCell);
  inverseUnitCell = (unitCell).inverse();

  // Read all the atoms
  for(int i=0; i<abs(numberOfAtoms);i++)
  {
    _scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), scannedLine);
    #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
      termsScannedLined = scannedLine.split(QRegExp("\\s+"), QString::SkipEmptyParts);
    #elif (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
      termsScannedLined = scannedLine.split(QRegExp("\\s+"), Qt::SkipEmptyParts);
    #else
      termsScannedLined = scannedLine.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    #endif
    if(termsScannedLined.size()<5) {throw std::runtime_error("Missing atom information");}

    int atomicNumber = termsScannedLined[0].toInt(&succes);
    if(!succes) {throw std::runtime_error("Atomic number not an int");}
    int validAtomicNumber = (atomicNumber >= 0 && static_cast<size_t>(atomicNumber) < PredefinedElements::predefinedElements.size()) ? atomicNumber : 0;

    std::shared_ptr<SKAsymmetricAtom> atom = std::make_shared<SKAsymmetricAtom>();
    atom->setElementIdentifier(validAtomicNumber);
    atom->setDisplayName(PredefinedElements::predefinedElements[validAtomicNumber]._chemicalSymbol);

    double3 position;
    succes = false;
    position.x = conversionFactor.x * termsScannedLined[2].toDouble(&succes);
    position.y = conversionFactor.y * termsScannedLined[3].toDouble(&succes);
    position.z = conversionFactor.z * termsScannedLined[4].toDouble(&succes);

    atom->setPosition((inverseUnitCell * (position - origin)).fract());

    _frame->atoms.push_back(atom);
  }

  // read orbital line and skip orbital index tokens
  if(numberOfAtoms<0)
  {
    _scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), scannedLine);
    #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
      QStringList orbitalWords = scannedLine.split(QRegExp("\\s+"), QString::SkipEmptyParts);
    #elif (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
      QStringList orbitalWords = scannedLine.split(QRegExp("\\s+"), Qt::SkipEmptyParts);
    #else
      QStringList orbitalWords = scannedLine.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    #endif
    if(!orbitalWords.isEmpty())
    {
      bool moSuccess = false;
      int numberOfMolecularOrbitals = orbitalWords[0].toInt(&moSuccess);
      if(moSuccess && numberOfMolecularOrbitals > 0)
      {
        int remainingOrbitalsToSkip = numberOfMolecularOrbitals - (orbitalWords.size() - 1);
        double dummyToken = 0.0;
        while(remainingOrbitalsToSkip > 0 && !_scanner.isAtEnd())
        {
          if(_scanner.scanDouble(dummyToken))
          {
            remainingOrbitalsToSkip -= 1;
          }
          else
          {
            break;
          }
        }
      }
    }
  }

  int numberOfElements = dimensions.x * dimensions.y * dimensions.z;
  std::vector<float> dataPoints;
  dataPoints.resize(numberOfElements);
  float maximumValue = std::numeric_limits<float>::lowest();
  float minimumValue = std::numeric_limits<float>::max();
  double sum=0.0;
  double sumSquared=0.0;
  for(int x=0;x<dimensions.x;x++) // X is the outer loop
  {
    for(int y=0;y<dimensions.y;y++) // Y is the middle loop
    {
      for(int z=0;z<dimensions.z;z++) // Z is the inner loop
      {
        // a value that is not a (finite) number is left where it is by the scanner: stop instead of going on with
        // an indeterminate value
        double value = 0.0;
        if(!_scanner.scanDouble(value)) {throw std::runtime_error("Could not parse the grid data");}
        int index = x+dimensions.x*y+z*dimensions.x*dimensions.y;
        dataPoints[index] = value;

        if(value>maximumValue) maximumValue = value;
        if(value<minimumValue) minimumValue = value;
        sum += value;
        sumSquared += value * value;
      }
    }
  }

  _frame->origin = origin;
  _frame->dimensions = dimensions;
  _frame->range = std::pair(minimumValue, maximumValue);
  _frame->average = numberOfElements > 0 ? (sum / double(numberOfElements)) : 0.0;
  _frame->variance = numberOfElements > 0 ? ((sumSquared - (sum * sum) / double(numberOfElements)) / double(std::max(1, numberOfElements - 1))) : 0.0;
  _frame->byteData = QByteArray(reinterpret_cast<char*>(dataPoints.data()), dataPoints.size() * sizeof(float));
  _frame->applyInferredMaterialType();

  _movies.push_back({_frame});
}
