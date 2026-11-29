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

#include "scanner.h"
#include <QFile>
#include <QTextStream>
#include <QFileInfo>
#include "characterset.h"
#include <cmath>

Scanner::Scanner(QUrl &url, CharacterSet charactersToBeSkipped): _charactersToBeSkipped(charactersToBeSkipped)
{
  QFile file(url.toLocalFile());
  QFileInfo info(file);

  if (file.open(QIODevice::ReadOnly | QIODevice::Text))
  {
    _displayName = info.baseName();
    QByteArray byteArray = file.readAll();
    _string = QString(byteArray);
  }
  file.close();

   _scanLocation = _string.constBegin();
}

Scanner::Scanner(QString &content, CharacterSet charactersToBeSkipped): _charactersToBeSkipped(charactersToBeSkipped)
{
  _string = content;
  _scanLocation = _string.constBegin();
}

QString::const_iterator Scanner::find_first_not_of(const QString & chars, const QString & text, QString::const_iterator location)
{
  QString::const_iterator it = location;
  QString::const_iterator end = text.constEnd();
  while(it != end)
  {
    if(chars.contains(*it) == false)
        return it;
    ++it;
  }

  return  text.constEnd();
}


QString::const_iterator Scanner::find_first_of(const QString & chars, const QString & text, QString::const_iterator location)
{
  QString::const_iterator it = location;
  QString::const_iterator end = text.constEnd();
  while(it != end)
  {
    if(chars.contains(*it))
        return it;
    ++it;
  }

  return  text.constEnd();
}

bool Scanner::scanCharacters(CharacterSet set, QString &into)
{
  QString::const_iterator found = find_first_not_of(set.string(), _string, _scanLocation);

  // the characters of the set up to the next other character, or up to the end of the string; none at all (the
  // next character is not in the set, or the string is done) is no match, as for the other scans
  if (found == _scanLocation || _scanLocation >= _string.constEnd())
  {
    into = QString("");
    return false;
  }
  into = QString(_scanLocation, found - _scanLocation);
  _scanLocation = found;
  return true;
}

bool Scanner::scanLine(QString &into)
{
  QString::const_iterator newlineLocation = find_first_of(CharacterSet::newlineCharacter().string(), _string, _scanLocation);

  // nothing left
  if (_scanLocation >= _string.constEnd())
  {
    into = QString("");
    return false;
  }

  // the last line need not end with a newline
  if (newlineLocation >= _string.constEnd())
  {
    into = QString(_scanLocation, _string.constEnd() - _scanLocation);
    _scanLocation = _string.constEnd();
  }
  else
  {
    into = QString(_scanLocation, newlineLocation - _scanLocation);
    _scanLocation = newlineLocation+1;
  }
  // a file with Windows line ends: the carriage return before the newline is not part of the line (it stayed on the
  // last value of every line)
  if (!into.isEmpty() && into.back() == QChar('\r')) into.chop(1);
  return true;
}

bool Scanner::scanUpToCharacters(CharacterSet set, QString &into)
{
  QString::const_iterator found = find_first_not_of(_charactersToBeSkipped.string(), _string, _scanLocation);

  if (found>=_string.constEnd())
  {
    _scanLocation = _string.constEnd();
    into = QString("");
    return false;
  }

  _scanLocation = found;

  // up to the next character of the set, or up to the end of the string (the last token need not be followed by
  // a delimiter)
  found = find_first_of(set.string(), _string, _scanLocation);
  into = QString(_scanLocation, found - _scanLocation);
  _scanLocation = found;
  // nothing scanned (the location is at a character of the set): no match, as for the other scans, or a loop over the
  // tokens stood still at a delimiter that is not skipped
  return !into.isEmpty();
}

bool Scanner::isAtEnd()
{
  return _scanLocation >= _string.constEnd();
}

bool Scanner::scanDouble(double &value)
{
  QString::const_iterator found = find_first_not_of(_charactersToBeSkipped.string(), _string, _scanLocation);

  if (found>=_string.constEnd())
  {
    _scanLocation = _string.constEnd();
    return false;
  }

  _scanLocation = found;
  const QString::const_iterator first = found;

  // the token runs up to the next skipped character or to the end of the string
  found = find_first_of(_charactersToBeSkipped.string(), _string, _scanLocation);
  const QString into = QString(first, found - first);
  _scanLocation = found;

  // the whole token or nothing (QString::toDouble refuses a token it cannot read whole), and a number, not "nan"
  // or "inf", which the conversion takes: as a coordinate, a cell length or an occupancy of a malformed file they
  // went on into the arithmetic. A token that is not a number is left to be scanned as something else.
  bool success = false;
  const double converted = into.toDouble(&success);
  if (!success || !std::isfinite(converted))
  {
    _scanLocation = first;
    return false;
  }
  value = converted;
  return true;
}

bool Scanner::scanInt(int &value)
{
  QString::const_iterator found = find_first_not_of(_charactersToBeSkipped.string(), _string, _scanLocation);

  if (found>=_string.constEnd())
  {
    _scanLocation = _string.constEnd();
    return false;
  }

  _scanLocation = found;
  const QString::const_iterator first = found;

  // the token runs up to the next skipped character or to the end of the string
  found = find_first_of(_charactersToBeSkipped.string(), _string, _scanLocation);
  const QString into = QString(first, found - first);
  _scanLocation = found;

  // the whole token or nothing; a token that is not an integer is left to be scanned as something else
  bool success = false;
  const int converted = into.toInt(&success);
  if (!success)
  {
    _scanLocation = first;
    return false;
  }
  value = converted;
  return true;
}
