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

#include "skchgcarparser.h"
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
#include "skposcarparser.h"

SKCHGCARParser::SKCHGCARParser(QUrl url, bool onlyAsymmetricUnitCell, bool asMolecule, CharacterSet charactersToBeSkipped): SKParser(),
  _scanner(url, charactersToBeSkipped), _onlyAsymmetricUnitCell(onlyAsymmetricUnitCell),_asMolecule(asMolecule), _frame(std::make_shared<SKStructure>()), _spaceGroupHallNumber(1)
{
  _frame->kind = SKStructure::Kind::VASPDensityVolume;
  _frame->displayName = _scanner.displayName();
  _frame->drawUnitCell = true;
}



void SKCHGCARParser::startParsing()
{
  QString scannedLine;
  QStringList termsScannedLined{};
  bool succes = false;

  // the cell and the atoms: the same block as a POSCAR
  SKPOSCARParser::parseStructure(_scanner, _frame);
  std::shared_ptr<SKCell> cell = _frame->cell;

  // skip line
  _scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), scannedLine);
  #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), QString::SkipEmptyParts);
  #elif (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
    termsScannedLined = scannedLine.split(QRegExp("\\s+"), Qt::SkipEmptyParts);
  #else
    termsScannedLined = scannedLine.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
  #endif
  if(termsScannedLined.size()<3) {throw std::runtime_error("Missing dimensions");}

  int3 dimensions;
  dimensions.x = termsScannedLined[0].toInt(&succes);
  if(!succes) {throw std::runtime_error("Could not parse x-dimension");}

  dimensions.y = termsScannedLined[1].toInt(&succes);
  if(!succes) {throw std::runtime_error("Could not parse y-dimension");}

  dimensions.z = termsScannedLined[2].toInt(&succes);
  if(!succes) {throw std::runtime_error("Could not parse z-dimension");}

  double inverseVolume = 1.0/cell->volume();

  int numberOfElements = dimensions.x * dimensions.y * dimensions.z;
  std::vector<float> dataPoints;
  dataPoints.resize(numberOfElements);
  float maximumValue = std::numeric_limits<float>::lowest();
  float minimumValue = std::numeric_limits<float>::max();
  double sum=0.0;
  double sumSquared=0.0;
  int index=0;
  for(int z=0;z<dimensions.z;z++) // Z is the outer loop
  {
    for(int y=0;y<dimensions.y;y++) // Y is the middle loop
    {
      for(int x=0;x<dimensions.x;x++) // X is the inner loop
      {
        // a value that is not a (finite) number is left where it is by the scanner: stop instead of going on with
        // an indeterminate value
        double value = 0.0;
        if(!_scanner.scanDouble(value)) {throw std::runtime_error("Could not parse the grid data");}

        // data in CHGCAR is multiplied by the volume
        double dataPoint = value * inverseVolume;
        dataPoints[index] = float(dataPoint);

        if(dataPoint>maximumValue) maximumValue = float(dataPoint);
        if(dataPoint<minimumValue) minimumValue = float(dataPoint);
        sum += dataPoint;
        sumSquared += dataPoint * dataPoint;

        index++;
      }
    }
  }
  _frame->cell = cell;
  _frame->dimensions = dimensions;
  _frame->range = std::pair(minimumValue, maximumValue);
  _frame->average = numberOfElements > 0 ? (sum / double(numberOfElements)) : 0.0;
  _frame->variance = numberOfElements > 0 ? ((sumSquared - (sum * sum) / double(numberOfElements)) / double(std::max(1, numberOfElements - 1))) : 0.0;
  _frame->byteData = QByteArray(reinterpret_cast<char*>(dataPoints.data()), dataPoints.size() * sizeof(float));
  _frame->applyInferredMaterialType();

  _movies.push_back({_frame});
}
