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

#include "skposcarparser.h"
#include <QDebug>
#include <QString>
#include <QStringList>
#include <QtGlobal>
#include <cmath>
#include <algorithm>
#include <array>
#include <vector>
#include <qmath.h>
#include "symmetrykitprotocols.h"
#include "skasymmetricatom.h"
#include "skelement.h"

namespace
{
std::runtime_error parseError(const QString &message)
{
  return std::runtime_error(QString("POSCAR parse error: %1").arg(message).toStdString());
}

// A number of a POSCAR, the whole token: digits with an optional sign, point and exponent, the exponent also with
// the 'D' that Fortran writes ("0.5D-01" was refused), and finite: "nan" and "inf" were numbers that passed every
// check on the scaling factor and the cell.
double parseNumber(const QString &token, const QString &context)
{
  QString text = token;
  bool wellFormed = !text.isEmpty();
  for (QChar &character : text)
  {
    if (character == QChar('D') || character == QChar('d')) character = QChar('e');
    if (!((character >= QChar('0') && character <= QChar('9')) || character == QChar('+') || character == QChar('-') ||
          character == QChar('.') || character == QChar('e') || character == QChar('E')))
    {
      wellFormed = false;
    }
  }
  double value{};
  if (wellFormed)
  {
    bool success = false;
    value = text.toDouble(&success);
    wellFormed = success && std::isfinite(value);
  }
  if (!wellFormed)
  {
    throw parseError(QString("'%1' is not a number in %2").arg(token, context));
  }
  return value;
}

QStringList splitTokens(const QString &line)
{
  QStringList tokens{};
  qsizetype position = 0;

  while (position < line.size())
  {
    while (position < line.size() && line[position].isSpace())
    {
      ++position;
    }

    if (position >= line.size())
    {
      break;
    }

    const qsizetype start = position;
    while (position < line.size() && !line[position].isSpace())
    {
      ++position;
    }

    tokens.push_back(line.mid(start, position - start));
  }

  return tokens;
}

// '#' and '!' both start a comment (VASP input uses either)
void stripInlineComment(QString &line)
{
  for (qsizetype i = 0; i < line.size(); ++i)
  {
    if (line[i] == QChar('#') || line[i] == QChar('!'))
    {
      line.truncate(i);
      return;
    }
  }
}

bool isIntegerToken(const QString &token)
{
  if (token.isEmpty())
  {
    return false;
  }

  qsizetype index = 0;
  if (token[0] == QChar('+') || token[0] == QChar('-'))
  {
    if (token.size() == 1)
    {
      return false;
    }
    index = 1;
  }

  return std::all_of(token.begin() + index, token.end(),
                     [](QChar character) { return character >= QChar('0') && character <= QChar('9'); });
}

bool isAllIntegerTokens(const QStringList &tokens)
{
  return !tokens.isEmpty() &&
         std::all_of(tokens.begin(), tokens.end(), [](const QString &token) { return isIntegerToken(token); });
}

// The comment line, which may be empty (reading it as a token would skip a blank line and take the scaling factor
// for the comment). Carriage returns end a line as well: a file with "\r\n" or with "\r" alone has the lines of one
// with "\n" (read up to the "\n", the comment line swallowed a file of "\r" lines whole).
void skipCommentLine(Scanner &scanner)
{
  const QString &content = scanner.content();
  QString::const_iterator location = scanner.scanLocation();
  const QString::const_iterator end = content.constEnd();
  while (location != end && *location != QChar('\n') && *location != QChar('\r'))
  {
    ++location;
  }
  if (location != end)
  {
    const bool carriageReturn = *location == QChar('\r');
    ++location;
    if (carriageReturn && location != end && *location == QChar('\n')) ++location;
  }
  scanner.setScanLocation(location);
}

// The next line with content; blank lines are skipped by the scanner, and a line holding only a comment is skipped
// here (it used to come back empty, which the callers take for the end of the file).
QString readLine(Scanner &scanner)
{
  QString line;
  while (scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), line))
  {
    stripInlineComment(line);
    line = line.trimmed();
    if (!line.isEmpty()) return line;
  }
  return {};
}

