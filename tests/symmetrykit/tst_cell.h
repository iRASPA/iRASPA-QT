#include <QtTest>
#include <symmetrykit.h>

// Regression tests for SKCell and SKBoundingBox (the counterparts of the raspa3 tests in
// tests/raspa3-tests/symmetry_structure_fixes.cpp).
class TestCell : public QObject
{
  Q_OBJECT

private slots:
  void set_box_divides_the_box_over_the_replicas();
  void angle_setters_keep_the_inverse_unit_cell();
  void left_handed_cells_have_positive_volume_widths_and_replicas();
  void cell_angles_of_collinear_axes_are_not_nan();
  void angle_setters_keep_a_rotated_cell_oriented_and_setters_update_the_bounding_box();
  void cell_setters_constructors_and_replica_indices_stay_consistent();
  void angle_setters_keep_flipped_and_left_handed_triangular_cells();
  void a_flat_bounding_box_gives_a_cell_with_a_thickness();
  void an_axis_without_length_takes_the_default_direction();
  void normalized_fractional_positions_are_those_of_the_unit_cell();
  void bounding_box_aspect_ratio_radius_and_transformation();
};
