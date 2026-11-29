#include <symmetrykit.h>
#include "tst_parsers.h"

#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace
{
typedef std::vector<std::tuple<double3, int, double>> AtomList;

bool near(double a, double b, double tolerance) { return std::fabs(a - b) <= tolerance; }

SKPOSCARParser poscarParser(const QString& content)
{
  return SKPOSCARParser(content, false, false, CharacterSet::whitespaceAndNewlineCharacterSet());
}

bool poscarThrows(const QString& content)
{
  try
  {
    SKPOSCARParser parser = poscarParser(content);
    parser.startParsing();
  }
  catch (const std::runtime_error&)
  {
    return true;
  }
  return false;
}

int uniqueTypeCount(const AtomList& atoms)
{
  std::set<int> types{};
  for (const std::tuple<double3, int, double>& atom : atoms) types.insert(std::get<1>(atom));
  return static_cast<int>(types.size());
}

QString poscarWith(const QString& scale, const QString& firstAtomLine, const QString& mode = QString("Direct"))
{
  return QString("comment\n") + scale + QString("\n4.0 0.0 0.0\n0.0 4.0 0.0\n0.0 0.0 4.0\nSn Cl\n1 1\n") + mode +
         QString("\n") + firstAtomLine + QString("\n0.5 0.5 0.5 T T T\n");
}

// The structure read from a CIF with the given content (the reader takes a file).
std::shared_ptr<SKStructure> readCIF(const QString& content)
{
  QTemporaryDir directory;
  if (!directory.isValid()) return nullptr;
  const QString path = directory.filePath(QString("test.cif"));
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly)) return nullptr;
  file.write(content.toUtf8());
  file.close();

  QUrl url = QUrl::fromLocalFile(path);
  SKCIFParser parser = SKCIFParser(url, false, false, CharacterSet::whitespaceAndNewlineCharacterSet());
  parser.startParsing();
  return parser.movies().front().front();
}

const QString cifCell = QString(
    "data_test\n"
    "_cell_length_a 10.0\n"
    "_cell_length_b 11.0\n"
    "_cell_length_c 12.0\n"
    "_cell_angle_alpha 90.0\n"
    "_cell_angle_beta 90.0\n"
    "_cell_angle_gamma 90.0\n");
}  // namespace

void TestParsers::scanner_takes_a_number_from_the_whole_token_only()
{
  QString content("3.5 2x");
  Scanner scanner(content, CharacterSet::whitespaceAndNewlineCharacterSet());
  int n = -1;
  double x = -1.0;
  QVERIFY(!scanner.scanInt(n));
  QCOMPARE(n, -1);
  QVERIFY(scanner.scanDouble(x));  // the refused token is still there
  QCOMPARE(x, 3.5);
  QVERIFY(!scanner.scanDouble(x));
  QCOMPARE(x, 3.5);
  QString token;
  QVERIFY(scanner.scanUpToCharacters(CharacterSet::whitespaceAndNewlineCharacterSet(), token));
  QCOMPARE(token, QString("2x"));
}

void TestParsers::scanner_reads_numbers_and_the_last_token_and_line()
{
  QString numbersContent("1.5 -7 2.25");
  Scanner numbers(numbersContent, CharacterSet::whitespaceAndNewlineCharacterSet());
  double x{};
  int n{};
  QVERIFY(numbers.scanDouble(x));
  QCOMPARE(x, 1.5);
  QVERIFY(numbers.scanInt(n));
  QCOMPARE(n, -7);
  // the last token has no delimiter after it
  QVERIFY(numbers.scanDouble(x));
  QCOMPARE(x, 2.25);
  QVERIFY(!numbers.scanDouble(x));
  QString lettersContent("abc");
  QVERIFY(!Scanner(lettersContent, CharacterSet::whitespaceAndNewlineCharacterSet()).scanDouble(x));

  QString tokensContent("alpha\tbeta");
  Scanner tokens(tokensContent, CharacterSet::whitespaceAndNewlineCharacterSet());
  QString token;
  QVERIFY(tokens.scanUpToCharacters(CharacterSet::whitespaceAndNewlineCharacterSet(), token));
  QCOMPARE(token, QString("alpha"));  // the tab is whitespace
  QVERIFY(tokens.scanUpToCharacters(CharacterSet::whitespaceAndNewlineCharacterSet(), token));
  QCOMPARE(token, QString("beta"));
  QVERIFY(tokens.isAtEnd());

  QString linesContent("first\nlast");
  Scanner lines(linesContent, CharacterSet::whitespaceCharacterSet());
  QString line;
  QVERIFY(lines.scanLine(line));
  QCOMPARE(line, QString("first"));
  QVERIFY(lines.scanLine(line));
  QCOMPARE(line, QString("last"));
  QVERIFY(!lines.scanLine(line));
}