QString readRequiredLine(Scanner &scanner, const QString &context)
{
  const QString line = readLine(scanner);
  if (line.isEmpty())
  {
    throw parseError(context);
  }

  return line;
}

double readScaleFactor(Scanner &scanner)
{
  const QString scaleLine = readRequiredLine(scanner, "missing universal scaling factor");
  const QStringList tokens = splitTokens(scaleLine);
  if (tokens.isEmpty())
  {
    throw parseError("missing universal scaling factor");
  }

  return parseNumber(tokens.front(), "the universal scaling factor");
}

double3x3 readLatticeVectors(Scanner &scanner)
{
  double3x3 unitCell{};

  for (int vectorIndex = 0; vectorIndex < 3; ++vectorIndex)
  {
    const QString line = readRequiredLine(scanner, QString("missing lattice vector %1").arg(vectorIndex + 1));
    const QStringList tokens = splitTokens(line);
    if (tokens.size() < 3)
    {
      throw parseError(QString("incomplete lattice vector %1").arg(vectorIndex + 1));
    }

    double *components[3][3] = {{&unitCell.ax, &unitCell.ay, &unitCell.az},
                                {&unitCell.bx, &unitCell.by, &unitCell.bz},
                                {&unitCell.cx, &unitCell.cy, &unitCell.cz}};
    for (int componentIndex = 0; componentIndex < 3; ++componentIndex)
    {
      *components[vectorIndex][componentIndex] =
          parseNumber(tokens[componentIndex], QString("lattice vector %1").arg(vectorIndex + 1));
    }
  }

  return unitCell;
}

std::vector<int> parseSpeciesCounts(const QStringList &tokens, const QString &context)
{
  if (tokens.isEmpty())
  {
    throw parseError(context);
  }

  std::vector<int> counts{};
  counts.reserve(static_cast<size_t>(tokens.size()));
  for (const QString &token : tokens)
  {
    bool success = false;
    const int count = isIntegerToken(token) ? token.toInt(&success) : 0;
    if (!success)
    {
      throw parseError(QString("expected species count in %1").arg(context));
    }
    // a negative count would be summed into the number of atoms and cast to an unsigned size downstream
    if (count < 0)
    {
      throw parseError(QString("negative species count %1 in %2").arg(count).arg(context));
    }
    counts.push_back(count);
  }

  return counts;
}

// VASP 5 lists the element symbols on a line before the species counts; VASP 4 has the counts alone.
std::pair<QStringList, std::vector<int>> readSpeciesLines(Scanner &scanner)
{
  const QString firstSpeciesLine = readRequiredLine(scanner, "missing element symbols or species counts");
  const QStringList firstTokens = splitTokens(firstSpeciesLine);

  if (isAllIntegerTokens(firstTokens))
  {
    return {QStringList{}, parseSpeciesCounts(firstTokens, "species counts line")};
  }

  const QString countsLine = readRequiredLine(scanner, "missing species counts after element symbols");
  const QStringList countTokens = splitTokens(countsLine);
  std::vector<int> counts = parseSpeciesCounts(countTokens, "species counts line");

  if (static_cast<size_t>(firstTokens.size()) != counts.size())
  {
    throw parseError(QString("number of element symbols (%1) does not match number of species counts (%2)")
                         .arg(firstTokens.size()).arg(counts.size()));
  }

  return {firstTokens, counts};
}

