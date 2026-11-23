#include "contracts.h"
#include "program.h"

int main(void) {
    library_t library = {GCF, E, 0, 1};
    return run_program(&library, 0);
}
