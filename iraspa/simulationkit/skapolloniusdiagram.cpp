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

#include "skapolloniusdiagram.h"
#include "skvoronoi.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Implementation notes
// --------------------
// Two tangency problems arise, and both collapse onto the same small linear system. Requiring a
// sphere of radius t centred at c to touch site i from outside gives |c - x_i| = r_i + t. Squaring
// yields |c|^2 - 2 c.x_i + |x_i|^2 = t^2 + 2 r_i t + r_i^2, and subtracting the equation for one chosen
// site cancels both the |c|^2 and the t^2 term, leaving conditions that are *linear* in the four
// unknowns (c, t):
//
//     2 (x_i - x_0).c + 2 (r_i - r_0) t = (|x_i|^2 - r_i^2) - (|x_0|^2 - r_0^2).
//
// Four sites give three such rows, which is exactly enough to write c as an affine function of t;
// substituting back into any one tangency condition leaves a single quadratic in t. That is the
// vertex case. For a point on the trisector curve of three sites, two rows come from tangency and
// the third from the sampling plane, and the same solve applies. So one routine,
// solveTangencyRows, does the algebra for both, and neither case needs iteration or a high-degree
// predicate.
//
// The expensive part is not the algebra but deciding which quadruples of sites to try. Candidates
// are drawn from radical-diagram adjacency: the radical diagram is cheap, coincides with the
// Apollonius diagram when the radii are equal, and stays combinatorially close as they spread.
// Every candidate is then certified against an exhaustive neighbourhood search, so adjacency only
// influences which vertices are *found*, never whether a found vertex is real.

namespace
{
// (std::numbers::pi, which C++17 does not have)
constexpr double skPi = 3.14159265358979323846264338327950288;

// Three rows in four unknowns leave a line, and a quadratic meets a line at most twice, so a tangency has
// at most two solutions and they go in a fixed place. Millions of quadruples are solved and nearly all of
// them are thrown away again, so what a solution is returned in is worth as much as the algebra: a vector
// here would spend more time in the allocator than in the arithmetic.
struct TangentSpheres
{
  std::array<SKApolloniusTangentSphere, 2> spheres{};
  std::size_t count{0};

  void add(const SKApolloniusTangentSphere& sphere) { spheres[count++] = sphere; }
  const SKApolloniusTangentSphere* begin() const { return spheres.data(); }
  const SKApolloniusTangentSphere* end() const { return spheres.data() + count; }
  bool empty() const { return count == 0; }
};

// Solves three rows that are linear in the four unknowns (c, t) together with the tangency condition for
// the reference site, returning the at most two (c, t), restricted to t >= 0 unless negative clearance is
// admitted. Rows are given as `rows[i].c + timeCoefficients[i] * t = constants[i]`.
//
// Three rows in four unknowns leave a line, and the tangency condition, being quadratic, meets that line at
// most twice. The line is taken from the null space of the rows rather than by writing c as a function of t
// and substituting, because that function does not always exist. Three collinear site centres contribute
// two rows with parallel coefficients of c, leaving those coefficients of rank two; what the rows then fix
// is t, with c free to move along a direction, which is the circle of tangent spheres that three collinear
// spheres share. It is the same line either way, so reading it off the null space treats the arrangements
// alike, and the arrangement that has no c as a function of t is not special: it is simply the one whose
// null vector has no component along t.
// The two roots of a s^2 + b s + c = 0, the one written (-b + root) / 2a first and the one with the root
// taken away second, for a not zero and `squareRoot` the root of the discriminant.
//
// Written that way, one of the two is a difference of numbers nearly alike whenever a c is small beside b^2,
// and what is left of it is the rounding of the other. A small a is that case: one root goes off to infinity
// and the one that stays, the tangent sphere there actually is, came out with the digits that the size of
// 1/a had taken from it, a millionth of an Angstrom gone at an a of 1e-10. So the sum that does not cancel is
// formed once, and gives one root divided by a and the other as c divided by it.
std::pair<double, double> quadraticRoots(double a, double b, double c, double squareRoot)
{
  double sum = -0.5 * (b + std::copysign(squareRoot, b));
  if (sum == 0.0) return {0.0, 0.0};  // b and the discriminant both nothing, so c is too: a double root at zero
  return (b >= 0.0) ? std::pair{c / sum, sum / a} : std::pair{sum / a, c / sum};
}

TangentSpheres solveTangencyRows(const std::array<double3, 3>& rows, const double3& timeCoefficients,
                                 const double3& constants, const double3& referenceCentre, double referenceRadius,
                                 bool allowNegativeRadius = false)
{
  // The rows as three of four columns, the last column holding the coefficients of t.
  std::array<std::array<double, 4>, 3> system;
  double scale = 0.0;
  for (std::size_t i = 0; i < 3; ++i)
  {
    system[i] = {rows[i].x, rows[i].y, rows[i].z, timeCoefficients[i]};
    scale = std::max(scale, std::sqrt(rows[i].length_squared() + timeCoefficients[i] * timeCoefficients[i]));
  }

  // The determinant of the rows with one column struck out. Alternating in sign these are the components of
  // the null vector, the generalised cross product of the three rows.
  auto minorWithout = [&](std::size_t skipped)
  {
    std::array<std::size_t, 3> kept{};
    for (std::size_t column = 0, written = 0; column < 4; ++column)
      if (column != skipped) kept[written++] = column;
    auto entry = [&](std::size_t row, std::size_t column) { return system[row][kept[column]]; };
    return entry(0, 0) * (entry(1, 1) * entry(2, 2) - entry(1, 2) * entry(2, 1)) -
           entry(0, 1) * (entry(1, 0) * entry(2, 2) - entry(1, 2) * entry(2, 0)) +
           entry(0, 2) * (entry(1, 0) * entry(2, 1) - entry(1, 1) * entry(2, 0));
  };

  std::array<double, 4> along{minorWithout(0), -minorWithout(1), minorWithout(2), -minorWithout(3)};
  double alongNorm = std::sqrt(along[0] * along[0] + along[1] * along[1] + along[2] * along[2] + along[3] * along[3]);

  // Every minor vanishing means the rows have rank below three and leave a surface rather than a line, so
  // there is no isolated solution to find: four concyclic centres of equal radii, say, or for the trisector
  // case a sampling plane that holds the curve instead of cutting it.
  if (scale <= 0.0 || alongNorm < 1.0e-12 * scale * scale * scale) return {};
  for (double& component : along) component /= alongNorm;

  // A point on the line, found by striking out the column whose minor is largest, which is the best
  // conditioned of the four ways to do it, and holding that unknown at zero.
  std::size_t held = 0;
  for (std::size_t column = 1; column < 4; ++column)
    if (std::abs(along[column]) > std::abs(along[held])) held = column;
  std::array<std::size_t, 3> kept{};
  for (std::size_t column = 0, written = 0; column < 4; ++column)
    if (column != held) kept[written++] = column;

  // double3x3 is built from columns, so each column of the reduced rows becomes one of its columns.
  double3x3 reduced(double3(system[0][kept[0]], system[1][kept[0]], system[2][kept[0]]),
                    double3(system[0][kept[1]], system[1][kept[1]], system[2][kept[1]]),
                    double3(system[0][kept[2]], system[1][kept[2]], system[2][kept[2]]));
  double3 solved = reduced.inverse() * constants;

  std::array<double, 4> base{};
  base[held] = 0.0;
  for (std::size_t column = 0; column < 3; ++column) base[kept[column]] = solved[column];

  double3 baseCentre(base[0], base[1], base[2]);
  double baseRadius = base[3];
  double3 alongCentre(along[0], along[1], along[2]);
  double alongRadius = along[3];

  // Substituting c = baseCentre + s * alongCentre and t = baseRadius + s * alongRadius into the unsquared
  // tangency |c - x_ref| = r_ref + t, squared.
  double3 offset = baseCentre - referenceCentre;
  double reach = referenceRadius + baseRadius;
  double a = double3::dot(alongCentre, alongCentre) - alongRadius * alongRadius;
  double b = 2.0 * (double3::dot(offset, alongCentre) - reach * alongRadius);
  double c = double3::dot(offset, offset) - reach * reach;

  std::array<double, 2> roots{};
  std::size_t rootCount = 0;
  if (std::abs(a) < 1.0e-14)
  {
    if (std::abs(b) > 1.0e-14 * scale) roots[rootCount++] = -c / b;
  }
  else
  {
    double discriminant = b * b - 4.0 * a * c;
    // A double root is a discriminant of zero formed as the difference of two equal numbers, and comes out as
    // their rounding, of either sign: four spheres in a plane whose tangent sphere has its centre in that plane
    // (a planar ring of four atoms of two kinds) lost it whenever the rounding fell below zero. What is nothing
    // against the terms it is formed of is taken as nothing; those are the two squares that c is itself the
    // difference of, c being as small as b there.
    const double discriminantScale =
        b * b + 4.0 * std::abs(a) * (double3::dot(offset, offset) + reach * reach);
    if (discriminant < 0.0 && discriminant >= -1.0e-11 * discriminantScale) discriminant = 0.0;
    if (discriminant < 0.0) return {};
    const auto [withRootAdded, withRootTaken] = quadraticRoots(a, b, c, std::sqrt(discriminant));
    roots[rootCount++] = withRootAdded;
    roots[rootCount++] = withRootTaken;
  }

  TangentSpheres spheres;
  for (std::size_t root = 0; root < rootCount; ++root)
  {
    double s = roots[root];
    double t = baseRadius + s * alongRadius;
    if (t < 0.0 && !allowNegativeRadius) continue;

    // The rows hold the tangency conditions squared, so a root only satisfies the unsquared condition
    // |c - x| = r + t when r + t is not negative. With t confined to be non-negative this is automatic;
    // once negative t is admitted it has to be imposed, or the extraneous roots of the squaring are
    // taken for vertices.
    if (referenceRadius + t < 0.0) continue;

    spheres.add(SKApolloniusTangentSphere{baseCentre + s * alongCentre, t});
  }
  return spheres;
}

// The row contributed by requiring tangency to `centre`/`radius` relative to a reference site.
void tangencyRow(const double3& centre, double radius, const double3& referenceCentre, double referenceRadius,
                 double3& row, double& timeCoefficient, double& constant)
{
  row = 2.0 * (centre - referenceCentre);
  timeCoefficient = 2.0 * (radius - referenceRadius);
  constant = (double3::dot(centre, centre) - radius * radius) -
             (double3::dot(referenceCentre, referenceCentre) - referenceRadius * referenceRadius);
}

// The points of the trisector of three sites at one value of the clearance.
//
// Imposing all three tangencies at a fixed clearance leaves two linear conditions on the centre, whose
// intersection is a line, and one quadratic, so a trisector meets each clearance level in at most two
// points, one on each of the two branches that make up the curve. Sweeping the clearance therefore
// traverses the whole curve, and, usefully, the sweep runs out at a finite clearance exactly when the
// curve is closed: an open trisector reaches every clearance above its minimum.
// The line the centre of a sphere tangent to three sites lies on at one clearance, and the quadratic that places
// it along that line: a t^2 + b t + c = 0 for the centre base + t direction. Nothing where the two linear
// conditions do not meet in a line, which is where the three centres are collinear.
//
// The base is linear in the clearance and the direction does not depend on it, so the discriminant
// b^2 - 4 a c is a quadratic polynomial of the clearance: the clearances at which the trisector exists are an
// interval between its roots (or what lies outside them).
struct TrisectorLevel
{
  double3 base;
  double3 direction;
  double directionLength;
  double a;
  double b;
  double discriminant;
};

std::optional<TrisectorLevel> trisectorLevel(const std::array<double3, 3>& centres, const std::array<double, 3>& radii,
                                             double clearance)
{
  double referenceDistance = radii[0] + clearance;

  std::array<double3, 2> rows;
  std::array<double, 2> constants;
  for (std::size_t i = 0; i < 2; ++i)
  {
    double timeCoefficient = 0.0;
    tangencyRow(centres[i + 1], radii[i + 1], centres[0], radii[0], rows[i], timeCoefficient, constants[i]);
    constants[i] -= timeCoefficient * clearance;
  }

  double3 direction = double3::cross(rows[0], rows[1]);
  double directionLength = direction.length();
  double scale = std::max(rows[0].length(), rows[1].length());
  if (scale <= 0.0 || directionLength < 1.0e-12 * scale * scale) return std::nullopt;

  // Any point on the line where the two planes meet; the third row pins it down along the line.
  double3x3 matrix(double3(rows[0].x, rows[1].x, direction.x), double3(rows[0].y, rows[1].y, direction.y),
                   double3(rows[0].z, rows[1].z, direction.z));
  if (std::abs(matrix.determinant()) < 1.0e-30) return std::nullopt;
  double3 base = matrix.inverse() * double3(constants[0], constants[1], 0.0);

  double3 offset = base - centres[0];
  double a = double3::dot(direction, direction);
  double b = 2.0 * double3::dot(offset, direction);
  double c = double3::dot(offset, offset) - referenceDistance * referenceDistance;
  return TrisectorLevel{base, direction, directionLength, a, b, b * b - 4.0 * a * c};
}

std::vector<double3> trisectorPointsAtClearance(const std::array<double3, 3>& centres,
                                                const std::array<double, 3>& radii, double clearance)
{
  // The conditions below are the tangencies squared, so a clearance deeper than any of the three radii would be
  // answered with the extraneous roots of the squaring.
  double referenceDistance = radii[0] + clearance;
  if (referenceDistance < 0.0 || radii[1] + clearance < 0.0 || radii[2] + clearance < 0.0) return {};

  const std::optional<TrisectorLevel> level = trisectorLevel(centres, radii, clearance);
  if (!level.has_value() || level->discriminant < 0.0) return {};
  const double3& base = level->base;
  const double3& direction = level->direction;
  const double directionLength = level->directionLength;
  const double a = level->a;
  const double b = level->b;

  double root = std::sqrt(level->discriminant);
  std::vector<double3> points;
  points.push_back(base + ((-b + root) / (2.0 * a)) * direction);

  // The two are one where they lie within a billionth of an Angstrom of each other. That is a distance and has to
  // be asked as one: the coefficients of the quadratic are of different powers of a length, so against a sum of
  // them how near the two have to be to count as one would depend on how large the structure is.
  if ((root / a) * directionLength > 1.0e-9) points.push_back(base + ((-b - root) / (2.0 * a)) * direction);
  return points;
}

// The trisector of three sites whose centres lie on one line: a circle about that line, of one clearance the
// whole way round. With x the place along the line and rho the distance from it, the tangencies are
// (x - t_i)^2 + rho^2 = (r_i + clearance)^2 with t_i the places of the centres, and the differences of them are
// two linear conditions on x and the clearance. Nothing where the centres are not on a line (to the tolerance at
// which 'trisectorLevel' gives up), or where there is no such circle.
struct TrisectorCircle
{
  double3 centre;
  double3 axis;
  double radius;
  double clearance;
};

std::optional<TrisectorCircle> collinearTrisectorCircle(const std::array<double3, 3>& centres,
                                                        const std::array<double, 3>& radii)
{
  const double3 first = centres[1] - centres[0];
  const double3 second = centres[2] - centres[0];
  const double scale = 2.0 * std::max(first.length(), second.length());
  if (scale <= 0.0 || 4.0 * double3::cross(first, second).length() >= 1.0e-12 * scale * scale) return std::nullopt;

  const double3 axis = double3::normalize(first.length() > second.length() ? first : second);
  const double t1 = double3::dot(first, axis);
  const double t2 = double3::dot(second, axis);
  const double d1 = radii[1] - radii[0];
  const double d2 = radii[2] - radii[0];
  // -2 t_i x - 2 d_i clearance = r_i^2 - r_0^2 - t_i^2
  const double rhs1 = radii[1] * radii[1] - radii[0] * radii[0] - t1 * t1;
  const double rhs2 = radii[2] * radii[2] - radii[0] * radii[0] - t2 * t2;
  const double determinant = 4.0 * (t1 * d2 - t2 * d1);
  const double size = std::max({std::abs(t1), std::abs(t2), std::abs(d1), std::abs(d2)});
  if (std::abs(determinant) <= 1.0e-12 * size * size) return std::nullopt;
  const double x = (-2.0 * d2 * rhs1 + 2.0 * d1 * rhs2) / determinant;
  const double clearance = (-2.0 * t1 * rhs2 + 2.0 * t2 * rhs1) / determinant;
  if (radii[0] + clearance < 0.0 || radii[1] + clearance < 0.0 || radii[2] + clearance < 0.0) return std::nullopt;
  const double radiusSquared = (radii[0] + clearance) * (radii[0] + clearance) - x * x;
  if (!(radiusSquared > 1.0e-18)) return std::nullopt;
  return TrisectorCircle{centres[0] + x * axis, axis, std::sqrt(radiusSquared), clearance};
}

// The pair of directions the angle about the axis of a bisector sheet is measured in.
std::pair<double3, double3> sheetAngleFrame(const double3& axis)
{
  double3 reference = std::abs(axis.x) < 0.9 ? double3(1.0, 0.0, 0.0) : double3(0.0, 1.0, 0.0);
  double3 inPlane = double3::cross(axis, reference);
  inPlane = (1.0 / inPlane.length()) * inPlane;
  return {inPlane, double3::cross(axis, inPlane)};
}

// A point of the bisector sheet of two sites, at one clearance and one angle about the axis joining their
// centres. The sheet is one branch of a hyperboloid of revolution about that axis, so at each clearance
// the two tangent spheres meet in a circle, and the circle shrinks to a point at the apex below which the
// sheet does not reach.
std::optional<double3> bisectorSheetPoint(const double3& firstCentre, double firstRadius,
                                         const double3& secondCentre, double secondRadius, double clearance,
                                         double angle)
{
  double firstDistance = firstRadius + clearance;
  double secondDistance = secondRadius + clearance;
  if (firstDistance < 0.0 || secondDistance < 0.0) return std::nullopt;

  double3 axis = secondCentre - firstCentre;
  double separation = axis.length();
  if (separation < 1.0e-12) return std::nullopt;
  axis = (1.0 / separation) * axis;

  double along = (separation * separation + firstDistance * firstDistance - secondDistance * secondDistance) /
                 (2.0 * separation);
  double radialSquared = firstDistance * firstDistance - along * along;
  if (radialSquared < 0.0) return std::nullopt;
  double radial = std::sqrt(radialSquared);

  const auto [inPlane, across] = sheetAngleFrame(axis);
  return firstCentre + along * axis + (radial * std::cos(angle)) * inPlane + (radial * std::sin(angle)) * across;
}

// A point of a bisector sheet the other way about: the sheet laid flat as a disc, with the distance from the
// centre the clearance above the apex and the angle the angle about the axis. The sheet is one branch of a
// hyperboloid of revolution, or a plane, and either way this is one to one, so curves on the sheet keep their
// nesting on the disc.
double2 flattenedOnSheet(const double3& firstCentre, double firstRadius, const double3& secondCentre,
                         double secondRadius, const double3& point)
{
  double3 axis = secondCentre - firstCentre;
  double separation = axis.length();
  axis = (1.0 / separation) * axis;
  const auto [inPlane, across] = sheetAngleFrame(axis);
  double3 offset = point - firstCentre;
  double apex = 0.5 * (separation - firstRadius - secondRadius);
  double height = std::max(0.0, offset.length() - firstRadius - apex);
  double angle = std::atan2(double3::dot(offset, across), double3::dot(offset, inPlane));
  return double2(height * std::cos(angle), height * std::sin(angle));
}

// Identifies a vertex by its four sites in a translation-invariant way, so that every periodic
// copy, and every one of the four sites that generates it, yields the same key.
//
// The four sites alone are not an identity. A quadruple admits up to two distinct tangent spheres,
// the two roots of the quadratic, and both can be empty and so both be genuine vertices; Kamarianakis
// distinguishes them as v_ijkl and v_ikjl by the orientation of the tetrahedron of tangency points, taken here
// on their directions from the centre.
// Keying on the sites alone therefore collides two different vertices and silently drops one, which
// leaves the arcs between them unpaired. `orientation` separates them.
struct SiteTuple
{
  std::array<std::int64_t, 16> data{};
  std::int64_t orientation{0};
  bool operator<(const SiteTuple& other) const
  {
    if (data != other.data) return data < other.data;
    return orientation < other.orientation;
  }
  bool operator==(const SiteTuple& other) const { return data == other.data && orientation == other.orientation; }
};

}  // namespace

// For each position, one of the positions it coincides with to within `tolerance`, the same one for all of
// a coinciding set, so that what shares an answer is what is the same point. Coincidence is periodic: a
// point near a face of the cell coincides with one near the opposite face.
//
// A grid of the tolerance's own size is laid over the cell and the points are dropped into it, so a point
// can only coincide with the points in its own cell of the grid or in one of the twenty-six around it, and
// what has to be searched does not grow with how many points coincide. Every match is united, not only the
// first: two copies slightly further apart than the tolerance belong to one set when a third lies between them.
//
// The grid may be coarser than the tolerance and still be right, since what it has to do is put every pair
// closer than the tolerance within a cell of each other, which a coarser grid also does; that is what lets
// the division count be capped, and it is capped so that a very large cell cannot ask for more divisions
// than there are numbers to count them with. Only the occupied cells are held, so the count costs nothing.
//
// Declared in the interface, so that the grouping can be tested on its own.
std::vector<std::size_t> coincidentGroups(const double3x3& unitCell, const double3x3& inverseCell,
                                          const double3& perpendicularWidths, const std::vector<double3>& positions,
                                          double tolerance)
{
  // no positive tolerance: nothing coincides, and the bucket width below would divide by it
  if (!(tolerance > 0.0))
  {
    std::vector<std::size_t> alone(positions.size());
    std::iota(alone.begin(), alone.end(), std::size_t{0});
    return alone;
  }

  constexpr std::int32_t mostDivisions = 1 << 20;
  auto divisionsAlong = [&](double width)
  { return std::clamp(static_cast<std::int32_t>(std::min(width / tolerance, 1.0e9)), 1, mostDivisions); };
  int3 divisions(divisionsAlong(perpendicularWidths.x), divisionsAlong(perpendicularWidths.y),
                 divisionsAlong(perpendicularWidths.z));

  auto cellOf = [&](const double3& position)
  {
    double3 fractional = double3::fract(inverseCell * position);
    return int3(std::min(divisions.x - 1, static_cast<std::int32_t>(fractional.x * divisions.x)),
                std::min(divisions.y - 1, static_cast<std::int32_t>(fractional.y * divisions.y)),
                std::min(divisions.z - 1, static_cast<std::int32_t>(fractional.z * divisions.z)));
  };

  struct CellHash
  {
    std::size_t operator()(const std::array<std::int32_t, 3>& cell) const
    {
      std::size_t hash = 1469598103934665603ull;
      for (std::int32_t coordinate : cell) hash = (hash ^ static_cast<std::size_t>(coordinate)) * 1099511628211ull;
      return hash;
    }
  };
  std::unordered_map<std::array<std::int32_t, 3>, std::vector<std::size_t>, CellHash> occupants;

  // Coincidence is transitive: a vertex within tolerance of two earlier copies that are slightly further apart
  // than the tolerance from each other joins them into one group. Every match is united (union-find), not only
  // the first, which used to leave such copies in separate groups.
  std::vector<std::size_t> parent(positions.size());
  for (std::size_t p = 0; p < positions.size(); ++p) parent[p] = p;
  auto find = [&parent](std::size_t node)
  {
    while (parent[node] != node) node = parent[node] = parent[parent[node]];
    return node;
  };
  for (std::size_t p = 0; p < positions.size(); ++p)
  {
    int3 own = cellOf(positions[p]);

    for (std::int32_t ox = -1; ox <= 1; ++ox)
      for (std::int32_t oy = -1; oy <= 1; ++oy)
        for (std::int32_t oz = -1; oz <= 1; ++oz)
        {
          std::array<std::int32_t, 3> neighbour{(own.x + ox + divisions.x) % divisions.x,
                                                (own.y + oy + divisions.y) % divisions.y,
                                                (own.z + oz + divisions.z) % divisions.z};
          auto entry = occupants.find(neighbour);
          if (entry == occupants.end()) continue;
          for (std::size_t other : entry->second)
          {
            double3 delta = inverseCell * (positions[p] - positions[other]);
            delta = double3(delta.x - std::round(delta.x), delta.y - std::round(delta.y),
                            delta.z - std::round(delta.z));
            if ((unitCell * delta).length() < tolerance)
            {
              std::size_t left = find(p);
              std::size_t right = find(other);
              if (left != right) parent[left] = right;
            }
          }
        }

    occupants[{own.x, own.y, own.z}].push_back(p);
  }

  // the representative of each vertex's group (a vertex alone in its group is its own)
  std::vector<std::size_t> group(positions.size());
  for (std::size_t p = 0; p < positions.size(); ++p) group[p] = find(p);
  return group;
}

namespace
{

// For the sets that are asked about a key far more often than they are read in order. Ordinary FNV-1a
// over the words of the key.
struct SiteWordsHash
{
  std::size_t operator()(const std::vector<std::int64_t>& words) const
  {
    std::size_t hash = 1469598103934665603ull;
    for (std::int64_t word : words) hash = (hash ^ static_cast<std::size_t>(word)) * 1099511628211ull;
    return hash;
  }
};

struct SiteTupleHash
{
  std::size_t operator()(const SiteTuple& key) const
  {
    std::size_t hash = 1469598103934665603ull;
    for (std::int64_t word : key.data) hash = (hash ^ static_cast<std::size_t>(word)) * 1099511628211ull;
    return (hash ^ static_cast<std::size_t>(key.orientation)) * 1099511628211ull;
  }
};

// Sorts (site, image) pairs and rebases the images on the first pair, which removes the lattice
// translation. `count` pairs are used; the remainder of the key stays zero. When `permutation` is
// given it receives the sorted order, so that a caller can evaluate the orientation of the tangency
// tetrahedron in the same canonical order and get a sign that does not depend on how the quadruple
// happened to be enumerated.
SiteTuple canonicalTuple(const std::size_t* indices, const int3* images, std::size_t count, int3& appliedOffset,
                         std::array<std::size_t, 4>* permutation = nullptr)
{
  std::array<std::array<std::int64_t, 5>, 4> pairs{};
  for (std::size_t i = 0; i < count; ++i)
    pairs[i] = {static_cast<std::int64_t>(indices[i]), images[i].x, images[i].y, images[i].z,
                static_cast<std::int64_t>(i)};
  std::sort(pairs.begin(), pairs.begin() + static_cast<std::ptrdiff_t>(count),
            [](const auto& lhs, const auto& rhs)
            {
              return std::tie(lhs[0], lhs[1], lhs[2], lhs[3]) < std::tie(rhs[0], rhs[1], rhs[2], rhs[3]);
            });

  appliedOffset = int3(static_cast<std::int32_t>(pairs[0][1]), static_cast<std::int32_t>(pairs[0][2]),
                       static_cast<std::int32_t>(pairs[0][3]));

  SiteTuple key;
  for (std::size_t i = 0; i < count; ++i)
  {
    key.data[4 * i + 0] = pairs[i][0];
    key.data[4 * i + 1] = pairs[i][1] - appliedOffset.x;
    key.data[4 * i + 2] = pairs[i][2] - appliedOffset.y;
    key.data[4 * i + 3] = pairs[i][3] - appliedOffset.z;
    if (permutation != nullptr) (*permutation)[i] = static_cast<std::size_t>(pairs[i][4]);
  }
  return key;
}

}  // namespace

// Exported for testing (see the interface); the two below are used by vertexBranches and the ring walk.
// Whether site m, tangent where sites i, j and k are, lies on their curve all along it. The curve is what the two
// equations of the trisector cut out, and every one of them is a row (c_m - c_i, r_m - r_i, K_m - K_i). A site
// tangent at a point of the curve has its K settled by its other two entries, so it adds no equation exactly when
// its first two entries are a combination of those of the two others in the triple.
bool onCurveOf(const std::vector<double3>& centres, const std::vector<double>& radii, std::size_t i, std::size_t j,
               std::size_t k, std::size_t m)
{
  constexpr double sameCurveTolerance = 1.0e-9;
  auto row = [&](std::size_t site)
  {
    double3 offset = centres[site] - centres[i];
    return std::array<double, 4>{offset.x, offset.y, offset.z, radii[site] - radii[i]};
  };
  auto inner = [](const std::array<double, 4>& lhs, const std::array<double, 4>& rhs)
  { return lhs[0] * rhs[0] + lhs[1] * rhs[1] + lhs[2] * rhs[2] + lhs[3] * rhs[3]; };
  // Gram-Schmidt. A zero row (a site coinciding with site i) has no direction to remove along; the division by its
  // norm gave 0/0, which -ffast-math leaves undefined.
  auto remove = [&](std::array<double, 4>& from, const std::array<double, 4>& along)
  {
    const double norm = inner(along, along);
    if (norm == 0.0) return;
    const double share = inner(from, along) / norm;
    for (std::size_t c = 0; c < 4; ++c) from[c] -= share * along[c];
  };

  std::array<double, 4> first = row(j);
  std::array<double, 4> second = row(k);
  std::array<double, 4> candidate = row(m);
  const double size = inner(candidate, candidate);
  const double secondSize = inner(second, second);
  remove(second, first);
  // a second row that is a multiple of the first (three sites in line with radii changing linearly) leaves only
  // round-off, along which the candidate would be divided by nearly nothing: the rows then span one direction and
  // the candidate is tested against that
  if (inner(second, second) <= sameCurveTolerance * sameCurveTolerance * secondSize) second = {0.0, 0.0, 0.0, 0.0};
  remove(candidate, first);
  remove(candidate, second);
  return inner(candidate, candidate) <= sameCurveTolerance * sameCurveTolerance * size;
}

// The sites on one curve in cyclic order round its direction, from their unit directions at a point of it.
std::vector<std::size_t> cyclicOrder(const std::vector<double3>& unitToSite, std::vector<std::size_t> sites,
                                     const double3& direction)
{
  double3 middle(0.0, 0.0, 0.0);
  for (std::size_t s : sites) middle = middle + unitToSite[s];
  middle = (1.0 / static_cast<double>(sites.size())) * middle;
  // the angles are measured from the first site that does not sit at the middle; when every site does (all their
  // directions coincide) there is no order to decide, and the normalisation divided by zero
  double3 across(0.0, 0.0, 0.0);
  for (std::size_t s : sites)
  {
    across = unitToSite[s] - middle;
    if (across.length_squared() > 0.0) break;
  }
  if (!(across.length_squared() > 0.0)) return sites;
  across = (1.0 / across.length()) * across;
  double3 round = double3::cross(direction, across);
  std::vector<std::pair<double, std::size_t>> byAngle;
  for (std::size_t s : sites)
  {
    double3 offset = unitToSite[s] - middle;
    byAngle.push_back({std::atan2(double3::dot(offset, round), double3::dot(offset, across)), s});
  }
  std::sort(byAngle.begin(), byAngle.end());
  for (std::size_t s = 0; s < sites.size(); ++s) sites[s] = byAngle[s].second;
  return sites;
}

