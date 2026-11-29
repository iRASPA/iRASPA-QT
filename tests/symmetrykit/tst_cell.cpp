#include <symmetrykit.h>
#include "tst_cell.h"

#include <cmath>
#include <vector>

namespace
{
const double pi = 3.14159265358979323846;
const double degree = pi / 180.0;

double3x3 fromCellParameters(double a, double b, double c, double alpha, double beta, double gamma)
{
  return SKCell(a, b, c, alpha, beta, gamma).unitCell();
}

bool near(double a, double b, double tolerance) { return std::fabs(a - b) <= tolerance; }
}  // namespace

void TestCell::set_box_divides_the_box_over_the_replicas()
{
  SKCell cell(10.0, 10.0, 10.0, pi / 2.0, pi / 2.0, pi / 2.0);
  cell.setMaximumReplicas(int3(1, 0, 0));  // two replicas along a
  cell.setBox(double3x3(double3(30.0, 0.0, 0.0), double3(0.0, 12.0, 0.0), double3(0.0, 0.0, 14.0)));
  QVERIFY(near(cell.unitCell().ax, 15.0, 1e-12));
  QVERIFY(near(cell.unitCell().by, 12.0, 1e-12));
  QVERIFY(near(cell.inverseUnitCell().ax, 1.0 / 15.0, 1e-12));
}

void TestCell::angle_setters_keep_the_inverse_unit_cell()
{
  SKCell cell(10.0, 11.0, 12.0, pi / 2.0, pi / 2.0, pi / 2.0);
  cell.setAlphaAngle(80.0 * degree);
  const double3x3 product = cell.unitCell() * cell.inverseUnitCell();
  QVERIFY(near(product.ax, 1.0, 1e-12));
  QVERIFY(near(product.bz, 0.0, 1e-12));
  QVERIFY(near(product.cz, 1.0, 1e-12));
}

void TestCell::left_handed_cells_have_positive_volume_widths_and_replicas()
{
  // the same box with c reversed: a negative determinant, but the volume, the distances between opposite faces
  // and the number of replicas needed for a cutoff are those of the right-handed box (they came out negative)
  const double3x3 right(double3(10.0, 0.0, 0.0), double3(2.0, 12.0, 0.0), double3(1.0, 3.0, 14.0));
  const double3x3 left(double3(10.0, 0.0, 0.0), double3(2.0, 12.0, 0.0), double3(-1.0, -3.0, -14.0));
  QVERIFY(left.determinant() < 0.0);
  SKCell rightCell(right);
  SKCell leftCell(left);

  QVERIFY(near(rightCell.volume(), 10.0 * 12.0 * 14.0, 1e-9));
  QVERIFY(near(leftCell.volume(), rightCell.volume(), 1e-9));

  const double3 rightWidths = rightCell.perpendicularWidths();
  const double3 leftWidths = leftCell.perpendicularWidths();
  QVERIFY(rightWidths.x > 0.0);
  QVERIFY(near(leftWidths.x, rightWidths.x, 1e-9));
  QVERIFY(near(leftWidths.y, rightWidths.y, 1e-9));
  QVERIFY(near(leftWidths.z, rightWidths.z, 1e-9));

  const int3 rightReplicas = rightCell.numberOfReplicas(12.0);
  const int3 leftReplicas = leftCell.numberOfReplicas(12.0);
  QCOMPARE(rightReplicas.x, 3);  // the width along a is 10, twice the cutoff is 24
  QCOMPARE(leftReplicas.x, rightReplicas.x);
  QCOMPARE(leftReplicas.y, rightReplicas.y);
  QCOMPARE(leftReplicas.z, rightReplicas.z);

  // a cell just narrower than a multiple of twice the cut-off needs one replica more (the width used to be
  // added to in the denominator, which gave one too few)
  SKCell narrow(24.0 - 5.0e-7, 30.0, 30.0, pi / 2.0, pi / 2.0, pi / 2.0);
  QCOMPARE(narrow.numberOfReplicas(12.0).x, 2);
  SKCell exact(24.0, 30.0, 30.0, pi / 2.0, pi / 2.0, pi / 2.0);
  QCOMPARE(exact.numberOfReplicas(12.0).x, 1);
}

