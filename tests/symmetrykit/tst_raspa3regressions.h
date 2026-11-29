#pragma once

#include <QObject>

// Runs the regression tests ported from raspa3 (tests/symmetrykit-tests and the symmetry part of
// tests/raspa3-tests/symmetry_structure_fixes.cpp), one data row per test.
class Raspa3Regressions : public QObject
{
  Q_OBJECT

 public:
  Raspa3Regressions();

 private slots:
  void regression_data();
  void regression();
};