namespace
{

// The edges leaving a vertex: which triples of its sites carry one, and in which direction.
//
// Wang et al. give the tangent to the trisector of three sites at a point v as the cross product of
// the differences of the unit vectors from v to the sites, each such difference being the normal of
// one bisector sheet at v. That fixes the line but not which of its two halves is in the diagram.
// Moving off v along the trisector keeps the three sites equidistant while every other site becomes
// nearer or farther; only where all of them become farther does the tangent sphere stay empty and the
// arc belong to the diagram. The clearance to site m has gradient u_m, the unit vector from m to v, so
// the gap between site m and the triple grows along a direction d at the rate (u_m - u_i).d, and its
// sign is the test. A half on which no site encroaches is an edge.
//
// With four sites each triple omits one site, whose gap grows one way and shrinks the other, so exactly
// one half of each of the four trisectors survives and there are four branches. With more, a triple can
// lose both halves, to different sites, and only those triples whose tangency points span a facet of
// the hull of all of them keep one.
//
// A rate too small to have a reliable sign means one of two things. The site can lie on the same curve as the
// triple, in which case it is tied with them along the whole of it and there is nothing to decide: every triple
// of such a set names one curve, so they are one branch and it holds them all, in cyclic order round the direction.
// The tangency points of those sites are the corners of one facet of the hull, and neighbours along that facet
// are the cells that meet along the edge. Otherwise the gap is governed by curvature rather than slope, which
// this test cannot see. Rather than guess, such a branch is admitted and reported through `ambiguous`, so that a
// diagram resting on a guess cannot claim to be consistent.
std::vector<SKApolloniusBranch> vertexBranches(const double3& centre, const std::vector<double3>& siteCentres,
                                              const std::vector<double>& siteRadii, std::size_t& ambiguous)
{
  std::size_t count = siteCentres.size();
  std::vector<double3> unitToSite(count);
  for (std::size_t s = 0; s < count; ++s)
  {
    double3 delta = centre - siteCentres[s];
    double length = delta.length();
    unitToSite[s] = (length > 1.0e-12) ? (1.0 / length) * delta : double3(0.0, 0.0, 0.0);
  }

  constexpr double decidableRate = 1.0e-9;
  std::vector<SKApolloniusBranch> branches;
  std::vector<std::vector<std::size_t>> facets;  // the sites of each branch by position, to know one seen before
  for (std::size_t i = 0; i < count; ++i)
    for (std::size_t j = i + 1; j < count; ++j)
      for (std::size_t k = j + 1; k < count; ++k)
      {
        double3 tangent = double3::cross(unitToSite[i] - unitToSite[j], unitToSite[j] - unitToSite[k]);
        double length = tangent.length();
        if (length < 1.0e-14) continue;  // the three bisector normals are dependent: no trisector here
        tangent = (1.0 / length) * tangent;

        for (double sign : {1.0, -1.0})
        {
          double3 direction = sign * tangent;
          bool outgoing = true;
          bool undecided = false;
          std::vector<std::size_t> facet{i, j, k};
          for (std::size_t m = 0; m < count && outgoing; ++m)
          {
            if (m == i || m == j || m == k) continue;
            double rate = double3::dot(unitToSite[m] - unitToSite[i], direction);
            if (rate < -decidableRate)
              outgoing = false;
            else if (rate <= decidableRate)
            {
              if (onCurveOf(siteCentres, siteRadii, i, j, k, m))
                facet.push_back(m);
              else
                undecided = true;
            }
          }
          if (!outgoing) continue;

          // The same curve leaving the same way, reached again through another triple of its sites.
          std::sort(facet.begin(), facet.end());
          bool seen = false;
          for (std::size_t b = 0; b < branches.size() && !seen; ++b)
            seen = facets[b] == facet && double3::dot(branches[b].direction, direction) > 0.0;
          if (seen) continue;

          if (undecided) ++ambiguous;
          facets.push_back(facet);
          branches.push_back(SKApolloniusBranch{cyclicOrder(unitToSite, facet, direction), direction});
        }
      }
  return branches;
}

// Orientation of the tetrahedron of unit directions from the centre of a tangent sphere to its four sites,
// taken in canonical site order. This is the sign that distinguishes the two vertices a quadruple can support.
//
// The directions and not the tangency points themselves, which stand at the signed radius along them. A negative
// radius puts each point on the far side of the centre, turning the tetrahedron inside out, so one root of each
// sign would come out with the same sign here and the second to be found be taken for the first. The roots of a
// quadruple have opposite orientations of their directions whatever the signs of their radii.
std::int64_t tangencyOrientation(const double3& centre, const std::array<double3, 4>& siteCentres,
                                 const std::array<std::size_t, 4>& permutation)
{
  std::array<double3, 4> direction;
  for (std::size_t i = 0; i < 4; ++i)
  {
    double3 delta = siteCentres[permutation[i]] - centre;
    double length = delta.length();
    direction[i] = (length > 1.0e-12) ? (1.0 / length) * delta : double3(0.0, 0.0, 0.0);
  }
  double determinant = double3::dot(direction[1] - direction[0],
                                    double3::cross(direction[2] - direction[0], direction[3] - direction[0]));
  return (determinant >= 0.0) ? 1 : -1;
}


// A cell list over site images, used for the exhaustive emptiness certification. The certification
// must not depend on the candidate adjacency, or a spurious vertex could slip through.
struct SiteGrid
{
  double3x3 cell;
  double3x3 inverseCell;
  int3 binCount;
  double3 binWidth;
  std::vector<double3> positions;
  std::vector<std::vector<std::size_t>> bins;

  void build(const double3x3& unitCell, const double3x3& unitCellInverse, const double3& perpendicularWidths,
             const std::vector<double3>& fractionalPositions, double volume)
  {
    cell = unitCell;
    inverseCell = unitCellInverse;
    std::size_t count = fractionalPositions.size();
    double target = std::cbrt(volume / std::max(1.0, static_cast<double>(count) / 4.0));
    binCount = int3(std::max(1, static_cast<std::int32_t>(perpendicularWidths.x / target)),
                    std::max(1, static_cast<std::int32_t>(perpendicularWidths.y / target)),
                    std::max(1, static_cast<std::int32_t>(perpendicularWidths.z / target)));
    binWidth = double3(perpendicularWidths.x / binCount.x, perpendicularWidths.y / binCount.y,
                       perpendicularWidths.z / binCount.z);

    positions.resize(count);
    bins.assign(static_cast<std::size_t>(binCount.x) * static_cast<std::size_t>(binCount.y) *
                    static_cast<std::size_t>(binCount.z),
                {});
    for (std::size_t i = 0; i < count; ++i)
    {
      double3 fractional = double3::fract(fractionalPositions[i]);
      positions[i] = cell * fractional;
      std::int32_t bx = std::min(binCount.x - 1, static_cast<std::int32_t>(fractional.x * binCount.x));
      std::int32_t by = std::min(binCount.y - 1, static_cast<std::int32_t>(fractional.y * binCount.y));
      std::int32_t bz = std::min(binCount.z - 1, static_cast<std::int32_t>(fractional.z * binCount.z));
      bins[static_cast<std::size_t>((bz * binCount.y + by) * binCount.x + bx)].push_back(i);
    }
  }

  // Visits every site image whose centre lies within `searchRadius` of `wrappedCentre`, reporting
  // the site index, its image position, and the lattice image it came from.
  template <typename Visitor>
  void forEachNear(const double3& wrappedCentre, double searchRadius, Visitor&& visit) const
  {
    auto split = [](std::int32_t coordinate, std::int32_t extent)
    {
      std::int32_t image = (coordinate >= 0) ? coordinate / extent : -((-coordinate + extent - 1) / extent);
      return std::pair<std::int32_t, std::int32_t>{coordinate - image * extent, image};
    };

    double3 fractional = inverseCell * wrappedCentre;
    std::int32_t cx = std::min(binCount.x - 1, static_cast<std::int32_t>(fractional.x * binCount.x));
    std::int32_t cy = std::min(binCount.y - 1, static_cast<std::int32_t>(fractional.y * binCount.y));
    std::int32_t cz = std::min(binCount.z - 1, static_cast<std::int32_t>(fractional.z * binCount.z));

    int3 span(static_cast<std::int32_t>(std::ceil(searchRadius / binWidth.x)) + 1,
              static_cast<std::int32_t>(std::ceil(searchRadius / binWidth.y)) + 1,
              static_cast<std::int32_t>(std::ceil(searchRadius / binWidth.z)) + 1);

    for (std::int32_t oz = -span.z; oz <= span.z; ++oz)
      for (std::int32_t oy = -span.y; oy <= span.y; ++oy)
        for (std::int32_t ox = -span.x; ox <= span.x; ++ox)
        {
          auto [bx, lx] = split(cx + ox, binCount.x);
          auto [by, ly] = split(cy + oy, binCount.y);
          auto [bz, lz] = split(cz + oz, binCount.z);
          int3 image(lx, ly, lz);
          double3 shift = cell * double3(lx, ly, lz);
          for (std::size_t j : bins[static_cast<std::size_t>((bz * binCount.y + by) * binCount.x + bx)])
            visit(j, positions[j] + shift, image);
        }
  }

  // Whether any site image overlaps the sphere of radius `radius` about `wrappedCentre`, which is to say
  // whether any site comes nearer to it than r_j + radius. This is the certification a candidate vertex
  // has to pass, and nearly every candidate proposed fails it, so what the test costs is decided by how
  // quickly a failure is found. The bins are therefore taken in shells outwards from the one the centre
  // is in, and the search stops at the first site that overlaps: an intruder is usually close by, being a
  // site that was nearly a site of the vertex, and is met in the first shell or two. A sphere that is
  // genuinely empty costs the full search, as it must.
  bool intrudes(const double3& wrappedCentre, double radius, const std::vector<double>& radii, double maximumRadius,
                double tolerance) const
  {
    auto split = [](std::int32_t coordinate, std::int32_t extent)
    {
      std::int32_t image = (coordinate >= 0) ? coordinate / extent : -((-coordinate + extent - 1) / extent);
      return std::pair<std::int32_t, std::int32_t>{coordinate - image * extent, image};
    };

    double searchRadius = std::max(0.0, radius + maximumRadius);
    double3 fractional = inverseCell * wrappedCentre;
    std::int32_t cx = std::min(binCount.x - 1, static_cast<std::int32_t>(fractional.x * binCount.x));
    std::int32_t cy = std::min(binCount.y - 1, static_cast<std::int32_t>(fractional.y * binCount.y));
    std::int32_t cz = std::min(binCount.z - 1, static_cast<std::int32_t>(fractional.z * binCount.z));

    int3 span(static_cast<std::int32_t>(std::ceil(searchRadius / binWidth.x)) + 1,
              static_cast<std::int32_t>(std::ceil(searchRadius / binWidth.y)) + 1,
              static_cast<std::int32_t>(std::ceil(searchRadius / binWidth.z)) + 1);
    std::int32_t widest = std::max({span.x, span.y, span.z});

    for (std::int32_t shell = 0; shell <= widest; ++shell)
      for (std::int32_t oz = -std::min(shell, span.z); oz <= std::min(shell, span.z); ++oz)
        for (std::int32_t oy = -std::min(shell, span.y); oy <= std::min(shell, span.y); ++oy)
          for (std::int32_t ox = -std::min(shell, span.x); ox <= std::min(shell, span.x); ++ox)
          {
            if (std::max({std::abs(ox), std::abs(oy), std::abs(oz)}) != shell) continue;

            auto [bx, lx] = split(cx + ox, binCount.x);
            auto [by, ly] = split(cy + oy, binCount.y);
            auto [bz, lz] = split(cz + oz, binCount.z);
            double3 shift = cell * double3(lx, ly, lz);
            for (std::size_t j : bins[static_cast<std::size_t>((bz * binCount.y + by) * binCount.x + bx)])
              if ((wrappedCentre - (positions[j] + shift)).length() < radii[j] + radius - tolerance) return true;
          }
    return false;
  }

  // Clearance min_j(|x - x_j| - r_j) at a point, together with the site image that attains it.
  // `upperBound` must be an upper bound on the answer so the search radius can be sized exactly.
  double clearance(const double3& wrappedPoint, const std::vector<double>& radii, double upperBound,
                   double maximumRadius, std::size_t& nearestIndex, int3& nearestImage) const
  {
    double best = upperBound;
    nearestIndex = std::numeric_limits<std::size_t>::max();
    forEachNear(wrappedPoint, upperBound + maximumRadius,
                [&](std::size_t j, const double3& image, const int3& latticeImage)
                {
                  double value = (wrappedPoint - image).length() - radii[j];
                  if (value < best)
                  {
                    best = value;
                    nearestIndex = j;
                    nearestImage = latticeImage;
                  }
                });
    return best;
  }
};

}  // namespace

namespace
{
// The spheres tangent to four sites, as `skApolloniusTangentSpheres` gives them but without allocating,
// which is what the searches over quadruples use.
TangentSpheres tangentSpheresOf(const std::array<double3, 4>& centres, const std::array<double, 4>& radii,
                                bool allowNegativeRadius)
{
  std::array<double3, 3> rows;
  double3 timeCoefficients(0.0, 0.0, 0.0);
  double3 constants(0.0, 0.0, 0.0);
  double timeArray[3];
  double constantArray[3];
  for (std::size_t i = 0; i < 3; ++i)
    tangencyRow(centres[i + 1], radii[i + 1], centres[0], radii[0], rows[i], timeArray[i], constantArray[i]);

  timeCoefficients = double3(timeArray[0], timeArray[1], timeArray[2]);
  constants = double3(constantArray[0], constantArray[1], constantArray[2]);
  TangentSpheres solutions =
      solveTangencyRows(rows, timeCoefficients, constants, centres[0], radii[0], allowNegativeRadius);

  // solveTangencyRows can only impose the unsquared tangency for the site it was given as reference.
  // The other three were folded into differences of squares, so each needs the same test, and each
  // needs its distance to come out right rather than merely right in magnitude.
  TangentSpheres kept;
  for (const SKApolloniusTangentSphere& sphere : solutions)
  {
    bool tangent = true;
    for (std::size_t i = 0; i < 4 && tangent; ++i)
    {
      double tangentDistance = radii[i] + sphere.radius;
      if (tangentDistance < 0.0 || std::abs((sphere.centre - centres[i]).length() - tangentDistance) >
                                       1.0e-6 * std::max(1.0, tangentDistance))
        tangent = false;
    }
    if (tangent) kept.add(sphere);
  }
  return kept;
}

}  // namespace

std::vector<SKApolloniusTangentSphere> skApolloniusTangentSpheres(const std::array<double3, 4>& centres,
                                                                 const std::array<double, 4>& radii,
                                                                 bool allowNegativeRadius)
{
  TangentSpheres spheres = tangentSpheresOf(centres, radii, allowNegativeRadius);
  return std::vector<SKApolloniusTangentSphere>(spheres.begin(), spheres.end());
}

std::optional<SKApolloniusTangentSphere> skApolloniusTrisectorPoint(const std::array<double3, 3>& centres,
                                                                   const std::array<double, 3>& radii,
                                                                   const double3& from, const double3& to, double t,
                                                                   bool allowNegativeRadius)
{
  // Two rows from tangency to sites 1 and 2 relative to site 0, and a third from the plane cutting
  // the chord at parameter t, which selects one point on the curve.
  double3 chord = to - from;
  double chordLength = chord.length();
  if (chordLength < 1.0e-12) return std::nullopt;
  double3 normal = chord / chordLength;
  double3 planePoint = from + t * chord;

  std::array<double3, 3> rows;
  double timeArray[3];
  double constantArray[3];
  for (std::size_t i = 0; i < 2; ++i)
    tangencyRow(centres[i + 1], radii[i + 1], centres[0], radii[0], rows[i], timeArray[i], constantArray[i]);
  rows[2] = normal;
  timeArray[2] = 0.0;
  constantArray[2] = double3::dot(normal, planePoint);

  TangentSpheres solutions =
      solveTangencyRows(rows, double3(timeArray[0], timeArray[1], timeArray[2]),
                        double3(constantArray[0], constantArray[1], constantArray[2]), centres[0], radii[0],
                        allowNegativeRadius);

  // The rows carry the tangency to sites 1 and 2 squared, so a root of them need not satisfy the
  // unsquared condition. With the clearance confined to be non-negative it always does; once the curve
  // is followed inside the sites the wrong branch of each square root becomes a solution too, and has
  // to be thrown out.
  //
  // The plane meets the curve in up to two points, on opposite branches; the one nearest the chord is
  // kept, which is the branch the arc between the two vertices runs along.
  std::optional<SKApolloniusTangentSphere> best;
  double bestDistance = std::numeric_limits<double>::max();
  for (const SKApolloniusTangentSphere& sphere : solutions)
  {
    bool tangent = true;
    for (std::size_t i = 0; i < 3 && tangent; ++i)
    {
      double tangentDistance = radii[i] + sphere.radius;
      if (tangentDistance < 0.0 || std::abs((sphere.centre - centres[i]).length() - tangentDistance) >
                                       1.0e-6 * std::max(1.0, tangentDistance))
        tangent = false;
    }
    if (!tangent) continue;

    double distance = (sphere.centre - planePoint).length();
    if (distance < bestDistance)
    {
      bestDistance = distance;
      best = sphere;
    }
  }
  return best;
}

// The radius and the position describe the same vertex, the one of largest radius, whatever its sign: in the
// diagram of the entire space the radii are negative inside the spheres, and the two used to start from different
// floors (0 and -1), so that the radius could belong to no vertex and the position to another one. The floor is
// the lowest finite double: the code is compiled with fast math, under which an infinity is folded away.
double SKApolloniusDiagram::largestEmptySphereRadius() const
{
  double maximum = std::numeric_limits<double>::lowest();
  for (const SKApolloniusVertex& vertex : vertices) maximum = std::max(maximum, vertex.radius);
  return vertices.empty() ? 0.0 : maximum;
}

double3 SKApolloniusDiagram::largestEmptySpherePosition() const
{
  double maximum = std::numeric_limits<double>::lowest();
  double3 position(0.0, 0.0, 0.0);
  for (const SKApolloniusVertex& vertex : vertices)
    if (vertex.radius > maximum)
    {
      maximum = vertex.radius;
      position = vertex.position;
    }
  return position;
}

