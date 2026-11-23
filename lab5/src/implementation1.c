#include <math.h>
#include "contracts.h"

int GCF(int A, int B) {
    if (A <= 0 || B <= 0) return 0;

    while (B != 0) {
        int remainder = A % B;
        A = B;
        B = remainder;
    }
    return A;
}

float E(int x) {
    if (x <= 0) return NAN;

    return (float)pow(1.0 + 1.0 / x, x);
}
