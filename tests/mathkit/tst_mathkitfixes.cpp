#include <mathkit.h>
#include <ring.h>
#include <marchingcubes.h>
#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <vector>
#include "tst_mathkitfixes.h"

void MathKitFixes::double3_fract_stays_below_one()
{
  // x - floor(x) rounds to 1.0 for a tiny negative x; the member and the static form agree bit for bit
  for (double value : {-5e-17, -1e-300, 0.0, 0.25, 1.0, -1.0, 2.75, -2.75, 1.0 - 1e-16, 1e-17, 0.5, 1.5, -0.5})
  {
    const double3 v(value, -value, value + 0.5);
    const double3 s = double3::fract(v);
    const double3 m = v.fract();
    for (int i = 0; i < 3; i++)
    {
      QVERIFY(s[i] >= 0.0);
      QVERIFY(s[i] < 1.0);
      QCOMPARE(m[i], s[i]);
    }
  }
  QCOMPARE(double3::fract(double3(1.5, -0.25, 3.0)).x, 0.5);
  QCOMPARE(double3::fract(double3(1.5, -0.25, 3.0)).y, 0.75);
  QCOMPARE(double3::fract(double3(1.5, -0.25, 3.0)).z, 0.0);
  // the member used to take x - rint(x), which left 0.5 for 1.5 but 1.0 for a component rounding to it
  QCOMPARE(double3(1.5, -0.25, 3.0).fract().x, 0.5);
}

void MathKitFixes::float3_fract_stays_below_one()
{
  for (float value : {-5e-9f, -1e-30f, 0.0f, 0.25f, 1.0f, -1.0f, 2.75f, -2.75f, 1.5f})
  {
    float3 v(value, -value, value + 0.5f);
    const float3 s = v.fract();
    for (int i = 0; i < 3; i++)
    {
      QVERIFY(s[i] >= 0.0f);
      QVERIFY(s[i] < 1.0f);
    }
  }
  QCOMPARE(float3(1.5f, -0.25f, 3.0f).fract().x, 0.5f);
  QCOMPARE(float3(1.5f, -0.25f, 3.0f).fract().y, 0.75f);
}

void MathKitFixes::double3_normalized_returns_a_copy()
{
  const double3 v(3.0, 0.0, 4.0);
  const double3 n = v.normalized();
  QCOMPARE(v.x, 3.0);
  QCOMPARE(v.z, 4.0);
  QCOMPARE(n.x, 0.6);
  QCOMPARE(n.y, 0.0);
  QCOMPARE(n.z, 0.8);
}

void MathKitFixes::double3_zero_vector_normalizes_to_zero()
{
  const double3 zero(0.0, 0.0, 0.0);
  const double3 a = double3::normalize(zero);
  const double3 b = zero.normalized();
  double3 c = zero;
  c.normalise();
  for (int i = 0; i < 3; i++)
  {
    QCOMPARE(a[i], 0.0);
    QCOMPARE(b[i], 0.0);
    QCOMPARE(c[i], 0.0);
  }
  QCOMPARE(double3::normalize(double3(0.0, 2.0, 0.0)).y, 1.0);
}

void MathKitFixes::double3_keyhash_and_keyequal_are_consistent()
{
  // keys that compare equal must hash equal: the comparison is exact, as the hash is
  const double3 a(0.1, 0.2, 0.3);
  const double3 b(0.1 + 5e-4, 0.2, 0.3);
  QVERIFY(double3::KeyEqual()(a, a));
  QVERIFY(!double3::KeyEqual()(a, b));
  QCOMPARE(double3::KeyHash()(a), double3::KeyHash()(double3(0.1, 0.2, 0.3)));
  // the earlier hash, h1 ^ (h2 << 1) ^ h3, gave (a, b, c) and (c, b, a) the same value
  QVERIFY(double3::KeyHash()(double3(1.0, 2.0, 3.0)) != double3::KeyHash()(double3(3.0, 2.0, 1.0)));

  std::unordered_set<double3, double3::KeyHash, double3::KeyEqual> set;
  set.insert(a);
  set.insert(double3(0.1, 0.2, 0.3));
  set.insert(b);
  QCOMPARE(set.size(), size_t(2));
}