void readCoordinateModeLine(Scanner &scanner, bool &cartesian, bool &hasSelectiveDynamics)
{
  hasSelectiveDynamics = false;

  QString line = readRequiredLine(scanner, "missing coordinate mode or selective dynamics flag");
  if (line.startsWith(QString("selective"), Qt::CaseInsensitive))
  {
    hasSelectiveDynamics = true;
    line = readRequiredLine(scanner, "missing coordinate mode after selective dynamics flag");
  }

  const QStringList tokens = splitTokens(line);
  if (tokens.isEmpty())
  {
    throw parseError("missing Direct/Cartesian coordinate mode");
  }

  // VASP reads the first character of the line alone: 'C', 'c', 'K' or 'k' is Cartesian, 'D' or 'd' direct.
  const QString &mode = tokens.front();
  const QChar first = mode.front().toLower();
  if (first == QChar('d'))
  {
    cartesian = false;
    return;
  }

  if (first == QChar('c') || first == QChar('k'))
  {
    cartesian = true;
    return;
  }

  throw parseError(QString("expected Direct or Cartesian coordinate mode, got '%1'").arg(mode));
}

double3 parseAtomPosition(const QStringList &tokens, bool hasSelectiveDynamics)
{
  const qsizetype minimumTokenCount = hasSelectiveDynamics ? 6 : 3;
  if (tokens.size() < minimumTokenCount)
  {
    throw parseError("incomplete atom coordinate line");
  }

  return double3(parseNumber(tokens[0], "an atom coordinate line"), parseNumber(tokens[1], "an atom coordinate line"),
                 parseNumber(tokens[2], "an atom coordinate line"));
}

// The selective-dynamics flags of an atom line: 'T' lets the atom move along that lattice vector, 'F' holds it.
// They were neither checked nor kept.
bool3 parseFixedFlags(const QStringList &tokens)
{
  std::array<bool, 3> fixed{};
  for (int i = 0; i < 3; ++i)
  {
    const QString &flag = tokens[3 + i];
    const QChar first = flag.front().toUpper();
    // VASP reads a Fortran logical: T or F, also written .TRUE. and .FALSE.
    const QChar letter = (first == QChar('.') && flag.size() > 1) ? flag[1].toUpper() : first;
    if (letter != QChar('T') && letter != QChar('F'))
    {
      throw parseError(QString("expected a selective dynamics flag T or F, got '%1'").arg(flag));
    }
    fixed[static_cast<size_t>(i)] = letter == QChar('F');
  }
  return bool3(fixed[0], fixed[1], fixed[2]);
}

void assignAtomElement(const std::shared_ptr<SKAsymmetricAtom> &atom, const QString &chemicalElementString, int speciesIndex)
{
  atom->setDisplayName(chemicalElementString);
  // a VASP species label carries its POTCAR variant ('Fe_pv', 'O_s', 'Fe_pv/5ae3c0' in VASP 5.4 and later): the
  // element is the part before it (the whole label missed the table)
  qsizetype variantPosition = chemicalElementString.size();
  for (qsizetype i = 0; i < chemicalElementString.size(); ++i)
  {
    if (chemicalElementString[i] == QChar('_') || chemicalElementString[i] == QChar('/'))
    {
      variantPosition = i;
      break;
    }
  }
  // the table of chemical symbols is case-sensitive: 'FE' and 'fe' are read as 'Fe'
  QString chemicalElement = chemicalElementString.left(variantPosition).simplified().toLower();
  if (!chemicalElement.isEmpty())
  {
    chemicalElement.replace(0, 1, chemicalElement[0].toUpper());
  }
  if (const std::map<QString,int>::const_iterator index = PredefinedElements::atomicNumberData.find(chemicalElement);
      index != PredefinedElements::atomicNumberData.end())
  {
    atom->setElementIdentifier(index->second);
  }
  else
  {
    // an unnamed species takes its number in the file for an element; past the table there is none
    atom->setElementIdentifier(static_cast<size_t>(speciesIndex + 1) < PredefinedElements::predefinedElements.size() ? speciesIndex + 1 : 0);
  }
}
}  // namespace

SKPOSCARParser::SKPOSCARParser(QUrl url, bool proteinOnlyAsymmetricUnitCell, bool asMolecule, CharacterSet charactersToBeSkipped): SKParser(),
  _scanner(url, charactersToBeSkipped), _proteinOnlyAsymmetricUnitCell(proteinOnlyAsymmetricUnitCell),_asMolecule(asMolecule), _frame(std::make_shared<SKStructure>()), _spaceGroupHallNumber(1)
{
  _frame->kind = SKStructure::Kind::crystal;
  _frame->displayName = _scanner.displayName();
  _frame->drawUnitCell = true;
}