// "nan" and "inf" are no numbers of a file: as a coordinate, a cell length or an occupancy they went on into the
// arithmetic.
void TestParsers::scanner_refuses_numbers_that_are_not_finite()
{
  for (const QString& text : {QString("nan 1.0"), QString("inf 1.0"), QString("-inf 1.0"), QString("1e999 1.0")})
  {
    QString content = text;
    Scanner scanner(content, CharacterSet::whitespaceAndNewlineCharacterSet());
    double x = -1.0;
    QVERIFY2(!scanner.scanDouble(x), qPrintable(text));
    QCOMPARE(x, -1.0);
  }
}

void TestParsers::whitespace_and_newline_set_holds_the_tab()
{
  const QString set = CharacterSet::whitespaceAndNewlineCharacterSet().string();
  QVERIFY(set.contains(QChar('\t')));
  QVERIFY(set.contains(QChar(' ')));
  QVERIFY(set.contains(QChar('\n')));
  QVERIFY(set.contains(QChar('\r')));
}

// The single bytes \x85 and \xA0 are no UTF-8: they were decoded to the replacement character U+FFFD, and every
// undecodable byte of a file was then a newline or a space.
void TestParsers::character_sets_hold_no_replacement_character()
{
  for (CharacterSet set : {CharacterSet::newlineCharacter(), CharacterSet::newlineCharacterSet(),
                           CharacterSet::whitespaceAndNewlineCharacterSet(), CharacterSet::whitespaceCharacterSet()})
  {
    QVERIFY(!set.string().contains(QChar(0xFFFD)));
  }

  // a line with an undecodable byte (the 0xC5 of a Latin-1 'Å') and with a real 'Å' is one line
  QString text = QString::fromUtf8(QByteArray("10.0 0.0 0.0 # a in \xC5ngstrom, \xC3\x85ngstrom\nnext"));
  Scanner scanner(text, CharacterSet::whitespaceCharacterSet());
  QString line;
  QVERIFY(scanner.scanUpToCharacters(CharacterSet::newlineCharacterSet(), line));
  QVERIFY(line.endsWith(QString::fromUtf8("\xC3\x85ngstrom")));
  QVERIFY(line.startsWith(QString("10.0 0.0 0.0 # a in ")));
}

void TestParsers::scanning_characters_without_a_match_is_false()
{
  QString content("abc def");
  Scanner scanner(content, CharacterSet::newlineCharacterSet());
  QString into = "unchanged";
  QVERIFY(!scanner.scanCharacters(CharacterSet::whitespaceCharacterSet(), into));
  QVERIFY(into.isEmpty());
  QVERIFY(scanner.scanUpToCharacters(CharacterSet::whitespaceCharacterSet(), into));
  QCOMPARE(into, QString("abc"));
  QVERIFY(scanner.scanCharacters(CharacterSet::whitespaceCharacterSet(), into));
  QCOMPARE(into, QString(" "));
}

void TestParsers::scanning_up_to_characters_without_scanning_any_is_false()
{
  QString content(",abc");
  Scanner scanner(content, CharacterSet::whitespaceCharacterSet());
  QString into = "unchanged";
  QVERIFY(!scanner.scanUpToCharacters(CharacterSet(QByteArray(",")), into));
  QVERIFY(into.isEmpty());
}

void TestParsers::a_line_with_a_windows_line_end_has_no_carriage_return()
{
  QString content("first line\r\nsecond\r\nlast\r");
  Scanner scanner(content, CharacterSet::whitespaceCharacterSet());
  QString line;
  QVERIFY(scanner.scanLine(line));
  QCOMPARE(line, QString("first line"));
  QVERIFY(scanner.scanLine(line));
  QCOMPARE(line, QString("second"));
  QVERIFY(scanner.scanLine(line));
  QCOMPARE(line, QString("last"));
  QVERIFY(!scanner.scanLine(line));
}

