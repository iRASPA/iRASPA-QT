#include "tst_raspa3regressions.h"

#include <QtTest>

#include "raspa3testshim.h"

Raspa3Regressions::Raspa3Regressions() {}

void Raspa3Regressions::regression_data()
{
  QTest::addColumn<int>("index");
  const std::vector<raspa3shim::RegisteredTest>& tests = raspa3shim::registeredTests();
  for (std::size_t i = 0; i < tests.size(); ++i)
  {
    QTest::newRow((tests[i].suite + "." + tests[i].name).c_str()) << int(i);
  }
}

void Raspa3Regressions::regression()
{
  QFETCH(int, index);
  raspa3shim::registeredTests()[std::size_t(index)].function();
}
