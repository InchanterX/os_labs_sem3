#include <stdlib.h>
#include "common.h"

int main(int argc, char **argv)
{
    if (argc != 4)
        return 1;
    int slot = atoi(argv[2]);
    if (slot < 1 || slot > MAX_NODES)
        return 1;
    return worker(argv[1], slot, atoi(argv[3]));
}