void TestCell::cell_angles_of_collinear_axes_are_not_nan()
{
  // parallel and antiparallel axes from their vectors: the cosine rounds to within an ulp of +-1 either way
  const double overOne = std::nextafter(1.0, 2.0);
  const double3 b(0.1 * 3.0, 0.2 * 3.0, 0.3 * 3.0);
  const double3 c(0.1 * 3.0 * 10.0 * 0.37, 0.2 * 3.0 * 10.0 * 0.37, 0.3 * 3.0 * 10.0 * 0.37);
  const std::vector<double3x3> cells = {double3x3(double3(10.0, 0.0, 0.0), b, c),
                                        double3x3(double3(10.0, 0.0, 0.0), b, -1.0 * c),
                                        double3x3(double3(10.0, 0.0, 0.0), -overOne * b, b)};
  for (const double3x3& axes : cells)
  {
    const SKCell cell(axes);
    QVERIFY(!std::isnan(cell.alpha()));
    QVERIFY(!std::isnan(cell.beta()));
    QVERIFY(!std::isnan(cell.gamma()));
  }
  QVERIFY(near(SKCell(cells[0]).alpha(), 0.0, 1e-7));
  QVERIFY(near(SKCell(cells[1]).alpha(), pi, 1e-7));
}

void TestCell::angle_setters_keep_a_rotated_cell_oriented_and_setters_update_the_bounding_box()
{
  // a monoclinic cell rotated by 30 degrees about z and then 40 degrees about x
  const double3x3 canonical = fromCellParameters(10.0, 11.0, 12.0, 80.0 * degree, 90.0 * degree, 90.0 * degree);
  const double cz = std::cos(30.0 * degree), sz = std::sin(30.0 * degree);
  const double cx = std::cos(40.0 * degree), sx = std::sin(40.0 * degree);
  const double3x3 aboutZ(double3(cz, sz, 0.0), double3(-sz, cz, 0.0), double3(0.0, 0.0, 1.0));
  const double3x3 aboutX(double3(1.0, 0.0, 0.0), double3(0.0, cx, sx), double3(0.0, -sx, cx));
  const double3x3 rotation = aboutX * aboutZ;
  const double3x3 rotated = rotation * canonical;
  SKCell cell(rotated);

  // setting alpha used to put the new c axis in the canonical frame (a along x) while a and b stayed rotated, which
  // changed beta and gamma as well; now only alpha changes and the a and b axes stay where they were
  cell.setAlphaAngle(70.0 * degree);
  QVERIFY(near(cell.a(), 10.0, 1e-10));
  QVERIFY(near(cell.b(), 11.0, 1e-10));
  QVERIFY(near(cell.c(), 12.0, 1e-10));
  QVERIFY(near(cell.alpha(), 70.0 * degree, 1e-10));
  QVERIFY(near(cell.beta(), 90.0 * degree, 1e-10));
  QVERIFY(near(cell.gamma(), 90.0 * degree, 1e-10));
  QVERIFY(near((cell.unitCell()[0] - rotated[0]).length(), 0.0, 1e-10));
  QVERIFY(near((cell.unitCell()[1] - rotated[1]).length(), 0.0, 1e-10));

  // setting gamma rebuilds b and c; the cell is the rotated image of the cell with the new parameters
  cell.gamma(100.0 * degree);
  cell.setBetaAngle(85.0 * degree);
  const double3x3 expected = rotation * fromCellParameters(10.0, 11.0, 12.0, 70.0 * degree, 85.0 * degree, 100.0 * degree);
  for (int i = 0; i < 3; ++i)
  {
    QVERIFY2(near((cell.unitCell()[i] - expected[i]).length(), 0.0, 1e-9), qPrintable(QString::number(i)));
  }
  QVERIFY(near((cell.unitCell()[0] - rotated[0]).length(), 0.0, 1e-10));

  // a cell in the canonical frame stays in it, with exact zeros
  SKCell canonicalCell(10.0, 11.0, 12.0, 90.0 * degree, 90.0 * degree, 90.0 * degree);
  QCOMPARE(canonicalCell.unitCell().bx, 0.0);
  QCOMPARE(canonicalCell.unitCell().cx, 0.0);
  QCOMPARE(canonicalCell.unitCell().cy, 0.0);
  canonicalCell.setAlphaAngle(80.0 * degree);
  QCOMPARE(canonicalCell.unitCell().ay, 0.0);
  QCOMPARE(canonicalCell.unitCell().az, 0.0);
  QCOMPARE(canonicalCell.unitCell().bz, 0.0);
  QVERIFY(near(canonicalCell.alpha(), 80.0 * degree, 1e-12));

  // the bounding box followed no setter: it encloses the full cell after each of them
  SKCell box(10.0, 10.0, 10.0, 90.0 * degree, 90.0 * degree, 90.0 * degree);
  box.setMaximumReplicas(int3(1, 0, 0));
  QVERIFY(near(box.boundingBox().maximum().x, 20.0, 1e-12));
  box.setMinimumReplicaY(-1);
  QVERIFY(near(box.boundingBox().minimum().y, -10.0, 1e-12));
  box.setLengthA(5.0);
  QVERIFY(near(box.boundingBox().maximum().x, 10.0, 1e-12));
  box.c(7.0);
  QVERIFY(near(box.boundingBox().maximum().z, 7.0, 1e-12));
  box.setGammaAngle(60.0 * degree);
  QVERIFY(near((box.boundingBox().maximum() - box.enclosingBoundingBox().maximum()).length(), 0.0, 0.0));
  QVERIFY(near((box.boundingBox().minimum() - box.enclosingBoundingBox().minimum()).length(), 0.0, 0.0));
  box.setUnitCell(double3x3(double3(3.0, 0.0, 0.0), double3(0.0, 4.0, 0.0), double3(0.0, 0.0, 5.0)));
  QVERIFY(near(box.boundingBox().maximum().x, 6.0, 1e-12));
  QVERIFY(near(box.boundingBox().minimum().y, -4.0, 1e-12));
  box.setBox(double3x3(double3(8.0, 0.0, 0.0), double3(0.0, 8.0, 0.0), double3(0.0, 0.0, 8.0)));
  QVERIFY(near(box.boundingBox().maximum().x, 8.0, 1e-12));
  QVERIFY(near(box.boundingBox().minimum().y, -4.0, 1e-12));
}