SKPOSCARParser::SKPOSCARParser(QString content, bool proteinOnlyAsymmetricUnitCell, bool asMolecule, CharacterSet charactersToBeSkipped): SKParser(),
  _scanner(content, charactersToBeSkipped), _proteinOnlyAsymmetricUnitCell(proteinOnlyAsymmetricUnitCell),_asMolecule(asMolecule), _frame(std::make_shared<SKStructure>()), _spaceGroupHallNumber(1)
{
  _frame->kind = SKStructure::Kind::crystal;
  _frame->drawUnitCell = true;
}

// The cell and the atoms of a POSCAR; the CHGCAR, LOCPOT and ELFCAR files start with the same block.
void SKPOSCARParser::parseStructure(Scanner &scanner, const std::shared_ptr<SKStructure> &frame) noexcept(false)
{
  // the first line is the comment, which may be empty
  skipCommentLine(scanner);
  const double scaleFactor = readScaleFactor(scanner);
  const double3x3 rawUnitCell = readLatticeVectors(scanner);
  // a zero scaling factor or a cell without volume gave infinite or NaN coordinates instead of an error
  if (scaleFactor == 0.0)
  {
    throw parseError("the universal scaling factor is zero");
  }
  const double rawVolume = std::fabs(rawUnitCell.determinant());
  if (!(rawVolume > 0.0))
  {
    throw parseError("the lattice vectors do not span a cell (zero volume)");
  }
  // a negative scaling factor is the volume of the cell: the lattice vectors are scaled to it
  const double scale = scaleFactor < 0.0 ? std::cbrt(-scaleFactor / rawVolume) : scaleFactor;
  const double3x3 unitCell = double3x3(scale * rawUnitCell[0], scale * rawUnitCell[1], scale * rawUnitCell[2]);
  const std::pair<QStringList, std::vector<int>> species = readSpeciesLines(scanner);
  const QStringList &elementLabels = species.first;
  const std::vector<int> &speciesCounts = species.second;

  bool cartesian = false;
  bool hasSelectiveDynamics = false;
  readCoordinateModeLine(scanner, cartesian, hasSelectiveDynamics);

  frame->cell = std::make_shared<SKCell>(unitCell);
  const double3x3 inverseUnitCell = unitCell.inverse();

  for (size_t speciesIndex = 0; speciesIndex < speciesCounts.size(); ++speciesIndex)
  {
    const int numberOfAtoms = speciesCounts[speciesIndex];
    const QString chemicalElementString = static_cast<qsizetype>(speciesIndex) < elementLabels.size()
                                              ? elementLabels[static_cast<qsizetype>(speciesIndex)].trimmed()
                                              : QString::number(speciesIndex + 1);

    for (int atomIndex = 0; atomIndex < numberOfAtoms; ++atomIndex)
    {
      const QString atomLine = readRequiredLine(scanner, "unexpected end of file while reading atom positions");
      const QStringList tokens = splitTokens(atomLine);
      const double3 position = parseAtomPosition(tokens, hasSelectiveDynamics);

      std::shared_ptr<SKAsymmetricAtom> atom = std::make_shared<SKAsymmetricAtom>();
      assignAtomElement(atom, chemicalElementString, static_cast<int>(speciesIndex));
      if (hasSelectiveDynamics) atom->setIsFixed(parseFixedFlags(tokens));
      // Cartesian positions are scaled by the scaling factor like the lattice vectors
      atom->setPosition(cartesian ? inverseUnitCell * (scale * position) : position);
      frame->atoms.push_back(atom);
    }
  }
}

void SKPOSCARParser::startParsing() noexcept(false)
{
  parseStructure(_scanner, _frame);

  _frame->applyInferredMaterialType();
  _movies.push_back({_frame});
}