void MathKitFixes::bool3_indices_are_its_components()
{
  const bool3 initial;
  QVERIFY(!initial.x && !initial.y && !initial.z);
  bool3 b(true, false, true);
  QVERIFY(b[0] && !b[1] && b[2]);
  b[1] = true;
  QVERIFY(b.y);
  b.b[0] = false;
  QVERIFY(!b.x);
  QCOMPARE(sizeof(bool3), size_t(3));
}

void MathKitFixes::normalise_divides_by_the_four_dimensional_length()
{
  double4 d(1.0, 2.0, 2.0, 4.0);
  d.normalise();
  QCOMPARE(d.x, 0.2);
  QCOMPARE(d.y, 0.4);
  QCOMPARE(d.z, 0.4);
  QCOMPARE(d.w, 0.8);

  float4 f(1.0f, 2.0f, 2.0f, 4.0f);
  f.normalise();
  QCOMPARE(f.x, 0.2f);
  QCOMPARE(f.y, 0.4f);
  QCOMPARE(f.z, 0.4f);
  QCOMPARE(f.w, 0.8f);
}

void MathKitFixes::four_vector_subtraction_subtracts_every_component()
{
  float4 f(5.0f, 6.0f, 7.0f, 8.0f);
  f -= float4(1.0f, 2.0f, 3.0f, 4.0f);
  QCOMPARE(f.x, 4.0f);
  QCOMPARE(f.y, 4.0f);
  QCOMPARE(f.z, 4.0f);
  QCOMPARE(f.w, 4.0f);

  double4 d(5.0, 6.0, 7.0, 8.0);
  d -= double4(1.0, 2.0, 3.0, 4.0);
  QCOMPARE(d.x, 4.0);
  QCOMPARE(d.y, 4.0);
  QCOMPARE(d.z, 4.0);
  QCOMPARE(d.w, 4.0);
}

void MathKitFixes::four_by_four_transpose_swaps_every_element()
{
  double4x4 d;
  float4x4 f;
  for (int column = 0; column < 4; column++)
  {
    for (int row = 0; row < 4; row++)
    {
      d[column][row] = 10.0 * column + row;
      f[column][row] = 10.0f * column + row;
    }
  }
  const double4x4 dt = d.transpose();
  const float4x4 ft = f.transpose();
  for (int column = 0; column < 4; column++)
  {
    for (int row = 0; row < 4; row++)
    {
      QCOMPARE(dt[column][row], d[row][column]);
      QCOMPARE(ft[column][row], f[row][column]);
    }
  }
}

void MathKitFixes::float3x3_subscript_writes_into_the_matrix()
{
  float3x3 m;
  m[1] = float3(1.0f, 2.0f, 3.0f);
  m[2].y = 7.0f;
  QCOMPARE(m.m12, 1.0f);
  QCOMPARE(m.m22, 2.0f);
  QCOMPARE(m.m32, 3.0f);
  QCOMPARE(m.m23, 7.0f);
}

void MathKitFixes::float4x4_not_equal()
{
  float4x4 a;
  float4x4 b;
  for (int column = 0; column < 4; column++)
  {
    for (int row = 0; row < 4; row++)
    {
      a[column][row] = float(column == row);
      b[column][row] = float(column == row);
    }
  }
  QVERIFY(!(a != b));
  b.m23 = 0.5f;
  QVERIFY(a != b);
}

