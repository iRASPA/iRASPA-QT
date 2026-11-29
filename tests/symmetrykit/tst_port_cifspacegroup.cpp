// Tests of how the CIF reader of the Qt port settles the space-group setting of a file, and of the CIF symmetry
// operation parser, after the port of the raspa3 fixes (run through raspa3testshim.h).

#include "raspa3testshim.h"

#include <optional>
#include <vector>

#include <QFile>
#include <QString>
#include <QtMath>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUrl>

#include <mathkit.h>
#include <symmetrykit.h>
#include "skcifsymmetryoperationparser.h"
#include "skseitzmatrix.h"

namespace
{
// the Hall number the CIF reader gives a file with these lines
std::optional<int> hallNumberOfCIF(const QString& cif)
{
  QTemporaryDir directory;
  if (!directory.isValid()) return std::nullopt;
  const QString path = directory.filePath(QString("structure.cif"));
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return std::nullopt;
  QTextStream out(&file);
  out << cif;
  file.close();

  SKCIFParser parser = SKCIFParser(QUrl::fromLocalFile(path), false, false, CharacterSet::whitespaceAndNewlineCharacterSet());
  parser.startParsing();
  return parser.spaceGroupHallNumber();
}

// the operations of a setting as a CIF lists them, optionally all moved to another origin
QString symmetryLoop(int hallNumber, double3 originShift = double3(0.0, 0.0, 0.0))
{
  const auto component = [](int x, int y, int z, double t)
  {
    QString text;
    const auto term = [&text](int coefficient, const char* name)
    {
      if (coefficient == 0) return;
      text += (coefficient > 0 ? (text.isEmpty() ? "" : "+") : "-");
      text += name;
    };
    term(x, "x");
    term(y, "y");
    term(z, "z");
    t -= std::floor(t);
    if (t > 1e-9) text += "+" + QString::number(t, 'f', 5);
    return text;
  };
  QString loop = "loop_\n_symmetry_equiv_pos_as_xyz\n";
  for (const SKSeitzIntegerMatrix& m : SKSpaceGroup(hallNumber).spaceGroupSetting().fullSeitzMatrices().operations)
  {
    // x -> R (x + s) + t - s
    const double3 t = double3(m.translation.x / 24.0, m.translation.y / 24.0, m.translation.z / 24.0) +
                      m.rotation * originShift - originShift;
    const union int3x3& r = m.rotation.int3x3;
    loop += "'" + component(r.m11, r.m12, r.m13, t.x) + "," + component(r.m21, r.m22, r.m23, t.y) + "," +
            component(r.m31, r.m32, r.m33, t.z) + "'\n";
  }
  return loop;
}

const char* const orthorhombicCell =
    "_cell_length_a 5.0\n_cell_length_b 6.0\n_cell_length_c 7.0\n"
    "_cell_angle_alpha 90.0\n_cell_angle_beta 90.0\n_cell_angle_gamma 90.0\n";
const char* const cubicCell =
    "_cell_length_a 10.0\n_cell_length_b 10.0\n_cell_length_c 10.0\n"
    "_cell_angle_alpha 90.0\n_cell_angle_beta 90.0\n_cell_angle_gamma 90.0\n";
const char* const atomLoop =
    "loop_\n_atom_site_label\n_atom_site_type_symbol\n_atom_site_fract_x\n_atom_site_fract_y\n_atom_site_fract_z\n"
    "Si1 Si 0.1234 0.2345 0.3456\n";
}  // namespace

// The operations listed in a file say which setting its coordinates are in: P b n m (Hall 294) under the number of
// its group, whose first setting is P n m a (Hall 292).
TEST(PortCifSpaceGroup, ListedOperationsSelectTheSettingOfTheGroup)
{
  const std::optional<int> hall = hallNumberOfCIF(QString("data_test\n") + orthorhombicCell +
                                                  "_symmetry_Int_Tables_number 62\n" + symmetryLoop(294) + atomLoop);
  EXPECT_EQ(hall, std::optional<int>(294));
}

