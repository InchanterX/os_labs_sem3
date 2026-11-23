#ifndef PROGRAM_H
#define PROGRAM_H

typedef enum {
    STATUS_OK = 0,
    STATUS_BAD_ARGS,
    STATUS_IO_ERROR,
    STATUS_LIBRARY_ERROR
} status_t;

typedef struct {
    int (*gcf)(int, int);
    float (*e)(int);
    void *handle;
    int implementation;
} library_t;

status_t run_program(library_t *library, status_t (*switch_library)(library_t *));

#endif