void TestCell::cell_setters_constructors_and_replica_indices_stay_consistent()
{
  // the a/b/c and angle setters left the full cell (unit cell times replicas) at its old value
  SKCell cell(10.0, 10.0, 10.0, pi / 2.0, pi / 2.0, pi / 2.0);
  cell.setMaximumReplicas(int3(1, 2, 0));  // 2 x 3 x 1 replicas
  cell.a(20.0);
  QVERIFY(near(cell.box().ax, 40.0, 1e-12));
  cell.alpha(pi / 3.0);
  // the b vector is scaled by 3 replicas, the c vector (one replica along z) is the unit cell's
  QVERIFY(near(cell.box().by, 3.0 * cell.unitCell().by, 1e-12));
  QVERIFY(near(cell.box().cy, cell.unitCell().cy, 1e-12));
  QVERIFY(near(cell.box().cz, cell.unitCell().cz, 1e-12));
  QVERIFY(near((cell.box() * cell.box().inverse()).ax, 1.0, 1e-12));

  // the bounding-box and super-cell constructors left the bounding box at its default
  const SKBoundingBox box(double3(0.0, 0.0, 0.0), double3(5.0, 6.0, 7.0));
  SKCell fromBox(box);
  QVERIFY(near((fromBox.boundingBox().maximum() - double3(5.0, 6.0, 7.0)).length(), 0.0, 1e-12));
  QVERIFY(near(fromBox.boundingBox().minimum().length(), 0.0, 1e-12));
  SKCell superCell(cell, int3(0, 0, 0), int3(1, 1, 1));
  QVERIFY(near((superCell.boundingBox().maximum() - superCell.enclosingBoundingBox().maximum()).length(), 0.0, 0.0));
  QVERIFY(near((superCell.boundingBox().minimum() - superCell.enclosingBoundingBox().minimum()).length(), 0.0, 0.0));

  // The replica of an instance index. In this application the atom instances are numbered by the renderAtoms
  // loops of iRASPAKit (x slowest, z fastest), which is the order replicaFromIndex decodes; it differs from raspa3,
  // where the index is the position in the render translation list (x fastest).
  SKCell replicas(10.0, 10.0, 10.0, pi / 2.0, pi / 2.0, pi / 2.0);
  replicas.setMinimumReplicas(int3(-1, 0, 0));
  replicas.setMaximumReplicas(int3(0, 2, 3));  // 2 x 3 x 4
  QCOMPARE(replicas.totalNumberOfReplicas(), 24);
  QCOMPARE(static_cast<int>(replicas.renderTranslationVectors().size()), 24);
  int index = 0;
  for (int k1 = -1; k1 <= 0; k1++)
  {
    for (int k2 = 0; k2 <= 2; k2++)
    {
      for (int k3 = 0; k3 <= 3; k3++)
      {
        QCOMPARE(replicas.replicaFromIndex(index), int3(k1, k2, k3));
        // the index of an atom instance: the copy times the number of replicas, plus the replica
        QCOMPARE(replicas.replicaFromIndex(index + 5 * 24), int3(k1, k2, k3));
        ++index;
      }
    }
  }
  // a negative index is no negative remainder, and no replicas (a maximum below a minimum) no division by zero
  QCOMPARE(replicas.replicaFromIndex(-1), int3(0, 2, 3));
  replicas.setMaximumReplicas(int3(-2, 2, 3));
  QCOMPARE(replicas.replicaFromIndex(7), int3(-1, 0, 0));
  replicas.setBox(double3x3(double3(8.0, 0.0, 0.0), double3(0.0, 9.0, 0.0), double3(0.0, 0.0, 8.0)));
  QVERIFY(near(replicas.unitCell().ax, 8.0, 1e-12));
  QVERIFY(near(replicas.unitCell().by, 3.0, 1e-12));
}

