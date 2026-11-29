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

#include <QDataStream>

// A union like int3 and double3: b[0..2] are x, y and z.
union bool3
{
  bool b[3];
  struct {bool x, y, z;};

  bool3(): x(false), y(false), z(false) {}
  bool3(bool x, bool y, bool z): x(x), y(y), z(z) {}
  inline bool & operator [] (int i) { return b[i]; }
  inline const bool & operator [] (int i) const { return b[i]; }

  friend QDataStream &operator<<(QDataStream &, const bool3 &);
  friend QDataStream &operator>>(QDataStream &, bool3 &);
};