void MathKitFixes::zero_quaternion_is_the_identity_rotation()
{
  const simd_quatd zero(0.0, 0.0, 0.0, 0.0);

  const simd_quatd normalized = zero.normalized();
  QCOMPARE(normalized.ix, 0.0);
  QCOMPARE(normalized.iy, 0.0);
  QCOMPARE(normalized.iz, 0.0);
  QCOMPARE(normalized.r, 0.0);

  simd_quatd q = zero;
  const double3 angles = q.EulerAngles();
  QCOMPARE(angles.x, 0.0);
  QCOMPARE(angles.y, 0.0);
  QCOMPARE(angles.z, 0.0);

  const double3x3 d(zero);
  const float3x3 f(zero);
  const double4x4 d4 = double4x4::Rotationdouble4x4FromQuaternion(zero);
  const float4x4 f4 = float4x4::Rotationfloat4x4FromQuaternion(zero);
  for (int column = 0; column < 3; column++)
  {
    for (int row = 0; row < 3; row++)
    {
      QCOMPARE(d[column][row], column == row ? 1.0 : 0.0);
      QCOMPARE(f[column][row], column == row ? 1.0f : 0.0f);
      QCOMPARE(d4[column][row], column == row ? 1.0 : 0.0);
      QCOMPARE(f4[column][row], column == row ? 1.0f : 0.0f);
    }
  }

  // a unit quaternion is unaffected: a quarter turn about z takes x to y
  const double3x3 quarter(simd_quatd(0.0, 0.0, std::sqrt(0.5), std::sqrt(0.5)));
  const double3 image = quarter * double3(1.0, 0.0, 0.0);
  QVERIFY(std::fabs(image.x) < 1e-14);
  QVERIFY(std::fabs(image.y - 1.0) < 1e-14);
  QVERIFY(std::fabs(image.z) < 1e-14);
}

void MathKitFixes::axis_angle_quaternion_of_a_non_unit_axis_is_a_rotation()
{
  const simd_quatd q = simd_quatd::fromAxisAngle(M_PI / 2.0, double3(0.0, 0.0, 5.0));
  QVERIFY(std::fabs(q.ix * q.ix + q.iy * q.iy + q.iz * q.iz + q.r * q.r - 1.0) < 1e-14);
  QVERIFY(std::fabs(q.iz - std::sqrt(0.5)) < 1e-14);
  QVERIFY(std::fabs(q.r - std::sqrt(0.5)) < 1e-14);

  // the zero axis is no rotation
  const simd_quatd identity = simd_quatd::fromAxisAngle(1.0, double3(0.0, 0.0, 0.0));
  QCOMPARE(identity.ix, 0.0);
  QCOMPARE(identity.iy, 0.0);
  QCOMPARE(identity.iz, 0.0);
  QCOMPARE(identity.r, 1.0);
}

void MathKitFixes::double3x3_inverse()
{
  const double3x3 m(double3(2.0, 1.0, 0.0), double3(0.5, 3.0, 1.0), double3(-1.0, 0.25, 4.0));
  const double3x3 products[3] = {m * m.inverse(), m * double3x3::inverse(m),
                                 m.transpose() * double3x3(m).inversetranpose()};
  for (const double3x3 &product : products)
  {
    for (int column = 0; column < 3; column++)
    {
      for (int row = 0; row < 3; row++)
      {
        QVERIFY(std::fabs(product[column][row] - (column == row ? 1.0 : 0.0)) < 1e-14);
      }
    }
  }
}

void MathKitFixes::double3x3_cell_parameters_have_exact_zeros_for_right_angles()
{
  const double rightAngle = 90.0 * M_PI / 180.0;
  QCOMPARE(double3x3::cosCellAngle(rightAngle), 0.0);
  QCOMPARE(double3x3::sinCellAngle(rightAngle), 1.0);

  const double3x3 orthorhombic = double3x3::fromCellParameters(10.0, 20.0, 30.0, rightAngle, rightAngle, rightAngle);
  for (int column = 0; column < 3; column++)
  {
    for (int row = 0; row < 3; row++)
    {
      QCOMPARE(orthorhombic[column][row], column == row ? 10.0 * (column + 1) : 0.0);
    }
  }

  // a general cell reproduces its lengths and angles
  const double alpha = 80.0 * M_PI / 180.0, beta = 95.0 * M_PI / 180.0, gamma = 110.0 * M_PI / 180.0;
  const double3x3 triclinic = double3x3::fromCellParameters(5.0, 6.0, 7.0, alpha, beta, gamma);
  QVERIFY(std::fabs(triclinic[0].length() - 5.0) < 1e-12);
  QVERIFY(std::fabs(triclinic[1].length() - 6.0) < 1e-12);
  QVERIFY(std::fabs(triclinic[2].length() - 7.0) < 1e-12);
  QVERIFY(std::fabs(std::acos(double3::dot(triclinic[1], triclinic[2]) / 42.0) - alpha) < 1e-12);
  QVERIFY(std::fabs(std::acos(double3::dot(triclinic[0], triclinic[2]) / 35.0) - beta) < 1e-12);
  QVERIFY(std::fabs(std::acos(double3::dot(triclinic[0], triclinic[1]) / 30.0) - gamma) < 1e-12);

  // angles that cannot close a cell give a flat cell instead of the NaN of a negative square root
  const double3x3 flat = double3x3::fromCellParameters(1.0, 1.0, 1.0, 10.0 * M_PI / 180.0, rightAngle, rightAngle + 0.5);
  QVERIFY(std::isfinite(flat[2].z));
}