// A triangular cell with a negative diagonal entry is not the canonical form: one turned 180 degrees about x, and a
// left-handed one, keep their orientation and handedness when an angle is set (they were rebuilt in the canonical,
// right-handed frame).
void TestCell::angle_setters_keep_flipped_and_left_handed_triangular_cells()
{
  const std::vector<double3x3> frames = {double3x3(double3(1.0, 0.0, 0.0), double3(0.0, -1.0, 0.0), double3(0.0, 0.0, -1.0)),
                                         double3x3(double3(1.0, 0.0, 0.0), double3(0.0, 1.0, 0.0), double3(0.0, 0.0, -1.0))};
  for (const double3x3& frame : frames)
  {
    SKCell cell(frame * fromCellParameters(10.0, 11.0, 12.0, 90.0 * degree, 90.0 * degree, 90.0 * degree));
    cell.setAlphaAngle(70.0 * degree);
    const double3x3 expected = frame * fromCellParameters(10.0, 11.0, 12.0, 70.0 * degree, 90.0 * degree, 90.0 * degree);
    for (int i = 0; i < 3; ++i)
    {
      QVERIFY2(near((cell.unitCell()[i] - expected[i]).length(), 0.0, 1e-9), qPrintable(QString::number(i)));
    }
    QVERIFY(near(cell.alpha(), 70.0 * degree, 1e-10));
  }
}