void TestParsers::index_paths_compare_equal_and_decrement_stops_at_zero()
{
  QVERIFY(IndexPath(3) == IndexPath(3));
  QVERIFY(!(IndexPath(3) == IndexPath(4)));
  QVERIFY(!(IndexPath(3) == IndexPath(3).appending(1)));

  IndexPath path(0);
  path.decreaseValueAtLastIndex();
  QCOMPARE(path.lastIndex(), int64_t(0));
  IndexPath two(2);
  two.decreaseValueAtLastIndex();
  QCOMPARE(two.lastIndex(), int64_t(1));
}

void TestParsers::element_periods_and_residue_tables()
{
  // beryllium is in period 2 and selenium in period 4 (both said 3)
  QCOMPARE(PredefinedElements::predefinedElements[4]._chemicalSymbol, QString("Be"));
  QCOMPARE(PredefinedElements::predefinedElements[4]._period, qint64(2));
  QCOMPARE(PredefinedElements::predefinedElements[34]._chemicalSymbol, QString("Se"));
  QCOMPARE(PredefinedElements::predefinedElements[34]._period, qint64(4));

  // the oxygen of water is oxygen
  QCOMPARE(PredefinedElements::residueDefinitionsElement.at(QString("HOH+O")), QString("O"));

  // PDB atom names in the bonded-atom table carry no padding, so exact lookups find them
  for (const auto& [key, bonded] : PredefinedElements::residueDefinitionsBondedAtoms)
  {
    QCOMPARE(key, key.trimmed());
    for (const QString& name : bonded) QVERIFY2(name == name.trimmed(), qPrintable(key));
  }
  QCOMPARE(PredefinedElements::residueDefinitionsBondedAtoms.at(QString("ALA+CA")),
           (std::vector<QString>{QString("N"), QString("CB"), QString("C")}));

  // every element is found by its symbol at its atomic number
  for (size_t i = 1; i < PredefinedElements::predefinedElements.size(); ++i)
  {
    const SKElement& element = PredefinedElements::predefinedElements[i];
    QCOMPARE(element._atomicNumber, qint64(i));
    QCOMPARE(PredefinedElements::atomicNumberData.at(element._chemicalSymbol), int(i));
  }
}

void TestParsers::poscar_vasp4_species_counts()
{
  // (the species counts without element symbols, with inline comments on the atom lines)
  const QString poscar = QString(
      "Sn Cl K like comment\n"
      "1.0\n"
      "10.0 0.0 0.0\n"
      "0.0 10.0 0.0\n"
      "0.0 0.0 10.0\n"
      "1 2 3\n"
      "Direct\n"
      "0.0 0.0 0.0 # first\n"
      "0.1 0.1 0.1\n"
      "0.2 0.2 0.2 ! third\n"
      "0.3 0.3 0.3\n"
      "0.4 0.4 0.4\n"
      "0.5 0.5 0.5\n");
  SKPOSCARParser parser = poscarParser(poscar);
  parser.startParsing();

  const AtomList atoms = parser.firstTestFrame();
  QCOMPARE(static_cast<int>(atoms.size()), 6);
  QCOMPARE(uniqueTypeCount(atoms), 3);
  // an unnamed species takes its number in the file for an element
  QCOMPARE(std::get<1>(atoms[0]), 1);
  QCOMPARE(std::get<1>(atoms[1]), 2);
  QCOMPARE(std::get<1>(atoms[3]), 3);
  QCOMPARE(parser.movies().front().front()->cell->unitCell().ax, 10.0);
}

void TestParsers::poscar_vasp5_element_symbols()
{
  const QString poscar = QString(
      "VASP5 example\n"
      "1.0\n"
      "4.0 0.0 0.0\n"
      "0.0 4.0 0.0\n"
      "0.0 0.0 4.0\n"
      "Sn Cl K\n"
      "1 2 1\n"
      "Direct\n"
      "0.0 0.0 0.0\n"
      "0.25 0.25 0.25\n"
      "0.5 0.5 0.5\n"
      "0.75 0.75 0.75\n");
  SKPOSCARParser parser = poscarParser(poscar);
  parser.startParsing();

  const AtomList atoms = parser.firstTestFrame();
  QCOMPARE(static_cast<int>(atoms.size()), 4);
  QCOMPARE(uniqueTypeCount(atoms), 3);
  QCOMPARE(std::get<1>(atoms[0]), 50);
  QCOMPARE(std::get<1>(atoms[1]), 17);
  QCOMPARE(std::get<1>(atoms[2]), 17);
  QCOMPARE(std::get<1>(atoms[3]), 19);
}