void MathKitFixes::stream_operators_separate_the_components()
{
  std::stringstream doubleStream;
  doubleStream << double2(1.5, 2.5);
  QCOMPARE(doubleStream.str(), std::string("1.5,2.5"));
  double2 d;
  doubleStream >> d;
  QCOMPARE(d.x, 1.5);
  QCOMPARE(d.y, 2.5);

  std::stringstream floatStream;
  floatStream << float2(1.5f, 2.5f);
  QCOMPARE(floatStream.str(), std::string("1.5,2.5"));
  float2 f;
  floatStream >> f;
  QCOMPARE(f.x, 1.5f);
  QCOMPARE(f.y, 2.5f);

  double4x4 m;
  float4x4 n;
  for (int column = 0; column < 4; column++)
  {
    for (int row = 0; row < 4; row++)
    {
      m[column][row] = 4 * column + row + 1;
      n[column][row] = float(4 * column + row + 1);
    }
  }
  std::stringstream matrixStream;
  matrixStream << m;
  QCOMPARE(matrixStream.str(), std::string("1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16"));
  std::stringstream floatMatrixStream;
  floatMatrixStream << n;
  QCOMPARE(floatMatrixStream.str(), std::string("1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16"));
}

void MathKitFixes::int3x3_from_a_value_is_diagonal()
{
  const int3x3 m(5);
  for (int i = 0; i < 9; ++i)
  {
    QCOMPARE(m.m[i], (i % 4 == 0) ? 5 : 0);
  }
  const int3x3 zero;
  for (int i = 0; i < 9; ++i)
  {
    QCOMPARE(zero.m[i], 0);
  }
}

void MathKitFixes::ring_floor_division_and_modulo_round_down_and_accept_a_zero_divisor()
{
  QCOMPARE(Ring::floorDivision(7, 2), 3);
  QCOMPARE(Ring::floorDivision(-7, 2), -4);
  QCOMPARE(Ring::floorDivision(7, -2), -4);
  QCOMPARE(Ring::floorDivision(-7, -2), 3);
  QCOMPARE(Ring::floorDivision(-8, 2), -4);
  QCOMPARE(Ring::modulo(7, 2), 1);
  QCOMPARE(Ring::modulo(-7, 2), 1);
  QCOMPARE(Ring::modulo(7, -2), -1);
  QCOMPARE(Ring::modulo(-7, -2), -1);
  QCOMPARE(Ring::modulo(-8, 2), 0);

  // a zero divisor used to cast an infinite double to int; it gives 0, as divisionModulo does
  QCOMPARE(Ring::floorDivision(5, 0), 0);
  QCOMPARE(Ring::modulo(5, 0), 0);
  QVERIFY(Ring::divisionModulo(5, 0) == std::make_pair(0, 0));
}

void MathKitFixes::ring_matrix_from_nested_data_drops_entries_beyond_its_size()
{
  // an extra column in the last row, and an extra row, used to index past the storage
  const RingMatrix extraColumn(2, 2, {{1, 2}, {3, 4, 5}});
  QVERIFY(extraColumn == RingMatrix(2, 2, {{1, 2}, {3, 4}}));
  const RingMatrix extraRow(2, 2, {{1, 2}, {3, 4}, {5, 6}});
  QVERIFY(extraRow == RingMatrix(2, 2, {{1, 2}, {3, 4}}));
}