SKApolloniusDiagram SKApolloniusDiagram::create(const double3x3& unitCell,
                                                const std::vector<double3>& fractionalPositions,
                                                const std::vector<double>& radii, std::size_t neighbourRings,
                                                SKApolloniusRegion region)
{
  // Over all of space a vertex of negative clearance is admitted, and a site intrudes on a candidate
  // only if its own clearance there is smaller, which is the same test read with a signed radius.
  bool allowNegativeRadius = (region == SKApolloniusRegion::EntireSpace);

  SKApolloniusDiagram diagram;
  std::size_t siteCount = fractionalPositions.size();
  // One site in a periodic cell is already an infinite set of spheres, and the four a vertex needs may
  // be four images of it, so what has to be non-empty is the cell and not the count of sites in it.
  if (siteCount == 0 || radii.size() != siteCount) return diagram;

  // A cell without volume has no inverse: its 0 / 0 went on into the bin counts, the conversion of a NaN to an
  // integer, before anything refused the cell.
  if (!(std::abs(unitCell.determinant()) > 1.0e-12))
  {
    throw std::invalid_argument("SKApolloniusDiagram: the unit cell has no volume");
  }
  double3x3 inverseCell = unitCell.inverse();
  double volume = std::abs(unitCell.determinant());

  // Perpendicular widths of the cell, needed to size the bins. The columns of the cell matrix are the
  // lattice vectors, so they are what the widths are built from; taking the rows instead would give the
  // widths of a different cell whenever the cell is not orthogonal.
  double3 a = unitCell[0];
  double3 b = unitCell[1];
  double3 c = unitCell[2];
  double3 perpendicularWidths(volume / double3::cross(b, c).length(), volume / double3::cross(c, a).length(),
                              volume / double3::cross(a, b).length());

  double maximumRadius = 0.0;
  for (double radius : radii) maximumRadius = std::max(maximumRadius, radius);

  // An upper bound on the radius of any empty sphere. Four sites in near-degenerate position have a
  // common tangent sphere that is astronomically large, and such a sphere is never a vertex here
  // because periodicity guarantees a site image within the lattice covering radius of every point.
  // Half the sum of the lattice vector lengths bounds all four half-diagonals and so bounds the
  // covering radius. Discarding candidates above it keeps the emptiness search radius finite, which
  // it otherwise would not be.
  double emptyRadiusBound = 0.5 * (a.length() + b.length() + c.length());

  SiteGrid grid;
  grid.build(unitCell, inverseCell, perpendicularWidths, fractionalPositions, volume);

  // Candidate adjacency from the radical diagram. It coincides with Apollonius adjacency for equal
  // radii and stays close as they spread, which makes it a strong seed; correctness of the result
  // does not rest on it, only the chance of finding every vertex does.
  SKVoronoi radical(unitCell, fractionalPositions, radii);
  std::vector<std::vector<std::pair<std::size_t, int3>>> adjacency(siteCount);
  {
    std::vector<SKVoronoiCell> radicalCells = radical.computeAllCells();
    for (std::size_t i = 0; i < siteCount; ++i)
      for (const SKVoronoiFace& face : radicalCells[i].faces)
        adjacency[i].push_back({face.neighborIndex, face.neighborImage});

    // Whether the spheres leave any free space at all, which the radical cells say exactly. A point is outside
    // every sphere when its power to the nearest site is positive; within a cell that power is the cell's own
    // site's, |x - c|^2 - r^2, a convex function, so over the cell it is greatest at a corner. Where no corner
    // of any cell is outside its own sphere the spheres cover the crystal, and a diagram of the free space
    // then has no vertex because there is none to have, not because one was missed.
    bool anyFreeCorner = false;
    for (std::size_t i = 0; i < siteCount && !anyFreeCorner; ++i)
    {
      // (the corners of a cell are given from its site)
      for (const double3& corner : radicalCells[i].verticesCartesian)
      {
        if (corner.length_squared() > radii[i] * radii[i] * (1.0 + 1.0e-12))
        {
          anyFreeCorner = true;
          break;
        }
      }
    }
    diagram.verification.solidThroughout = !anyFreeCorner;
  }

  // Widening by extra rings composes the image shifts, so a neighbour of a neighbour is recorded at
  // the image where it actually sits relative to the original site.
  for (std::size_t ring = 1; ring < std::max<std::size_t>(1, neighbourRings); ++ring)
  {
    std::vector<std::vector<std::pair<std::size_t, int3>>> widened = adjacency;
    for (std::size_t i = 0; i < siteCount; ++i)
    {
      for (const auto& [j, imageJ] : adjacency[i])
        for (const auto& [k, imageK] : adjacency[j])
        {
          int3 image(imageJ.x + imageK.x, imageJ.y + imageK.y, imageJ.z + imageK.z);
          if (k == i && image.x == 0 && image.y == 0 && image.z == 0) continue;
          widened[i].push_back({k, image});
        }
      std::sort(widened[i].begin(), widened[i].end(),
                [](const auto& lhs, const auto& rhs)
                {
                  return std::tie(lhs.first, lhs.second.x, lhs.second.y, lhs.second.z) <
                         std::tie(rhs.first, rhs.second.x, rhs.second.y, rhs.second.z);
                });
      widened[i].erase(std::unique(widened[i].begin(), widened[i].end(),
                                   [](const auto& lhs, const auto& rhs)
                                   {
                                     return lhs.first == rhs.first && lhs.second.x == rhs.second.x &&
                                            lhs.second.y == rhs.second.y && lhs.second.z == rhs.second.z;
                                   }),
                       widened[i].end());
    }
    adjacency = std::move(widened);
  }

  // Enumerate quadruples: each site together with three of its candidate neighbours. Every vertex
  // is reachable from all four of its sites, so it will be proposed several times and deduplicated
  // by its canonical site tuple.
  std::map<SiteTuple, std::size_t> vertexLookup;
  constexpr double emptinessTolerance = 1.0e-7;

  // Quadruples already solved, keyed by their canonical form, from which the lattice translation has been
  // removed. A quadruple is reached from each of its four sites, and in the sweep below from every box that
  // its vertex is near, so most of the ones proposed have been solved already. What a quadruple gives is
  // fixed by the shape it makes: translating it translates its tangent spheres, which are wrapped back into
  // the cell and canonicalised to the same keys, and leaves the emptiness of those spheres alone. So a
  // quadruple seen a second time can add nothing, and both the tangency and the certification of it are
  // spared.
  std::unordered_set<SiteTuple, SiteTupleHash> solvedQuadruples;
  auto quadrupleIsNew = [&solvedQuadruples](const std::size_t* indices, const int3* images)
  {
    int3 unusedOffset;
    return solvedQuadruples.insert(canonicalTuple(indices, images, 4, unusedOffset)).second;
  };

  for (std::size_t i = 0; i < siteCount; ++i)
  {
    const std::vector<std::pair<std::size_t, int3>>& neighbours = adjacency[i];
    std::size_t count = neighbours.size();
    double3 centreI = grid.positions[i];

    for (std::size_t p = 0; p < count; ++p)
      for (std::size_t q = p + 1; q < count; ++q)
        for (std::size_t r = q + 1; r < count; ++r)
        {
          std::array<std::size_t, 4> siteIndices{i, neighbours[p].first, neighbours[q].first, neighbours[r].first};
          std::array<int3, 4> siteImages{int3(0, 0, 0), neighbours[p].second, neighbours[q].second,
                                         neighbours[r].second};

          if (!quadrupleIsNew(siteIndices.data(), siteImages.data())) continue;

          std::array<double3, 4> centres;
          std::array<double, 4> tangentRadii;
          centres[0] = centreI;
          tangentRadii[0] = radii[i];
          for (std::size_t s = 1; s < 4; ++s)
          {
            centres[s] = grid.positions[siteIndices[s]] +
                         unitCell * double3(siteImages[s].x, siteImages[s].y, siteImages[s].z);
            tangentRadii[s] = radii[siteIndices[s]];
          }

          for (const SKApolloniusTangentSphere& sphere : tangentSpheresOf(centres, tangentRadii, allowNegativeRadius))
          {
            if (sphere.radius > emptyRadiusBound) continue;

            // Certify emptiness exhaustively. Any site closer than r_j + t would overlap the
            // tangent sphere, which would mean this is not a vertex of the diagram. The search
            // radius is exact: a site can only intrude if its centre is within t + r_max.
            double3 wrappedCentre = unitCell * double3::fract(inverseCell * sphere.centre);
            double3 latticeShift = wrappedCentre - sphere.centre;
            if (grid.intrudes(wrappedCentre, sphere.radius, radii, maximumRadius, emptinessTolerance)) continue;

            // Re-express the four sites relative to the wrapped centre, so that stored images are
            // consistent with the stored position and every periodic copy canonicalises alike.
            double3 shiftFractional = inverseCell * latticeShift;
            int3 shift(static_cast<std::int32_t>(std::llround(shiftFractional.x)),
                       static_cast<std::int32_t>(std::llround(shiftFractional.y)),
                       static_cast<std::int32_t>(std::llround(shiftFractional.z)));
            std::array<int3, 4> shiftedImages;
            for (std::size_t s = 0; s < 4; ++s)
              shiftedImages[s] = int3(siteImages[s].x + shift.x, siteImages[s].y + shift.y, siteImages[s].z + shift.z);

            int3 unusedOffset;
            std::array<std::size_t, 4> permutation{};
            SiteTuple key = canonicalTuple(siteIndices.data(), shiftedImages.data(), 4, unusedOffset, &permutation);
            std::array<double3, 4> shiftedCentres;
            for (std::size_t s = 0; s < 4; ++s) shiftedCentres[s] = centres[s] + latticeShift;
            key.orientation = tangencyOrientation(wrappedCentre, shiftedCentres, permutation);
            if (vertexLookup.count(key) != 0) continue;

            // Branches are left until the cotangent sets are known, since a vertex found here as a
            // quadruple may turn out to be part of a larger set and its edges depend on the whole of it.
            vertexLookup.emplace(key, diagram.vertices.size());
            diagram.vertices.push_back(
                SKApolloniusVertex{wrappedCentre, sphere.radius,
                                   std::vector<std::size_t>(siteIndices.begin(), siteIndices.end()),
                                   std::vector<int3>(shiftedImages.begin(), shiftedImages.end()),
                                   {}});
          }
        }
  }

  // Each branch of a vertex runs along the trisector of its sites, a one-dimensional locus whose two ends
  // are vertices. So each curve should be met by exactly two branches, and that pairing is the edge. The
  // branch is carried alongside the vertex, since it holds the direction the arc leaves in, and since a
  // vertex may meet one curve with two branches when the trisector passes through it.
  //
  // A curve with more than three sites on it is named by three of them, the first three once its sites are
  // sorted. Sorting by site and then by image is unmoved by a lattice translation, so both ends of an arc, which
  // see the same sites in frames a translation apart, pick the same three. `carriedTriples` has every triple of
  // a curve's sites, for the search below for curves that carry no vertex, to which any of them would otherwise
  // look like a curve of its own.
  struct IncidentBranch
  {
    std::size_t vertex;
    std::size_t branch;
    int3 offset;  // lattice shift canonicalisation applied to reach the key's frame
  };
  std::unordered_set<SiteTuple, SiteTupleHash> carriedTriples;
  auto buildTripleLookup = [&]()
  {
    std::map<SiteTuple, std::vector<IncidentBranch>> lookup;
    for (std::size_t v = 0; v < diagram.vertices.size(); ++v)
    {
      const SKApolloniusVertex& vertex = diagram.vertices[v];
      for (std::size_t b = 0; b < vertex.branches.size(); ++b)
      {
        std::vector<std::pair<std::size_t, int3>> curveSites;
        for (std::size_t position : vertex.branches[b].sites)
          curveSites.push_back({vertex.siteIndices[position], vertex.siteImages[position]});
        std::sort(curveSites.begin(), curveSites.end(),
                  [](const auto& lhs, const auto& rhs)
                  {
                    return std::tie(lhs.first, lhs.second.x, lhs.second.y, lhs.second.z) <
                           std::tie(rhs.first, rhs.second.x, rhs.second.y, rhs.second.z);
                  });

        auto keyOf = [&](std::size_t first, std::size_t second, std::size_t third, int3& offset)
        {
          std::array<std::size_t, 3> indices{curveSites[first].first, curveSites[second].first, curveSites[third].first};
          std::array<int3, 3> images{curveSites[first].second, curveSites[second].second, curveSites[third].second};
          return canonicalTuple(indices.data(), images.data(), 3, offset);
        };

        for (std::size_t first = 0; first < curveSites.size(); ++first)
          for (std::size_t second = first + 1; second < curveSites.size(); ++second)
            for (std::size_t third = second + 1; third < curveSites.size(); ++third)
            {
              int3 unusedOffset;
              carriedTriples.insert(keyOf(first, second, third, unusedOffset));
            }

        int3 offset;
        SiteTuple key = keyOf(0, 1, 2, offset);
        lookup[key].push_back(IncidentBranch{v, b, offset});
      }
    }
    return lookup;
  };

  // Completeness pass, following the vertex location of Wang et al., Section 5.2. Enumerating
  // candidate quadruples from radical adjacency is a heuristic and does miss vertices. Rather than
  // widen it, which converges slowly and costs cubically, the cell is swept: a box is subdivided
  // until few enough sites can be nearest anywhere inside it to take those sites in quadruples, and
  // every quadruple of them is solved. Since every vertex has four nearest sites, and the sites that
  // can be nearest in a box containing it include them, the quadruple that gives it is among those
  // solved, so no vertex can escape the sweep whenever the box holding it is finished. Boxes near a
  // face or an edge of the diagram come down to two or three sites and cost nothing, which is what
  // keeps the refinement local.
  //
  // The sweep also collects the triples it passes, which is how the trisectors that carry no vertex are
  // later found: they cannot be reached from the vertices, so they need a source of candidates that
  // does not depend on vertices existing.
  std::unordered_set<SiteTuple, SiteTupleHash> candidateTriples;
  {
    // Wang et al. describe a cube carrying the sites that may dominate part of it, and reach that set by
    // a Dijkstra-like propagation over cubes through a queue of distance events. What matters about the
    // propagation is that a cube is told which sites to reckon with by its parent rather than by a fresh
    // search: a box lies inside its parent, so the sites that concern it are among those that concerned
    // the parent, and the whole sweep then costs one distance per site per box instead of a range query
    // per box. The queue itself is unnecessary, since a box knows its own parent.
    //
    // For the parent's list to answer for the child it has to be drawn a little wider than the test the
    // child applies to it, and the margin that closes is four times the circumradius. Writing d_i for the
    // clearance to site i and S(c, r, a) for {i : d_i(c) <= min_j d_j(c) + a r}, the clearance is
    // 1-Lipschitz, so for a child of centre c' and circumradius r/2 inside a parent of centre c and
    // circumradius r,
    //
    //     i in S(c', r/2, 4)  =>  d_i(c) <= d_i(c') + r <= min_j d_j(c') + 2r + r <= min_j d_j(c) + 4r,
    //
    // that is S(c', r/2, 4) is contained in S(c, r, 4). The margin four is the fixed point of that
    // recursion and so is the one that lets the lists nest all the way down. Theorem 6 needs only
    // S(c, r, 2) to decide the box, which is read off the wider list at no cost.
    struct CandidateSite
    {
      std::size_t index;
      int3 image;
      double3 position;  // of that image, so descending the tree costs one distance and no lattice work
    };

    // The list belongs to the level rather than to the box. All eight children of a box reckon with the
    // same sites, and the boxes are taken depth first, so while a box of some level is being processed no
    // other box of that level has been reached and the one list per level is the only one any of them
    // needs. That is what keeps the sweep free of allocation: a box costs one distance per site on its
    // list and nothing else.
    // A box is its corner and its level, since every box of a level has the same size: the size and the
    // circumradius that go with it are worked out once per level rather than once per box. It also carries
    // how many sites could be nearest in its parent, which is what tells it whether splitting is achieving
    // anything.
    struct Cube
    {
      double3 originFractional;
      std::size_t level;
      std::size_t parentNearestCount;
    };

    // Half the longest diagonal, the radius of the sphere about the centre that encloses the box.
    auto circumradius = [&](const double3& sizeFractional)
    {
      double largest = 0.0;
      for (double sx : {-0.5, 0.5})
        for (double sy : {-0.5, 0.5})
          for (double sz : {-0.5, 0.5})
            largest = std::max(largest, (unitCell * double3(sx * sizeFractional.x, sy * sizeFractional.y,
                                                           sz * sizeFractional.z))
                                            .length());
      return largest;
    };

    // The list a box of the coarsest level starts from, which is the only one that has to come out of the
    // grid. The query has to reach every site within 4r of the nearest one, and how far that is is not
    // known until the nearest is, so it widens until it does.
    auto gatherFromGrid = [&](const double3& centre, double radius, std::vector<CandidateSite>& out)
    {
      out.clear();
      double searchRadius = maximumRadius + 4.0 * radius + 1.0;
      double smallest = 0.0;
      bool found = false;
      // (one attempt more than the doublings: a site first found on the last doubling still has the nearest
      // looked for again at the radius that follows from it, which used to be skipped)
      for (std::size_t attempt = 0; attempt < 9; ++attempt)
      {
        found = false;
        smallest = std::numeric_limits<double>::max();
        grid.forEachNear(centre, searchRadius,
                         [&](std::size_t j, const double3& image, const int3&)
                         {
                           found = true;
                           smallest = std::min(smallest, (centre - image).length() - radii[j]);
                         });
        if (found && searchRadius >= smallest + 4.0 * radius + maximumRadius) break;
        if (!found && attempt >= 7) break;
        searchRadius = found ? (smallest + 4.0 * radius + maximumRadius + 1.0e-6) : (2.0 * searchRadius);
      }
      if (!found) return;

      double threshold = smallest + 4.0 * radius;
      grid.forEachNear(centre, searchRadius,
                       [&](std::size_t j, const double3& image, const int3& imageOffset)
                       {
                         if ((centre - image).length() - radii[j] <= threshold)
                           out.push_back(CandidateSite{j, imageOffset, image});
                       });
    };

    // `nearby` is the list of the box the quadruple came from, which is at hand and in cache. Nearly every
    // quadruple proposed meets at no vertex, and the site that spoils it is usually one of these, so trying
    // them before the grid is what most candidates cost in total. It is only a shortcut: a candidate that
    // survives it is still certified against everything.
    auto certifyAndStore = [&](const std::array<std::size_t, 4>& quadIndices, const std::array<int3, 4>& quadImages,
                               const std::vector<CandidateSite>& nearby)
    {
      if (!quadrupleIsNew(quadIndices.data(), quadImages.data())) return;

      std::array<double3, 4> quadCentres;
      std::array<double, 4> quadRadii;
      for (std::size_t s = 0; s < 4; ++s)
      {
        quadCentres[s] =
            grid.positions[quadIndices[s]] + unitCell * double3(quadImages[s].x, quadImages[s].y, quadImages[s].z);
        quadRadii[s] = radii[quadIndices[s]];
      }

      for (const SKApolloniusTangentSphere& sphere : tangentSpheresOf(quadCentres, quadRadii, allowNegativeRadius))
      {
        if (sphere.radius > emptyRadiusBound) continue;

        bool spoiled = false;
        for (std::size_t s = 0; s < nearby.size() && !spoiled; ++s)
          spoiled = (sphere.centre - nearby[s].position).length() <
                    radii[nearby[s].index] + sphere.radius - emptinessTolerance;
        if (spoiled) continue;

        double3 wrappedCentre = unitCell * double3::fract(inverseCell * sphere.centre);
        double3 latticeShift = wrappedCentre - sphere.centre;
        if (grid.intrudes(wrappedCentre, sphere.radius, radii, maximumRadius, emptinessTolerance)) continue;

        double3 shiftFractional = inverseCell * latticeShift;
        int3 shift(static_cast<std::int32_t>(std::llround(shiftFractional.x)),
                   static_cast<std::int32_t>(std::llround(shiftFractional.y)),
                   static_cast<std::int32_t>(std::llround(shiftFractional.z)));
        std::array<int3, 4> shiftedImages;
        for (std::size_t s = 0; s < 4; ++s)
          shiftedImages[s] = int3(quadImages[s].x + shift.x, quadImages[s].y + shift.y, quadImages[s].z + shift.z);

        int3 unusedOffset;
        std::array<std::size_t, 4> permutation{};
        SiteTuple newKey = canonicalTuple(quadIndices.data(), shiftedImages.data(), 4, unusedOffset, &permutation);
        std::array<double3, 4> shiftedCentres;
        for (std::size_t s = 0; s < 4; ++s) shiftedCentres[s] = quadCentres[s] + latticeShift;
        newKey.orientation = tangencyOrientation(wrappedCentre, shiftedCentres, permutation);
        if (vertexLookup.count(newKey) != 0) continue;

        vertexLookup.emplace(newKey, diagram.vertices.size());
        diagram.vertices.push_back(
            SKApolloniusVertex{wrappedCentre, sphere.radius,
                               std::vector<std::size_t>(quadIndices.begin(), quadIndices.end()),
                               std::vector<int3>(shiftedImages.begin(), shiftedImages.end()),
                               {}});
      }
    };

    // A floor on refinement, at a box far smaller than any site separation, so that the recursion has a
    // bound that does not depend on the sites being in any particular position. The rules below finish a
    // box long before it, and on the structures this has been run on it is never reached; it is here for
    // the configuration that would defeat them.
    constexpr double smallestBoxCircumradius = 1.0e-3;

    // The coarsest boxes are sized by the geometry and not as a fraction of the cell, so that the list a
    // box has to reckon with is set by how the sites are packed rather than by how large the cell is.
    // Dividing the cell a fixed number of times would grow that list with the cell, which is the one way
    // this sweep could fail to be linear in the number of sites.
    constexpr double initialBoxEdge = 3.0;
    int3 initialDivisions(std::max(1, static_cast<std::int32_t>(std::llround(perpendicularWidths.x / initialBoxEdge))),
                          std::max(1, static_cast<std::int32_t>(std::llround(perpendicularWidths.y / initialBoxEdge))),
                          std::max(1, static_cast<std::int32_t>(std::llround(perpendicularWidths.z / initialBoxEdge))));
    double3 initialSize(1.0 / initialDivisions.x, 1.0 / initialDivisions.y, 1.0 / initialDivisions.z);

    std::vector<Cube> stack;
    std::vector<std::vector<CandidateSite>> levelReachable(1);
    std::vector<double3> levelSize{initialSize};
    std::vector<double> levelRadius{circumradius(initialSize)};
    auto reachLevel = [&](std::size_t level)
    {
      while (levelSize.size() <= level)
      {
        levelSize.push_back(0.5 * levelSize.back());
        levelRadius.push_back(0.5 * levelRadius.back());
      }
      if (levelReachable.size() <= level) levelReachable.resize(level + 1);
    };

    for (std::int32_t ix = 0; ix < initialDivisions.x; ++ix)
      for (std::int32_t iy = 0; iy < initialDivisions.y; ++iy)
        for (std::int32_t iz = 0; iz < initialDivisions.z; ++iz)
          stack.push_back(Cube{double3(static_cast<double>(ix) * initialSize.x, static_cast<double>(iy) * initialSize.y,
                                       static_cast<double>(iz) * initialSize.z),
                               0, std::numeric_limits<std::size_t>::max()});

    std::vector<double> clearances;
    std::vector<std::pair<std::size_t, int3>> nearestSites;  // S(c, r, 2): can be nearest inside the box
    std::vector<std::int64_t> finishedKey;
    std::unordered_set<std::vector<std::int64_t>, SiteWordsHash> finishedSets;

    while (!stack.empty())
    {
      Cube cube = stack.back();
      stack.pop_back();

      // Room for this box's own list and for the one it may write for its children, taken before either is
      // referred to so that neither reference is left dangling by the growth.
      reachLevel(cube.level + 1);

      double3 centre = unitCell * (cube.originFractional + 0.5 * levelSize[cube.level]);
      double radius = levelRadius[cube.level];

      // A box of the coarsest level is the one that has no parent to inherit from.
      if (cube.level == 0) gatherFromGrid(centre, radius, levelReachable[0]);
      const std::vector<CandidateSite>& reachable = levelReachable[cube.level];

      clearances.resize(reachable.size());
      double smallest = std::numeric_limits<double>::max();
      for (std::size_t s = 0; s < reachable.size(); ++s)
      {
        clearances[s] = (centre - reachable[s].position).length() - radii[reachable[s].index];
        smallest = std::min(smallest, clearances[s]);
      }
      if (reachable.empty()) continue;

      // Over the free region alone, a box whose clearance is negative throughout holds no vertex and no
      // point of any trisector the diagram keeps, since the clearance cannot rise by more than the
      // circumradius anywhere in the box. Such a box lies inside the sites and is not explored.
      if (!allowNegativeRadius && smallest + radius < 0.0) continue;

      nearestSites.clear();
      for (std::size_t s = 0; s < reachable.size(); ++s)
        if (clearances[s] < smallest + 2.0 * radius)
          nearestSites.push_back({reachable[s].index, reachable[s].image});

      // Where a box is down to a few possible nearest sites there is nothing left to narrow: whatever the
      // diagram does inside it, it does with those sites and no others. So the box is finished here rather
      // than refined, by taking its sites in threes and in fours.
      //
      // Every quadruple is solved, and each vertex inside the box is tangent to four sites that are nearest
      // there, so it is tangent to four of these and is among the solutions; the certification throws out
      // the quadruples that meet at no vertex of the diagram, as it does everywhere else. Every triple is
      // recorded, and a trisector inside the box likewise runs on three of these, which is what the search
      // for the closed ones later needs. And since a child box lies inside this one, the same holds of
      // anything in any of them: refining could turn up nothing that solving these does not.
      //
      // Since that argument holds of a box of any size, a box may be finished whenever finishing it is
      // cheaper than splitting it, and when to do so is a question of cost alone and not of correctness.
      // Two things answer it. One is that the box is down to few sites, six being where the fifteen
      // quadruples of six cost about what the level of refinement they replace costs. The other is that
      // splitting the parent did not reduce the count, so splitting this box is unlikely to either, and the
      // quadruples are better paid for once here than in eight children and again in theirs. This second is
      // what a degeneracy looks like from inside the sweep, and having it is what lets the sweep leave
      // degeneracies alone rather than refine at them: sites exactly cotangent stay cotangent however far a
      // box around them is split, and Wang et al.'s condition of refining until four sites remain is
      // precisely the one that would never be met. It is held to sets whose quadruples are few enough to be
      // worth it, a coarse box holding hundreds of sites with no degeneracy anywhere near it.
      constexpr std::size_t fewSites = 6;
      constexpr std::size_t affordableSites = 16;
      bool splittingIsHelping = nearestSites.size() < cube.parentNearestCount;
      if (nearestSites.size() <= fewSites || radius < smallestBoxCircumradius ||
          (!splittingIsHelping && nearestSites.size() <= affordableSites))
      {
        if (nearestSites.size() > affordableSites) ++diagram.verification.degenerateSweepBoxes;

        const std::vector<std::pair<std::size_t, int3>>& sites = nearestSites;
        if (sites.size() >= 3)
        {
          // Boxes far outnumber the sets of sites they finish with: the boxes along one edge of the diagram
          // are finished by the same three sites, those around one vertex by the same four, and a box in one
          // corner of the cell by the same set as its periodic twin in another. So the set is asked about
          // before it is worked with, and only a set not seen before is taken in threes and fours. What the
          // set is asked in is its canonical form, sorted and with the lattice translation removed, which is
          // what makes the twins the same set.
          std::sort(nearestSites.begin(), nearestSites.end(),
                    [](const auto& lhs, const auto& rhs)
                    {
                      return std::tie(lhs.first, lhs.second.x, lhs.second.y, lhs.second.z) <
                             std::tie(rhs.first, rhs.second.x, rhs.second.y, rhs.second.z);
                    });
          int3 base = nearestSites.front().second;
          finishedKey.clear();
          for (const auto& [index, image] : nearestSites)
            finishedKey.insert(finishedKey.end(), {static_cast<std::int64_t>(index), image.x - base.x,
                                                  image.y - base.y, image.z - base.z});
          if (!finishedSets.insert(finishedKey).second) continue;

          for (std::size_t i = 0; i < sites.size(); ++i)
            for (std::size_t j = i + 1; j < sites.size(); ++j)
              for (std::size_t k = j + 1; k < sites.size(); ++k)
              {
                std::array<std::size_t, 3> tripleIndices{sites[i].first, sites[j].first, sites[k].first};
                std::array<int3, 3> tripleImages{sites[i].second, sites[j].second, sites[k].second};
                int3 tripleOffset;
                candidateTriples.insert(canonicalTuple(tripleIndices.data(), tripleImages.data(), 3, tripleOffset));

                for (std::size_t l = k + 1; l < sites.size(); ++l)
                  certifyAndStore({sites[i].first, sites[j].first, sites[k].first, sites[l].first},
                                  {sites[i].second, sites[j].second, sites[k].second, sites[l].second}, reachable);
              }
        }
        continue;
      }

      // The sites the children reckon with, which are those on this box's list that they can still be
      // concerned by, written to the level below for all eight of them to read.
      std::vector<CandidateSite>& childReachable = levelReachable[cube.level + 1];
      childReachable.clear();
      for (std::size_t s = 0; s < reachable.size(); ++s)
        if (clearances[s] <= smallest + 4.0 * radius) childReachable.push_back(reachable[s]);

      const double3& half = levelSize[cube.level + 1];
      for (std::size_t ix = 0; ix < 2; ++ix)
        for (std::size_t iy = 0; iy < 2; ++iy)
          for (std::size_t iz = 0; iz < 2; ++iz)
            stack.push_back(Cube{cube.originFractional + double3(static_cast<double>(ix) * half.x,
                                                                 static_cast<double>(iy) * half.y,
                                                                 static_cast<double>(iz) * half.z),
                                 cube.level + 1, nearestSites.size()});
    }
  }

  // Cotangent sets, and the branches that follow from them.
  //
  // A sphere touching more than four sites is one vertex of the diagram belonging to all of them, but its
  // tangency is satisfied by each quadruple drawn from the set, so the two passes above have constructed
  // it once per quadruple. Those copies sit at the same point and are gathered here into the single vertex
  // they are, carrying the union of their sites. Nothing else can coincide: the radius of a certified
  // tangent sphere is the clearance at its centre, so its centre determines it, and two vertices at one
  // point can only be one vertex found twice.
  //
  // Coincidence is judged on the minimum image, since a vertex on a cell face may be wrapped to either
  // side of it. Which copies to compare comes from a grid of the tolerance's own size laid over the cell:
  // a copy can only coincide with one in its own cell of that grid or in a neighbouring one, and the cells
  // wrap, so a vertex on a face of the unit cell meets the copies of it that came out on the far side. Which
  // matters because a degenerate configuration can produce a hundred copies of one vertex and there is no
  // bound on how many: comparing the copies with one another would be quadratic in a quantity that is not
  // the size of the answer.
  {
    constexpr double coincidenceTolerance = 1.0e-6;
    std::size_t rawCount = diagram.vertices.size();
    std::vector<std::size_t> parent(rawCount);
    for (std::size_t v = 0; v < rawCount; ++v) parent[v] = v;
    auto find = [&parent](std::size_t node)
    {
      while (parent[node] != node) node = parent[node] = parent[parent[node]];
      return node;
    };

    std::vector<double3> rawPositions;
    rawPositions.reserve(rawCount);
    for (const SKApolloniusVertex& vertex : diagram.vertices) rawPositions.push_back(vertex.position);
    std::vector<std::size_t> groupOf =
        coincidentGroups(unitCell, inverseCell, perpendicularWidths, rawPositions, coincidenceTolerance);
    for (std::size_t v = 0; v < rawCount; ++v)
    {
      std::size_t left = find(v);
      std::size_t right = find(groupOf[v]);
      if (left != right) parent[left] = right;
    }

    std::map<std::size_t, std::vector<std::size_t>> groups;
    for (std::size_t v = 0; v < rawCount; ++v) groups[find(v)].push_back(v);

    std::vector<SKApolloniusVertex> merged;
    merged.reserve(groups.size());
    for (const auto& [root, members] : groups)
    {
      // The first member's frame is the one the set is expressed in; the others are shifted onto it, so
      // that a copy wrapped to the far face of the cell contributes its sites at the images they occupy
      // as seen from here.
      const SKApolloniusVertex& leader = diagram.vertices[members.front()];
      std::vector<std::pair<std::size_t, int3>> cotangent;
      for (std::size_t member : members)
      {
        const SKApolloniusVertex& copy = diagram.vertices[member];
        double3 delta = inverseCell * (leader.position - copy.position);
        int3 shift(static_cast<std::int32_t>(std::llround(delta.x)), static_cast<std::int32_t>(std::llround(delta.y)),
                   static_cast<std::int32_t>(std::llround(delta.z)));
        for (std::size_t s = 0; s < copy.siteIndices.size(); ++s)
          cotangent.push_back({copy.siteIndices[s], int3(copy.siteImages[s].x + shift.x, copy.siteImages[s].y + shift.y,
                                                        copy.siteImages[s].z + shift.z)});
      }
      std::sort(cotangent.begin(), cotangent.end(),
                [](const auto& lhs, const auto& rhs)
                {
                  return std::tie(lhs.first, lhs.second.x, lhs.second.y, lhs.second.z) <
                         std::tie(rhs.first, rhs.second.x, rhs.second.y, rhs.second.z);
                });
      cotangent.erase(std::unique(cotangent.begin(), cotangent.end(),
                                  [](const auto& lhs, const auto& rhs)
                                  {
                                    return lhs.first == rhs.first && lhs.second.x == rhs.second.x &&
                                           lhs.second.y == rhs.second.y && lhs.second.z == rhs.second.z;
                                  }),
                      cotangent.end());

      SKApolloniusVertex vertex{leader.position, leader.radius, {}, {}, {}};
      std::vector<double3> siteCentres;
      std::vector<double> siteRadii;
      for (const auto& [index, image] : cotangent)
      {
        vertex.siteIndices.push_back(index);
        vertex.siteImages.push_back(image);
        siteCentres.push_back(grid.positions[index] + unitCell * double3(image.x, image.y, image.z));
        siteRadii.push_back(radii[index]);
      }
      vertex.branches =
          vertexBranches(vertex.position, siteCentres, siteRadii, diagram.verification.ambiguousBranches);
      if (vertex.siteIndices.size() > 4) ++diagram.verification.degenerateVertices;
      merged.push_back(std::move(vertex));
    }
    diagram.vertices = std::move(merged);
  }

  std::map<SiteTuple, std::vector<IncidentBranch>> tripleLookup = buildTripleLookup();

  // Each arc's samples in order, in its own frame, for what the faces below need to know about where it runs.
  std::map<std::size_t, std::vector<double3>> arcPaths;

  for (const auto& [key, incident] : tripleLookup)
  {
    if (incident.size() < 2)
    {
      // One vertex on a triple means its arc does not end at a second vertex inside the free region.
      // The subdivision sweep above is exhaustive over vertices of non-negative clearance, so the
      // missing end cannot be one this construction was entitled to find: it is a vertex of negative
      // clearance, lying inside the spheres, at which the arc leaves the free region. Such an arc is
      // clipped rather than absent, and is counted apart from a genuine pairing failure.
      //
      // That is the free region's excuse and no other's. Over all of space the vertices of negative
      // clearance are in the diagram, nothing is clipped, and an arc with one end is an arc whose other end
      // was not found. Counted as clipped it was forgiven twice over, as a triple and as the valence its
      // vertex is short of, and the diagram came back complete.
      if (region == SKApolloniusRegion::EntireSpace)
      {
        ++diagram.verification.unpairedTriples;
        continue;
      }
      ++diagram.verification.truncatedTriples;
      if (!incident.empty())
        diagram.verification.truncatedSheets +=
            diagram.vertices[incident.front().vertex].branches[incident.front().branch].sites.size();
      continue;
    }

    // The triple as seen in the frame of the key itself, i.e. with zero applied offset.
    std::array<std::size_t, 3> baseIndices;
    std::array<int3, 3> baseImages;
    std::array<double3, 3> baseCentres;
    std::array<double, 3> tangentRadii;
    for (std::size_t s = 0; s < 3; ++s)
    {
      baseIndices[s] = static_cast<std::size_t>(key.data[4 * s + 0]);
      baseImages[s] = int3(static_cast<std::int32_t>(key.data[4 * s + 1]),
                           static_cast<std::int32_t>(key.data[4 * s + 2]),
                           static_cast<std::int32_t>(key.data[4 * s + 3]));
      baseCentres[s] = grid.positions[baseIndices[s]] +
                       unitCell * double3(baseImages[s].x, baseImages[s].y, baseImages[s].z);
      tangentRadii[s] = radii[baseIndices[s]];
    }

    // A trisector carries an ordering of its points, and a vertex bounds an edge together with its
    // neighbour in that ordering, not with an arbitrary partner. What orders it is the curve's own
    // parameter, which is come by in closed form, because a trisector is always a plane conic.
    //
    // Subtracting the tangency conditions pairwise leaves, for i = 1 and 2,
    //
    //     n_i . x + d_i t = K_i,   n_i = 2(c_i - c_0),  d_i = 2(r_i - r_0),
    //                              K_i = |c_i|^2 - |c_0|^2 - r_i^2 + r_0^2,
    //
    // one equation for each pair, linear in the position x and in the clearance t alike. Unless all three
    // radii are alike, t can be eliminated between the two, and what is left is a single linear equation in
    // x: the plane the curve lies in. Within that plane t is an affine function of position, so what remains
    // of the tangency to site 0, |x - c_0| = r_0 + t, is a quadratic. Laying the plane's first axis along the
    // gradient of t leaves that quadratic already in principal position, with coefficients 1 - g^2 and 1 for
    // g the size of the gradient, so there is no eigenproblem to solve: the conic is an ellipse for g below
    // one and the branch of a hyperbola for g above it, and either way its own parameter is at hand.
    //
    // Nothing in this is a special arrangement to be recognised, which is the point of doing it this way.
    // Collinear centres are g = 0: the clearance does not vary within the plane, the ellipse is a circle,
    // and the angle round it orders the vertices. That is the arrangement no ordering by clearance can
    // handle, since the clearance is the same at every point of it. Nearly collinear centres are a small g
    // and a nearly round ellipse, ordered by the very same formula, so nothing turns on how nearly collinear
    // they are, which is what a threshold on collinearity would have turned on. Radii nearly alike are a
    // large g and a nearly straight branch, and again the same formula, approaching the straight line it
    // ought to. Only radii exactly alike stand apart, and only because there is then no t to eliminate: the
    // two equations are planes in their own right and the curve is the line they cut in.
    enum class Shape
    {
      Line,     // three equal radii: the ordinary Voronoi edge, ordered along its direction
      Ellipse,  // ordered by the angle round it, and closed, so its last vertex meets its first
      Branch    // one branch of a hyperbola, or a parabola, ordered across the axis of the conic
    };

    // The two pairwise equations, the one with the larger difference of radii first so that the clearance is
    // eliminated using the better conditioned of the two.
    std::array<double3, 2> difference;
    std::array<double, 2> radiusDifference;
    std::array<double, 2> constants;
    for (std::size_t i = 0; i < 2; ++i)
    {
      difference[i] = 2.0 * (baseCentres[i + 1] - baseCentres[0]);
      radiusDifference[i] = 2.0 * (tangentRadii[i + 1] - tangentRadii[0]);
      constants[i] = double3::dot(baseCentres[i + 1], baseCentres[i + 1]) -
                     double3::dot(baseCentres[0], baseCentres[0]) - tangentRadii[i + 1] * tangentRadii[i + 1] +
                     tangentRadii[0] * tangentRadii[0];
    }
    if (std::abs(radiusDifference[1]) > std::abs(radiusDifference[0]))
    {
      std::swap(difference[0], difference[1]);
      std::swap(radiusDifference[0], radiusDifference[1]);
      std::swap(constants[0], constants[1]);
    }

    Shape shape = Shape::Line;
    double3 lineDirection(0.0, 0.0, 0.0);
    double3 planeOrigin(0.0, 0.0, 0.0);
    double3 firstAxis(0.0, 0.0, 0.0);   // along the gradient of the clearance within the plane
    double3 secondAxis(0.0, 0.0, 0.0);  // across it
    double centreOffset = 0.0;          // where the conic is centred along the first axis
    double firstSemiAxis = 0.0;
    double secondSemiAxis = 0.0;
    // The clearance is affine along the first axis, t = originClearance + rate * u, which is what makes
    // the bottleneck of an arc a matter of the least u it reaches and no search at all.
    double rate = 0.0;
    double originClearance = 0.0;
    double reach = 0.0;
    double flattening = 0.0;
    double extent = 0.0;
    double heightSquared = 0.0;  // |planeOrigin - c_0|^2, the offset of the plane from site 0
    bool nearlyParabolic = false;  // the conic's centre is too far off to measure from; see below

    double radiusScale = std::max({tangentRadii[0], tangentRadii[1], tangentRadii[2], 1.0});
    if (std::abs(radiusDifference[0]) < 1.0e-14 * radiusScale)
    {
      lineDirection = double3::cross(difference[0], difference[1]);
      double straightness = difference[0].length() * difference[1].length();
      if (lineDirection.length() < 1.0e-12 * straightness)
      {
        // Equal radii on collinear centres: the two planes are parallel and there is no curve to order.
        ++diagram.verification.unpairedTriples;
        continue;
      }
      lineDirection = lineDirection / lineDirection.length();
    }
    else
    {
      double3 planeNormal = radiusDifference[0] * difference[1] - radiusDifference[1] * difference[0];
      double planeScale = std::abs(radiusDifference[0]) * difference[1].length() +
                          std::abs(radiusDifference[1]) * difference[0].length();
      if (planeNormal.length() < 1.0e-12 * planeScale)
      {
        // The two equations say the same thing, so the points of equal clearance are a surface rather than
        // a curve and there is no ordering to make. No vertex can arise on such a triple to begin with.
        ++diagram.verification.unpairedTriples;
        continue;
      }
      double planeConstant =
          (radiusDifference[0] * constants[1] - radiusDifference[1] * constants[0]) / planeNormal.length();
      planeNormal = planeNormal / planeNormal.length();

      // The plane, taken with its origin at the point of it nearest site 0, so that the offset from that
      // site is along the normal and drops out of the conic's linear terms.
      planeOrigin = baseCentres[0] + (planeConstant - double3::dot(planeNormal, baseCentres[0])) * planeNormal;
      double3 fromSite = planeOrigin - baseCentres[0];

      double3 gradient =
          -(difference[0] - double3::dot(difference[0], planeNormal) * planeNormal) / radiusDifference[0];
      rate = gradient.length();
      firstAxis = (rate > 0.0) ? gradient / rate
                               : double3::cross(planeNormal, (std::abs(planeNormal.x) < 0.9) ? double3(1.0, 0.0, 0.0)
                                                                                             : double3(0.0, 1.0, 0.0));
      firstAxis = firstAxis / firstAxis.length();
      secondAxis = double3::cross(planeNormal, firstAxis);

      originClearance = (constants[0] - double3::dot(difference[0], planeOrigin)) / radiusDifference[0];
      reach = tangentRadii[0] + originClearance;
      heightSquared = double3::dot(fromSite, fromSite);
      flattening = 1.0 - rate * rate;

      // Both closed forms below measure along the first axis from the centre of the conic, which stands at
      // h g / (1 - g^2) for h the reach. As g comes to one that runs off to infinity, on the ellipse's side
      // as on the hyperbola's, and a coordinate of a few Angstrom taken as the difference of two numbers
      // that large has no digits left: with g within 1e-12 of one a point of the curve was misplaced by
      // hundredths of an Angstrom, and a bottleneck read off it by as much. The parabola at exactly one is
      // not a case apart but the middle of a stretch where the centre is no use, and the stretch is told
      // by what goes wrong in it: the centre being further off than ten thousand times as far as any
      // vertex on the curve is from the plane's origin. Short of that the centre costs twelve digits at
      // most of sixteen. Past it every vertex is on the one part of the conic that passes near the origin,
      // the near half of a long ellipse or the near branch of a hyperbola, the rest being that much further
      // away again than anything in the crystal; that part is a graph over the second axis, which orders
      // it, and it is placed from the tangency to site 0 directly, with no centre in it.
      double span = radiusScale;
      for (const IncidentBranch& entry : incident)
      {
        double3 position = diagram.vertices[entry.vertex].position -
                           unitCell * double3(entry.offset.x, entry.offset.y, entry.offset.z);
        span = std::max(span, (position - planeOrigin).length());
      }
      constexpr double centreTooFarOff = 1.0e4;
      nearlyParabolic = std::abs(reach * rate) >= centreTooFarOff * span * std::abs(flattening);

      if (nearlyParabolic)
      {
        shape = Shape::Branch;
      }
      else if (rate < 1.0)
      {
        // (1 - g^2)(u - u_c)^2 + v^2 = C, an ellipse, and a circle when the clearance does not vary at all.
        shape = Shape::Ellipse;
        centreOffset = reach * rate / flattening;
        extent = reach * reach / flattening - heightSquared;
        if (extent <= 0.0)
        {
          // No real curve at all, so the vertices reported on it cannot be there.
          ++diagram.verification.unpairedTriples;
          continue;
        }
        secondSemiAxis = std::sqrt(extent);
        firstSemiAxis = std::sqrt(extent / flattening);
      }
      else
      {
        // Above one the conic opens: each branch of it, and a parabola too, gives the first coordinate as a
        // function of the second, so the second orders the curve outright. Only one of the two branches can
        // be a trisector, the other being where the tangency holds with its sign reversed, so there is one
        // curve to order here as much as in the other cases.
        shape = Shape::Branch;
        // The same constants as the ellipse's, and used the same way to place a point on the curve.
        centreOffset = reach * rate / flattening;
        extent = reach * reach / flattening - heightSquared;
      }
    }

    struct OrderedVertex
    {
      std::size_t vertex;
      std::size_t branch;
      int3 offset;
      double along;  // position along the curve, increasing the way the ordering runs
      bool forward;  // whether the edge leaves along the direction the ordering runs
    };

    std::vector<OrderedVertex> ordered;
    ordered.reserve(incident.size());
    for (const IncidentBranch& entry : incident)
    {
      // Undo the offset that canonicalisation applied, which puts every incident vertex in the
      // single frame in which they all share this copy of the triple.
      const SKApolloniusVertex& incidentVertex = diagram.vertices[entry.vertex];
      double3 position = incidentVertex.position - unitCell * double3(entry.offset.x, entry.offset.y, entry.offset.z);
      double3 outgoing = incidentVertex.branches[entry.branch].direction;

      double along = 0.0;
      bool forward = false;
      if (shape == Shape::Line)
      {
        along = double3::dot(position, lineDirection);
        forward = double3::dot(outgoing, lineDirection) > 0.0;
      }
      else
      {
        double first = double3::dot(position - planeOrigin, firstAxis) - centreOffset;
        double second = double3::dot(position - planeOrigin, secondAxis);
        double firstStep = double3::dot(outgoing, firstAxis);
        double secondStep = double3::dot(outgoing, secondAxis);
        if (shape == Shape::Ellipse)
        {
          // The angle of the point on the ellipse, taken on the ellipse's own scale in each direction so
          // that a flattened one is measured as soundly as a round one, and the tangent there.
          along = std::atan2(second / secondSemiAxis, first / firstSemiAxis);
          forward = secondSemiAxis * secondSemiAxis * first * secondStep -
                        firstSemiAxis * firstSemiAxis * second * firstStep >
                    0.0;
        }
        else
        {
          along = second;
          forward = secondStep > 0.0;
        }
      }

      ordered.push_back(OrderedVertex{entry.vertex, entry.branch, entry.offset, along, forward});
    }
    if (ordered.size() < 2)
    {
      ++diagram.verification.unpairedTriples;
      continue;
    }
    // A curve that runs straight through a vertex of more than four sites has that vertex on it twice, at one
    // and the same place: once for the half that arrives and once for the half that leaves. The half that
    // arrives is the one whose edge leaves the vertex against the ordering, and it comes first; ordered by the
    // place alone the two came out either way round, and the wrong way round neither half was paired with
    // its neighbour, so both edges at the vertex were lost.
    std::sort(ordered.begin(), ordered.end(),
              [](const OrderedVertex& lhs, const OrderedVertex& rhs)
              {
                if (lhs.along != rhs.along) return lhs.along < rhs.along;
                return !lhs.forward && rhs.forward;
              });

    // A point of the curve at a given value of that same parameter, and the clearance there. Both are in
    // closed form: the position because the conic is in principal position in the plane's own axes, and
    // the clearance because it is affine along the first of them, t = originClearance + g u. So a sample
    // costs a cosine at worst and needs no tangency system solved for it.
    //
    // The straight line of three equal radii is the one case with no such t to be had, the clearance
    // there being the distance to a site rather than an affine function, and it is taken as it comes.
    double3 lineBase(0.0, 0.0, 0.0);
    double branchSign = 1.0;
    {
      const OrderedVertex& reference = ordered.front();
      double3 referencePosition =
          diagram.vertices[reference.vertex].position -
          unitCell * double3(reference.offset.x, reference.offset.y, reference.offset.z);
      if (shape == Shape::Line)
      {
        lineBase = referencePosition - reference.along * lineDirection;
      }
      else if (shape == Shape::Branch && !nearlyParabolic)
      {
        // Which of the hyperbola's two branches is the trisector, the other holding the tangency with
        // its sign reversed. The whole curve is on one of them, so one vertex settles it.
        double first = double3::dot(referencePosition - planeOrigin, firstAxis) - centreOffset;
        branchSign = (first < 0.0) ? -1.0 : 1.0;
      }
    }

    auto curvePoint = [&](double along) -> std::optional<std::pair<double3, double>>
    {
      if (shape == Shape::Line)
      {
        double3 position = lineBase + along * lineDirection;
        return std::pair{position, (position - baseCentres[0]).length() - tangentRadii[0]};
      }

      double first = 0.0;
      double second = 0.0;
      if (shape == Shape::Ellipse)
      {
        first = firstSemiAxis * std::cos(along);
        second = secondSemiAxis * std::sin(along);
      }
      else
      {
        second = along;
        if (!nearlyParabolic)
        {
          double squared = (extent - second * second) / flattening;
          if (squared < 0.0) return std::nullopt;
          first = branchSign * std::sqrt(squared);
        }
        else
        {
          // With no centre to measure from, straight from the tangency to site 0: u^2 + v^2 + |c_0 - o|^2 =
          // (h + g u)^2 for h the reach, which is (1 - g^2) u^2 - 2 h g u + w = 0 with w = v^2 + |c_0 - o|^2
          // - h^2. Of its two roots the one wanted is the one that stays where it is as g goes to one, where
          // the other goes to infinity; it is taken as w over the larger of the two sums the formula offers,
          // which loses nothing however small 1 - g^2 is and is the parabola's own 2 h u = w when it is zero.
          double remainder = second * second + heightSquared - reach * reach;
          double discriminant = reach * reach * rate * rate - flattening * remainder;
          if (discriminant < 0.0) return std::nullopt;
          double denominator = reach * rate + std::copysign(std::sqrt(discriminant), reach);
          if (std::abs(denominator) < 1.0e-12) return std::nullopt;
          first = remainder / denominator;
        }
      }

      double alongFirstAxis = centreOffset + first;
      return std::pair{planeOrigin + alongFirstAxis * firstAxis + second * secondAxis,
                       originClearance + rate * alongFirstAxis};
    };

    // The clearance along the curve is smooth and turns at one point at most: the far end of the ellipse,
    // the waist of the open branch, or the foot of the perpendicular from site 0 on the straight line. The
    // least clearance on an arc is therefore at one of its two ends or at that point, so putting it among
    // the samples makes the bottleneck exact instead of as fine as the sampling is.
    std::array<double, 3> turningPoints{};
    std::size_t turningCount = 0;
    if (shape == Shape::Line)
    {
      turningPoints[turningCount++] = double3::dot(baseCentres[0] - lineBase, lineDirection);
    }
    else if (shape == Shape::Ellipse)
    {
      // Where the first coordinate is least, which is where an affine clearance is least. A circle, the
      // mark of collinear centres, has the same clearance everywhere and no turn to look for.
      if (rate > 0.0)
      {
        turningPoints[turningCount++] = -skPi;
        turningPoints[turningCount++] = skPi;
        turningPoints[turningCount++] = 3.0 * skPi;
      }
    }
    else
    {
      turningPoints[turningCount++] = 0.0;
    }

    // Consecutive vertices along the curve delimit its arcs, including the arc that wraps from the
    // last back to the first, which is a real edge on a closed trisector and is the pair of infinite
    // ends on an open one. An arc is in the diagram only if the edges leaving both of its endpoints
    // run into it, which is what tells the two apart and needs no classification of the curve: on an
    // open trisector the extreme vertices send their edges outwards, so the wrapping arc is refused.
    std::vector<bool> paired(ordered.size(), false);
    for (std::size_t p = 0; p < ordered.size(); ++p)
    {
      std::size_t q = (p + 1) % ordered.size();
      if (q == p) continue;

      // Going from p to q runs with the ordering, so p must leave that way and q must leave against it
      // for the arc between them to be an edge.
      if (!ordered[p].forward) continue;
      if (ordered[q].forward) continue;

      std::size_t fromVertex = ordered[p].vertex;
      std::size_t toVertex = ordered[q].vertex;
      const int3& fromOffset = ordered[p].offset;
      const int3& toOffset = ordered[q].offset;

      // The pair that closes the ordering, from its last vertex round to its first.
      const bool wraps = q < p;

      // An open curve has no such arc: it is ordered one way only, and its clearance grows without bound
      // towards both of its ends (it is a convex function of the parameter on the line and on the branch
      // alike), so an edge that runs outwards from an extreme vertex has to end at a vertex further out, of
      // positive clearance, that was not found. An edge used to be made of the pair all the same, straight
      // from the one vertex to the other with the narrower of their two radii for a bottleneck, through
      // whatever lies between them.
      if (wraps && shape != Shape::Ellipse)
      {
        ++diagram.verification.unpairedTriples;
        continue;
      }

      // The two halves of a trisector that runs through a vertex are consecutive in this ordering, and
      // the arc between them is the point itself rather than an edge. Not so round the closing pair of an
      // ellipse: with that vertex the only one on it, the arc from the half that leaves round to the half
      // that arrives is the whole of the curve, and an edge.
      if (!wraps && fromVertex == toVertex && fromOffset.x == toOffset.x && fromOffset.y == toOffset.y &&
          fromOffset.z == toOffset.z)
        continue;

      paired[p] = true;
      paired[q] = true;

      int3 toImage(fromOffset.x - toOffset.x, fromOffset.y - toOffset.y, fromOffset.z - toOffset.z);

      std::array<std::size_t, 3> indices = baseIndices;
      std::array<int3, 3> images;
      std::array<double3, 3> centres;
      for (std::size_t s = 0; s < 3; ++s)
      {
        images[s] = int3(baseImages[s].x + fromOffset.x, baseImages[s].y + fromOffset.y,
                         baseImages[s].z + fromOffset.z);
        centres[s] = grid.positions[indices[s]] + unitCell * double3(images[s].x, images[s].y, images[s].z);
      }

      double3 from = diagram.vertices[fromVertex].position;
      double3 to = diagram.vertices[toVertex].position + unitCell * double3(toImage.x, toImage.y, toImage.z);

      // Sample the arc to get its bottleneck and length, walking the curve in its own parameter: the very
      // one the vertices were ordered by, so that the samples land on the stretch of curve between them
      // and nowhere else. Cutting the chord into equal parts instead reaches only the part of a strongly
      // curved arc that projects onto the chord, and where the cutting plane meets the curve twice it
      // takes whichever point is nearer the chord, which on such an arc is the wrong one. Either way it
      // reads a bottleneck wider than the arc really has, and a probe is then let through a wall.
      //
      // The stretch of the curve inside the sites is followed too. An arc of the free space may leave
      // it in the middle and return: that is what the window between two cages is, wide at both ends
      // and shut where it passes the ring of atoms. Its bottleneck is the clearance at that ring, and
      // it is negative, which is how a passage a probe cannot pass is told apart from one it can. Stop
      // at the boundary of the free region instead and both look alike.
      // The samples are kept, since the narrowest of them is where the passage is tightest and the
      // window across it is cut there; a sample that could not be placed is left out of that choice,
      // as it is left out of the bottleneck.
      constexpr std::size_t sampleCount = 16;
      std::array<double3, sampleCount + 1 + turningPoints.size()> curve;
      std::array<double, sampleCount + 1 + turningPoints.size()> clearance;

      // The arc runs from p to q the way the ordering runs. On the closed ellipse the last vertex meets
      // the first the long way round, which is a turn of the parameter past its wrap.
      double alongFrom = ordered[p].along;
      double alongTo = ordered[q].along;
      const bool spanned = true;
      if (wraps) alongTo += 2.0 * skPi;

      // The curve is placed in the frame of the key, and this arc in the frame where its own `from`
      // vertex sits at the position it is stored at.
      double3 toArcFrame = unitCell * double3(fromOffset.x, fromOffset.y, fromOffset.z);

      curve[0] = from;
      clearance[0] = diagram.vertices[fromVertex].radius;
      curve[sampleCount] = to;
      clearance[sampleCount] = diagram.vertices[toVertex].radius;

      double length = 0.0;
      bool sampled = spanned;
      for (std::size_t s = 1; s <= sampleCount; ++s)
      {
        double parameter = static_cast<double>(s) / static_cast<double>(sampleCount);
        std::optional<std::pair<double3, double>> point =
            spanned ? curvePoint(alongFrom + parameter * (alongTo - alongFrom)) : std::nullopt;
        if (point.has_value() && s < sampleCount)
        {
          curve[s] = point->first + toArcFrame;
          clearance[s] = point->second;
        }
        else if (s < sampleCount)
        {
          curve[s] = from + parameter * (to - from);
          clearance[s] = std::numeric_limits<double>::max();
          sampled = false;
        }
        length += (curve[s] - curve[s - 1]).length();
      }

      // The turn of the clearance, where the arc reaches it, which is the bottleneck exactly. Its own
      // neighbours are kept alongside it, since the samples no longer run in order once it is added and
      // the direction across the passage is read off them below.
      std::size_t sampleTotal = sampleCount + 1;
      std::array<double3, turningPoints.size()> turningChord{};
      for (std::size_t k = 0; k < turningCount && spanned; ++k)
      {
        double turn = turningPoints[k];
        if (turn <= alongFrom || turn >= alongTo) continue;
        std::optional<std::pair<double3, double>> point = curvePoint(turn);
        if (!point.has_value())
        {
          sampled = false;
          continue;
        }
        double step = 1.0e-4 * std::max(std::abs(alongTo - alongFrom), 1.0e-6);
        std::optional<std::pair<double3, double>> before = curvePoint(std::max(turn - step, alongFrom));
        std::optional<std::pair<double3, double>> after = curvePoint(std::min(turn + step, alongTo));
        turningChord[sampleTotal - (sampleCount + 1)] =
            (before.has_value() && after.has_value()) ? after->first - before->first : to - from;
        curve[sampleTotal] = point->first + toArcFrame;
        clearance[sampleTotal] = point->second;
        ++sampleTotal;
      }
      if (!sampled) ++diagram.verification.unsampledArcs;

      std::size_t narrowest = 0;
      for (std::size_t s = 1; s < sampleTotal; ++s)
        if (clearance[s] < clearance[narrowest]) narrowest = s;

      // The tangent of the trisector at the narrowest sample. The curve is the intersection of two
      // clearance bisectors, whose normals at a point are the differences of the unit vectors from the
      // sites to it, so the tangent is the cross product of those two differences: exact, and no more
      // work than the chord between neighbouring samples would be. It is oriented by that chord, since
      // the cross product fixes the line and not which way along it the arc runs. Where the two normals
      // are parallel, which is where the curve is not cut out by them transversally, the chord is all
      // there is.
      double3 chord = (narrowest > sampleCount)
                          ? turningChord[narrowest - (sampleCount + 1)]
                          : curve[std::min(narrowest + 1, sampleCount)] - curve[narrowest > 0 ? narrowest - 1 : 0];
      std::array<double3, 3> fromSite;
      for (std::size_t s = 0; s < 3; ++s)
      {
        double3 offset = curve[narrowest] - centres[s];
        double offsetLength = offset.length();
        fromSite[s] = offsetLength > 0.0 ? offset / offsetLength : double3(0.0, 0.0, 0.0);
      }
      double3 tangent = double3::cross(fromSite[0] - fromSite[1], fromSite[0] - fromSite[2]);
      if (tangent.length() < 1.0e-10) tangent = chord;
      if (double3::dot(tangent, chord) < 0.0) tangent = -tangent;

      double tangentLength = tangent.length();
      double3 direction = tangentLength > 0.0 ? tangent / tangentLength : double3(0.0, 0.0, 0.0);

      arcPaths[diagram.edges.size()] = std::vector<double3>(curve.begin(), curve.begin() + sampleCount + 1);

      // Every site on the curve rather than the three that named it, as the vertex it leaves sees them, which is
      // the frame the edge records them in.
      const SKApolloniusVertex& start = diagram.vertices[fromVertex];
      std::vector<std::size_t> curveIndices;
      std::vector<int3> curveImages;
      for (std::size_t position : start.branches[ordered[p].branch].sites)
      {
        curveIndices.push_back(start.siteIndices[position]);
        curveImages.push_back(start.siteImages[position]);
      }

      diagram.edges.push_back(SKApolloniusEdge{fromVertex, toVertex, toImage, std::move(curveIndices),
                                               std::move(curveImages), clearance[narrowest], curve[narrowest],
                                               direction, length, false});
    }

    // A branch left without an edge. Over the free region its arc runs into the spheres and ends there at a
    // vertex of negative clearance, which is not in this diagram: the arc is clipped, as the arc of a triple with
    // a single vertex is, and is counted with those. Counted only there, a curve with three vertices outside the
    // spheres and one inside them left a vertex one edge short with nothing to account for it. Over all of
    // space nothing is clipped and the branch shows as the valence its vertex is short of.
    if (region != SKApolloniusRegion::EntireSpace)
    {
      for (std::size_t p = 0; p < ordered.size(); ++p)
      {
        if (paired[p]) continue;
        // an edge running outwards from the end of an open curve is not clipped but short of its far vertex
        if (shape != Shape::Ellipse && ((p == 0 && !ordered[p].forward) || (p + 1 == ordered.size() && ordered[p].forward)))
          continue;
        ++diagram.verification.truncatedTriples;
        diagram.verification.truncatedSheets +=
            diagram.vertices[ordered[p].vertex].branches[ordered[p].branch].sites.size();
      }
    }
  }

  // Trisectors that carry no vertex.
  //
  // Everything above reaches the diagram through its vertices, so a trisector on which no fourth site
  // ever intrudes is invisible to it: there is no vertex to start from. Such a curve is closed, and it
  // is a real Apollonius edge, a ring-shaped channel whose narrowest point is a bottleneck a probe must
  // pass. Wang et al. describe them in Sections 4.2 and 5.5 and close the gap by replicating the
  // offending site into four perturbed copies, which reintroduces vertices artificially. They are found
  // directly here instead, by sweeping the clearance along each candidate trisector: the sweep decides
  // whether the curve is bounded, and where it is bounded it also traverses it, so the same pass proves
  // the curve closed, proves no site intrudes, and measures the bottleneck and length.
  //
  // The widest clearance each ring reaches is kept alongside it: together with the bottleneck it gives the
  // band of clearances the ring occupies, which is what decides later whether the ring bounds a face of
  // its own or is a hole in a larger one.
  std::map<std::size_t, double> ringTopClearance;
  {
    constexpr std::size_t bracketSamples = 192;
    constexpr std::size_t traverseSamples = 96;
    constexpr std::size_t bisectionSteps = 40;
    double intrusionTolerance = 1.0e-7;

    // In the order the triples canonicalise in, so that the rings come out in an order that is the
    // structure's and not the hash table's.
    std::vector<SiteTuple> ringCandidates(candidateTriples.begin(), candidateTriples.end());
    std::sort(ringCandidates.begin(), ringCandidates.end());

    for (const SiteTuple& key : ringCandidates)
    {
      if (carriedTriples.count(key) != 0) continue;  // the curve already carries vertices

      std::array<std::size_t, 3> indices;
      std::array<int3, 3> images;
      std::array<double3, 3> centres;
      std::array<double, 3> tripleRadii;
      for (std::size_t s = 0; s < 3; ++s)
      {
        indices[s] = static_cast<std::size_t>(key.data[4 * s + 0]);
        images[s] = int3(static_cast<std::int32_t>(key.data[4 * s + 1]),
                         static_cast<std::int32_t>(key.data[4 * s + 2]),
                         static_cast<std::int32_t>(key.data[4 * s + 3]));
        centres[s] = grid.positions[indices[s]] + unitCell * double3(images[s].x, images[s].y, images[s].z);
        tripleRadii[s] = radii[indices[s]];
      }

      // How deep the curve can go inside the sites is limited by its own three alone, each being tangent only
      // as far as its own radius. Another site, however small, has no say in it.
      double lowestClearance =
          allowNegativeRadius ? -std::min({tripleRadii[0], tripleRadii[1], tripleRadii[2]}) : 0.0;

      double minimumClearance = 0.0;
      double maximumClearance = 0.0;
      double length = 0.0;
      double3 pinch(0.0, 0.0, 0.0);
      double3 chord(0.0, 0.0, 0.0);
      double3 onRing(0.0, 0.0, 0.0);

      // Centres on one line: the trisector is a circle about the line, of one clearance all the way round. The
      // sweep of the clearance below has nothing to hold on to there (the two linear conditions of a level are
      // parallel, and a curve of one clearance has no band to bracket), and such a ring, the channel about a
      // linear chain of three atoms that nothing cuts, was not found at all. It is walked by its angle instead.
      if (const std::optional<TrisectorCircle> circle = collinearTrisectorCircle(centres, tripleRadii))
      {
        if (circle->clearance < lowestClearance || circle->clearance > emptyRadiusBound) continue;

        const std::pair<double3, double3> frame = sheetAngleFrame(circle->axis);
        auto onCircle = [&](double angle)
        {
          return circle->centre +
                 circle->radius * (std::cos(angle) * frame.first + std::sin(angle) * frame.second);
        };
        bool intruded = false;
        for (std::size_t sample = 0; sample < 2 * traverseSamples && !intruded; ++sample)
        {
          const double angle = 2.0 * skPi * static_cast<double>(sample) /
                               static_cast<double>(2 * traverseSamples);
          double3 wrapped = unitCell * double3::fract(inverseCell * onCircle(angle));
          grid.forEachNear(wrapped, std::max(0.0, circle->clearance + maximumRadius),
                           [&](std::size_t j, const double3& image, const int3&)
                           {
                             if ((wrapped - image).length() - radii[j] < circle->clearance - intrusionTolerance)
                               intruded = true;
                           });
        }
        if (intruded) continue;

        minimumClearance = circle->clearance;
        maximumClearance = circle->clearance;
        length = 2.0 * skPi * circle->radius;
        pinch = onCircle(0.0);
        onRing = pinch;
        chord = frame.second;  // the tangent of the circle at angle zero
      }
      else
      {
        // An open trisector reaches every clearance above its minimum, so if the curve still exists at the
        // largest clearance any empty sphere can have, it is not closed and is not what is sought here.
        if (!trisectorPointsAtClearance(centres, tripleRadii, emptyRadiusBound).empty()) continue;

        // Over the free region the sweep starts at a clearance of zero, which is the bottom of a ring only when
        // the ring lies outside the spheres. A curve that is there at zero in two places goes on inside them:
        // what the sweep then walked was an arc from the one place on the surface of the spheres to the other,
        // and it was closed into a ring by the chord between the two, through the atom, with a bottleneck of
        // zero at the middle of that chord. Such a curve is followed all the way down, as an arc between two
        // vertices is followed through its dip: it is a ring whose bottleneck is negative, which no probe
        // passes, or, with a site intruding on the part inside the spheres, no ring at all.
        if (!allowNegativeRadius && trisectorPointsAtClearance(centres, tripleRadii, 0.0).size() == 2)
        {
          lowestClearance = -std::min({tripleRadii[0], tripleRadii[1], tripleRadii[2]});
        }

        // Bracket the clearances the curve occupies. The discriminant of the level quadratic is a quadratic
        // polynomial of the clearance (see 'trisectorLevel'), so three values of it give the interval in closed
        // form. Looked for at evenly spaced clearances alone, a ring whose band of clearances is narrower than
        // their spacing was not there at any of them and was dropped: three sites that are nearly on a line have a
        // ring that is nearly a circle of one clearance, a band of a hundredth of an Angstrom against a spacing of
        // a tenth in a cell of 30.
        double firstPresent = 0.0;
        double lastPresent = 0.0;
        bool anyPresent = false;
        bool bracketedInClosedForm = false;
        {
          const double low = lowestClearance;
          const double high = emptyRadiusBound;
          const double middle = 0.5 * (low + high);
          const std::optional<TrisectorLevel> atLow = trisectorLevel(centres, tripleRadii, low);
          const std::optional<TrisectorLevel> atMiddle = trisectorLevel(centres, tripleRadii, middle);
          const std::optional<TrisectorLevel> atHigh = trisectorLevel(centres, tripleRadii, high);
          if (atLow.has_value() && atMiddle.has_value() && atHigh.has_value() && high > low)
          {
            // the polynomial through the three values, in the clearance measured from the lower end
            const double span = high - low;
            const double firstSlope = (atMiddle->discriminant - atLow->discriminant) / (middle - low);
            const double secondSlope = (atHigh->discriminant - atMiddle->discriminant) / (high - middle);
            const double quadratic = (secondSlope - firstSlope) / span;
            const double linear = firstSlope - quadratic * (middle - low);
            const double constant = atLow->discriminant;
            auto polynomial = [&](double t) { return (quadratic * t + linear) * t + constant; };

            std::vector<double> breaks{0.0, span};
            const double magnitude =
                std::max({std::abs(atLow->discriminant), std::abs(atMiddle->discriminant), std::abs(atHigh->discriminant)});
            if (std::abs(quadratic) * span * span > 1.0e-14 * magnitude)
            {
              const double inner = linear * linear - 4.0 * quadratic * constant;
              if (inner >= 0.0)
              {
                // the root of larger magnitude first, the other from the product of the two
                const double q = -0.5 * (linear + (linear < 0.0 ? -1.0 : 1.0) * std::sqrt(inner));
                breaks.push_back(q / quadratic);
                if (q != 0.0) breaks.push_back(constant / q);
              }
            }
            else if (linear != 0.0)
            {
              breaks.push_back(-constant / linear);
            }
            breaks.erase(std::remove_if(breaks.begin(), breaks.end(), [&](double t) { return !(t >= 0.0 && t <= span); }),
                         breaks.end());
            std::sort(breaks.begin(), breaks.end());
            for (std::size_t piece = 0; piece + 1 < breaks.size() && !anyPresent; ++piece)
            {
              if (!(breaks[piece + 1] > breaks[piece])) continue;
              const double inside = 0.5 * (breaks[piece] + breaks[piece + 1]);
              if (polynomial(inside) < 0.0) continue;
              if (trisectorPointsAtClearance(centres, tripleRadii, low + inside).empty()) continue;
              firstPresent = low + inside;
              lastPresent = low + inside;
              anyPresent = true;
              bracketedInClosedForm = true;
            }
          }
        }
        for (std::size_t sample = 0; sample <= bracketSamples && !bracketedInClosedForm; ++sample)
        {
          double clearance = lowestClearance + (emptyRadiusBound - lowestClearance) *
                                                   static_cast<double>(sample) / static_cast<double>(bracketSamples);
          if (trisectorPointsAtClearance(centres, tripleRadii, clearance).empty()) continue;
          if (!anyPresent) firstPresent = clearance;
          lastPresent = clearance;
          anyPresent = true;
        }
        if (!anyPresent) continue;

        // Refine the two ends of that range. They are where the branches meet, so the lower end is the
        // bottleneck of the ring and the upper end its widest point.
        // (bracketed in closed form the curve is at one clearance inside its band, and the ends are sought from
        // there to the ends of the whole range: the curve is not there at the largest clearance, as was asked above)
        double clearanceBelow =
            bracketedInClosedForm ? lowestClearance
                                  : std::max(lowestClearance, firstPresent - (emptyRadiusBound - lowestClearance) /
                                                                                 static_cast<double>(bracketSamples));
        minimumClearance = firstPresent;
        for (std::size_t step = 0; step < bisectionSteps; ++step)
        {
          double middle = 0.5 * (clearanceBelow + minimumClearance);
          if (trisectorPointsAtClearance(centres, tripleRadii, middle).empty())
            clearanceBelow = middle;
          else
            minimumClearance = middle;
        }
        double clearanceAbove =
            bracketedInClosedForm
                ? emptyRadiusBound
                : lastPresent + (emptyRadiusBound - lowestClearance) / static_cast<double>(bracketSamples);
        maximumClearance = lastPresent;
        for (std::size_t step = 0; step < bisectionSteps; ++step)
        {
          double middle = 0.5 * (maximumClearance + clearanceAbove);
          if (trisectorPointsAtClearance(centres, tripleRadii, middle).empty())
            clearanceAbove = middle;
          else
            maximumClearance = middle;
        }
        if (maximumClearance <= minimumClearance) continue;

        // Traverse the ring, on both branches, and reject it the moment any site is nearer than the
        // clearance the three defining sites share. Those three sit exactly at that clearance, so the
        // tolerance excludes them without having to identify them.
        bool intruded = false;
        length = 0.0;
        std::array<std::optional<double3>, 2> previousOnBranch;
        std::array<double3, 2> firstOnBranch;
        std::array<std::optional<double3>, 2> secondOnBranch;
        for (std::size_t sample = 0; sample <= traverseSamples && !intruded; ++sample)
        {
          double clearance = minimumClearance + (maximumClearance - minimumClearance) *
                                                    static_cast<double>(sample) / static_cast<double>(traverseSamples);
          std::vector<double3> points = trisectorPointsAtClearance(centres, tripleRadii, clearance);
          if (points.empty()) continue;

          // Where the two branches have met the one point is on both of them. Taken as on the first alone, the second
          // would start a sample late and be a sample behind from there on, and what is read off the two together
          // at the same clearance, the pinch and the direction there, would come from two different clearances.
          for (std::size_t branch = 0; branch < 2 && !intruded; ++branch)
          {
            const double3& point = points[std::min(branch, points.size() - 1)];
            double3 wrapped = unitCell * double3::fract(inverseCell * point);
            grid.forEachNear(wrapped, std::max(0.0, clearance + maximumRadius),
                             [&](std::size_t j, const double3& image, const int3&)
                             {
                               if ((wrapped - image).length() - radii[j] < clearance - intrusionTolerance)
                                 intruded = true;
                             });

            if (previousOnBranch[branch].has_value())
            {
              length += (point - previousOnBranch[branch].value()).length();
              if (!secondOnBranch[branch].has_value()) secondOnBranch[branch] = point;
            }
            else
            {
              firstOnBranch[branch] = point;
            }
            previousOnBranch[branch] = point;
          }
        }
        if (intruded) continue;

        // The two branches meet at both ends, so closing the ring joins their far ends to each other.
        if (previousOnBranch[0].has_value() && previousOnBranch[1].has_value())
        {
          length += (previousOnBranch[0].value() - previousOnBranch[1].value()).length();
          length += (firstOnBranch[0] - firstOnBranch[1]).length();
        }

        // The narrowest point of a ring is the pinch where its two branches meet, at the lowest clearance
        // it reaches. The ring runs from one branch to the other through that point, so the chord between
        // the branches just above the pinch is the direction it runs in there.
        pinch = previousOnBranch[0].has_value() ? firstOnBranch[0] : firstOnBranch[1];
        onRing = pinch;
        if (previousOnBranch[0].has_value() && previousOnBranch[1].has_value())
        {
          pinch = 0.5 * (firstOnBranch[0] + firstOnBranch[1]);
          if (secondOnBranch[0].has_value() && secondOnBranch[1].has_value())
            chord = secondOnBranch[0].value() - secondOnBranch[1].value();
        }
      }
      double chordLength = chord.length();

      // Further sites on the same curve make it the curve of every triple of them, and it is one ring. They are
      // all tied with the three at any point of it, and the triples of them are then not to be tried again.
      const double3 wrappedOnRing = unitCell * double3::fract(inverseCell * onRing);
      const double3 wrapFractional = inverseCell * (wrappedOnRing - onRing);
      const int3 wrap(static_cast<std::int32_t>(std::llround(wrapFractional.x)),
                      static_cast<std::int32_t>(std::llround(wrapFractional.y)),
                      static_cast<std::int32_t>(std::llround(wrapFractional.z)));
      std::vector<std::size_t> ringIndices(indices.begin(), indices.end());
      std::vector<int3> ringImages(images.begin(), images.end());
      std::vector<double3> ringCentres(centres.begin(), centres.end());
      std::vector<double> ringRadii(tripleRadii.begin(), tripleRadii.end());
      grid.forEachNear(wrappedOnRing, std::max(0.0, minimumClearance + maximumRadius) + intrusionTolerance,
                       [&](std::size_t j, const double3& image, const int3& imageOffset)
                       {
                         if (std::abs((wrappedOnRing - image).length() - radii[j] - minimumClearance) > intrusionTolerance)
                           return;
                         int3 inFrame(imageOffset.x - wrap.x, imageOffset.y - wrap.y, imageOffset.z - wrap.z);
                         for (std::size_t s = 0; s < 3; ++s)
                           if (indices[s] == j && images[s].x == inFrame.x && images[s].y == inFrame.y &&
                               images[s].z == inFrame.z)
                             return;
                         ringCentres.push_back(grid.positions[j] +
                                               unitCell * double3(inFrame.x, inFrame.y, inFrame.z));
                         ringRadii.push_back(radii[j]);
                         if (!onCurveOf(ringCentres, ringRadii, 0, 1, 2, ringCentres.size() - 1))
                         {
                           ringCentres.pop_back();
                           ringRadii.pop_back();
                           return;
                         }
                         ringIndices.push_back(j);
                         ringImages.push_back(inFrame);
                       });
      if (ringIndices.size() > 3)
      {
        for (std::size_t first = 0; first < ringIndices.size(); ++first)
          for (std::size_t second = first + 1; second < ringIndices.size(); ++second)
            for (std::size_t third = second + 1; third < ringIndices.size(); ++third)
            {
              std::array<std::size_t, 3> tripleIndices{ringIndices[first], ringIndices[second], ringIndices[third]};
              std::array<int3, 3> tripleImages{ringImages[first], ringImages[second], ringImages[third]};
              int3 unusedOffset;
              carriedTriples.insert(canonicalTuple(tripleIndices.data(), tripleImages.data(), 3, unusedOffset));
            }

        std::vector<double3> unitToSite;
        for (const double3& site : ringCentres) unitToSite.push_back(double3::normalize(onRing - site));
        // the loop's direction at this point, for ordering the sites around it; the cross product vanishes when
        // the three unit vectors are coplanar, and the loop's chord stands in then, as for the bottleneck tangent
        // of an edge (a zero tangent would leave the order undecided)
        double3 tangent = double3::cross(unitToSite[0] - unitToSite[1], unitToSite[1] - unitToSite[2]);
        if (tangent.length() < 1.0e-10) tangent = chord;
        tangent = double3::normalize(tangent);
        std::vector<std::size_t> positions(ringIndices.size());
        std::iota(positions.begin(), positions.end(), std::size_t{0});
        positions = cyclicOrder(unitToSite, positions, tangent);
        std::vector<std::size_t> orderedIndices;
        std::vector<int3> orderedImages;
        for (std::size_t position : positions)
        {
          orderedIndices.push_back(ringIndices[position]);
          orderedImages.push_back(ringImages[position]);
        }
        ringIndices = std::move(orderedIndices);
        ringImages = std::move(orderedImages);
      }

      ringTopClearance[diagram.edges.size()] = maximumClearance;
      diagram.edges.push_back(SKApolloniusEdge{std::numeric_limits<std::size_t>::max(),
                                               std::numeric_limits<std::size_t>::max(), int3(0, 0, 0),
                                               std::move(ringIndices), std::move(ringImages), minimumClearance, pinch,
                                               chordLength > 0.0 ? chord / chordLength : double3(0.0, 0.0, 0.0), length,
                                               true});
      ++diagram.verification.vertexlessLoops;
    }
  }

  // Faces, one per site of each pair so that every cell owns its own, and cells.
  std::map<SiteTuple, std::size_t> faceLookup;
  auto faceKey = [](std::size_t owner, std::size_t other, const int3& relativeImage)
  {
    SiteTuple key;
    key.data[0] = static_cast<std::int64_t>(owner);
    key.data[4] = static_cast<std::int64_t>(other);
    key.data[5] = relativeImage.x;
    key.data[6] = relativeImage.y;
    key.data[7] = relativeImage.z;
    return key;
  };

  // Group the edges by the bisector surface they lie on. That surface is not yet a face: the edges on
  // one surface can enclose several regions of it that are separate faces of the diagram (Wang et al.,
  // Section 5.4), so each group is split below into its connected parts. Which two of an edge's three
  // sites the surface belongs to is kept with it, since a ring needs to know its third site to work out
  // which region of the surface it bounds.
  struct PatchEdge
  {
    std::size_t edgeIndex;
    std::size_t ownerLocal;  // position of the owning site among the edge's three
    std::size_t otherLocal;
  };
  struct PrimitivePatch
  {
    std::size_t owner;
    std::size_t other;
    int3 relativeImage;
    std::vector<PatchEdge> edges;
  };
  std::vector<PrimitivePatch> patches;
  std::map<SiteTuple, std::size_t> patchLookup;

  for (std::size_t e = 0; e < diagram.edges.size(); ++e)
  {
    // Only neighbours round an edge share a surface along it. With three sites every pair is that.
    const SKApolloniusEdge& edge = diagram.edges[e];
    const std::size_t siteCount = edge.siteIndices.size();
    for (std::size_t s = 0; s < siteCount; ++s)
      for (std::size_t o : {(s + 1) % siteCount, (s + siteCount - 1) % siteCount})
      {
        int3 relative(edge.siteImages[o].x - edge.siteImages[s].x, edge.siteImages[o].y - edge.siteImages[s].y,
                      edge.siteImages[o].z - edge.siteImages[s].z);
        SiteTuple key = faceKey(edge.siteIndices[s], edge.siteIndices[o], relative);
        auto [iterator, inserted] = patchLookup.try_emplace(key, patches.size());
        if (inserted) patches.push_back(PrimitivePatch{edge.siteIndices[s], edge.siteIndices[o], relative, {}});
        patches[iterator->second].edges.push_back(PatchEdge{e, s, o});
      }
  }

  // Which region of a bisector surface a ring bounds.
  //
  // A ring is a closed curve confined to the band of clearances it spans, and its own trisector is the
  // only place on the surface where the third site is exactly as near, so the parts of the surface below
  // and above that band each lie wholly on one side of the ring. The diagram keeps the side where the
  // third site is the farther one, so testing that site just outside the band settles which side that is. With
  // more sites on the curve every one of the others has to be the farther.
  // If either part beyond the band is kept, the region next to the ring reaches past it and the ring is
  // one boundary component of a larger region, a hole punched in it. If neither is, the region is the disc
  // the ring encloses and the ring bounds a face on its own, which is the face hump of Wang et al.,
  // Section 5.5.
  auto ringBoundsOwnFace = [&](const PatchEdge& patchEdge)
  {
    const SKApolloniusEdge& ring = diagram.edges[patchEdge.edgeIndex];
    auto found = ringTopClearance.find(patchEdge.edgeIndex);
    if (found == ringTopClearance.end()) return true;

    auto centreOf = [&](std::size_t local)
    {
      return grid.positions[ring.siteIndices[local]] +
             unitCell * double3(ring.siteImages[local].x, ring.siteImages[local].y, ring.siteImages[local].z);
    };

    double margin = std::max(1.0e-6, 1.0e-3 * (found->second - ring.bottleneckRadius));
    for (double clearance : {ring.bottleneckRadius - margin, found->second + margin})
    {
      std::optional<double3> point =
          bisectorSheetPoint(centreOf(patchEdge.ownerLocal), radii[ring.siteIndices[patchEdge.ownerLocal]],
                             centreOf(patchEdge.otherLocal), radii[ring.siteIndices[patchEdge.otherLocal]], clearance,
                             0.0);
      if (!point.has_value()) continue;

      bool kept = true;
      for (std::size_t local = 0; local < ring.siteIndices.size() && kept; ++local)
      {
        if (local == patchEdge.ownerLocal || local == patchEdge.otherLocal) continue;
        kept = (point.value() - centreOf(local)).length() - radii[ring.siteIndices[local]] > clearance;
      }
      if (kept) return false;
    }
    return true;
  };

  // Two edges of a surface belong to the same face when they meet at a vertex, so the faces are the
  // connected components of the surface's boundary. Rings meet nothing and so cannot be placed that way;
  // each is instead assigned to the region it bounds, which is either a region already found, as one more
  // boundary component of it, or a region of its own.
  //
  // A surface lives in the frame of its owning site, and in that frame a corner is a vertex together with the
  // lattice image it is seen in. Edges record their sites as seen from `from` where it stands and `to` at
  // `toImage` from it, so the owner's own image is what is taken off both. Different images of one vertex are
  // different corners, which a small or symmetric cell can put several of on one surface: read as one corner,
  // they would join regions that do not meet and leave a closed face looking as if four edges met at a corner.
  using FaceCorner = std::array<std::int64_t, 4>;
  auto cornersOf = [&](const PatchEdge& patchEdge)
  {
    const SKApolloniusEdge& edge = diagram.edges[patchEdge.edgeIndex];
    const int3& owner = edge.siteImages[patchEdge.ownerLocal];
    return std::array<FaceCorner, 2>{
        FaceCorner{static_cast<std::int64_t>(edge.from), -owner.x, -owner.y, -owner.z},
        FaceCorner{static_cast<std::int64_t>(edge.to), edge.toImage.x - owner.x, edge.toImage.y - owner.y,
                   edge.toImage.z - owner.z}};
  };

  // A region of a surface can have several boundaries with vertices on them, an outer rim and a hole bitten out of
  // the middle, and those are not connected through any corner. On the surface laid flat a closed boundary is a
  // loop, and a loop directly inside another bounds the same region exactly when the surface between them is in
  // the diagram, which a point just outside the inner one settles.
  //
  // A boundary that does not close, cut off by the free region, has no inside to speak of and is left as it is.
  auto joinLoopsOfOneRegion = [&](const PrimitivePatch& patch, std::map<FaceCorner, FaceCorner>& parent, auto&& find)
  {
    std::map<FaceCorner, std::vector<std::size_t>> edgesOfComponent;
    for (std::size_t e = 0; e < patch.edges.size(); ++e)
      if (!diagram.edges[patch.edges[e].edgeIndex].isLoop)
        edgesOfComponent[find(cornersOf(patch.edges[e])[0])].push_back(e);
    if (edgesOfComponent.size() < 2) return;

    const double3 ownerCentre = grid.positions[patch.owner];
    const double3 otherCentre =
        grid.positions[patch.other] + unitCell * double3(patch.relativeImage.x, patch.relativeImage.y, patch.relativeImage.z);
    const double ownerRadius = radii[patch.owner];
    const double otherRadius = radii[patch.other];

    struct Loop
    {
      FaceCorner member;
      std::vector<double2> outline;
      std::vector<std::size_t> arcMiddles;  // samples in the middle of an arc, where the curve has no corner
      double area;
    };
    std::vector<Loop> loops;
    for (const auto& [root, members] : edgesOfComponent)
    {
      // Each corner of a closed boundary is met by two of its edges, so walking from one comes back to it.
      std::map<FaceCorner, std::vector<std::size_t>> atCorner;
      for (std::size_t e : members)
        for (const FaceCorner& corner : cornersOf(patch.edges[e])) atCorner[corner].push_back(e);
      bool closed = true;
      for (const auto& [corner, meeting] : atCorner) closed = closed && meeting.size() == 2;
      if (!closed) continue;

      Loop loop{root, {}, {}, 0.0};
      std::set<std::size_t> walked;
      FaceCorner corner = cornersOf(patch.edges[members.front()])[0];
      for (std::size_t step = 0; step < members.size(); ++step)
      {
        std::size_t e = (walked.count(atCorner[corner][0]) != 0) ? atCorner[corner][1] : atCorner[corner][0];
        if (!walked.insert(e).second) break;
        const PatchEdge& patchEdge = patch.edges[e];
        const std::array<FaceCorner, 2> corners = cornersOf(patchEdge);
        const bool forwards = corners[0] == corner;
        const int3& owner = diagram.edges[patchEdge.edgeIndex].siteImages[patchEdge.ownerLocal];
        const double3 toOwner = unitCell * double3(owner.x, owner.y, owner.z);
        std::vector<double3> path = arcPaths.at(patchEdge.edgeIndex);
        if (!forwards) std::reverse(path.begin(), path.end());
        loop.arcMiddles.push_back(loop.outline.size() + path.size() / 2);
        for (std::size_t sample = 0; sample + 1 < path.size(); ++sample)
          loop.outline.push_back(
              flattenedOnSheet(ownerCentre, ownerRadius, otherCentre, otherRadius, path[sample] - toOwner));
        corner = forwards ? corners[1] : corners[0];
      }
      for (std::size_t i = 0; i < loop.outline.size(); ++i)
      {
        const double2& a = loop.outline[i];
        const double2& b = loop.outline[(i + 1) % loop.outline.size()];
        loop.area += 0.5 * (a.x * b.y - a.y * b.x);
      }
      loop.area = std::abs(loop.area);
      loops.push_back(std::move(loop));
    }

    auto inside = [](const std::vector<double2>& outline, const double2& point)
    {
      bool in = false;
      for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++)
        if ((outline[i].y > point.y) != (outline[j].y > point.y) &&
            point.x < outline[i].x + (outline[j].x - outline[i].x) * (point.y - outline[i].y) / (outline[j].y - outline[i].y))
          in = !in;
      return in;
    };

    for (const Loop& hole : loops)
    {
      // The smallest of the loops holding this one is the one directly around it.
      const Loop* around = nullptr;
      for (const Loop& candidate : loops)
        if (&candidate != &hole && candidate.area > hole.area && inside(candidate.outline, hole.outline.front()) &&
            (around == nullptr || candidate.area < around->area))
          around = &candidate;
      if (around == nullptr) continue;

      // Off the loop on the side away from its inside, from where it runs longest between samples. The start has to
      // be a sample, which is on the curve; the outline between two samples cuts inside a curved hole by more than
      // a small step off it, so that a point just outside the outline there may still be in the hole.
      const std::size_t count = hole.outline.size();
      std::size_t longest = count;
      double longestLength = 0.0;
      for (std::size_t i : hole.arcMiddles)
      {
        const double2 chord = hole.outline[(i + 1) % count] - hole.outline[(i + count - 1) % count];
        const double stretch = std::sqrt(double2::dot(chord, chord));
        if (stretch > longestLength)
        {
          longestLength = stretch;
          longest = i;
        }
      }
      if (longest == count) continue;
      const double2& onLoop = hole.outline[longest];
      const double2 chord = hole.outline[(longest + 1) % count] - hole.outline[(longest + count - 1) % count];
      const double stepOff = std::min(1.0e-4, 0.25 * longestLength);
      const double2 normal(-chord.y * stepOff / longestLength, chord.x * stepOff / longestLength);
      double2 outside = onLoop + normal;
      if (inside(hole.outline, outside)) outside = onLoop - normal;

      const double height = std::sqrt(double2::dot(outside, outside));
      const double apex = 0.5 * ((otherCentre - ownerCentre).length() - ownerRadius - otherRadius);
      const double clearance = apex + height;
      std::optional<double3> point = bisectorSheetPoint(ownerCentre, ownerRadius, otherCentre, otherRadius, clearance,
                                                        std::atan2(outside.y, outside.x));
      if (!point.has_value()) continue;

      const double3 wrapped = unitCell * double3::fract(inverseCell * point.value());
      bool kept = true;
      grid.forEachNear(wrapped, std::max(0.0, clearance + maximumRadius),
                       [&](std::size_t j, const double3& image, const int3&)
                       {
                         if ((wrapped - image).length() - radii[j] < clearance - 1.0e-9) kept = false;
                       });
      if (!kept) continue;

      FaceCorner left = find(hole.member);
      FaceCorner right = find(around->member);
      if (left != right) parent[left] = right;
    }
  };

  // Per face, how many of its edges meet each of its corners, kept alongside the faces because only here is it
  // known which of an edge's sites the face belongs to. An edge whose sites are images of one another can lie on
  // the same surface twice, in two different lifts.
  std::vector<std::map<FaceCorner, std::size_t>> cornerDegrees;

  for (const PrimitivePatch& patch : patches)
  {
    std::map<FaceCorner, FaceCorner> parent;
    auto find = [&parent](FaceCorner node)
    {
      while (parent[node] != node) node = parent[node] = parent[parent[node]];
      return node;
    };
    for (const PatchEdge& patchEdge : patch.edges)
    {
      if (diagram.edges[patchEdge.edgeIndex].isLoop) continue;
      for (const FaceCorner& corner : cornersOf(patchEdge)) parent.try_emplace(corner, corner);
    }
    for (const PatchEdge& patchEdge : patch.edges)
    {
      if (diagram.edges[patchEdge.edgeIndex].isLoop) continue;
      const std::array<FaceCorner, 2> corners = cornersOf(patchEdge);
      FaceCorner left = find(corners[0]);
      FaceCorner right = find(corners[1]);
      if (left != right) parent[left] = right;
    }
    joinLoopsOfOneRegion(patch, parent, find);

    std::map<FaceCorner, std::size_t> componentFace;
    for (const PatchEdge& patchEdge : patch.edges)
    {
      if (diagram.edges[patchEdge.edgeIndex].isLoop) continue;
      const std::array<FaceCorner, 2> corners = cornersOf(patchEdge);
      FaceCorner root = find(corners[0]);
      auto [iterator, inserted] = componentFace.try_emplace(root, diagram.faces.size());
      if (inserted)
      {
        diagram.faces.push_back(SKApolloniusFace{patch.owner, patch.other, patch.relativeImage, {}, false});
        cornerDegrees.emplace_back();
      }
      diagram.faces[iterator->second].edgeIndices.push_back(patchEdge.edgeIndex);
      for (const FaceCorner& corner : corners) ++cornerDegrees[iterator->second][corner];
    }

    // A region bounded by rings alone: the annulus between an outer ring and a hole in it, with no vertex on
    // either. Each of its rings has the surface beyond it in the diagram on one side, so none bounds a face of its
    // own, and with no face of vertices to be put on each was given one all the same: two faces for the one
    // region, and Euler's formula one over.
    std::optional<std::size_t> faceOfRingsAlone;
    std::size_t ringsOnThatFace = 0;

    for (const PatchEdge& patchEdge : patch.edges)
    {
      if (!diagram.edges[patchEdge.edgeIndex].isLoop) continue;

      const bool boundsOwnFace = ringBoundsOwnFace(patchEdge);
      if (componentFace.empty() && !boundsOwnFace)
      {
        if (!faceOfRingsAlone.has_value())
        {
          faceOfRingsAlone = diagram.faces.size();
          diagram.faces.push_back(SKApolloniusFace{patch.owner, patch.other, patch.relativeImage, {}, true});
          cornerDegrees.emplace_back();
        }
        diagram.faces[faceOfRingsAlone.value()].edgeIndices.push_back(patchEdge.edgeIndex);
        // Three rings are one region with two holes; with four they could as well be two annuli, which has not
        // been seen and is counted rather than guessed at.
        if (++ringsOnThatFace == 4) ++diagram.verification.ringsOfUncertainFace;
        continue;
      }

      if (!componentFace.empty() && !boundsOwnFace)
      {
        // A hole belongs to the region around it. Deciding which region that is only takes work when the
        // surface carries several, since then the hole is inside one of them and the others are elsewhere
        // on the same surface; that has not been seen, and rather than guess it is counted so that it
        // cannot pass unnoticed.
        if (componentFace.size() > 1) ++diagram.verification.ringsOfUncertainFace;
        diagram.faces[componentFace.begin()->second].edgeIndices.push_back(patchEdge.edgeIndex);
        continue;
      }

      diagram.faces.push_back(
          SKApolloniusFace{patch.owner, patch.other, patch.relativeImage, {patchEdge.edgeIndex}, true});
      cornerDegrees.emplace_back();
    }
  }

  // A patch closes when every vertex on its boundary is met by exactly two of its edges. A ring carries no
  // vertex, so it neither satisfies nor violates that condition, and a face bounded only by rings is closed
  // by construction.
  for (std::size_t f = 0; f < diagram.faces.size(); ++f)
  {
    SKApolloniusFace& face = diagram.faces[f];
    face.isClosed = !face.edgeIndices.empty();
    for (const auto& [corner, degree] : cornerDegrees[f])
      if (degree != 2) face.isClosed = false;
    if (!face.isClosed) ++diagram.verification.unclosedFaces;
  }

  diagram.cells.resize(siteCount);
  for (std::size_t i = 0; i < siteCount; ++i) diagram.cells[i] = SKApolloniusCell{i, {}, {}, true};
  for (std::size_t f = 0; f < diagram.faces.size(); ++f)
  {
    diagram.cells[diagram.faces[f].site1].faceIndices.push_back(f);
    diagram.cells[diagram.faces[f].site1].isEmpty = false;
  }
  for (std::size_t v = 0; v < diagram.vertices.size(); ++v)
    for (std::size_t site : diagram.vertices[v].siteIndices)
    {
      diagram.cells[site].vertexIndices.push_back(v);
      // a site with a vertex has a cell, also where every face of it was clipped away with its arcs
      diagram.cells[site].isEmpty = false;
    }
  for (SKApolloniusCell& cell : diagram.cells)
  {
    std::sort(cell.vertexIndices.begin(), cell.vertexIndices.end());
    cell.vertexIndices.erase(std::unique(cell.vertexIndices.begin(), cell.vertexIndices.end()),
                             cell.vertexIndices.end());
  }

  // Verification: a vertex carries one edge along each of its branches, four of them in the general
  // case and more where the configuration is degenerate.
  std::vector<std::size_t> valence(diagram.vertices.size(), 0);
  for (const SKApolloniusEdge& edge : diagram.edges)
  {
    if (edge.isLoop) continue;  // a closed trisector has no endpoints to contribute valence to
    ++valence[edge.from];
    ++valence[edge.to];
  }
  diagram.verification.vertexCount = diagram.vertices.size();
  for (std::size_t v = 0; v < diagram.vertices.size(); ++v)
  {
    const std::size_t branches = diagram.vertices[v].branches.size();
    if (valence[v] == branches) ++diagram.verification.verticesOfFullValence;
    if (valence[v] < branches) diagram.verification.branchesWithoutEdge += branches - valence[v];
  }

  // Vertices left sharing a position would be a cotangent set that the gathering above failed to bring
  // together, which would leave each copy pairing along triples the others also claim. The gathering is
  // meant to make this impossible, so any survivor is a defect and is reported as one.
  std::vector<double3> mergedPositions;
  mergedPositions.reserve(diagram.vertices.size());
  for (const SKApolloniusVertex& vertex : diagram.vertices) mergedPositions.push_back(vertex.position);
  std::vector<std::size_t> coincidentWith =
      coincidentGroups(unitCell, inverseCell, perpendicularWidths, mergedPositions, 1.0e-6);
  for (std::size_t v = 0; v < coincidentWith.size(); ++v)
    if (coincidentWith[v] != v) ++diagram.verification.coincidentVertices;

  return diagram;
}