void TestParsers::poscar_applies_scale_factor()
{
  const QString poscar = QString("scaled cell\n2.0\n1.0 0.0 0.0\n0.0 1.0 0.0\n0.0 0.0 1.0\n1\nDirect\n0.0 0.0 0.0\n");
  SKPOSCARParser parser = poscarParser(poscar);
  parser.startParsing();

  const double3x3 unitCell = parser.movies().front().front()->cell->unitCell();
  QCOMPARE(unitCell.ax, 2.0);
  QCOMPARE(unitCell.by, 2.0);
  QCOMPARE(unitCell.cz, 2.0);
}

void TestParsers::poscar_selective_dynamics_and_cartesian_mode()
{
  const QString poscar = QString(
      "selective dynamics example\n1.0\n4.0 0.0 0.0\n0.0 4.0 0.0\n0.0 0.0 4.0\nFe\n1\nSelective dynamics\nCartesian\n"
      "0.0 0.0 0.0 T T F\n");
  SKPOSCARParser parser = poscarParser(poscar);
  parser.startParsing();

  const AtomList atoms = parser.firstTestFrame();
  QCOMPARE(static_cast<int>(atoms.size()), 1);
  QCOMPARE(std::get<1>(atoms.front()), 26);
  QVERIFY(near(std::get<0>(atoms.front()).x, 0.0, 1e-12));
}

// VASP reads the first character of the coordinate-mode line alone: "Cart" is Cartesian as "Cartesian" is.
void TestParsers::poscar_coordinate_mode_is_its_first_character()
{
  // (the frame is in fractional coordinates: 2 Angstrom along an axis of 4 is a half, and a direct 2 is 2)
  const std::vector<std::pair<QString, double>> modes = {{"Cart", 0.5}, {"cartesian", 0.5}, {"K", 0.5},
                                                          {"Direct", 2.0}, {"dir", 2.0}};
  for (const auto& [mode, x] : modes)
  {
    const QString poscar =
        QString("coordinate mode\n1.0\n4.0 0.0 0.0\n0.0 4.0 0.0\n0.0 0.0 4.0\nFe\n1\n%1\n2.0 0.0 0.0\n").arg(mode);
    SKPOSCARParser parser = poscarParser(poscar);
    parser.startParsing();
    const AtomList atoms = parser.firstTestFrame();
    QVERIFY2(atoms.size() == 1, qPrintable(mode));
    QVERIFY2(near(std::get<0>(atoms.front()).x, x, 1e-12), qPrintable(mode));
  }
  QVERIFY(poscarThrows(QString("coordinate mode\n1.0\n4.0 0.0 0.0\n0.0 4.0 0.0\n0.0 0.0 4.0\nFe\n1\nFractional\n2.0 0.0 0.0\n")));
}

void TestParsers::poscar_rejects_mismatched_vasp5_species_lines()
{
  QVERIFY(poscarThrows(QString("bad vasp5\n1.0\n1.0 0.0 0.0\n0.0 1.0 0.0\n0.0 0.0 1.0\nSn Cl\n1\nDirect\n0.0 0.0 0.0\n")));
}

// VASP species labels with the POTCAR variant ('Fe_pv', 'O_s', and with the hash VASP 5.4 appends): the element is
// the part before it.
void TestParsers::poscar_species_labels_with_potcar_variants()
{
  const QString poscar = QString(
      "FeO with POTCAR labels\n1.0\n4.3 0.0 0.0\n0.0 4.3 0.0\n0.0 0.0 4.3\nFe_pv O_s/5ae3c0\n1 1\nDirect\n"
      "0.0 0.0 0.0\n0.5 0.5 0.5\n");
  SKPOSCARParser parser = poscarParser(poscar);
  parser.startParsing();

  const AtomList atoms = parser.firstTestFrame();
  QCOMPARE(static_cast<int>(atoms.size()), 2);
  QCOMPARE(std::get<1>(atoms[0]), 26);
  QCOMPARE(std::get<1>(atoms[1]), 8);
}