// The box of a planar molecule has no thickness: the cell made of it is given one, a cell without volume has no
// inverse.
void TestCell::a_flat_bounding_box_gives_a_cell_with_a_thickness()
{
  const SKBoundingBox flat(double3(0.0, 0.0, 1.0), double3(4.0, 5.0, 1.0));
  const SKCell cell(flat);
  QVERIFY(cell.volume() > 0.0);
  const double3x3 inverse = cell.inverseUnitCell();
  QVERIFY(std::isfinite(inverse.ax) && std::isfinite(inverse.by) && std::isfinite(inverse.cz));
  QVERIFY(near(cell.unitCell().ax, 4.0, 1e-12));
  QVERIFY(near(cell.unitCell().by, 5.0, 1e-12));
}

// An axis of no length has no direction to keep: it takes the axis of the canonical frame (the ratio of the lengths
// was a division by zero, and the cell not a number).
void TestCell::an_axis_without_length_takes_the_default_direction()
{
  SKCell cell(double3x3(double3(0.0, 0.0, 0.0), double3(0.0, 4.0, 0.0), double3(0.0, 0.0, 5.0)));
  cell.setLengthA(3.0);
  QVERIFY(near(cell.unitCell().ax, 3.0, 1e-12));
  QVERIFY(near(cell.unitCell().ay, 0.0, 1e-12));
  QVERIFY(near(cell.a(), 3.0, 1e-12));
  QVERIFY(near(cell.volume(), 60.0, 1e-9));
}

// The normalized fractional position is that in the unit cell, not in the box of all replicas.
void TestCell::normalized_fractional_positions_are_those_of_the_unit_cell()
{
  SKCell cell(10.0, 10.0, 10.0, pi / 2.0, pi / 2.0, pi / 2.0);
  cell.setMaximumReplicas(int3(1, 1, 1));
  const double3 s = cell.convertToNormalizedFractional(double3(12.5, -2.5, 5.0));
  QVERIFY(near(s.x, 0.25, 1e-12));
  QVERIFY(near(s.y, 0.75, 1e-12));
  QVERIFY(near(s.z, 0.5, 1e-12));
}

void TestCell::bounding_box_aspect_ratio_radius_and_transformation()
{
  // a box of no size (a point, or an empty scene) has no shape to compare: (1, 1, 1), not 0 / 0
  SKBoundingBox point(double3(1.0, 2.0, 3.0), double3(1.0, 2.0, 3.0));
  const double3 ratio = point.aspectRatio();
  QCOMPARE(ratio.x, 1.0);
  QCOMPARE(ratio.y, 1.0);
  QCOMPARE(ratio.z, 1.0);

  SKBoundingBox box(double3(0.0, 0.0, 0.0), double3(2.0, 4.0, 4.0));
  QVERIFY(near(box.aspectRatio().x, 0.5, 1e-12));
  // every corner of the box is half a diagonal from its centre
  QVERIFY(near(box.boundingSphereRadius(), 3.0, 1e-12));

  // the box follows the translation of the transformation (its centre was left where it was)
  double4x4 translation = double4x4(double4(1.0, 0.0, 0.0, 0.0), double4(0.0, 1.0, 0.0, 0.0),
                                    double4(0.0, 0.0, 1.0, 0.0), double4(10.0, 20.0, 30.0, 1.0));
  const SKBoundingBox moved = box.adjustForTransformation(translation);
  QVERIFY(near((moved.minimum() - double3(10.0, 20.0, 30.0)).length(), 0.0, 1e-12));
  QVERIFY(near((moved.maximum() - double3(12.0, 24.0, 34.0)).length(), 0.0, 1e-12));

  // a rotation about the centre of the box leaves the centre in place: a quarter turn about z swaps the extents
  double4x4 rotation = double4x4::AffinityMatrixToTransformationAroundArbitraryPoint(
      double4x4(double4(0.0, 1.0, 0.0, 0.0), double4(-1.0, 0.0, 0.0, 0.0), double4(0.0, 0.0, 1.0, 0.0),
                double4(0.0, 0.0, 0.0, 1.0)),
      box.center());
  SKBoundingBox turned = box.adjustForTransformation(rotation);
  QVERIFY(near((turned.center() - box.center()).length(), 0.0, 1e-12));
  QVERIFY(near(turned.widths().x, 4.0, 1e-12));
  QVERIFY(near(turned.widths().y, 2.0, 1e-12));
}
