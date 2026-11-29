#include <mathkit.h>
#include <stdlib.h>
#include <stdexcept>
#include "tst_hnf.h"

HermiteNormalForm::HermiteNormalForm()
{
}

HermiteNormalForm::~HermiteNormalForm()
{

}


void HermiteNormalForm::initTestCase()
{

}

void HermiteNormalForm::cleanupTestCase()
{

}

void HermiteNormalForm::test_case()
{
  for(int rows=2;rows<10;rows++)
  {
    for(int columns=2;columns<10;columns++)
    {
       for(int count=0;count<500;count++)
       {
         RingMatrix m = RingMatrix::createRandomRingMatrix(rows, columns, 4);
         // The entries of the transformation grow with the size of the matrix. One that does not fit in an int
         // is refused (it used to wrap silently, in the decomposition and in the product that checks it): such a
         // sample has no representable result and is passed over, but small matrices must never get there.
         try
         {
           std::tuple<RingMatrix,RingMatrix,std::vector<int>> hnf = m.HermiteNormalForm();
           const RingMatrix U = std::get<0>(hnf);
           const RingMatrix A = std::get<1>(hnf);
           const RingMatrix Um = U * m;
           if(!(Um == A))
           {
             qDebug() << m;
             qDebug() << Um;
             qDebug() << U;
             qDebug() << A;
           }
           QCOMPARE(Um, A);
         }
         catch(const std::overflow_error &)
         {
           QVERIFY2(rows > 5 || columns > 5, "overflow for a small matrix");
         }
       }
     }
  }
}