// A number is the whole token, with the 'D' exponent Fortran writes, and finite.
void TestParsers::poscar_numbers_are_read_whole()
{
  SKPOSCARParser parser = poscarParser(poscarWith("0.10000000D+01", "0.50000000D-01 +2.5d-1 1.0E-1"));
  parser.startParsing();
  const AtomList atoms = parser.firstTestFrame();
  QCOMPARE(static_cast<int>(atoms.size()), 2);
  QCOMPARE(std::get<0>(atoms[0]).x, 0.05);
  QCOMPARE(std::get<0>(atoms[0]).y, 0.25);
  QCOMPARE(std::get<0>(atoms[0]).z, 0.1);
  QCOMPARE(parser.movies().front().front()->cell->unitCell().ax, 4.0);

  const std::vector<std::pair<QString, QString>> refused = {{"nan", "0 0 0"}, {"inf", "0 0 0"}, {"1.0", "nan 0 0"},
                                                             {"1.0", "0 inf 0"}, {"1.0", "0.5x 0 0"},
                                                             {"1.0", "0 0 1e999"}, {"1.0abc", "0 0 0"}};
  for (const auto& [scale, line] : refused)
  {
    QVERIFY2(poscarThrows(poscarWith(scale, line)), qPrintable(scale + " / " + line));
  }
}

// The selective-dynamics flags are kept: 'F' holds the atom along that lattice vector.
void TestParsers::poscar_selective_dynamics_flags_fix_the_atom()
{
  SKPOSCARParser parser = poscarParser(poscarWith("1.0", "0.0 0.0 0.0 F T .FALSE.", "Selective dynamics\nDirect"));
  parser.startParsing();
  const std::vector<std::shared_ptr<SKAsymmetricAtom>> atoms = parser.movies().front().front()->atoms;
  QCOMPARE(static_cast<int>(atoms.size()), 2);
  QVERIFY(atoms[0]->isFixed().x);
  QVERIFY(!atoms[0]->isFixed().y);
  QVERIFY(atoms[0]->isFixed().z);
  QVERIFY(!(atoms[1]->isFixed().x || atoms[1]->isFixed().y || atoms[1]->isFixed().z));

  QVERIFY(poscarThrows(poscarWith("1.0", "0.0 0.0 0.0 F T 7", "Selective dynamics\nDirect")));
}

// Lines that end in a carriage return, with or without a line feed, are the lines of the file.
void TestParsers::poscar_carriage_return_line_ends()
{
  for (const QString& lineEnd : {QString("\r"), QString("\r\n")})
  {
    QString content = poscarWith("1.0", "0.25 0.5 0.75");
    content.replace(QString("\n"), lineEnd);
    SKPOSCARParser parser = poscarParser(content);
    parser.startParsing();
    const AtomList atoms = parser.firstTestFrame();
    QCOMPARE(static_cast<int>(atoms.size()), 2);
    QCOMPARE(std::get<0>(atoms[0]).y, 0.5);
    QCOMPARE(std::get<1>(atoms[0]), 50);
  }
}

// More unnamed species than there are elements: the ones past the table have no element.
void TestParsers::poscar_unnamed_species_past_the_table_of_elements()
{
  QString content = "comment\n1.0\n40.0 0.0 0.0\n0.0 40.0 0.0\n0.0 0.0 40.0\n";
  const int numberOfSpecies = 125;
  for (int i = 0; i < numberOfSpecies; ++i) content += "1 ";
  content += "\nDirect\n";
  for (int i = 0; i < numberOfSpecies; ++i) content += QString("%1 0.0 0.0\n").arg(i / 200.0);

  SKPOSCARParser parser = poscarParser(content);
  parser.startParsing();
  const AtomList atoms = parser.firstTestFrame();
  QCOMPARE(static_cast<int>(atoms.size()), numberOfSpecies);
  QCOMPARE(std::get<1>(atoms[0]), 1);
  QCOMPARE(std::get<1>(atoms[117]), 118);
  QCOMPARE(std::get<1>(atoms[118]), 0);
  QCOMPARE(std::get<1>(atoms[124]), 0);
}

