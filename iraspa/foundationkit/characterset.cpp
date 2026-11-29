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

#include "characterset.h"

CharacterSet::CharacterSet()
{

}

CharacterSet::CharacterSet(QByteArray chars)
{
  _string = QString(chars);
}

// \x0A   \n    Linefeed (LF)
// \x0B   \v    Vertical tab (VT)
// \x0C   \f    Formfeed (FF)
// \x0D   \r    Carriage return (CR)
//
// The Latin-1 bytes NEL (\x85) and NBSP (\xA0) are not part of the sets: as single bytes they are no valid UTF-8,
// and were decoded to the replacement character U+FFFD, so that every undecodable byte of a file (the 0xC5 of a
// Latin-1 'Å') was read as a newline. The whitespace-and-newline set was also cut off at eight of its ten bytes,
// which lost it its tab.

CharacterSet CharacterSet::newlineCharacter()
{
  return CharacterSet(QByteArray("\x0A",1));
}

CharacterSet CharacterSet::newlineCharacterSet()
{
  return CharacterSet(QByteArray("\x0A\x0B\x0C\x0D",4));
}

CharacterSet CharacterSet::whitespaceAndNewlineCharacterSet()
{
  // the newline set and the whitespace set together
  return CharacterSet(QByteArray("\x0A\x0B\x0C\x0D\x20\x09",6));
}


CharacterSet CharacterSet::whitespaceCharacterSet()
{
  return CharacterSet(QByteArray("\x20\x09",2));
}