void MathKitFixes::hermite_and_smith_normal_forms_transform_the_matrix()
{
  // a rank-deficient (rank one) and a full-rank matrix with more rows than the rank or equal to it
  for (const RingMatrix &input : {RingMatrix(3, 2, {{2, 4}, {1, 2}, {3, 6}}), RingMatrix(2, 2, {{2, 1}, {1, 3}}),
                                  RingMatrix(3, 3, {{2, 0, 1}, {4, 1, 3}, {6, 1, 4}})})
  {
    RingMatrix A = input;
    const std::tuple<RingMatrix, RingMatrix, std::vector<int>> hermite = A.HermiteNormalForm();
    const RingMatrix TA = std::get<0>(hermite) * input;
    for (int i = 0; i < input.rows(); ++i)
    {
      for (int j = 0; j < input.columns(); ++j)
      {
        QCOMPARE(TA(i, j), std::get<1>(hermite)(i, j));
      }
    }

    RingMatrix B = input;
    const std::tuple<RingMatrix, RingMatrix, RingMatrix> smith = B.SmithNormalForm();
    const RingMatrix UAV = std::get<0>(smith) * input * std::get<1>(smith);
    for (int i = 0; i < input.rows(); ++i)
    {
      for (int j = 0; j < input.columns(); ++j)
      {
        QCOMPARE(UAV(i, j), std::get<2>(smith)(i, j));
        if (i != j) QCOMPARE(std::get<2>(smith)(i, j), 0);
      }
    }
  }
}

void MathKitFixes::hermite_and_smith_normal_forms_of_large_entries_keep_the_rank()
{
  // 65536 * 65536 wraps to 0 in int, so the rank test of the second column used to see a dependent column
  const RingMatrix input(2, 2, {{65536, 0}, {0, 65536}});
  RingMatrix A = input;
  const std::tuple<RingMatrix, RingMatrix, std::vector<int>> hermite = A.HermiteNormalForm();
  QVERIFY(std::get<2>(hermite) == (std::vector<int>{0, 1}));
  QVERIFY(std::get<0>(hermite) * input == std::get<1>(hermite));
  QVERIFY(std::get<1>(hermite) == input);

  RingMatrix B = input;
  const std::tuple<RingMatrix, RingMatrix, RingMatrix> smith = B.SmithNormalForm();
  QVERIFY(std::get<0>(smith) * input * std::get<1>(smith) == std::get<2>(smith));
  QVERIFY(std::get<2>(smith) == input);
}

// the determinant of an integer matrix, by elimination with partial pivoting in doubles
static double determinant(const RingMatrix &matrix)
{
  const int n = matrix.rows();
  std::vector<double> a(n * n);
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++) a[i * n + j] = matrix(i, j);
  double result = 1.0;
  for (int column = 0; column < n; column++)
  {
    int pivot = column;
    for (int row = column + 1; row < n; row++)
      if (std::fabs(a[row * n + column]) > std::fabs(a[pivot * n + column])) pivot = row;
    if (std::fabs(a[pivot * n + column]) < 1e-9) return 0.0;
    if (pivot != column)
    {
      for (int j = 0; j < n; j++) std::swap(a[pivot * n + j], a[column * n + j]);
      result = -result;
    }
    result *= a[column * n + column];
    for (int row = column + 1; row < n; row++)
    {
      const double factor = a[row * n + column] / a[column * n + column];
      for (int j = column; j < n; j++) a[row * n + j] -= factor * a[column * n + j];
    }
  }
  return result;
}

