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

#include <cmath>
#include <ostream>
#include <QDataStream>
#include <QDebug>

#include "int3.h"
#include "bool3.h"
#include "hashcombine.h"

union double3
{
  double v[3];
  struct {double x, y, z;};

  double3(double x=0,double y=0, double z=0):x(x),y(y),z(z) {}
  double3(int3 a):x(double(a.x)),y(double(a.y)),z(double(a.z)) {}

  inline double & operator [] (int i) { return v[i]; }
  inline const double & operator [] (int i) const { return v[i]; }

  // normalises this vector in place and returns it (the port's long-standing API; callers rely on the mutation)
  double3 normalise();
  // returns a normalised copy and leaves this vector alone; a zero vector stays zero
  double3 normalized() const;
  double3 fract() const;
  static double3 randomVectorOnUnitSphere();

  inline double length() {return sqrt(x*x+y*y+z*z);}
  inline double length_squared() const {return (x*x+y*y+z*z);}
  inline double length() const {return sqrt(x*x+y*y+z*z);}
  inline static double3 abs(double3 v1) {return double3(std::abs(v1.x), std::abs(v1.y), std::abs(v1.z));}
  inline static double3 rint(double3 const &v) {return double3(std::rint(v.x), std::rint(v.y), std::rint(v.z));}
  // v - floor(v) rounds to 1.0 for tiny negative components (e.g. -5e-17); map that to 0.0 to stay in [0, 1)
  inline static double3 fract(double3 const &v)
  {
    double3 s(v.x - std::floor(v.x), v.y - std::floor(v.y), v.z - std::floor(v.z));
    if (s.x >= 1.0) s.x = 0.0;
    if (s.y >= 1.0) s.y = 0.0;
    if (s.z >= 1.0) s.z = 0.0;
    return s;
  }
  inline static double dot(const double3 &v1, const double3 &v2) {return v1.x*v2.x+v1.y*v2.y+v1.z*v2.z;}
  inline static double3 max(const double3 &v1, const double3 &v2) {return double3(std::max(v1.x,v2.x),std::max(v1.y,v2.y),std::max(v1.z,v2.z));}
  inline static double3 min(const double3 &v1, const double3 &v2) {return double3(std::min(v1.x,v2.x),std::min(v1.y,v2.y),std::min(v1.z,v2.z));}
  inline static double3 cross(const double3 &v1, const double3 &v2) {return double3(v1.y*v2.z - v2.y*v1.z, v1.z*v2.x - v2.z*v1.x, v1.x*v2.y - v2.x*v1.y);}
  inline static double3 normalize(const double3 &v)
  {
    // a zero vector stays zero, as in 'normalise()', instead of becoming NaN
    double length = sqrt((v.x * v.x) + (v.y * v.y) + (v.z * v.z));
    if (length == 0.0) return v;
    return double3(v.x / length, v.y / length, v.z / length);
  }
  inline static  double3 flip(double3 v, bool3 flip, double3 boundary) {return double3(flip.x ? boundary.x - v.x : v.x,
                                                                                       flip.y ? boundary.y - v.y : v.y,
                                                                                       flip.z ? boundary.z - v.z : v.z);}


  double3 operator-() const {return double3(-this->x, -this->y, -this->z);}
  double3& operator+=(const double3 &b) {this->x += b.x, this->y += b.y, this->z += b.z; return *this;}
  double3& operator-=(const double3 &b) {this->x -= b.x, this->y -= b.y, this->z -= b.z; return *this;}
  double3& operator*=(double b) {this->x *= b, this->y *= b, this->z *= b; return *this;}
  double3& operator/=(double b) {this->x /= b, this->y /= b, this->z /= b; return *this;}

  friend std::ostream& operator<<(std::ostream& out, const double3& vec) ;

  friend QDataStream &operator<<(QDataStream &, const double3 &);
  friend QDataStream &operator>>(QDataStream &, double3 &);

  friend QDebug operator<<(QDebug debug, const double3 &m);

  struct KeyHash{
      size_t operator()(const double3 &k) const{
      // combined in order: the earlier form, h1 ^ (h2 << 1) ^ h3, gave (a, b, c) and (c, b, a) the same hash
      size_t seed = 0;
      hash_combine(seed, k.x, k.y, k.z);
      return seed;
      }
  };

  // exact, as 'KeyHash' hashes the exact values; a tolerance cannot be used, since keys that compare equal must
  // have equal hashes
  struct KeyEqual{
    bool operator()( const double3& lhs, const double3& rhs ) const{
      return (lhs.x == rhs.x) && (lhs.y == rhs.y) && (lhs.z == rhs.z);
    }
  };
};


inline double3 operator+(const double3& a, const double3& b)
{
  return double3(a.x+b.x, a.y+b.y, a.z+b.z);
}

inline double3 operator-(const double3& a, const double3& b)
{
  return double3(a.x-b.x, a.y-b.y, a.z-b.z);
}

inline double3 operator*(const double3 &a, const double3 &b)
{
   return double3(a.x*b.x, a.y*b.y, a.z*b.z);
}

inline double3 operator/(const double3 &a, const double3 &b)
{
  return double3(a.x/b.x, a.y/b.y, a.z/b.z);
}

inline double3 operator*(const double3 &a, double b)
{
  return double3(a.x*b, a.y*b, a.z*b);
}

inline double3 operator*(const double &a, const double3 &b)
{
  return double3(a*b.x, a*b.y, a*b.z);
}
inline double3 operator/(const double3 &a, double b)
{
  return double3(a.x/b, a.y/b, a.z/b);
}