void TestParsers::poscar_blank_comment_negative_volume_and_scaled_cartesian_coordinates()
{
  // blank comment line, a negative scaling factor (a cell volume of 1000 A^3 from a 2x2x2 cube), Cartesian
  // coordinates scaled like the lattice
  const QString content = "\n-1000.0\n2.0 0.0 0.0\n0.0 2.0 0.0\n0.0 0.0 2.0\nSi\n1\nCartesian\n0.5 1.0 1.5\n";
  SKPOSCARParser parser = poscarParser(content);
  parser.startParsing();
  const double3x3 cell = parser.movies().front().front()->cell->unitCell();
  QVERIFY(near(cell.ax, 10.0, 1e-9));
  QVERIFY(near(cell.determinant(), 1000.0, 1e-6));

  const AtomList atoms = parser.firstTestFrame();
  QCOMPARE(static_cast<int>(atoms.size()), 1);
  // the Cartesian position (0.5, 1, 1.5) scaled by 5 is (2.5, 5, 7.5): fractional (0.25, 0.5, 0.75)
  QVERIFY(near(std::get<0>(atoms[0]).x, 0.25, 1e-12));
  QVERIFY(near(std::get<0>(atoms[0]).y, 0.5, 1e-12));
  QVERIFY(near(std::get<0>(atoms[0]).z, 0.75, 1e-12));
}

void TestParsers::poscar_skips_comment_lines_strips_bang_comments_and_rejects_cells_without_volume()
{
  // comment-only lines between the sections (they used to read as the end of the file), '!' comments (only '#'
  // was recognised), and the title line itself starting with '#'
  const QString content =
      "# title\n"
      "1.0  ! the scaling factor\n"
      "# the lattice\n"
      "4.0 0.0 0.0\n"
      "0.0 5.0 0.0 # b\n"
      "0.0 0.0 6.0 ! c\n"
      "! two species\n"
      "Si O\n"
      "1 1\n"
      "Direct\n"
      "# the atoms\n"
      "0.1 0.2 0.3 ! Si\n"
      "   # indented comment\n"
      "0.4 0.5 0.6 # O\n";
  SKPOSCARParser parser = poscarParser(content);
  parser.startParsing();
  QVERIFY(near(parser.movies().front().front()->cell->unitCell().by, 5.0, 1e-12));
  const AtomList atoms = parser.firstTestFrame();
  QCOMPARE(static_cast<int>(atoms.size()), 2);
  QCOMPARE(std::get<1>(atoms[0]), 14);
  QCOMPARE(std::get<1>(atoms[1]), 8);
  QVERIFY(near(std::get<0>(atoms[1]).z, 0.6, 1e-12));

  // a zero scaling factor and linearly dependent lattice vectors gave infinite or NaN coordinates
  QVERIFY(poscarThrows("cell\n0.0\n4.0 0.0 0.0\n0.0 5.0 0.0\n0.0 0.0 6.0\nSi\n1\nDirect\n0.1 0.2 0.3\n"));
  QVERIFY(poscarThrows("cell\n1.0\n4.0 0.0 0.0\n8.0 0.0 0.0\n0.0 0.0 6.0\nSi\n1\nCartesian\n1.0 2.0 3.0\n"));
  QVERIFY(poscarThrows("cell\n-100.0\n4.0 0.0 0.0\n8.0 0.0 0.0\n0.0 0.0 6.0\nSi\n1\nDirect\n0.1 0.2 0.3\n"));
}

void TestParsers::poscar_rejects_negative_species_counts()
{
  QVERIFY(poscarThrows("cell\n1.0\n4.0 0.0 0.0\n0.0 5.0 0.0\n0.0 0.0 6.0\nSi O\n2 -1\nDirect\n0.1 0.2 0.3\n"));
}