// The earlier construction, which a structure that is not periodic still goes through.

namespace
{
constexpr double EPSILON = 1e-9;

using GeneratorID = std::pair<std::size_t, int3>;

struct GeneratorIDLess
{
  bool operator()(const GeneratorID &a, const GeneratorID &b) const
  {
    if (a.first != b.first) return a.first < b.first;
    if (a.second.x != b.second.x) return a.second.x < b.second.x;
    if (a.second.y != b.second.y) return a.second.y < b.second.y;
    return a.second.z < b.second.z;
  }
};

bool solve3x3(const double A[3][3], const double b[3], double x[3])
{
  double M[3][4];
  for (int r = 0; r < 3; ++r)
  {
    for (int c = 0; c < 3; ++c) M[r][c] = A[r][c];
    M[r][3] = b[r];
  }

  for (int col = 0; col < 3; ++col)
  {
    int pivot = col;
    double maxVal = std::abs(M[col][col]);
    for (int row = col + 1; row < 3; ++row)
    {
      if (std::abs(M[row][col]) > maxVal)
      {
        maxVal = std::abs(M[row][col]);
        pivot = row;
      }
    }
    if (maxVal < 1e-11) return false;
    if (pivot != col)
    {
      for (int c = col; c < 4; ++c) std::swap(M[col][c], M[pivot][c]);
    }
    for (int row = col + 1; row < 3; ++row)
    {
      double factor = M[row][col] / M[col][col];
      for (int c = col; c < 4; ++c)
      {
        M[row][c] -= factor * M[col][c];
      }
    }
  }

  for (int row = 2; row >= 0; --row)
  {
    double sum = M[row][3];
    for (int c = row + 1; c < 3; ++c)
    {
      sum -= M[row][c] * x[c];
    }
    x[row] = sum / M[row][row];
  }
  return true;
}

bool refineOnTripletBisector(double3 &pos,
                             double &clearance,
                             const std::array<double3, 3> &centers,
                             const std::array<double, 3> &radii)
{
  for (int iter = 0; iter < 15; ++iter)
  {
    double3 d0 = pos - centers[0];
    double3 d1 = pos - centers[1];
    double3 d2 = pos - centers[2];
    double l0 = d0.length();
    double l1 = d1.length();
    double l2 = d2.length();
    if (l0 < EPSILON || l1 < EPSILON || l2 < EPSILON) return false;

    double f1 = (l1 - radii[1]) - (l0 - radii[0]);
    double f2 = (l2 - radii[2]) - (l0 - radii[0]);
    if (std::abs(f1) < 1e-12 && std::abs(f2) < 1e-12)
    {
      clearance = l0 - radii[0];
      return true;
    }

    double3 g1 = (d1 / l1) - (d0 / l0);
    double3 g2 = (d2 / l2) - (d0 / l0);

    double g11 = double3::dot(g1, g1);
    double g12 = double3::dot(g1, g2);
    double g22 = double3::dot(g2, g2);
    double det = g11 * g22 - g12 * g12;
    if (std::abs(det) < 1e-18) break;

    double alpha = (g22 * f1 - g12 * f2) / det;
    double beta = (-g12 * f1 + g11 * f2) / det;
    pos = pos - (alpha * g1 + beta * g2);
  }
  clearance = (pos - centers[0]).length() - radii[0];
  return true;
}

SKApolloniusDiagram::EdgeCurvatureType classifyTripletEdge(const std::array<double3, 3> &centers,
                                                           const std::array<double, 3> &radii)
{
  bool r01 = std::abs(radii[0] - radii[1]) < 1e-6;
  bool r12 = std::abs(radii[1] - radii[2]) < 1e-6;
  if (r01 && r12)
  {
    return SKApolloniusDiagram::EdgeCurvatureType::StraightLine;
  }

  double3 v1 = centers[1] - centers[0];
  double3 v2 = centers[2] - centers[0];
  double3 planeNormal = double3::cross(v1, v2);
  double normalLen = planeNormal.length();
  if (normalLen < 1e-9)
  {
    return SKApolloniusDiagram::EdgeCurvatureType::Hyperbola;
  }

  if ((r01 && !r12) || (r12 && !r01) || (std::abs(radii[0] - radii[2]) < 1e-6 && !r01))
  {
    return SKApolloniusDiagram::EdgeCurvatureType::Hyperbola;
  }

  return SKApolloniusDiagram::EdgeCurvatureType::Hyperbola;
}

bool solvePointOnBisectorWithPlane(const std::array<double3, 3> &centers,
                                   const std::array<double, 3> &radii,
                                   const double3 &planeNormal,
                                   double planeD,
                                   double3 &pos,
                                   double &clearance)
{
  for (int iter = 0; iter < 25; ++iter)
  {
    double3 d0 = pos - centers[0];
    double3 d1 = pos - centers[1];
    double3 d2 = pos - centers[2];
    double l0 = d0.length();
    double l1 = d1.length();
    double l2 = d2.length();
    if (l0 < EPSILON || l1 < EPSILON || l2 < EPSILON) return false;

    double f[3] = {
        (l1 - radii[1]) - (l0 - radii[0]),
        (l2 - radii[2]) - (l0 - radii[0]),
        double3::dot(planeNormal, pos) - planeD
    };

    if (std::abs(f[0]) < 1e-11 && std::abs(f[1]) < 1e-11 && std::abs(f[2]) < 1e-11)
    {
      clearance = l0 - radii[0];
      return true;
    }

    double3 g0 = (d1 / l1) - (d0 / l0);
    double3 g1 = (d2 / l2) - (d0 / l0);
    double J[3][3] = {
        {g0.x, g0.y, g0.z},
        {g1.x, g1.y, g1.z},
        {planeNormal.x, planeNormal.y, planeNormal.z}
    };
    double rhs[3] = {-f[0], -f[1], -f[2]};
    double step[3] = {0.0, 0.0, 0.0};
    if (!solve3x3(J, rhs, step))
    {
      return refineOnTripletBisector(pos, clearance, centers, radii);
    }
    pos += double3(step[0], step[1], step[2]);
  }
  clearance = (pos - centers[0]).length() - radii[0];
  double err1 = std::abs(((pos - centers[1]).length() - radii[1]) - clearance);
  double err2 = std::abs(((pos - centers[2]).length() - radii[2]) - clearance);
  return (err1 < 1e-5 && err2 < 1e-5);
}

struct TripletConicParam
{
  bool valid{false};
  int refIdx{0};
  double3 cRef;
  double rRef{0.0};
  double3 p0;
  double3 vDir;
  double a{0.0};
  double b{0.0};
  double c{0.0};
};

TripletConicParam buildTripletConicParam(const std::array<double3, 3> &centers,
                                         const std::array<double, 3> &radii)
{
  TripletConicParam param;
  int ref = 0;
  if (radii[1] < radii[ref]) ref = 1;
  if (radii[2] < radii[ref]) ref = 2;

  int i1 = (ref + 1) % 3;
  int i2 = (ref + 2) % 3;

  param.refIdx = ref;
  param.cRef = centers[static_cast<std::size_t>(ref)];
  param.rRef = radii[static_cast<std::size_t>(ref)];

  double3 d1 = centers[static_cast<std::size_t>(i1)] - param.cRef;
  double3 d2 = centers[static_cast<std::size_t>(i2)] - param.cRef;
  double dr1 = radii[static_cast<std::size_t>(i1)] - param.rRef;
  double dr2 = radii[static_cast<std::size_t>(i2)] - param.rRef;

  double3 n = double3::cross(d1, d2);
  double nSq = double3::dot(n, n);
  if (nSq < 1e-14)
  {
    return param;
  }

  double rhs0_1 = 0.5 * (double3::dot(d1, d1) - dr1 * dr1);
  double rhs0_2 = 0.5 * (double3::dot(d2, d2) - dr2 * dr2);

  double d1Sq = double3::dot(d1, d1);
  double d2Sq = double3::dot(d2, d2);
  double d12 = double3::dot(d1, d2);

  double alpha0 = (rhs0_1 * d2Sq - rhs0_2 * d12) / nSq;
  double beta0 = (rhs0_2 * d1Sq - rhs0_1 * d12) / nSq;
  param.p0 = alpha0 * d1 + beta0 * d2;

  double alphaV = (-dr1 * d2Sq + dr2 * d12) / nSq;
  double betaV = (-dr2 * d1Sq + dr1 * d12) / nSq;
  param.vDir = alphaV * d1 + betaV * d2;

  param.a = double3::dot(param.vDir, param.vDir) - 1.0;
  param.b = double3::dot(param.p0, param.vDir);
  param.c = double3::dot(param.p0, param.p0);
  param.valid = true;
  return param;
}

bool evaluateTripletConicAtS(const TripletConicParam &param,
                             const std::array<double3, 3> &centers,
                             const std::array<double, 3> &radii,
                             double s,
                             const double3 &hintPos,
                             double3 &outPos,
                             double &outClearance)
{
  if (!param.valid || s < 0.0) return false;
  double3 nUnit = double3::normalize(double3::cross(
      centers[static_cast<std::size_t>((param.refIdx + 1) % 3)] - param.cRef,
      centers[static_cast<std::size_t>((param.refIdx + 2) % 3)] - param.cRef));

  double hSq = s * s - (param.a * s * s + 2.0 * param.b * s + param.c);
  if (hSq < -1e-7) return false;
  double h = std::sqrt(std::max(0.0, hSq));

  double3 base = param.cRef + param.p0 + s * param.vDir;
  double3 candPlus = base + h * nUnit;
  double3 candMinus = base - h * nUnit;

  double distPlusSq = double3::dot(candPlus - hintPos, candPlus - hintPos);
  double distMinusSq = double3::dot(candMinus - hintPos, candMinus - hintPos);
  outPos = (distPlusSq <= distMinusSq) ? candPlus : candMinus;
  outClearance = s - param.rRef;

  refineOnTripletBisector(outPos, outClearance, centers, radii);
  return true;
}

} // namespace

