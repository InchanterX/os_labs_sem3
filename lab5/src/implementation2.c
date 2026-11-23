#include <math.h>
#include "contracts.h"

int GCF(int A, int B) {
    if (A <= 0 || B <= 0) return 0;

    int limit = A < B ? A : B;
    int result = 1;
    for (int i = 1; ; ++i) {
        if (A % i == 0 && B % i == 0) result = i;
        if (i == limit) break;
    }
    return result;
}

float E(int x) {
    if (x < 0) return NAN;

    double result = 1.0;
    double term = 1.0;
    for (int i = 1; i <= x; ++i) {
        term /= i;
        double next = result + term;
        if (next == result) break;
        result = next;
    }
    return (float)result;
}
