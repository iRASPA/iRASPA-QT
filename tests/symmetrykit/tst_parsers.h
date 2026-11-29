#include <QtTest>
#include <symmetrykit.h>

// Regression tests for the POSCAR and CIF readers, the scanner they are built on and the element and residue
// tables (the counterparts of the raspa3 tests in tests/symmetrykit-tests/poscar_parser.cpp,
// tests/raspa3-tests/symmetry_structure_fixes.cpp and tests/raspa3-tests/foundationkit_fixes.cpp).
class TestParsers : public QObject
{
  Q_OBJECT

private slots:
  // scanner and character sets
  void scanner_takes_a_number_from_the_whole_token_only();
  void scanner_reads_numbers_and_the_last_token_and_line();
  void scanner_refuses_numbers_that_are_not_finite();
  void whitespace_and_newline_set_holds_the_tab();
  void character_sets_hold_no_replacement_character();
  void scanning_characters_without_a_match_is_false();
  void scanning_up_to_characters_without_scanning_any_is_false();
  void a_line_with_a_windows_line_end_has_no_carriage_return();
  void index_paths_compare_equal_and_decrement_stops_at_zero();

  // tables
  void element_periods_and_residue_tables();

  // POSCAR
  void poscar_vasp4_species_counts();
  void poscar_vasp5_element_symbols();
  void poscar_applies_scale_factor();
  void poscar_selective_dynamics_and_cartesian_mode();
  void poscar_coordinate_mode_is_its_first_character();
  void poscar_rejects_mismatched_vasp5_species_lines();
  void poscar_species_labels_with_potcar_variants();
  void poscar_numbers_are_read_whole();
  void poscar_selective_dynamics_flags_fix_the_atom();
  void poscar_carriage_return_line_ends();
  void poscar_unnamed_species_past_the_table_of_elements();
  void poscar_blank_comment_negative_volume_and_scaled_cartesian_coordinates();
  void poscar_skips_comment_lines_strips_bang_comments_and_rejects_cells_without_volume();
  void poscar_rejects_negative_species_counts();
  void first_test_frame_is_the_first_frame_with_its_occupancies();

  // CIF
  void cif_tags_are_case_insensitive_and_tabs_separate();
  void cif_quoted_strings_and_text_fields_are_one_value();
  void cif_atom_rows_need_coordinates();
  void cif_atom_rows_with_a_label_only();
  void cif_numbers_are_finite();
};