std::vector<std::pair<double3, double>> SKApolloniusDiagram::solveApolloniusQuadruplet(
    const std::array<double3, 4> &centers,
    const std::array<double, 4> &radii)
{
  std::vector<std::pair<double3, double>> solutions;

  int ref = 0;
  for (int i = 1; i < 4; ++i)
  {
    if (radii[static_cast<std::size_t>(i)] < radii[static_cast<std::size_t>(ref)])
    {
      ref = i;
    }
  }

  const double3 &c0 = centers[static_cast<std::size_t>(ref)];
  double r0 = radii[static_cast<std::size_t>(ref)];

  double M[3][3];
  double rhsConst[3];
  double rhsR[3];

  int row = 0;
  for (int i = 0; i < 4; ++i)
  {
    if (i == ref) continue;
    double3 dc = centers[static_cast<std::size_t>(i)] - c0;
    double dr = radii[static_cast<std::size_t>(i)] - r0;

    M[row][0] = dc.x;
    M[row][1] = dc.y;
    M[row][2] = dc.z;

    rhsConst[row] = 0.5 * (double3::dot(dc, dc) - dr * dr);
    rhsR[row] = -dr;
    ++row;
  }

  double p0Arr[3] = {0.0, 0.0, 0.0};
  double vArr[3] = {0.0, 0.0, 0.0};
  if (!solve3x3(M, rhsConst, p0Arr) || !solve3x3(M, rhsR, vArr))
  {
    return solutions;
  }

  double3 p0(p0Arr[0], p0Arr[1], p0Arr[2]);
  double3 v(vArr[0], vArr[1], vArr[2]);

  double a = double3::dot(v, v) - 1.0;
  double b = double3::dot(p0, v);
  double c = double3::dot(p0, p0);

  std::vector<double> candidateS;
  if (std::abs(a) < 1e-11)
  {
    if (std::abs(b) > 1e-11)
    {
      candidateS.push_back(-c / (2.0 * b));
    }
  }
  else
  {
    double disc = b * b - a * c;
    if (disc >= -1e-9)
    {
      double sqrtDisc = std::sqrt(std::max(0.0, disc));
      candidateS.push_back((-b - sqrtDisc) / a);
      if (sqrtDisc > 1e-9)
      {
        candidateS.push_back((-b + sqrtDisc) / a);
      }
    }
  }

  for (double s : candidateS)
  {
    if (s < -1e-7) continue;
    double rTangent = s - r0;
    double3 center = c0 + p0 + s * v;

    bool valid = true;
    for (std::size_t i = 0; i < 4; ++i)
    {
      double dist = (center - centers[i]).length();
      double expected = rTangent + radii[i];
      if ( expected < -1e-6 || std::abs(dist - expected) > 1e-4)
      {
        valid = false;
        break;
      }
    }

    if (valid)
    {
      for (int iter = 0; iter < 8; ++iter)
      {
        double3 d0 = center - centers[0];
        double l0 = d0.length();
        if (l0 < EPSILON) break;
        double J[3][3];
        double f[3];
        bool ok = true;
        for (int k = 1; k <= 3; ++k)
        {
          double3 dk = center - centers[static_cast<std::size_t>(k)];
          double lk = dk.length();
          if (lk < EPSILON) { ok = false; break; }
          f[k - 1] = -((lk - radii[static_cast<std::size_t>(k)]) - (l0 - radii[0]));
          double3 gk = (dk / lk) - (d0 / l0);
          J[k - 1][0] = gk.x;
          J[k - 1][1] = gk.y;
          J[k - 1][2] = gk.z;
        }
        if (!ok) break;
        double step[3] = {0.0, 0.0, 0.0};
        if (!solve3x3(J, f, step)) break;
        center += double3(step[0], step[1], step[2]);
      }
      rTangent = (center - centers[0]).length() - radii[0];

      bool duplicate = false;
      for (const auto &existing : solutions)
      {
        if ((existing.first - center).length_squared() < 1e-10)
        {
          duplicate = true;
          break;
        }
      }
      if (!duplicate)
      {
        solutions.emplace_back(center, rTangent);
      }
    }
  }

  return solutions;
}
namespace
{
struct CurvedSurfaceFrame
{
  double3 cA;
  double rA;
  double3 cB;
  double rB;
  double3 axis;
  double3 u;
  double3 v;
  double d;
  double dr; // rA - rB
  bool isPlanar;
};

CurvedSurfaceFrame makeCurvedSurfaceFrame(const double3 &cA, double rA, const double3 &cB, double rB)
{
  CurvedSurfaceFrame f;
  f.cA = cA;
  f.rA = rA;
  f.cB = cB;
  f.rB = rB;
  double3 diff = cB - cA;
  f.d = diff.length();
  f.axis = (f.d > EPSILON) ? (diff / f.d) : double3(1.0, 0.0, 0.0);
  double3 ref = (std::abs(f.axis.x) < 0.9) ? double3(1.0, 0.0, 0.0) : double3(0.0, 1.0, 0.0);
  f.u = double3::normalize(double3::cross(f.axis, ref));
  f.v = double3::cross(f.axis, f.u);
  f.dr = rA - rB;
  f.isPlanar = (std::abs(f.dr) < 1e-7 || f.d <= std::abs(f.dr) + 1e-6);
  return f;
}

std::pair<double, double> projectToBisectorUV(const CurvedSurfaceFrame &f, const double3 &pos)
{
  double3 rel = pos - f.cA;
  return {double3::dot(rel, f.u), double3::dot(rel, f.v)};
}

double3 liftFromBisectorUV(const CurvedSurfaceFrame &f, double uCoord, double vCoord)
{
  double rhoSq = uCoord * uCoord + vCoord * vCoord;
  double zCoord = 0.5 * f.d;

  if (!f.isPlanar && f.d > std::abs(f.dr) + 1e-6)
  {
    double a = f.dr * 0.5; // half of (rA - rB)
    double c = f.d * 0.5;
    double bSq = c * c - a * a;
    if (bSq > 1e-10)
    {
      double offset = std::abs(a) * std::sqrt(1.0 + rhoSq / bSq);
      zCoord = (f.dr > 0.0) ? (c + offset) : (c - offset);
    }
  }

  return f.cA + zCoord * f.axis + uCoord * f.u + vCoord * f.v;
}

double3 bisectorNormalAt(const CurvedSurfaceFrame &f, const double3 &pos)
{
  double3 dA = pos - f.cA;
  double3 dB = pos - f.cB;
  double lA = dA.length();
  double lB = dB.length();
  if (lA < EPSILON || lB < EPSILON) return f.axis;
  double3 g = (dB / lB) - (dA / lA);
  double gLen = g.length();
  return (gLen > EPSILON) ? (-g / gLen) : f.axis;
}

void triangulateCurvedFace(SKApolloniusDiagram::ApolloniusFace &face,
                           const std::vector<double3> &loopPoints,
                           const double3 &cA, double rA,
                           const double3 &cB, double rB,
                           std::size_t gridSteps)
{
  face.triangles.clear();
  face.triangleNormals.clear();
  if (loopPoints.size() < 3) return;

  CurvedSurfaceFrame frame = makeCurvedSurfaceFrame(cA, rA, cB, rB);

  std::size_t n = loopPoints.size();
  std::vector<std::pair<double, double>> uvLoop(n);
  double centerU = 0.0, centerV = 0.0;
  for (std::size_t i = 0; i < n; ++i)
  {
    uvLoop[i] = projectToBisectorUV(frame, loopPoints[i]);
    centerU += uvLoop[i].first;
    centerV += uvLoop[i].second;
  }
  centerU /= static_cast<double>(n);
  centerV /= static_cast<double>(n);

  std::size_t rings = frame.isPlanar ? 1 : std::max<std::size_t>(2, gridSteps / 4);

  auto getPoint = [&](std::size_t r, std::size_t idx) -> double3
  {
    if (r == 0)
    {
      return liftFromBisectorUV(frame, centerU, centerV);
    }
    if (r == rings)
    {
      return loopPoints[idx % n];
    }
    double frac = static_cast<double>(r) / static_cast<double>(rings);
    double u = centerU + frac * (uvLoop[idx % n].first - centerU);
    double v = centerV + frac * (uvLoop[idx % n].second - centerV);
    return liftFromBisectorUV(frame, u, v);
  };

  auto emitTriangle = [&](const double3 &p0, const double3 &p1, const double3 &p2)
  {
    if ((p1 - p0).length_squared() < 1e-14 ||
        (p2 - p1).length_squared() < 1e-14 ||
        (p0 - p2).length_squared() < 1e-14)
    {
      return;
    }
    face.triangles.push_back(p0);
    face.triangles.push_back(p1);
    face.triangles.push_back(p2);
    face.triangleNormals.push_back(bisectorNormalAt(frame, p0));
    face.triangleNormals.push_back(bisectorNormalAt(frame, p1));
    face.triangleNormals.push_back(bisectorNormalAt(frame, p2));
  };

  for (std::size_t i = 0; i < n; ++i)
  {
    std::size_t next = (i + 1) % n;
    emitTriangle(getPoint(0, 0), getPoint(1, i), getPoint(1, next));

    for (std::size_t r = 1; r < rings; ++r)
    {
      double3 p00 = getPoint(r, i);
      double3 p01 = getPoint(r, next);
      double3 p10 = getPoint(r + 1, i);
      double3 p11 = getPoint(r + 1, next);
      emitTriangle(p00, p10, p11);
      emitTriangle(p00, p11, p01);
    }
  }
}

struct ImageData
{
  std::size_t atomIndex;
  int3 shift;
  double3 position;
  double radius;
};

struct CandidateVertex
{
  double3 position;
  double clearance;
  std::set<GeneratorID, GeneratorIDLess> touchers;
};

struct TripletKey
{
  GeneratorID g0;
  GeneratorID g1;
  GeneratorID g2;