// Both origin choices of F d -3 m are read as listed, whatever the Hermann-Mauguin symbol alone would give.
TEST(PortCifSpaceGroup, ListedOperationsSelectTheOriginChoice)
{
  for (const int listed : {525, 526})
  {
    const std::optional<int> hall = hallNumberOfCIF(QString("data_test\n") + cubicCell +
                                                    "_symmetry_space_group_name_H-M 'F d -3 m'\n" +
                                                    symmetryLoop(listed) + atomLoop);
    EXPECT_EQ(hall, std::optional<int>(listed)) << listed;
  }
}

// A Hall symbol names one setting and is the answer, also under the CIF2 tag.
TEST(PortCifSpaceGroup, HallSymbolIsTheAnswer)
{
  for (const char* tag : {"_symmetry_space_group_name_Hall", "_space_group_name_Hall", "_space_group.name_Hall"})
  {
    const std::optional<int> hall = hallNumberOfCIF(QString("data_test\n") + orthorhombicCell + tag +
                                                    " '-P 2c 2ab'\n" + symmetryLoop(294) + atomLoop);
    ASSERT_TRUE(hall.has_value()) << tag;
    EXPECT_EQ(SKSpaceGroup(*hall).spaceGroupSetting().HallString().simplified(), QString("-P 2c 2ab")) << tag;
  }
}

// Operations that are those of no tabulated setting exactly (P m m a about another origin) still give the group:
// the search that allows an origin shift and a change of basis is the fallback.
TEST(PortCifSpaceGroup, OperationsAboutAnotherOriginGiveTheGroup)
{
  const int pmma = SKSpaceGroupDataBase::spaceGroupHallData[51].front();
  const std::optional<int> hall = hallNumberOfCIF(QString("data_test\n") + orthorhombicCell +
                                                  symmetryLoop(pmma, double3(0.1, 0.0, 0.2)) + atomLoop);
  ASSERT_TRUE(hall.has_value());
  EXPECT_EQ(SKSpaceGroup(*hall).spaceGroupSetting().number(), 51);
}

// A setting qualifier after the Hermann-Mauguin symbol selects the setting.
TEST(PortCifSpaceGroup, HermannMauguinQualifierSelectsTheSetting)
{
  EXPECT_EQ(hallNumberOfCIF(QString("data_test\n") + cubicCell + "_symmetry_space_group_name_H-M 'F d -3 m :1'\n" + atomLoop),
            std::optional<int>(525));
  EXPECT_EQ(hallNumberOfCIF(QString("data_test\n") + cubicCell + "_symmetry_space_group_name_H-M 'F d -3 m :2'\n" + atomLoop),
            std::optional<int>(526));
}

// The port's integer parser reads what SKSpaceGroup::parseCifSymmetryOperation reads, in 24ths, and refuses the rest.
TEST(PortCifSpaceGroup, IntegerOperationParserFollowsTheSymmetryOperationParser)
{
  const std::optional<SKSeitzIntegerMatrix> decimal = SKCIFSymmetryOperationParser::parse("x-y, x, z+0.33333");
  ASSERT_TRUE(decimal.has_value());
  EXPECT_EQ(decimal->translation.z, 8);
  EXPECT_EQ(decimal->rotation.int3x3.m12, -1);
  const std::optional<SKSeitzIntegerMatrix> negative = SKCIFSymmetryOperationParser::parse("'-x, y-1/4, -z+3/4'");
  ASSERT_TRUE(negative.has_value());
  EXPECT_EQ(negative->translation.y, 18);
  EXPECT_EQ(negative->translation.z, 18);
  for (const char* expression : {"xx,y,z", "x1/2,y,z", "x,x,x", "x,y,z,", "2x,y,z", "x,,z", ""})
  {
    EXPECT_FALSE(SKCIFSymmetryOperationParser::parse(expression).has_value()) << expression;
  }
  EXPECT_FALSE(SKCIFSymmetryOperationParser::parseOperations({"x,y,z", "x,x,x"}).has_value());
}

// The stored transformation matrices are spelled out in the table: none is the zero matrix that a copy of a not yet
// initialized named constant would be.
TEST(PortCifSpaceGroup, DatabaseTransformationsAreInitialized)
{
  for (int hallNumber = 1; hallNumber <= 530; ++hallNumber)
  {
    EXPECT_NE(SKSpaceGroupDataBase::spaceGroupData[hallNumber].transformationMatrix().determinant(), 0) << hallNumber;
  }
}