// The test frame is the first frame, each atom with the occupancy the file gave (every frame used to be run
// together, with an occupancy of one).
void TestParsers::first_test_frame_is_the_first_frame_with_its_occupancies()
{
  const std::shared_ptr<SKStructure> structure = readCIF(cifCell + QString(
      "loop_\n"
      "_atom_site_label\n"
      "_atom_site_type_symbol\n"
      "_atom_site_fract_x\n"
      "_atom_site_fract_y\n"
      "_atom_site_fract_z\n"
      "_atom_site_occupancy\n"
      "Si1 Si 0.1 0.2 0.3 0.75\n"
      "Al1 Al 0.1 0.2 0.3 0.25\n"));
  QVERIFY(structure);
  QCOMPARE(static_cast<int>(structure->atoms.size()), 2);
  QCOMPARE(structure->atoms[0]->occupancy(), 0.75);
  QCOMPARE(structure->atoms[1]->occupancy(), 0.25);

  SKPOSCARParser parser = poscarParser(poscarWith("1.0", "0.25 0.5 0.75"));
  parser.startParsing();
  QCOMPARE(static_cast<int>(parser.firstTestFrame().size()), 2);
  QCOMPARE(std::get<2>(parser.firstTestFrame()[0]), 1.0);
}

// The tags of a CIF are case-insensitive, and a tab separates as a space does (the whitespace set had lost it).
void TestParsers::cif_tags_are_case_insensitive_and_tabs_separate()
{
  const std::shared_ptr<SKStructure> structure = readCIF(QString(
      "data_test\n"
      "_CELL_LENGTH_A\t10.0\n"
      "_Cell_Length_B\t11.0\n"
      "_cell_length_c\t12.0\n"
      "_cell_angle_alpha\t90.0\n"
      "_cell_angle_beta\t90.0\n"
      "_cell_angle_gamma\t90.0\n"
      "LOOP_\n"
      "\t_Atom_Site_Label\n"
      "\t_ATOM_SITE_TYPE_SYMBOL\n"
      "\t_atom_site_Fract_X\n"
      "\t_atom_site_fract_y\n"
      "\t_atom_site_fract_z\n"
      "Zn1\tZn\t0.25\t0.5\t0.75\n"
      "O1\tO\t0.1\t0.2\t0.3"));  // (the last value has no delimiter after it)
  QVERIFY(structure);
  QVERIFY(near(structure->cell->a(), 10.0, 1e-12));
  QVERIFY(near(structure->cell->b(), 11.0, 1e-12));
  QVERIFY(near(structure->cell->c(), 12.0, 1e-12));
  QCOMPARE(static_cast<int>(structure->atoms.size()), 2);
  QCOMPARE(structure->atoms[0]->elementIdentifier(), qint64(30));
  QVERIFY(near(structure->atoms[0]->position().y, 0.5, 1e-12));
  QCOMPARE(structure->atoms[1]->elementIdentifier(), qint64(8));
  QVERIFY(near(structure->atoms[1]->position().z, 0.3, 1e-12));
}

// A quoted string runs to its closing quote, a quote followed by whitespace (CIF 1.1), and a text field from the
// ';' that starts a line to the next one that does; their words are no values, tags or keywords of their own.
void TestParsers::cif_quoted_strings_and_text_fields_are_one_value()
{
  const std::shared_ptr<SKStructure> structure = readCIF(QString(
      "data_test\n"
      "_publ_section_comment\n"
      ";\n"
      "loop_ and _cell_length_a 99.0 in a 'text field'\n"
      "not the end ; this one does not start its line\n"
      ";\n"
      "_journal_name_full 'a dog's life with _cell_length_b 98.0'\n"
      "_chemical_name_common 'it's \"quoted\"'\n"
      "_cell_length_a 10.0\n"
      "_cell_length_b 11.0\n"
      "_cell_length_c 12.0\n"
      "_cell_angle_alpha 90.0\n"
      "_cell_angle_beta 90.0\n"
      "_cell_angle_gamma 90.0\n"
      "loop_\n"
      "_atom_site_label\n"
      "_atom_site_type_symbol\n"
      "_atom_site_description\n"
      "_atom_site_fract_x\n"
      "_atom_site_fract_y\n"
      "_atom_site_fract_z\n"
      "\"O5'\" O 'the oxygen's site' 0.1 0.2 0.3\n"
      "C1 C ;semi 0.4 0.5 0.6\n"
      "stop_\n"));
  QVERIFY(structure);
  QVERIFY(near(structure->cell->a(), 10.0, 1e-12));
  QVERIFY(near(structure->cell->b(), 11.0, 1e-12));
  QCOMPARE(static_cast<int>(structure->atoms.size()), 2);
  QCOMPARE(structure->atoms[0]->displayName(), QString("O5'"));
  QCOMPARE(structure->atoms[0]->elementIdentifier(), qint64(8));
  QVERIFY(near(structure->atoms[0]->position().z, 0.3, 1e-12));
  // a ';' that does not start a line starts an ordinary value
  QCOMPARE(structure->atoms[1]->elementIdentifier(), qint64(6));
  QVERIFY(near(structure->atoms[1]->position().x, 0.4, 1e-12));
}

