#include <QtTest>
#include <mathkit.h>

// Regression tests for the corrections taken over from the reference mathkit (raspa3).
class MathKitFixes : public QObject
{
  Q_OBJECT

private slots:
  void double3_fract_stays_below_one();
  void float3_fract_stays_below_one();
  void double3_normalized_returns_a_copy();
  void double3_zero_vector_normalizes_to_zero();
  void double3_keyhash_and_keyequal_are_consistent();
  void bool3_indices_are_its_components();
  void normalise_divides_by_the_four_dimensional_length();
  void four_vector_subtraction_subtracts_every_component();
  void four_by_four_transpose_swaps_every_element();
  void float3x3_subscript_writes_into_the_matrix();
  void float4x4_not_equal();
  void zero_quaternion_is_the_identity_rotation();
  void axis_angle_quaternion_of_a_non_unit_axis_is_a_rotation();
  void double3x3_inverse();
  void double3x3_cell_parameters_have_exact_zeros_for_right_angles();
  void stream_operators_separate_the_components();
  void int3x3_from_a_value_is_diagonal();
  void ring_floor_division_and_modulo_round_down_and_accept_a_zero_divisor();
  void ring_matrix_from_nested_data_drops_entries_beyond_its_size();
  void hermite_and_smith_normal_forms_transform_the_matrix();
  void hermite_and_smith_normal_forms_of_large_entries_keep_the_rank();
  void hermite_and_smith_transformations_are_unimodular();
  void random_ring_matrix_spans_both_signs();
  void matrix_products_refuse_mismatched_shapes();
  void ring_matrix_products_refuse_to_overflow();
  void matrix_keeps_a_fractional_initial_value();
  void marching_cubes_second_run_does_not_append_to_the_first();
  void marching_cubes_degenerate_interior_test_keeps_the_vertices_finite();
  void marching_cubes_periodic_single_plane_has_a_finite_gradient();
};