  bool operator<(const TripletKey &other) const
  {
    GeneratorIDLess cmp;
    if (cmp(g0, other.g0)) return true;
    if (cmp(other.g0, g0)) return false;
    if (cmp(g1, other.g1)) return true;
    if (cmp(other.g1, g1)) return false;
    return cmp(g2, other.g2);
  }
};

struct UnwrappedSegment
{
  std::size_t edgeIndex;
  double3 startPos;
  double3 endPos;
  int3 shiftStart;
  int3 shiftEnd;
};

std::vector<double3> stitchFaceBoundaryLoop(const std::vector<UnwrappedSegment> &segments,
                                            const std::vector<SKApolloniusDiagram::ApolloniusEdge> &edges,
                                            const double3x3 &latticeVectors)
{
  if (segments.empty()) return {};

  std::vector<bool> used(segments.size(), false);
  std::vector<double3> loop;

  used[0] = true;
  const auto &firstSeg = segments[0];
  const auto &firstEdge = edges[firstSeg.edgeIndex];
  double3 firstShiftVec = latticeVectors * double3(firstSeg.shiftStart.x, firstSeg.shiftStart.y, firstSeg.shiftStart.z);
  for (std::size_t k = 0; k < firstEdge.polylinePoints.size(); ++k)
  {
    loop.push_back(firstEdge.polylinePoints[k] + firstShiftVec);
  }
  double3 currentEnd = firstSeg.endPos;

  for (std::size_t step = 1; step < segments.size(); ++step)
  {
    std::size_t bestIdx = std::numeric_limits<std::size_t>::max();
    bool reverseBest = false;
    double bestDistSq = 1e-2;

    for (std::size_t i = 0; i < segments.size(); ++i)
    {
      if (used[i]) continue;
      double dStart = (segments[i].startPos - currentEnd).length_squared();
      double dEnd = (segments[i].endPos - currentEnd).length_squared();
      if (dStart < bestDistSq)
      {
        bestDistSq = dStart;
        bestIdx = i;
        reverseBest = false;
      }
      if (dEnd < bestDistSq)
      {
        bestDistSq = dEnd;
        bestIdx = i;
        reverseBest = true;
      }
    }

    if (bestIdx == std::numeric_limits<std::size_t>::max())
    {
      break;
    }

    used[bestIdx] = true;
    const auto &seg = segments[bestIdx];
    const auto &edge = edges[seg.edgeIndex];
    double3 shiftVec = latticeVectors * double3(seg.shiftStart.x, seg.shiftStart.y, seg.shiftStart.z);

    if (!reverseBest)
    {
      for (std::size_t k = 1; k < edge.polylinePoints.size(); ++k)
      {
        loop.push_back(edge.polylinePoints[k] + shiftVec);
      }
      currentEnd = seg.endPos;
    }
    else
    {
      for (std::size_t k = edge.polylinePoints.size() - 1; k > 0; --k)
      {
        loop.push_back(edge.polylinePoints[k - 1] + shiftVec);
      }
      currentEnd = seg.startPos;
    }
  }

  if (loop.size() > 2 && (loop.front() - loop.back()).length_squared() < 1e-6)
  {
    loop.pop_back();
  }

  return loop;
}

double3 minImageVector(const double3 &cartDelta,
                       const double3x3 &latticeVectors,
                       const double3x3 &invLattice,
                       bool isPeriodic)
{
  if (!isPeriodic) return cartDelta;
  double3 df = invLattice * cartDelta;
  df.x -= std::rint(df.x);
  df.y -= std::rint(df.y);
  df.z -= std::rint(df.z);
  return latticeVectors * df;
}

struct ExactApolloniusSubface
{
  std::size_t neighborAtomIndex{0};
  int3 periodicShift{0, 0, 0};
  std::vector<double3> boundaryVertices;
  std::vector<GeneratorID> boundaryThirdGenerators;
  std::vector<std::vector<double3>> edgePolylines;
  std::vector<double3> triangles;
  std::vector<double3> triangleNormals;
  double area{0.0};
};

struct ExactApolloniusCellResult
{
  std::size_t atomIndex{0};
  std::vector<ExactApolloniusSubface> subfaces;
  std::vector<double3> uniqueVertices;
  double volume{0.0};
  double surfaceArea{0.0};
};

std::pair<double3, double> rayHyperboloidIntersection(const double3 &p_i, double r_i,
                                                      const double3 &p_j, double r_j,
                                                      const double3 &uDir,
                                                      double maxBound)
{
  double3 d = p_j - p_i;
  double dr = r_i - r_j;
  double rhs0 = 0.5 * (double3::dot(d, d) - dr * dr);
  if (rhs0 <= 1e-12)
  {
    return {p_i, 0.0};
  }

  double du = double3::dot(d, uDir);
  double A = du * du - dr * dr;
  double B = -2.0 * du * rhs0;
  double C = rhs0 * rhs0;

  double bestT = maxBound;
  if (std::abs(A) < 1e-12)
  {
    if (std::abs(B) > 1e-12)
    {
      double t = -C / B;
      if (t > 0.0 && du * t - rhs0 >= -1e-9 * rhs0)
      {
        bestT = std::min(bestT, t);
      }
    }
  }
  else
  {
    double disc = B * B - 4.0 * A * C;
    if (disc >= 0.0)
    {
      double sqrtDisc = std::sqrt(disc);
      double t1 = (-B - sqrtDisc) / (2.0 * A);
      double t2 = (-B + sqrtDisc) / (2.0 * A);
      for (double t : {t1, t2})
      {
        if (t > 1e-12 && du * t - rhs0 >= -1e-7 * std::max(1.0, rhs0))
        {
          if (t < bestT)
          {
            bestT = t;
          }
        }
      }
    }
  }

  return {p_i + bestT * uDir, bestT};
}

struct NeighborCand
{
  std::size_t atomIdx;
  int3 shift;
  double3 pos;
  double radius;
  double surfDist;
};

struct ActiveSheet
{
  std::size_t atomIdx;
  int3 shift;
  double3 pos;
  double radius;
};

struct TripletArcSegment
{
  std::size_t sA;
  std::size_t sB;
  double sMin;
  double sMax;
  int branchSign; // +1 or -1 for normal side
  double3 pStart;
  double3 pEnd;
  bool isClosedLoop;
  TripletConicParam conic;
  std::array<double3, 3> centers;
  std::array<double, 3> radii;
  double3 nUnit;
};

bool evalTripletBranch(const TripletConicParam &param,
                       const double3 &nUnit,
                       int branchSign,
                       double s,
                       double3 &outPos)
{
  if (!param.valid || s < 0.0) return false;
  double hSq = s * s - (param.a * s * s + 2.0 * param.b * s + param.c);
  if (hSq < -1e-8) return false;
  double h = std::sqrt(std::max(0.0, hSq));
  outPos = param.cRef + param.p0 + s * param.vDir + (static_cast<double>(branchSign) * h) * nUnit;
  return true;
}

bool computeValidSInterval(const TripletConicParam &param, double maxS, double &sLo, double &sHi)
{
  if (!param.valid) return false;
  double A = 1.0 - param.a;
  double B = -2.0 * param.b;
  double C = -param.c;

  sLo = 0.0;
  sHi = maxS;

  if (std::abs(A) < 1e-12)
  {
    if (std::abs(B) < 1e-12)
    {
      return (C >= -1e-9);
    }
    double root = -C / B;
    if (B > 0.0)
    {
      sLo = std::max(sLo, root);
    }
    else
    {
      sHi = std::min(sHi, root);
    }
  }
  else
  {
    double disc = B * B - 4.0 * A * C;
    if (disc < -1e-9)
    {
      return (A > 0.0);
    }
    double sqrtDisc = std::sqrt(std::max(0.0, disc));
    double r1 = (-B - sqrtDisc) / (2.0 * A);
    double r2 = (-B + sqrtDisc) / (2.0 * A);
    if (r1 > r2) std::swap(r1, r2);

    if (A < 0.0)
    {
      sLo = std::max(sLo, r1);
      sHi = std::min(sHi, r2);
    }
    else
    {
      if (r2 >= 0.0)
      {
        sLo = std::max(sLo, r2);
      }
    }
  }

  return (sHi >= sLo - 1e-9);
}

void buildExactCellFromRayCast(std::size_t atomIndex,
                               const double3 &p_i,
                               double r_i,
                               const std::vector<NeighborCand> &candidates,
                               double maxBound,
                               ExactApolloniusCellResult &result)
{
  (void)atomIndex;
  const std::size_t numFibonacciRays = 600;
  const double goldenRatio = (1.0 + std::sqrt(5.0)) / 2.0;

  std::set<GeneratorID, GeneratorIDLess> activeSet;
  for (std::size_t k = 0; k < numFibonacciRays; ++k)
  {
    double z = 1.0 - (2.0 * static_cast<double>(k) + 1.0) / static_cast<double>(numFibonacciRays);
    double r = std::sqrt(std::max(0.0, 1.0 - z * z));
    double phi = 2.0 * M_PI * static_cast<double>(k) / goldenRatio;
    double3 uDir(r * std::cos(phi), r * std::sin(phi), z);

    double bestT = maxBound;
    std::size_t bestCand = std::numeric_limits<std::size_t>::max();
    for (std::size_t c = 0; c < candidates.size(); ++c)
    {
      auto [pt, t] = rayHyperboloidIntersection(p_i, r_i, candidates[c].pos, candidates[c].radius, uDir, bestT);
      if (t < bestT - 1e-9)
      {
        bestT = t;
        bestCand = c;
      }
    }
    if (bestCand != std::numeric_limits<std::size_t>::max())
    {
      activeSet.insert({candidates[bestCand].atomIdx, candidates[bestCand].shift});
    }
  }

  for (std::size_t c = 0; c < std::min(candidates.size(), std::size_t{28}); ++c)
  {
    activeSet.insert({candidates[c].atomIdx, candidates[c].shift});
  }

  std::vector<ActiveSheet> sheets;
  for (const auto &cand : candidates)
  {
    if (activeSet.find({cand.atomIdx, cand.shift}) != activeSet.end())
    {
      sheets.push_back(ActiveSheet{cand.atomIdx, cand.shift, cand.pos, cand.radius});
    }
  }

  const std::size_t nTheta = 28;
  const std::size_t nPhi = 56;
  const std::size_t totalVerts = (nTheta + 1) * nPhi;

  std::vector<double3> spherePos(totalVerts);
  std::vector<std::size_t> winnerSheet(totalVerts, 0);

  auto evalBisectorRay = [&](const ActiveSheet &sh, const double3 &uDir) -> double
  {
    auto [pt, t] = rayHyperboloidIntersection(p_i, r_i, sh.pos, sh.radius, uDir, maxBound);
    return t;
  };

  for (std::size_t it = 0; it <= nTheta; ++it)
  {
    double theta = M_PI * static_cast<double>(it) / static_cast<double>(nTheta);
    double sinT = std::sin(theta);
    double cosT = std::cos(theta);
    for (std::size_t ip = 0; ip < nPhi; ++ip)
    {
      double phi = 2.0 * M_PI * static_cast<double>(ip) / static_cast<double>(nPhi);
      double3 uDir(sinT * std::cos(phi), sinT * std::sin(phi), cosT);

      double bestT = maxBound;
      std::size_t bestS = 0;
      for (std::size_t s = 0; s < sheets.size(); ++s)
      {
        double t = evalBisectorRay(sheets[s], uDir);
        if (t < bestT)
        {
          bestT = t;
          bestS = s;
        }
      }
      std::size_t idx = it * nPhi + ip;
      spherePos[idx] = p_i + bestT * uDir;
      winnerSheet[idx] = bestS;
    }
  }

  auto refineEdgePoint = [&](const double3 &u0, const double3 &u1, std::size_t s0, std::size_t s1) -> double3
  {
    double lo = 0.0, hi = 1.0;
    for (int iter = 0; iter < 18; ++iter)
    {
      double mid = 0.5 * (lo + hi);
      double3 uMid = double3::normalize((1.0 - mid) * u0 + mid * u1);
      double t0 = evalBisectorRay(sheets[s0], uMid);
      double t1 = evalBisectorRay(sheets[s1], uMid);
      if (t0 <= t1) lo = mid;
      else hi = mid;
    }
    double mid = 0.5 * (lo + hi);
    double3 uMid = double3::normalize((1.0 - mid) * u0 + mid * u1);
    double t = std::min(evalBisectorRay(sheets[s0], uMid), evalBisectorRay(sheets[s1], uMid));
    double3 pos = p_i + t * uMid;
    double cl = t - r_i;
    refineOnTripletBisector(pos, cl,
                            {p_i, sheets[s0].pos, sheets[s1].pos},
                            {r_i, sheets[s0].radius, sheets[s1].radius});
    return pos;
  };

  auto refineCornerPoint = [&](const double3 &u0, const double3 &u1, const double3 &u2,
                               std::size_t s0, std::size_t s1, std::size_t s2) -> double3
  {
    std::array<double3, 4> c4 = {p_i, sheets[s0].pos, sheets[s1].pos, sheets[s2].pos};
    std::array<double, 4> r4 = {r_i, sheets[s0].radius, sheets[s1].radius, sheets[s2].radius};
    double3 approxU = double3::normalize(u0 + u1 + u2);
    double approxT = std::min({evalBisectorRay(sheets[s0], approxU),
                               evalBisectorRay(sheets[s1], approxU),
                               evalBisectorRay(sheets[s2], approxU)});
    double3 approxPos = p_i + approxT * approxU;

    auto sols = SKApolloniusDiagram::solveApolloniusQuadruplet(c4, r4);
    double bestDistSq = std::numeric_limits<double>::max();
    double3 bestPos = approxPos;
    for (const auto &[solPos, solR] : sols)
    {
      double dSq = (solPos - approxPos).length_squared();
      if (dSq < bestDistSq)
      {
        bestDistSq = dSq;
        bestPos = solPos;
      }
    }
    return bestPos;
  };

  std::map<std::size_t, ExactApolloniusSubface> subfaceMap;

  auto addSubfaceTri = [&](std::size_t sIdx, const double3 &a, const double3 &b, const double3 &c)
  {
    if ((b - a).length_squared() < 1e-14 || (c - b).length_squared() < 1e-14 || (a - c).length_squared() < 1e-14)
    {
      return;
    }
    auto &sf = subfaceMap[sIdx];
    sf.neighborAtomIndex = sheets[sIdx].atomIdx;
    sf.periodicShift = sheets[sIdx].shift;

    CurvedSurfaceFrame frame = makeCurvedSurfaceFrame(p_i, r_i, sheets[sIdx].pos, sheets[sIdx].radius);
    sf.triangles.push_back(a);
    sf.triangles.push_back(b);
    sf.triangles.push_back(c);
    sf.triangleNormals.push_back(bisectorNormalAt(frame, a));
    sf.triangleNormals.push_back(bisectorNormalAt(frame, b));
    sf.triangleNormals.push_back(bisectorNormalAt(frame, c));
  };

  auto processSphericalTri = [&](std::size_t i0, std::size_t i1, std::size_t i2)
  {
    std::size_t s0 = winnerSheet[i0];
    std::size_t s1 = winnerSheet[i1];
    std::size_t s2 = winnerSheet[i2];
    const double3 &p0 = spherePos[i0];
    const double3 &p1 = spherePos[i1];
    const double3 &p2 = spherePos[i2];

    if (s0 == s1 && s1 == s2)
    {
      addSubfaceTri(s0, p0, p1, p2);
      return;
    }

    double3 u0 = double3::normalize(p0 - p_i);
    double3 u1 = double3::normalize(p1 - p_i);
    double3 u2 = double3::normalize(p2 - p_i);

    if (s0 != s1 && s1 != s2 && s0 != s2)
    {
      double3 e01 = refineEdgePoint(u0, u1, s0, s1);
      double3 e12 = refineEdgePoint(u1, u2, s1, s2);
      double3 e20 = refineEdgePoint(u2, u0, s2, s0);
      double3 center = refineCornerPoint(u0, u1, u2, s0, s1, s2);

      addSubfaceTri(s0, p0, e01, center);
      addSubfaceTri(s0, p0, center, e20);
      addSubfaceTri(s1, p1, e12, center);
      addSubfaceTri(s1, p1, center, e01);
      addSubfaceTri(s2, p2, e20, center);
      addSubfaceTri(s2, p2, center, e12);

      subfaceMap[s0].edgePolylines.push_back({e01, center, e20});
      subfaceMap[s1].edgePolylines.push_back({e12, center, e01});
      subfaceMap[s2].edgePolylines.push_back({e20, center, e12});
      result.uniqueVertices.push_back(center);
    }
    else
    {
      std::size_t idxSolo = i0, idxA = i1, idxB = i2;
      if (s0 == s1) { idxSolo = i2; idxA = i0; idxB = i1; }
      else if (s0 == s2) { idxSolo = i1; idxA = i2; idxB = i0; }

      std::size_t sSolo = winnerSheet[idxSolo];
      std::size_t sPair = winnerSheet[idxA];
      double3 pSolo = spherePos[idxSolo];
      double3 pA = spherePos[idxA];
      double3 pB = spherePos[idxB];
      double3 uSolo = double3::normalize(pSolo - p_i);
      double3 uA = double3::normalize(pA - p_i);
      double3 uB = double3::normalize(pB - p_i);

      double3 eA = refineEdgePoint(uSolo, uA, sSolo, sPair);
      double3 eB = refineEdgePoint(uSolo, uB, sSolo, sPair);

      addSubfaceTri(sSolo, pSolo, eA, eB);
      addSubfaceTri(sPair, eA, pA, pB);
      addSubfaceTri(sPair, eA, pB, eB);

      subfaceMap[sSolo].edgePolylines.push_back({eA, eB});
      subfaceMap[sPair].edgePolylines.push_back({eB, eA});
    }
  };

  for (std::size_t it = 0; it < nTheta; ++it)
  {
    for (std::size_t ip = 0; ip < nPhi; ++ip)
    {
      std::size_t nextIp = (ip + 1) % nPhi;
      std::size_t v00 = it * nPhi + ip;
      std::size_t v01 = it * nPhi + nextIp;
      std::size_t v10 = (it + 1) * nPhi + ip;
      std::size_t v11 = (it + 1) * nPhi + nextIp;

      if (it > 0) processSphericalTri(v00, v10, v11);
      if (it + 1 < nTheta) processSphericalTri(v00, v11, v01);
    }
  }

  double totalVolume = 0.0;
  double totalArea = 0.0;
  for (auto &[sIdx, sf] : subfaceMap)
  {
    double sfArea = 0.0;
    for (std::size_t t = 0; t + 2 < sf.triangles.size(); t += 3)
    {
      const double3 &v0 = sf.triangles[t];
      const double3 &v1 = sf.triangles[t + 1];
      const double3 &v2 = sf.triangles[t + 2];
      double3 crossVec = double3::cross(v1 - v0, v2 - v0);
      sfArea += 0.5 * crossVec.length();
      totalVolume += std::abs(double3::dot(v0 - p_i, crossVec)) / 6.0;
    }
    sf.area = sfArea;
    totalArea += sfArea;
    result.subfaces.push_back(std::move(sf));
  }
  result.volume = totalVolume;
  result.surfaceArea = totalArea;
}
ExactApolloniusCellResult computeExactApolloniusCell(std::size_t atomIndex,
                                                     const std::vector<std::pair<double3, double>> &atoms,
                                                     const double3x3 &latticeVectors,
                                                     bool isPeriodic,
                                                     std::size_t polylineResolution)
{
  ExactApolloniusCellResult result;
  result.atomIndex = atomIndex;
  if (atomIndex >= atoms.size()) return result;

  const double3 &p_i = atoms[atomIndex].first;
  double r_i = atoms[atomIndex].second;

  double maxBound = 15.0;
  if (isPeriodic)
  {
    maxBound = std::max({latticeVectors[0].length(), latticeVectors[1].length(), latticeVectors[2].length()}) * 2.5;
  }
  else
  {
    for (const auto &a : atoms)
    {
      maxBound = std::max(maxBound, (a.first - p_i).length() + 15.0);
    }
  }

  std::vector<NeighborCand> candidates;
  int maxShell = isPeriodic ? 2 : 0;
  for (int nx = -maxShell; nx <= maxShell; ++nx)
  {
    for (int ny = -maxShell; ny <= maxShell; ++ny)
    {
      for (int nz = -maxShell; nz <= maxShell; ++nz)
      {
        int3 shift(nx, ny, nz);
        double3 shiftVec = latticeVectors * double3(nx, ny, nz);
        for (std::size_t j = 0; j < atoms.size(); ++j)
        {
          if (j == atomIndex && nx == 0 && ny == 0 && nz == 0) continue;
          double3 p_j = atoms[j].first + shiftVec;
          double r_j = atoms[j].second;
          double dist = (p_j - p_i).length();
          if (dist < 1e-8) continue;
          double surfDist = 0.5 * (dist - r_i - r_j);
          candidates.push_back(NeighborCand{j, shift, p_j, r_j, surfDist});
        }
      }
    }
  }

  if (!isPeriodic)
  {
    double boxDist = maxBound;
    const double3 dirs[6] = {
        {1, 0, 0}, {-1, 0, 0},
        {0, 1, 0}, {0, -1, 0},
        {0, 0, 1}, {0, 0, -1}
    };
    const int3 shifts[6] = {
        {1, 0, 0}, {-1, 0, 0},
        {0, 1, 0}, {0, -1, 0},
        {0, 0, 1}, {0, 0, -1}
    };
    for (int b = 0; b < 6; ++b)
    {
      double3 p_b = p_i + (2.0 * boxDist) * dirs[b];
      candidates.push_back(NeighborCand{atomIndex, shifts[b], p_b, r_i, boxDist - r_i});
    }
  }

  std::sort(candidates.begin(), candidates.end(),
            [](const NeighborCand &a, const NeighborCand &b) { return a.surfDist < b.surfDist; });

  std::set<GeneratorID, GeneratorIDLess> activeSet;
  const std::size_t numFibonacciRays = 500;
  const double goldenRatio = (1.0 + std::sqrt(5.0)) / 2.0;
  for (std::size_t k = 0; k < numFibonacciRays; ++k)
  {
    double z = 1.0 - (2.0 * static_cast<double>(k) + 1.0) / static_cast<double>(numFibonacciRays);
    double r = std::sqrt(std::max(0.0, 1.0 - z * z));
    double phi = 2.0 * M_PI * static_cast<double>(k) / goldenRatio;
    double3 uDir(r * std::cos(phi), r * std::sin(phi), z);

    double bestT = maxBound * 2.0;
    std::size_t bestCand = std::numeric_limits<std::size_t>::max();
    for (std::size_t c = 0; c < candidates.size(); ++c)
    {
      auto [pt, t] = rayHyperboloidIntersection(p_i, r_i, candidates[c].pos, candidates[c].radius, uDir, bestT);
      if (t < bestT - 1e-9)
      {
        bestT = t;
        bestCand = c;
      }
    }
    if (bestCand != std::numeric_limits<std::size_t>::max())
    {
      activeSet.insert({candidates[bestCand].atomIdx, candidates[bestCand].shift});
    }
  }
  for (std::size_t c = 0; c < std::min(candidates.size(), std::size_t{36}); ++c)
  {
    activeSet.insert({candidates[c].atomIdx, candidates[c].shift});
  }

  std::vector<ActiveSheet> sheets;
  for (const auto &cand : candidates)
  {
    if (activeSet.find({cand.atomIdx, cand.shift}) != activeSet.end())
    {
      sheets.push_back(ActiveSheet{cand.atomIdx, cand.shift, cand.pos, cand.radius});
    }
  }

  auto isValidOnCell = [&](const double3 &pos, std::size_t ignoreA, std::size_t ignoreB, std::size_t ignoreC, double tol) -> bool
  {
    double cl_i = (pos - p_i).length() - r_i;
    for (std::size_t m = 0; m < sheets.size(); ++m)
    {
      if (m == ignoreA || m == ignoreB || m == ignoreC) continue;
      double cl_m = (pos - sheets[m].pos).length() - sheets[m].radius;
      if (cl_m < cl_i - tol)
      {
        return false;
      }
    }
    return true;
  };

  std::vector<TripletArcSegment> validSegments;
  double maxS = maxBound * 2.0 + r_i;

  for (std::size_t a = 0; a < sheets.size(); ++a)
  {
    for (std::size_t b = a + 1; b < sheets.size(); ++b)
    {
      std::array<double3, 3> c3 = {p_i, sheets[a].pos, sheets[b].pos};
      std::array<double, 3> r3 = {r_i, sheets[a].radius, sheets[b].radius};
      TripletConicParam conic = buildTripletConicParam(c3, r3);
      if (!conic.valid) continue;

      double sLo = 0.0, sHi = maxS;
      if (!computeValidSInterval(conic, maxS, sLo, sHi)) continue;

      double3 d1 = c3[static_cast<std::size_t>((conic.refIdx + 1) % 3)] - conic.cRef;
      double3 d2 = c3[static_cast<std::size_t>((conic.refIdx + 2) % 3)] - conic.cRef;
      double3 crossD = double3::cross(d1, d2);
      double crossLen = crossD.length();
      if (crossLen < 1e-12) continue;
      double3 nUnit = crossD / crossLen;

      for (int branchSign : {+1, -1})
      {
        std::vector<double> cutS = {sLo, sHi};

        for (std::size_t k = 0; k < sheets.size(); ++k)
        {
          if (k == a || k == b) continue;
          std::array<double3, 4> c4 = {p_i, sheets[a].pos, sheets[b].pos, sheets[k].pos};
          std::array<double, 4> r4 = {r_i, sheets[a].radius, sheets[b].radius, sheets[k].radius};
          auto sols = SKApolloniusDiagram::solveApolloniusQuadruplet(c4, r4);
          for (const auto &[solPos, solR] : sols)
          {
            double sVal = solR + conic.rRef;
            if (sVal < sLo - 1e-6 || sVal > sHi + 1e-6) continue;
            sVal = std::clamp(sVal, sLo, sHi);

            double3 rel = solPos - (conic.cRef + conic.p0 + sVal * conic.vDir);
            double signedH = double3::dot(rel, nUnit);
            if ((branchSign > 0 && signedH >= -1e-5) || (branchSign < 0 && signedH <= 1e-5))
            {
              cutS.push_back(sVal);
            }
          }
        }

        std::sort(cutS.begin(), cutS.end());
        std::vector<double> uniqueS;
        for (double sVal : cutS)
        {
          if (uniqueS.empty() || std::abs(sVal - uniqueS.back()) > 1e-6)
          {
            uniqueS.push_back(sVal);
          }
        }

        for (std::size_t idx = 0; idx + 1 < uniqueS.size(); ++idx)
        {
          double s0 = uniqueS[idx];
          double s1 = uniqueS[idx + 1];
          if (s1 - s0 < 1e-6) continue;
          double sMid = 0.5 * (s0 + s1);
          double3 pMid;
          if (!evalTripletBranch(conic, nUnit, branchSign, sMid, pMid)) continue;

          double cl = (pMid - p_i).length() - r_i;
          refineOnTripletBisector(pMid, cl, c3, r3);

          if (isValidOnCell(pMid, a, b, std::numeric_limits<std::size_t>::max(), 1e-4))
          {
            double3 pStart, pEnd;
            evalTripletBranch(conic, nUnit, branchSign, s0, pStart);
            evalTripletBranch(conic, nUnit, branchSign, s1, pEnd);
            double cl0 = 0.0, cl1 = 0.0;
            refineOnTripletBisector(pStart, cl0, c3, r3);
            refineOnTripletBisector(pEnd, cl1, c3, r3);

            TripletArcSegment seg;
            seg.sA = a;
            seg.sB = b;
            seg.sMin = s0;
            seg.sMax = s1;
            seg.branchSign = branchSign;
            seg.pStart = pStart;
            seg.pEnd = pEnd;
            seg.isClosedLoop = false;
            seg.conic = conic;
            seg.centers = c3;
            seg.radii = r3;
            seg.nUnit = nUnit;
            validSegments.push_back(std::move(seg));
          }
        }
      }
    }
  }

  std::map<std::size_t, std::vector<std::size_t>> sheetToSegs;
  for (std::size_t segIdx = 0; segIdx < validSegments.size(); ++segIdx)
  {
    sheetToSegs[validSegments[segIdx].sA].push_back(segIdx);
    sheetToSegs[validSegments[segIdx].sB].push_back(segIdx);

    auto addUniqueVert = [&](const double3 &v)
    {
      for (const auto &ev : result.uniqueVertices)
      {
        if ((ev - v).length_squared() < 1e-6) return;
      }
      result.uniqueVertices.push_back(v);
    };
    addUniqueVert(validSegments[segIdx].pStart);
    addUniqueVert(validSegments[segIdx].pEnd);
  }

  double totalVolume = 0.0;
  double totalArea = 0.0;
  std::size_t numArcSamples = std::max<std::size_t>(4, polylineResolution / 2);

  for (const auto &[sIdx, segIndices] : sheetToSegs)
  {
    if (segIndices.empty()) continue;

    ExactApolloniusSubface sf;
    sf.neighborAtomIndex = sheets[sIdx].atomIdx;
    sf.periodicShift = sheets[sIdx].shift;

    std::vector<std::vector<double3>> rawPolylines;
    for (std::size_t segIdx : segIndices)
    {
      const auto &seg = validSegments[segIdx];
      std::vector<double3> arcPts;
      arcPts.reserve(numArcSamples + 1);
      for (std::size_t step = 0; step <= numArcSamples; ++step)
      {
        double frac = static_cast<double>(step) / static_cast<double>(numArcSamples);
        double sVal = seg.sMin + frac * (seg.sMax - seg.sMin);
        double3 pt;
        if (evalTripletBranch(seg.conic, seg.nUnit, seg.branchSign, sVal, pt))
        {
          double cl = 0.0;
          refineOnTripletBisector(pt, cl, seg.centers, seg.radii);
          arcPts.push_back(pt);
        }
      }
      if (arcPts.size() >= 2)
      {
        rawPolylines.push_back(arcPts);
        sf.edgePolylines.push_back(std::move(arcPts));
      }
    }

    if (rawPolylines.empty()) continue;

    struct MergedArc
    {
      std::vector<double3> pts;
      std::size_t otherSheet;
    };
    std::vector<MergedArc> mergedArcs;
    std::vector<bool> rawUsed(rawPolylines.size(), false);

    for (std::size_t i = 0; i < rawPolylines.size(); ++i)
    {
      if (rawUsed[i]) continue;
      rawUsed[i] = true;
      const auto &segI = validSegments[segIndices[i]];
      std::size_t otherI = (segI.sA == sIdx) ? segI.sB : segI.sA;
      std::vector<double3> chain = rawPolylines[i];

      bool extended = true;
      while (extended)
      {
        extended = false;
        for (std::size_t j = 0; j < rawPolylines.size(); ++j)
        {
          if (rawUsed[j]) continue;
          const auto &segJ = validSegments[segIndices[j]];
          std::size_t otherJ = (segJ.sA == sIdx) ? segJ.sB : segJ.sA;
          if (otherJ != otherI) continue;

          const auto &polyJ = rawPolylines[j];
          double tolSq = 1e-4;
          if ((chain.back() - polyJ.front()).length_squared() < tolSq)
          {
            for (std::size_t k = 1; k < polyJ.size(); ++k) chain.push_back(polyJ[k]);
            rawUsed[j] = true;
            extended = true;
          }
          else if ((chain.back() - polyJ.back()).length_squared() < tolSq)
          {
            for (std::size_t k = polyJ.size() - 1; k > 0; --k) chain.push_back(polyJ[k - 1]);
            rawUsed[j] = true;
            extended = true;
          }
          else if ((chain.front() - polyJ.back()).length_squared() < tolSq)
          {
            std::vector<double3> newChain = polyJ;
            for (std::size_t k = 1; k < chain.size(); ++k) newChain.push_back(chain[k]);
            chain = std::move(newChain);
            rawUsed[j] = true;
            extended = true;
          }
          else if ((chain.front() - polyJ.front()).length_squared() < tolSq)
          {
            std::vector<double3> newChain(polyJ.rbegin(), polyJ.rend());
            for (std::size_t k = 1; k < chain.size(); ++k) newChain.push_back(chain[k]);
            chain = std::move(newChain);
            rawUsed[j] = true;
            extended = true;
          }
        }
      }
      mergedArcs.push_back(MergedArc{std::move(chain), otherI});
    }

    std::vector<bool> used(mergedArcs.size(), false);
    std::vector<double3> loopPoints;
    used[0] = true;
    loopPoints = mergedArcs[0].pts;
    sf.boundaryVertices.push_back(mergedArcs[0].pts.front());
    sf.boundaryThirdGenerators.push_back({sheets[mergedArcs[0].otherSheet].atomIdx,
                                          sheets[mergedArcs[0].otherSheet].shift});

    for (std::size_t step = 1; step < mergedArcs.size(); ++step)
    {
      double3 currEnd = loopPoints.back();
      std::size_t bestIdx = std::numeric_limits<std::size_t>::max();
      bool rev = false;
      double bestDistSq = 1e-1;

      for (std::size_t i = 0; i < mergedArcs.size(); ++i)
      {
        if (used[i]) continue;
        double dFront = (mergedArcs[i].pts.front() - currEnd).length_squared();
        double dBack = (mergedArcs[i].pts.back() - currEnd).length_squared();
        if (dFront < bestDistSq)
        {
          bestDistSq = dFront;
          bestIdx = i;
          rev = false;
        }
        if (dBack < bestDistSq)
        {
          bestDistSq = dBack;
          bestIdx = i;
          rev = true;
        }
      }

      if (bestIdx == std::numeric_limits<std::size_t>::max()) break;
      used[bestIdx] = true;
      const auto &arc = mergedArcs[bestIdx];
      sf.boundaryVertices.push_back(currEnd);
      sf.boundaryThirdGenerators.push_back({sheets[arc.otherSheet].atomIdx,
                                            sheets[arc.otherSheet].shift});
      if (!rev)
      {
        for (std::size_t k = 1; k < arc.pts.size(); ++k)
        {
          loopPoints.push_back(arc.pts[k]);
        }
      }
      else
      {
        for (std::size_t k = arc.pts.size() - 1; k > 0; --k)
        {
          loopPoints.push_back(arc.pts[k - 1]);
        }
      }
    }

    if (loopPoints.size() > 2 && (loopPoints.front() - loopPoints.back()).length_squared() < 1e-4)
    {
      loopPoints.pop_back();
    }

    if (loopPoints.size() >= 3)
    {
      SKApolloniusDiagram::ApolloniusFace tempFace;
      triangulateCurvedFace(tempFace, loopPoints,
                            p_i, r_i,
                            sheets[sIdx].pos, sheets[sIdx].radius,
                            polylineResolution);
      sf.triangles = std::move(tempFace.triangles);
      sf.triangleNormals = std::move(tempFace.triangleNormals);

      double sfArea = 0.0;
      for (std::size_t t = 0; t + 2 < sf.triangles.size(); t += 3)
      {
        const double3 &v0 = sf.triangles[t];
        const double3 &v1 = sf.triangles[t + 1];
        const double3 &v2 = sf.triangles[t + 2];
        double3 crossVec = double3::cross(v1 - v0, v2 - v0);
        sfArea += 0.5 * crossVec.length();
        totalVolume += std::abs(double3::dot(v0 - p_i, crossVec)) / 6.0;
      }
      sf.area = sfArea;
      totalArea += sfArea;
      result.subfaces.push_back(std::move(sf));
    }
  }

  result.volume = totalVolume;
  result.surfaceArea = totalArea;

  bool needFallback = result.subfaces.size() < 4 || result.volume < 1e-6;
  if (!needFallback)
  {
    std::size_t closedTestCount = 32;
    const double goldenRatio2 = (1.0 + std::sqrt(5.0)) / 2.0;
    std::size_t hits = 0;
    for (std::size_t k = 0; k < closedTestCount; ++k)
    {
      double z = 1.0 - (2.0 * static_cast<double>(k) + 1.0) / static_cast<double>(closedTestCount);
      double r = std::sqrt(std::max(0.0, 1.0 - z * z));
      double phi = 2.0 * M_PI * static_cast<double>(k) / goldenRatio2;
      double3 rayDir(r * std::cos(phi), r * std::sin(phi), z);
      bool hitAny = false;
      for (const auto &sf : result.subfaces)
      {
        for (std::size_t t = 0; t + 2 < sf.triangles.size(); t += 3)
        {
          double3 v0 = sf.triangles[t] - p_i;
          double3 v1 = sf.triangles[t + 1] - p_i;
          double3 v2 = sf.triangles[t + 2] - p_i;
          double3 e1 = v1 - v0;
          double3 e2 = v2 - v0;
          double3 hVec = double3::cross(rayDir, e2);
          double det = double3::dot(e1, hVec);
          if (std::abs(det) < 1e-12) continue;
          double invDet = 1.0 / det;
          double3 sVec = -v0;
          double u = invDet * double3::dot(sVec, hVec);
          if (u < -1e-4 || u > 1.0 + 1e-4) continue;
          double3 qVec = double3::cross(sVec, e1);
          double v = invDet * double3::dot(rayDir, qVec);
          if (v < -1e-4 || u + v > 1.0 + 2e-4) continue;
          double tRay = invDet * double3::dot(e2, qVec);
          if (tRay > 1e-5)
          {
            hitAny = true;
            break;
          }
        }
        if (hitAny) break;
      }
      if (hitAny) ++hits;
    }
    if (hits < closedTestCount * 3 / 4)
    {
      needFallback = true;
    }
  }

  if (needFallback)
  {
    result.subfaces.clear();
    result.uniqueVertices.clear();
    result.volume = 0.0;
    result.surfaceArea = 0.0;
    buildExactCellFromRayCast(atomIndex, p_i, r_i, candidates, maxBound, result);
  }

  return result;
}
} // namespace

