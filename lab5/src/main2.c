#include <dlfcn.h>
#include <stdio.h>
#include "program.h"

static status_t close_library(library_t *library) {
    if (library->handle && dlclose(library->handle) != 0) {
        fprintf(stderr, "dlclose failed: %s\n", dlerror());
        return STATUS_LIBRARY_ERROR;
    }
    library->handle = NULL;
    return STATUS_OK;
}

static status_t load_library(library_t *library, int implementation) {
    const char *path = implementation == 1 ? "./libcontract1.so" : "./libcontract2.so";
    library_t next = {0};
    next.handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!next.handle) {
        fprintf(stderr, "dlopen failed: %s\n", dlerror());
        return STATUS_LIBRARY_ERROR;
    }

    dlerror();
    next.gcf = (int (*)(int, int))dlsym(next.handle, "GCF");
    const char *error = dlerror();
    if (error) {
        fprintf(stderr, "dlsym failed: %s\n", error);
        close_library(&next);
        return STATUS_LIBRARY_ERROR;
    }

    next.e = (float (*)(int))dlsym(next.handle, "E");
    error = dlerror();
    if (error) {
        fprintf(stderr, "dlsym failed: %s\n", error);
        close_library(&next);
        return STATUS_LIBRARY_ERROR;
    }

    if (close_library(library) != STATUS_OK) {
        close_library(&next);
        return STATUS_LIBRARY_ERROR;
    }
    next.implementation = implementation;
    *library = next;
    return STATUS_OK;
}

static status_t switch_library(library_t *library) {
    return load_library(library, library->implementation == 1 ? 2 : 1);
}

int main(void) {
    library_t library = {0};
    status_t status = load_library(&library, 1);
    if (status == STATUS_OK) status = run_program(&library, switch_library);
    if (close_library(&library) != STATUS_OK) status = STATUS_LIBRARY_ERROR;
    return status;
}