// An atom row has coordinates. A loop that names the sites without them added an atom at the origin for every row.
void TestParsers::cif_atom_rows_need_coordinates()
{
  const std::shared_ptr<SKStructure> structure = readCIF(cifCell + QString(
      "loop_\n"
      "_atom_site_label\n"
      "_atom_site_type_symbol\n"
      "_atom_site_fract_x\n"
      "_atom_site_fract_y\n"
      "_atom_site_fract_z\n"
      "Si1 Si 0.1 0.2 0.3\n"
      "O1 O 0.4 0.5 0.6\n"
      "O2 O ? ? ?\n"
      "loop_\n"
      "_atom_site_label\n"
      "_atom_site_type_symbol\n"
      "_atom_site_calc_flag\n"
      "Si1 Si d\n"
      "O1 O d\n"));
  QVERIFY(structure);
  QCOMPARE(static_cast<int>(structure->atoms.size()), 2);
  QCOMPARE(structure->atoms[0]->elementIdentifier(), qint64(14));
  QCOMPARE(structure->atoms[1]->elementIdentifier(), qint64(8));
}

// An atom row has a type symbol or a site label (CSD, ICSD and RASPA2 files often give the label only).
void TestParsers::cif_atom_rows_with_a_label_only()
{
  const std::shared_ptr<SKStructure> structure = readCIF(cifCell + QString(
      "loop_\n"
      "_atom_site_label\n"
      "_atom_site_fract_x\n"
      "_atom_site_fract_y\n"
      "_atom_site_fract_z\n"
      "Zn1 0.1 0.2 0.3\n"
      "O12 0.4 0.5 0.6\n"
      "Si1A 0.7 0.8 0.9\n"
      "CO1 0.2 0.2 0.2\n"
      "Co2 0.3 0.3 0.3\n"
      "OW1 0.5 0.5 0.5\n"
      "Xx1 0.6 0.6 0.6\n"));
  QVERIFY(structure);
  QCOMPARE(static_cast<int>(structure->atoms.size()), 6);
  QCOMPARE(structure->atoms[0]->elementIdentifier(), qint64(30));
  QCOMPARE(structure->atoms[0]->displayName(), QString("Zn1"));
  QCOMPARE(structure->atoms[1]->elementIdentifier(), qint64(8));
  QCOMPARE(structure->atoms[2]->elementIdentifier(), qint64(14));
  QCOMPARE(structure->atoms[3]->elementIdentifier(), qint64(6));   // a label is not normalised in case: no cobalt
  QCOMPARE(structure->atoms[4]->elementIdentifier(), qint64(27));
  QCOMPARE(structure->atoms[5]->elementIdentifier(), qint64(8));
}

// "nan" and "inf" are no cell lengths or coordinates.
void TestParsers::cif_numbers_are_finite()
{
  const std::shared_ptr<SKStructure> structure = readCIF(QString(
      "data_test\n"
      "_cell_length_a inf\n"
      "_cell_length_b nan\n"
      "_cell_length_c 12.0(3)\n"
      "_cell_angle_alpha 90.0\n"
      "_cell_angle_beta 90.0\n"
      "_cell_angle_gamma 90.0\n"
      "loop_\n"
      "_atom_site_label\n"
      "_atom_site_type_symbol\n"
      "_atom_site_fract_x\n"
      "_atom_site_fract_y\n"
      "_atom_site_fract_z\n"
      "Si1 Si 0.1 0.2 0.3\n"
      "O1 O nan 0.5 0.6\n"));
  QVERIFY(structure);
  // (a cell length that is not given takes the default of this reader, 20)
  QVERIFY(near(structure->cell->a(), 20.0, 1e-12));
  QVERIFY(near(structure->cell->b(), 20.0, 1e-12));
  QVERIFY(near(structure->cell->c(), 12.0, 1e-12));
  QCOMPARE(static_cast<int>(structure->atoms.size()), 1);
}