SKApolloniusDiagram::ApolloniusNetwork SKApolloniusDiagram::computeNetworkLegacy(
    const std::vector<std::pair<double3, double>> &atoms,
    const double3x3 &latticeVectors,
    bool isPeriodic,
    std::size_t polylineResolution)
{
  ApolloniusNetwork net;
  if (atoms.empty()) return net;

  double minR = atoms[0].second;
  double maxR = atoms[0].second;
  for (const auto &a : atoms)
  {
    minR = std::min(minR, a.second);
    maxR = std::max(maxR, a.second);
  }
  bool equalRadii = (maxR - minR) < 1e-7;

  double3x3 invLattice = isPeriodic ? latticeVectors.inverse() : double3x3::identity();

  int maxShell = isPeriodic ? 2 : 0;
  std::vector<ImageData> images;
  for (int nx = -maxShell; nx <= maxShell; ++nx)
  {
    for (int ny = -maxShell; ny <= maxShell; ++ny)
    {
      for (int nz = -maxShell; nz <= maxShell; ++nz)
      {
        int3 shift(nx, ny, nz);
        double3 shiftVec = latticeVectors * double3(nx, ny, nz);
        for (std::size_t i = 0; i < atoms.size(); ++i)
        {
          images.push_back(ImageData{i, shift, atoms[i].first + shiftVec, atoms[i].second});
        }
      }
    }
  }

  double3 cellCenter{0.0, 0.0, 0.0};
  double maxRadiusFromCenter = 0.0;
  if (!isPeriodic)
  {
    for (const auto &a : atoms) cellCenter += a.first;
    cellCenter = cellCenter / static_cast<double>(atoms.size());
    for (const auto &a : atoms)
    {
      maxRadiusFromCenter = std::max(maxRadiusFromCenter, (a.first - cellCenter).length() + a.second);
    }
  }

  auto lookupGeneratorPositionAndRadius = [&](const GeneratorID &gen) -> std::pair<double3, double>
  {
    double3 shiftVec = latticeVectors * double3(gen.second.x, gen.second.y, gen.second.z);
    return {atoms[gen.first].first + shiftVec, atoms[gen.first].second};
  };

  auto checkEmptySphere = [&](const double3 &pos, double clearance) -> std::pair<bool, std::set<GeneratorID, GeneratorIDLess>>
  {
    std::set<GeneratorID, GeneratorIDLess> touchers;
    constexpr double VIOLATION_TOL = 1e-4;
    constexpr double TOUCH_TOL = 1e-3;

    for (const auto &img : images)
    {
      double dist = (pos - img.position).length() - img.radius;
      if (dist < clearance - VIOLATION_TOL)
      {
        return {false, {}};
      }
      if (std::abs(dist - clearance) <= TOUCH_TOL)
      {
        touchers.insert({img.atomIndex, img.shift});
      }
    }
    return {true, touchers};
  };

  std::vector<CandidateVertex> candidateVertices;

  auto addCandidateVertex = [&](const double3 &rawPos, double rawClearance)
  {
    if (!isPeriodic)
    {
      if ((rawPos - cellCenter).length() > maxRadiusFromCenter * 3.0 + 15.0)
      {
        return;
      }
    }

    double3 wrappedCart = rawPos;
    double3 frac = invLattice * rawPos;
    int3 shift(0, 0, 0);
    if (isPeriodic)
    {
      shift = int3(static_cast<int>(std::floor(frac.x + 1e-6)),
                   static_cast<int>(std::floor(frac.y + 1e-6)),
                   static_cast<int>(std::floor(frac.z + 1e-6)));
      frac = frac - double3(shift.x, shift.y, shift.z);
      wrappedCart = latticeVectors * frac;
    }

    auto [isValid, touchers] = checkEmptySphere(wrappedCart, rawClearance);
    if (!isValid || touchers.size() < 4)
    {
      return;
    }

    constexpr double MERGE_TOL = 1e-3;
    for (auto &existing : candidateVertices)
    {
      double3 delta = minImageVector(existing.position - wrappedCart, latticeVectors, invLattice, isPeriodic);
      if (delta.length_squared() < MERGE_TOL * MERGE_TOL)
      {
        for (const auto &t : touchers)
        {
          existing.touchers.insert(t);
        }
        return;
      }
    }

    candidateVertices.push_back(CandidateVertex{wrappedCart, rawClearance, std::move(touchers)});
  };

  SKVoronoi::VoronoiNetwork radNet = SKVoronoi::computeNetwork(atoms, latticeVectors, isPeriodic,
                                                               SKVoronoi::VoronoiType::Radical, 10.0);

  if (equalRadii && isPeriodic)
  {
    for (const auto &vn : radNet.nodes)
    {
      auto [isValid, touchers] = checkEmptySphere(vn.cartesianPosition, vn.maxFreeSphereRadius);
      if (touchers.size() >= 4)
      {
        candidateVertices.push_back(CandidateVertex{vn.cartesianPosition, vn.maxFreeSphereRadius, std::move(touchers)});
      }
    }
  }
  else
  {
    std::set<std::array<GeneratorID, 4>> testedQuadruplets;

    auto testQuadruplet = [&](std::array<GeneratorID, 4> quad)
    {
      std::sort(quad.begin(), quad.end(), GeneratorIDLess{});
      for (int k = 0; k < 3; ++k)
      {
        if (quad[static_cast<std::size_t>(k)] == quad[static_cast<std::size_t>(k + 1)]) return;
      }

      int3 baseShift = quad[0].second;
      for (auto &g : quad)
      {
        g.second = g.second - baseShift;
      }
      std::sort(quad.begin(), quad.end(), GeneratorIDLess{});

      if (testedQuadruplets.find(quad) != testedQuadruplets.end()) return;
      testedQuadruplets.insert(quad);

      std::array<double3, 4> c4;
      std::array<double, 4> r4;
      for (std::size_t k = 0; k < 4; ++k)
      {
        auto [p, r] = lookupGeneratorPositionAndRadius(quad[k]);
        c4[k] = p;
        r4[k] = r;
      }

      auto sols = solveApolloniusQuadruplet(c4, r4);
      for (const auto &[pos, r] : sols)
      {
        addCandidateVertex(pos, r);
      }
    };

    for (std::size_t i = 0; i < radNet.cells.size(); ++i)
    {
      const auto &cell = radNet.cells[i];
      GeneratorID g0{i, int3(0, 0, 0)};

      for (std::size_t vIdx = 0; vIdx < cell.vertices.size(); ++vIdx)
      {
        std::vector<GeneratorID> incidentFaces;
        for (const auto &face : cell.faces)
        {
          if (std::find(face.vertexIndices.begin(), face.vertexIndices.end(), vIdx) != face.vertexIndices.end())
          {
            incidentFaces.push_back({face.neighborAtomIndex, face.periodicShift});
          }
        }
        if (incidentFaces.size() >= 3)
        {
          for (std::size_t a = 0; a < incidentFaces.size(); ++a)
          {
            for (std::size_t b = a + 1; b < incidentFaces.size(); ++b)
            {
              for (std::size_t c = b + 1; c < incidentFaces.size(); ++c)
              {
                testQuadruplet({g0, incidentFaces[a], incidentFaces[b], incidentFaces[c]});
              }
            }
          }
        }
      }
    }

    const std::size_t maxNeighbors = std::min<std::size_t>(images.size(), 14);
    for (std::size_t i = 0; i < atoms.size(); ++i)
    {
      GeneratorID g0{i, int3(0, 0, 0)};
      double3 p0 = atoms[i].first;
      double r0 = atoms[i].second;

      std::vector<std::pair<double, GeneratorID>> nearest;
      nearest.reserve(images.size());
      for (const auto &img : images)
      {
        if (img.atomIndex == i && img.shift == int3(0, 0, 0)) continue;
        double surfDist = (img.position - p0).length() - r0 - img.radius;
        nearest.push_back({surfDist, {img.atomIndex, img.shift}});
      }
      std::partial_sort(nearest.begin(),
                        nearest.begin() + static_cast<std::ptrdiff_t>(std::min(maxNeighbors, nearest.size())),
                        nearest.end(),
                        [](const auto &a, const auto &b) { return a.first < b.first; });

      std::size_t limit = std::min(maxNeighbors, nearest.size());
      for (std::size_t a = 0; a < limit; ++a)
      {
        for (std::size_t b = a + 1; b < limit; ++b)
        {
          for (std::size_t c = b + 1; c < limit; ++c)
          {
            testQuadruplet({g0, nearest[a].second, nearest[b].second, nearest[c].second});
          }
        }
      }
    }
  }

  std::vector<std::set<GeneratorID, GeneratorIDLess>> vertexTouchers;
  net.vertices.reserve(candidateVertices.size());
  vertexTouchers.reserve(candidateVertices.size());

  for (const auto &cv : candidateVertices)
  {
    ApolloniusVertex av;
    av.cartesianPosition = cv.position;
    av.fractionalPosition = isPeriodic ? (invLattice * cv.position) : cv.position;
    av.clearanceRadius = cv.clearance;

    std::size_t count = 0;
    for (const auto &g : cv.touchers)
    {
      if (count < 4)
      {
        av.generatorAtoms[count] = g.first;
        av.generatorShifts[count] = g.second;
        ++count;
      }
    }
    net.vertices.push_back(av);
    vertexTouchers.push_back(cv.touchers);
  }

  std::set<std::tuple<std::size_t, std::size_t, int, int, int, TripletKey>> constructedEdges;

  auto getShiftedTouchers = [&](std::size_t vIdx, const int3 &shift) -> std::set<GeneratorID, GeneratorIDLess>
  {
    std::set<GeneratorID, GeneratorIDLess> shifted;
    for (const auto &g : vertexTouchers[vIdx])
    {
      shifted.insert({g.first, g.second + shift});
    }
    return shifted;
  };

  int edgeShell = isPeriodic ? 1 : 0;
  for (std::size_t u = 0; u < net.vertices.size(); ++u)
  {
    const auto &touchU = vertexTouchers[u];
    const double3 &posU = net.vertices[u].cartesianPosition;

    for (std::size_t v = u; v < net.vertices.size(); ++v)
    {
      for (int sx = -edgeShell; sx <= edgeShell; ++sx)
      {
        for (int sy = -edgeShell; sy <= edgeShell; ++sy)
        {
          for (int sz = -edgeShell; sz <= edgeShell; ++sz)
          {
            int3 shiftV(sx, sy, sz);
            if (u == v && std::tie(sx, sy, sz) <= std::make_tuple(0, 0, 0)) continue;

            double3 posV = net.vertices[v].cartesianPosition + latticeVectors * double3(sx, sy, sz);
            double chordLen = (posV - posU).length();
            if (chordLen < 1e-5) continue;

            auto touchV = getShiftedTouchers(v, shiftV);
            std::vector<GeneratorID> shared;
            for (const auto &g : touchU)
            {
              if (touchV.find(g) != touchV.end())
              {
                shared.push_back(g);
              }
            }

            if (shared.size() < 3) continue;

            for (std::size_t i = 0; i < shared.size(); ++i)
            {
              for (std::size_t j = i + 1; j < shared.size(); ++j)
              {
                for (std::size_t k = j + 1; k < shared.size(); ++k)
                {
                  std::array<GeneratorID, 3> trip = {shared[i], shared[j], shared[k]};
                  std::sort(trip.begin(), trip.end(), GeneratorIDLess{});

                  std::array<double3, 3> c3;
                  std::array<double, 3> r3;
                  for (std::size_t m = 0; m < 3; ++m)
                  {
                    auto [p, r] = lookupGeneratorPositionAndRadius(trip[m]);
                    c3[m] = p;
                    r3[m] = r;
                  }

                  std::size_t steps = std::max<std::size_t>(4, polylineResolution);
                  std::vector<double3> pts(steps + 1);
                  std::vector<double> clearances(steps + 1);
                  pts[0] = posU;
                  clearances[0] = net.vertices[u].clearanceRadius;
                  pts[steps] = posV;
                  clearances[steps] = net.vertices[v].clearanceRadius;

                  double3 chordDir = (posV - posU) / chordLen;
                  TripletConicParam conicParam = buildTripletConicParam(c3, r3);
                  double sStart = clearances[0] + conicParam.rRef;
                  double sEnd = clearances[steps] + conicParam.rRef;
                  bool monotonicS = conicParam.valid && (std::abs(sEnd - sStart) > 1e-3 * chordLen);

                  bool traceValid = true;
                  for (std::size_t s = 1; s < steps; ++s)
                  {
                    double t = static_cast<double>(s) / static_cast<double>(steps);
                    double3 linearHint = (1.0 - t) * posU + t * posV;
                    double3 p = linearHint;
                    double cl = 0.0;

                    if (monotonicS)
                    {
                      double sTarget = (1.0 - t) * sStart + t * sEnd;
                      if (!evaluateTripletConicAtS(conicParam, c3, r3, sTarget, linearHint, p, cl))
                      {
                        p = linearHint;
                        double planeD = double3::dot(chordDir, linearHint);
                        if (!solvePointOnBisectorWithPlane(c3, r3, chordDir, planeD, p, cl))
                        {
                          traceValid = false;
                          break;
                        }
                      }
                    }
                    else
                    {
                      double planeD = double3::dot(chordDir, linearHint);
                      if (!solvePointOnBisectorWithPlane(c3, r3, chordDir, planeD, p, cl))
                      {
                        traceValid = false;
                        break;
                      }
                    }

                    for (const auto &img : images)
                    {
                      GeneratorID imgGen{img.atomIndex, img.shift};
                      if (imgGen == trip[0] || imgGen == trip[1] || imgGen == trip[2]) continue;
                      double dImg = (p - img.position).length() - img.radius;
                      if (dImg < cl - 5e-4)
                      {
                        traceValid = false;
                        break;
                      }
                    }
                    if (!traceValid) break;

                    pts[s] = p;
                    clearances[s] = cl;
                  }

                  if (!traceValid) continue;

                  std::size_t minIdx = 0;
                  for (std::size_t s = 1; s <= steps; ++s)
                  {
                    if (clearances[s] < clearances[minIdx])
                    {
                      minIdx = s;
                    }
                  }
                  double bottleneckR = clearances[minIdx];
                  double3 bottleneckPos = pts[minIdx];

                  if (minIdx > 0 && minIdx < steps)
                  {
                    double cPrev = clearances[minIdx - 1];
                    double cCurr = clearances[minIdx];
                    double cNext = clearances[minIdx + 1];
                    double denom = 2.0 * (cPrev - 2.0 * cCurr + cNext);
                    if (std::abs(denom) > 1e-12)
                    {
                      double offset = std::clamp((cPrev - cNext) / denom, -0.5, 0.5);
                      double tMin = (static_cast<double>(minIdx) + offset) / static_cast<double>(steps);
                      double3 pCand = (1.0 - tMin) * posU + tMin * posV;
                      double clCand = cCurr;
                      double planeD = double3::dot(chordDir, pCand);
                      if (solvePointOnBisectorWithPlane(c3, r3, chordDir, planeD, pCand, clCand) && clCand < bottleneckR)
                      {
                        bottleneckR = clCand;
                        bottleneckPos = pCand;
                      }
                    }
                  }

                  int3 normBase = trip[0].second;
                  std::array<GeneratorID, 3> normTrip = trip;
                  for (auto &g : normTrip) g.second = g.second - normBase;
                  std::sort(normTrip.begin(), normTrip.end(), GeneratorIDLess{});
                  TripletKey tKey{normTrip[0], normTrip[1], normTrip[2]};

                  auto edgeKey = std::make_tuple(u, v, sx, sy, sz, tKey);
                  if (constructedEdges.find(edgeKey) != constructedEdges.end()) continue;
                  constructedEdges.insert(edgeKey);

                  ApolloniusEdge edge;
                  edge.startVertex = u;
                  edge.endVertex = v;
                  edge.periodicShift = shiftV;
                  edge.bottleneckRadius = bottleneckR;
                  edge.bottleneckPosition = bottleneckPos;
                  for (std::size_t m = 0; m < 3; ++m)
                  {
                    edge.generatorAtoms[m] = trip[m].first;
                    edge.generatorShifts[m] = trip[m].second;
                  }
                  edge.curvatureType = classifyTripletEdge(c3, r3);
                  edge.polylinePoints = std::move(pts);
                  edge.polylineClearances = std::move(clearances);

                  net.edges.push_back(std::move(edge));
                }
              }
            }
          }
        }
      }
    }
  }

  {
    std::map<std::tuple<std::size_t, std::size_t, int, int, int>, std::vector<std::size_t>> endpointGroups;
    for (std::size_t eIdx = 0; eIdx < net.edges.size(); ++eIdx)
    {
      const auto &e = net.edges[eIdx];
      endpointGroups[{e.startVertex, e.endVertex, e.periodicShift.x, e.periodicShift.y, e.periodicShift.z}].push_back(eIdx);
    }

    std::vector<bool> keepEdge(net.edges.size(), true);
    for (const auto &[key, group] : endpointGroups)
    {
      if (group.size() <= 1) continue;
      for (std::size_t i = 0; i < group.size(); ++i)
      {
        std::size_t eA = group[i];
        if (!keepEdge[eA]) continue;
        double3 midA = net.edges[eA].polylinePoints[net.edges[eA].polylinePoints.size() / 2];
        for (std::size_t j = i + 1; j < group.size(); ++j)
        {
          std::size_t eB = group[j];
          if (!keepEdge[eB]) continue;
          double3 midB = net.edges[eB].polylinePoints[net.edges[eB].polylinePoints.size() / 2];
          if ((midA - midB).length_squared() < 1e-4)
          {
            keepEdge[eB] = false;
          }
        }
      }
    }

    std::vector<ApolloniusEdge> filteredEdges;
    filteredEdges.reserve(net.edges.size());
    for (std::size_t eIdx = 0; eIdx < net.edges.size(); ++eIdx)
    {
      if (keepEdge[eIdx])
      {
        filteredEdges.push_back(std::move(net.edges[eIdx]));
      }
    }
    net.edges = std::move(filteredEdges);
  }

  net.cells.resize(atoms.size());
  for (std::size_t i = 0; i < atoms.size(); ++i)
  {
    net.cells[i].atomIndex = i;
  }

  if (equalRadii)
  {
    using PairKey = std::tuple<std::size_t, std::size_t, int, int, int>;
    std::map<PairKey, std::vector<UnwrappedSegment>> pairToSegments;

    for (std::size_t eIdx = 0; eIdx < net.edges.size(); ++eIdx)
    {
      const auto &edge = net.edges[eIdx];
      for (int a = 0; a < 3; ++a)
      {
        for (int b = a + 1; b < 3; ++b)
        {
          GeneratorID gA{edge.generatorAtoms[static_cast<std::size_t>(a)], edge.generatorShifts[static_cast<std::size_t>(a)]};
          GeneratorID gB{edge.generatorAtoms[static_cast<std::size_t>(b)], edge.generatorShifts[static_cast<std::size_t>(b)]};

          if (GeneratorIDLess{}(gB, gA))
          {
            std::swap(gA, gB);
          }

          int3 shiftAnchor = gA.second;
          int3 relShiftB = gB.second - shiftAnchor;
          PairKey key{gA.first, gB.first, relShiftB.x, relShiftB.y, relShiftB.z};

          int3 shiftStart = -shiftAnchor;
          int3 shiftEnd = edge.periodicShift - shiftAnchor;
          double3 startPos = net.vertices[edge.startVertex].cartesianPosition +
                             latticeVectors * double3(shiftStart.x, shiftStart.y, shiftStart.z);
          double3 endPos = net.vertices[edge.endVertex].cartesianPosition +
                           latticeVectors * double3(shiftEnd.x, shiftEnd.y, shiftEnd.z);

          pairToSegments[key].push_back(UnwrappedSegment{eIdx, startPos, endPos, shiftStart, shiftEnd});
        }
      }
    }

    for (auto &[key, segments] : pairToSegments)
    {
      auto [atomA, atomB, sx, sy, sz] = key;
      int3 shiftB(sx, sy, sz);

      ApolloniusFace face;
      face.atomA = atomA;
      face.atomB = atomB;
      face.periodicShiftB = shiftB;

      std::set<std::size_t> uniqueEdges;
      std::set<std::size_t> uniqueVerts;
      for (const auto &seg : segments)
      {
        uniqueEdges.insert(seg.edgeIndex);
        uniqueVerts.insert(net.edges[seg.edgeIndex].startVertex);
        uniqueVerts.insert(net.edges[seg.edgeIndex].endVertex);
      }
      face.edgeIndices.assign(uniqueEdges.begin(), uniqueEdges.end());
      face.vertexIndices.assign(uniqueVerts.begin(), uniqueVerts.end());

      std::vector<double3> loopPoints = stitchFaceBoundaryLoop(segments, net.edges, latticeVectors);
      auto [cA, rA] = lookupGeneratorPositionAndRadius({atomA, int3(0, 0, 0)});
      auto [cB, rB] = lookupGeneratorPositionAndRadius({atomB, shiftB});

      triangulateCurvedFace(face, loopPoints, cA, rA, cB, rB, polylineResolution);

      std::size_t faceIdx = net.faces.size();
      net.faces.push_back(std::move(face));

      if (atomA < net.cells.size())
      {
        net.cells[atomA].faceIndices.push_back(faceIdx);
      }
      if (atomB < net.cells.size() && (atomB != atomA || shiftB != int3(0, 0, 0)))
      {
        net.cells[atomB].faceIndices.push_back(faceIdx);
      }
    }

    for (std::size_t i = 0; i < atoms.size(); ++i)
    {
      auto &cell = net.cells[i];
      std::set<std::size_t> cellVerts;
      double totalArea = 0.0;
      for (std::size_t fIdx : cell.faceIndices)
      {
        const auto &face = net.faces[fIdx];
        for (std::size_t vIdx : face.vertexIndices) cellVerts.insert(vIdx);
        for (std::size_t t = 0; t + 2 < face.triangles.size(); t += 3)
        {
          double3 e1 = face.triangles[t + 1] - face.triangles[t];
          double3 e2 = face.triangles[t + 2] - face.triangles[t];
          totalArea += 0.5 * double3::cross(e1, e2).length();
        }
      }
      cell.vertexIndices.assign(cellVerts.begin(), cellVerts.end());
      cell.surfaceArea = totalArea;
      if (i < radNet.cells.size())
      {
        cell.volume = radNet.cells[i].volume;
      }
    }
  }
  else
  {
    net.vertices.clear();
    net.edges.clear();
    net.faces.clear();

    auto findOrAddExactVertex = [&](const double3 &rawPos,
                                    const std::array<GeneratorID, 4> &gens) -> std::pair<std::size_t, int3>
    {
      double3 wrappedCart = rawPos;
      double3 frac = invLattice * rawPos;
      int3 shift(0, 0, 0);
      if (isPeriodic)
      {
        shift = int3(static_cast<int>(std::floor(frac.x + 1e-6)),
                     static_cast<int>(std::floor(frac.y + 1e-6)),
                     static_cast<int>(std::floor(frac.z + 1e-6)));
        frac = frac - double3(shift.x, shift.y, shift.z);
        wrappedCart = latticeVectors * frac;
      }

      constexpr double MERGE_TOL = 2e-2;
      for (std::size_t idx = 0; idx < net.vertices.size(); ++idx)
      {
        double3 delta = minImageVector(net.vertices[idx].cartesianPosition - wrappedCart,
                                       latticeVectors, invLattice, isPeriodic);
        if (delta.length_squared() < MERGE_TOL * MERGE_TOL)
        {
          return {idx, shift};
        }
      }

      ApolloniusVertex av;
      av.cartesianPosition = wrappedCart;
      av.fractionalPosition = frac;
      auto [c0, r0] = lookupGeneratorPositionAndRadius(gens[0]);
      av.clearanceRadius = (rawPos - c0).length() - r0;
      for (std::size_t k = 0; k < 4; ++k)
      {
        av.generatorAtoms[k] = gens[k].first;
        av.generatorShifts[k] = gens[k].second - shift;
      }
      std::size_t newIdx = net.vertices.size();
      net.vertices.push_back(av);
      return {newIdx, shift};
    };

    struct AddedEdgeKey
    {
      std::size_t u;
      std::size_t v;
      int3 shift;
      double3 midWrapped;
    };
    std::vector<AddedEdgeKey> addedEdges;

    for (std::size_t i = 0; i < atoms.size(); ++i)
    {
      ExactApolloniusCellResult exactCell = computeExactApolloniusCell(i, atoms, latticeVectors, isPeriodic, polylineResolution);
      auto &cell = net.cells[i];
      cell.volume = exactCell.volume;
      cell.surfaceArea = exactCell.surfaceArea;

      std::set<std::size_t> cellVertSet;
      GeneratorID gA{i, int3(0, 0, 0)};

      for (auto &sf : exactCell.subfaces)
      {
        GeneratorID gB{sf.neighborAtomIndex, sf.periodicShift};

        ApolloniusFace face;
        face.atomA = i;
        face.atomB = sf.neighborAtomIndex;
        face.periodicShiftB = sf.periodicShift;
        face.triangles = std::move(sf.triangles);
        face.triangleNormals = std::move(sf.triangleNormals);

        std::size_t m = sf.boundaryVertices.size();
        std::vector<std::pair<std::size_t, int3>> loopVertIds(m);
        for (std::size_t k = 0; k < m; ++k)
        {
          GeneratorID gPrev = sf.boundaryThirdGenerators[(k + m - 1) % m];
          GeneratorID gCurr = sf.boundaryThirdGenerators[k];
          std::array<GeneratorID, 4> gens = {gA, gB, gPrev, gCurr};
          loopVertIds[k] = findOrAddExactVertex(sf.boundaryVertices[k], gens);
          face.vertexIndices.push_back(loopVertIds[k].first);
          cellVertSet.insert(loopVertIds[k].first);
        }

        for (const auto &poly : sf.edgePolylines)
        {
          if (poly.size() < 2) continue;
          std::array<GeneratorID, 4> dummyGens = {gA, gB, gA, gB};
          auto [uIdx, shiftU] = findOrAddExactVertex(poly.front(), dummyGens);
          auto [vIdx, shiftV] = findOrAddExactVertex(poly.back(), dummyGens);
          cellVertSet.insert(uIdx);
          cellVertSet.insert(vIdx);

          int3 edgeShift = shiftV - shiftU;
          double3 shiftVecU = latticeVectors * double3(shiftU.x, shiftU.y, shiftU.z);
          double3 midRaw = poly[poly.size() / 2] - shiftVecU;
          double3 midFrac = invLattice * midRaw;
          if (isPeriodic)
          {
            midFrac.x -= std::floor(midFrac.x + 1e-6);
            midFrac.y -= std::floor(midFrac.y + 1e-6);
            midFrac.z -= std::floor(midFrac.z + 1e-6);
          }
          double3 midWrapped = isPeriodic ? (latticeVectors * midFrac) : midRaw;

          std::size_t existingEdgeIdx = std::numeric_limits<std::size_t>::max();
          for (std::size_t eIdx = 0; eIdx < addedEdges.size(); ++eIdx)
          {
            double3 dMid = minImageVector(addedEdges[eIdx].midWrapped - midWrapped,
                                          latticeVectors, invLattice, isPeriodic);
            if (dMid.length_squared() < 4e-2)
            {
              bool matchDirect = (addedEdges[eIdx].u == uIdx && addedEdges[eIdx].v == vIdx && addedEdges[eIdx].shift == edgeShift);
              bool matchRev = (addedEdges[eIdx].u == vIdx && addedEdges[eIdx].v == uIdx && addedEdges[eIdx].shift == -edgeShift);
              if (matchDirect || matchRev)
              {
                existingEdgeIdx = eIdx;
                break;
              }
            }
          }

          if (existingEdgeIdx != std::numeric_limits<std::size_t>::max())
          {
            face.edgeIndices.push_back(existingEdgeIdx);
            continue;
          }

          ApolloniusEdge edge;
          edge.startVertex = uIdx;
          edge.endVertex = vIdx;
          edge.periodicShift = edgeShift;
          edge.curvatureType = EdgeCurvatureType::Hyperbola;

          double minCl = std::numeric_limits<double>::max();
          double3 minPos = poly.front() - shiftVecU;
          for (const auto &pt : poly)
          {
            double3 shiftedPt = pt - shiftVecU;
            double cl = (pt - atoms[i].first).length() - atoms[i].second;
            edge.polylinePoints.push_back(shiftedPt);
            edge.polylineClearances.push_back(cl);
            if (cl < minCl)
            {
              minCl = cl;
              minPos = shiftedPt;
            }
          }
          edge.bottleneckRadius = minCl;
          edge.bottleneckPosition = minPos;
          edge.generatorAtoms = {i, sf.neighborAtomIndex, i};
          edge.generatorShifts = {int3(0, 0, 0) - shiftU, sf.periodicShift - shiftU, int3(0, 0, 0) - shiftU};

          std::size_t newEdgeIdx = net.edges.size();
          net.edges.push_back(std::move(edge));
          addedEdges.push_back(AddedEdgeKey{uIdx, vIdx, edgeShift, midWrapped});
          face.edgeIndices.push_back(newEdgeIdx);
        }

        std::size_t faceIdx = net.faces.size();
        net.faces.push_back(std::move(face));
        cell.faceIndices.push_back(faceIdx);
      }

      cell.vertexIndices.assign(cellVertSet.begin(), cellVertSet.end());
    }
  }

  return net;
}