void MathKitFixes::hermite_and_smith_transformations_are_unimodular()
{
  // The transformations must be invertible over the integers (determinant +1 or -1), also for a matrix that is
  // rank deficient: the 9 x 3 systems of the origin-shift search usually are. The zero matrix used to get a
  // zero transformation.
  for (int rank = 0; rank <= 3; rank++)
  {
    for (int count = 0; count < 200; count++)
    {
      RingMatrix m(9, 3, 0);
      if (rank > 0)
      {
        m = RingMatrix::createRandomRingMatrix(9, rank, 2) * RingMatrix::createRandomRingMatrix(rank, 3, 2);
      }

      RingMatrix A = m;
      const std::tuple<RingMatrix, RingMatrix, std::vector<int>> hermite = A.HermiteNormalForm();
      QVERIFY(std::get<0>(hermite) * m == std::get<1>(hermite));
      QVERIFY(std::fabs(std::fabs(determinant(std::get<0>(hermite))) - 1.0) < 1e-6);

      RingMatrix B = m;
      const std::tuple<RingMatrix, RingMatrix, RingMatrix> smith = B.SmithNormalForm();
      QVERIFY(std::get<0>(smith) * m * std::get<1>(smith) == std::get<2>(smith));
      QVERIFY(std::fabs(std::fabs(determinant(std::get<0>(smith))) - 1.0) < 1e-6);
      QVERIFY(std::fabs(std::fabs(determinant(std::get<1>(smith))) - 1.0) < 1e-6);
      for (int i = 0; i < 9; i++)
        for (int j = 0; j < 3; j++)
          if (i != j) QCOMPARE(std::get<2>(smith)(i, j), 0);
    }
  }
}

void MathKitFixes::random_ring_matrix_spans_both_signs()
{
  // the entries used to be drawn from [-limit, -1] only
  const RingMatrix m = RingMatrix::createRandomRingMatrix(20, 20, 3);
  bool negative = false, positive = false;
  for (int i = 0; i < 20; i++)
  {
    for (int j = 0; j < 20; j++)
    {
      QVERIFY(m(i, j) >= -3 && m(i, j) <= 3);
      negative = negative || m(i, j) < 0;
      positive = positive || m(i, j) > 0;
    }
  }
  QVERIFY(negative);
  QVERIFY(positive);
}

void MathKitFixes::matrix_products_refuse_mismatched_shapes()
{
  // a 2 x 3 times a 2 x 2 used to read the right factor past its storage
  const Matrix wide(2, 3, 1.0);
  const Matrix square(2, 2, 1.0);
  const RingMatrix ringWide(2, 3, 1);
  const RingMatrix ringSquare(2, 2, 1);
  QVERIFY_THROWS_EXCEPTION(std::invalid_argument, wide * square);
  QVERIFY_THROWS_EXCEPTION(std::invalid_argument, ringWide * ringSquare);
  QVERIFY_THROWS_EXCEPTION(std::invalid_argument, ringWide * square);
  QVERIFY_THROWS_EXCEPTION(std::invalid_argument, wide * ringSquare);

  // matching shapes multiply as before
  const RingMatrix ringTall(3, 2, 2);
  const Matrix tall(3, 2, 2.0);
  QVERIFY(ringWide * ringTall == RingMatrix(2, 2, 6));
  const Matrix products[3] = {wide * tall, ringWide * tall, wide * ringTall};
  for (const Matrix &product : products)
  {
    QCOMPARE(product.rows(), 2);
    QCOMPARE(product.columns(), 2);
    for (int i = 0; i < 2; i++)
    {
      for (int j = 0; j < 2; j++)
      {
        QCOMPARE(product(i, j), 6.0);
      }
    }
  }
}

void MathKitFixes::ring_matrix_products_refuse_to_overflow()
{
  const RingMatrix large(1, 1, {{70000}});
  QVERIFY_THROWS_EXCEPTION(std::overflow_error, static_cast<void>(large * large));
  const RingMatrix fits(1, 1, {{40000}});
  QCOMPARE((fits * fits)(0, 0), 1600000000);
}

void MathKitFixes::matrix_keeps_a_fractional_initial_value()
{
  // the initial value was taken as an int
  const Matrix m(2, 2, 0.5);
  QCOMPARE(m(0, 0), 0.5);
  QCOMPARE(m(1, 1), 0.5);
}

