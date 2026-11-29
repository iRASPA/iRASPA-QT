#include <mathkit.h>
#include <stdlib.h>
#include <stdexcept>
#include "tst_smf.h"

SmithNormalForm::SmithNormalForm()
{
}

SmithNormalForm::~SmithNormalForm()
{

}


void SmithNormalForm::initTestCase()
{

}

void SmithNormalForm::cleanupTestCase()
{

}

void SmithNormalForm::test_case()
{
  for(int rows=2;rows<10;rows++)
  {
    for(int columns=2;columns<10;columns++)
    {
       for(int count=0;count<500;count++)
       {
         RingMatrix m = RingMatrix::createRandomRingMatrix(rows, columns, 4);
         // The entries of the transformations grow with the size of the matrix. One that does not fit in an int
         // is refused (it used to wrap silently, in the decomposition and in the products that check it): such a
         // sample has no representable result and is passed over, but small matrices must never get there.
         try
         {
           std::tuple<RingMatrix,RingMatrix,RingMatrix> smf = m.SmithNormalForm();
           const RingMatrix U = std::get<0>(smf);
           const RingMatrix V = std::get<1>(smf);
           const RingMatrix A = std::get<2>(smf);
           const RingMatrix UmV = U * m * V;
           if(!(UmV == A))
           {
             qDebug() << UmV;
             qDebug() << A;
           }
           QCOMPARE(UmV, A);
         }
         catch(const std::overflow_error &)
         {
           QVERIFY2(rows > 5 || columns > 5, "overflow for a small matrix");
         }
       }
     }
  }
}