// The network of a periodic structure, read off the diagram of its free space.
//
// This is what raspa3's ApolloniusPoreNetwork::create does with the diagram, written into the network this
// application's pore analysis reads: a vertex of the diagram is a vertex of the network, with the radius of its
// tangent sphere as its clearance, and an arc between two vertices is an edge, with the bottleneck the diagram
// measured along it. A ring, the closed trisector no fourth site cuts, carries no vertex and joins nothing to
// anything, so it is no edge of the network; the rings are counted instead.
//
// An edge also carries its arc as a line of points, each with the clearance there. The points come from cutting
// the chord between the two vertices into equal parts and taking the point of the curve in each cutting plane
// (skApolloniusTrisectorPoint), the stretch inside the spheres included, and a part whose plane does not meet the
// curve is left out. The narrowest point the diagram found is put among them where it falls along the chord, so
// that the least clearance along the line is the bottleneck of the edge.
//
// The faces and cells name what the diagram names, the two sites of a face with its edges and vertices and the
// faces and vertices of a cell. No surface is triangulated for a face and no volume or area is measured for a
// cell: nothing reads them, and the diagram does not have them.
SKApolloniusDiagram::ApolloniusNetwork SKApolloniusDiagram::computeNetwork(
    const std::vector<std::pair<double3, double>> &atoms,
    const double3x3 &latticeVectors,
    bool isPeriodic,
    std::size_t polylineResolution)
{
  if (!isPeriodic)
  {
    return computeNetworkLegacy(atoms, latticeVectors, false, polylineResolution);
  }

  ApolloniusNetwork net;
  if (atoms.empty()) return net;

  // A cell without volume has no inverse and no diagram; `create` refuses it by throwing, and here, where the
  // caller is a button, it is an empty network that is not complete.
  if (!(std::abs(latticeVectors.determinant()) > 1.0e-12))
  {
    net.networkIsComplete = false;
    return net;
  }
  const double3x3 inverseLattice = latticeVectors.inverse();

  // The sites in fractional coordinates inside the cell, and for each the lattice vector that was taken off to
  // put it there, so that the images the diagram speaks of can be given back as images of the atoms as passed.
  const std::size_t atomCount = atoms.size();
  std::vector<double3> fractionalPositions(atomCount);
  std::vector<double3> wrappedPositions(atomCount);
  std::vector<int3> wrapShifts(atomCount);
  std::vector<double> radii(atomCount);
  for (std::size_t i = 0; i < atomCount; ++i)
  {
    const double3 fractional = inverseLattice * atoms[i].first;
    double3 wrapped(fractional.x - std::floor(fractional.x), fractional.y - std::floor(fractional.y),
                    fractional.z - std::floor(fractional.z));
    if (wrapped.x >= 1.0) wrapped.x = 0.0;
    if (wrapped.y >= 1.0) wrapped.y = 0.0;
    if (wrapped.z >= 1.0) wrapped.z = 0.0;
    wrapShifts[i] = int3(static_cast<int>(std::lround(fractional.x - wrapped.x)),
                         static_cast<int>(std::lround(fractional.y - wrapped.y)),
                         static_cast<int>(std::lround(fractional.z - wrapped.z)));
    fractionalPositions[i] = wrapped;
    wrappedPositions[i] = latticeVectors * wrapped;
    radii[i] = atoms[i].second;
  }

  const SKApolloniusDiagram diagram =
      SKApolloniusDiagram::create(latticeVectors, fractionalPositions, radii, 1, SKApolloniusRegion::FreeSpace);

  net.verification = diagram.verification;
  // (the reading raspa3's ApolloniusPoreNetwork::networkIsComplete makes of it: what the nodes and arcs need,
  //  which a degenerate input that leaves a branch a tie or a patch open does not take away)
  net.networkIsComplete =
      (diagram.verification.vertexCount > 0 || diagram.verification.solidThroughout) &&
      diagram.verification.coincidentVertices == 0 && diagram.verification.unpairedTriples == 0 &&
      diagram.verification.unsampledArcs == 0 &&
      diagram.verification.branchesWithoutEdge <= diagram.verification.truncatedTriples;

  // the image of an atom as passed that the diagram's image of the wrapped site is
  auto imageOfAtom = [&](std::size_t atomIndex, const int3 &siteImage)
  {
    return int3(siteImage.x - wrapShifts[atomIndex].x, siteImage.y - wrapShifts[atomIndex].y,
                siteImage.z - wrapShifts[atomIndex].z);
  };

  net.vertices.reserve(diagram.vertices.size());
  for (const SKApolloniusVertex &vertex : diagram.vertices)
  {
    ApolloniusVertex networkVertex;
    networkVertex.cartesianPosition = vertex.position;
    networkVertex.fractionalPosition = inverseLattice * vertex.position;
    networkVertex.clearanceRadius = vertex.radius;
    for (std::size_t s = 0; s < std::min<std::size_t>(4, vertex.siteIndices.size()); ++s)
    {
      networkVertex.generatorAtoms[s] = vertex.siteIndices[s];
      networkVertex.generatorShifts[s] = imageOfAtom(vertex.siteIndices[s], vertex.siteImages[s]);
    }
    net.vertices.push_back(networkVertex);
  }

  const std::size_t noEdge = std::numeric_limits<std::size_t>::max();
  std::vector<std::size_t> networkEdgeOf(diagram.edges.size(), noEdge);
  const std::size_t steps = std::max<std::size_t>(4, polylineResolution);

  net.edges.reserve(diagram.edges.size());
  for (std::size_t e = 0; e < diagram.edges.size(); ++e)
  {
    const SKApolloniusEdge &edge = diagram.edges[e];
    if (edge.isLoop)
    {
      ++net.numberOfRings;
      continue;
    }

    ApolloniusEdge networkEdge;
    networkEdge.startVertex = edge.from;
    networkEdge.endVertex = edge.to;
    networkEdge.periodicShift = edge.toImage;
    networkEdge.bottleneckRadius = edge.bottleneckRadius;
    networkEdge.bottleneckPosition = edge.bottleneckPosition;

    const double3 from = diagram.vertices[edge.from].position;
    const double3 to = diagram.vertices[edge.to].position +
                       latticeVectors * double3(edge.toImage.x, edge.toImage.y, edge.toImage.z);

    // The first three sites of the curve name it; the others on it, where there are any, lie on the same curve.
    const bool named = edge.siteIndices.size() >= 3 && edge.siteImages.size() >= 3;
    std::array<double3, 3> centres{};
    std::array<double, 3> siteRadii{};
    if (named)
    {
      for (std::size_t s = 0; s < 3; ++s)
      {
        const std::size_t site = edge.siteIndices[s];
        const int3 &image = edge.siteImages[s];
        networkEdge.generatorAtoms[s] = site;
        networkEdge.generatorShifts[s] = imageOfAtom(site, image);
        centres[s] = wrappedPositions[site] + latticeVectors * double3(image.x, image.y, image.z);
        siteRadii[s] = radii[site];
      }
      networkEdge.curvatureType = classifyTripletEdge(centres, siteRadii);
    }

    // the arc as a line of points with their clearances, each with where it falls along the chord
    std::vector<std::pair<double, std::pair<double3, double>>> samples;
    samples.reserve(steps + 2);
    samples.push_back({0.0, {from, diagram.vertices[edge.from].radius}});
    if (named)
    {
      for (std::size_t s = 1; s < steps; ++s)
      {
        const double parameter = static_cast<double>(s) / static_cast<double>(steps);
        const std::optional<SKApolloniusTangentSphere> point =
            skApolloniusTrisectorPoint(centres, siteRadii, from, to, parameter, true);
        if (point.has_value()) samples.push_back({parameter, {point->centre, point->radius}});
      }
    }
    samples.push_back({1.0, {to, diagram.vertices[edge.to].radius}});

    // The narrowest point, unless it is one of the ends. Along a chord of no length, that of a curve leaving a
    // vertex and returning to it, it goes in the middle.
    {
      const double3 chord = to - from;
      const double chordSquared = chord.length_squared();
      const double along =
          chordSquared > 1.0e-24 ? double3::dot(edge.bottleneckPosition - from, chord) / chordSquared : 0.5;
      const bool atAnEnd = (edge.bottleneckPosition - from).length_squared() < 1.0e-18 ||
                           (edge.bottleneckPosition - to).length_squared() < 1.0e-18;
      if (!atAnEnd)
      {
        std::size_t place = 1;
        while (place + 1 < samples.size() && samples[place].first < along) ++place;
        samples.insert(samples.begin() + static_cast<std::ptrdiff_t>(place),
                       {along, {edge.bottleneckPosition, edge.bottleneckRadius}});
      }
    }

    networkEdge.polylinePoints.reserve(samples.size());
    networkEdge.polylineClearances.reserve(samples.size());
    for (const auto &sample : samples)
    {
      networkEdge.polylinePoints.push_back(sample.second.first);
      networkEdge.polylineClearances.push_back(sample.second.second);
    }

    networkEdgeOf[e] = net.edges.size();
    net.edges.push_back(std::move(networkEdge));
  }

  net.faces.reserve(diagram.faces.size());
  for (const SKApolloniusFace &face : diagram.faces)
  {
    ApolloniusFace networkFace;
    networkFace.atomA = face.site1;
    networkFace.atomB = face.site2;
    // (the second site as seen from the first, both as passed)
    networkFace.periodicShiftB = int3(face.site2Image.x - wrapShifts[face.site2].x + wrapShifts[face.site1].x,
                                      face.site2Image.y - wrapShifts[face.site2].y + wrapShifts[face.site1].y,
                                      face.site2Image.z - wrapShifts[face.site2].z + wrapShifts[face.site1].z);
    std::set<std::size_t> faceVertices;
    for (std::size_t edgeIndex : face.edgeIndices)
    {
      if (edgeIndex >= networkEdgeOf.size() || networkEdgeOf[edgeIndex] == noEdge) continue;
      networkFace.edgeIndices.push_back(networkEdgeOf[edgeIndex]);
      faceVertices.insert(diagram.edges[edgeIndex].from);
      faceVertices.insert(diagram.edges[edgeIndex].to);
    }
    networkFace.vertexIndices.assign(faceVertices.begin(), faceVertices.end());
    net.faces.push_back(std::move(networkFace));
  }

  net.cells.resize(atomCount);
  for (std::size_t i = 0; i < atomCount; ++i) net.cells[i].atomIndex = i;
  for (const SKApolloniusCell &cell : diagram.cells)
  {
    if (cell.siteIndex >= atomCount) continue;
    net.cells[cell.siteIndex].faceIndices = cell.faceIndices;
    net.cells[cell.siteIndex].vertexIndices = cell.vertexIndices;
  }

  return net;
}