void MathKitFixes::marching_cubes_second_run_does_not_append_to_the_first()
{
  // the distance from the centre of a 12^3 grid, so isosurfaces are spheres
  const int n = 12;
  MarchingCubes cubes(n, n, n);
  cubes.init_all();
  for (int k = 0; k < n; ++k)
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i)
      {
        double x = static_cast<double>(i) - 5.5;
        double y = static_cast<double>(j) - 5.5;
        double z = static_cast<double>(k) - 5.5;
        cubes.set_data(real(std::sqrt(x * x + y * y + z * z)), i, j, k);
      }

  cubes.run(3.0);
  const int vertices = cubes.nverts();
  const int triangles = cubes.ntrigs();
  QVERIFY(triangles > 0);

  cubes.run(3.0);
  QCOMPARE(cubes.nverts(), vertices);
  QCOMPARE(cubes.ntrigs(), triangles);

  // a smaller sphere on the same instance has fewer triangles, and every triangle refers to a current vertex
  cubes.run(2.0);
  QVERIFY(cubes.ntrigs() < triangles);
  for (int t = 0; t < cubes.ntrigs(); ++t)
  {
    QVERIFY(cubes.triangles()[t].v1 < cubes.nverts());
    QVERIFY(cubes.triangles()[t].v2 < cubes.nverts());
    QVERIFY(cubes.triangles()[t].v3 < cubes.nverts());
  }
}

void MathKitFixes::marching_cubes_degenerate_interior_test_keeps_the_vertices_finite()
{
  // a single cube with opposite corners 0 and 6 positive (case 4) whose interior-test quadratic has a == b == 0,
  // so the stationary point -b / (2a) is NaN; the components stay separated: two triangles
  MarchingCubes cubes(2, 2, 2);
  cubes.init_all();
  cubes.set_periodic(false);
  const real corner[8] = {1.0f, -1.0f, -1.0f, -3.0f, -1.0f, -3.0f, 1.0f, -1.0f};
  for (int p = 0; p < 8; ++p)
  {
    cubes.set_data(corner[p], (p ^ (p >> 1)) & 1, (p >> 1) & 1, p >> 2);
  }
  cubes.run(0.0);
  QCOMPARE(cubes.ntrigs(), 2);
  QVERIFY(cubes.nverts() > 0);
  for (int v = 0; v < cubes.nverts(); ++v)
  {
    const Vertex &vertex = cubes.vertices()[v];
    QVERIFY(std::isfinite(vertex.x) && std::isfinite(vertex.y) && std::isfinite(vertex.z));
    QVERIFY(std::isfinite(vertex.nx) && std::isfinite(vertex.ny) && std::isfinite(vertex.nz));
  }
}

void MathKitFixes::marching_cubes_periodic_single_plane_has_a_finite_gradient()
{
  // a periodic grid of one plane along x: its gradient along x used to take a remainder modulo zero; the field
  // changes sign along y, so the intersection pass evaluates gradients at every point of the plane
  MarchingCubes cubes(1, 4, 4);
  cubes.init_all();
  cubes.set_periodic(false);
  for (int k = 0; k < 4; ++k)
    for (int j = 0; j < 4; ++j) cubes.set_data(real(j) - 1.5f, 0, j, k);
  cubes.run(0.0);
  QVERIFY(cubes.nverts() > 0);
  for (int v = 0; v < cubes.nverts(); ++v)
  {
    const Vertex &vertex = cubes.vertices()[v];
    QVERIFY(std::isfinite(vertex.x) && std::isfinite(vertex.y) && std::isfinite(vertex.z));
    QVERIFY(std::isfinite(vertex.nx) && std::isfinite(vertex.ny) && std::isfinite(vertex.nz));
    QVERIFY(std::fabs(vertex.ny - 1.0f) < 1e-6f);
  }

  // the same plane declared periodic (the default): the join along x has period zero and must not be divided by
  MarchingCubes periodic(1, 4, 4);
  periodic.init_all();
  for (int k = 0; k < 4; ++k)
    for (int j = 0; j < 4; ++j) periodic.set_data(real(j) - 1.5f, 0, j, k);
  periodic.run(0.0);
  QVERIFY(periodic.nverts() > 0);
  for (int v = 0; v < periodic.nverts(); ++v)
  {
    const Vertex &vertex = periodic.vertices()[v];
    QVERIFY(std::isfinite(vertex.nx) && std::isfinite(vertex.ny) && std::isfinite(vertex.nz));
  }
}
