#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "program.h"

static status_t parse_int(char **str, int min, int *out) {
    char *end = NULL;

    while (isspace((unsigned char)**str)) ++*str;
    errno = 0;
    long value = strtol(*str, &end, 10);

    if (end == *str || errno == ERANGE) return STATUS_BAD_ARGS;
    if (*end != '\0' && !isspace((unsigned char)*end)) return STATUS_BAD_ARGS;
    if (value < min || value > INT_MAX) return STATUS_BAD_ARGS;

    *str = end;
    *out = (int)value;
    return STATUS_OK;
}

static status_t execute_command(char *str, library_t *library, status_t (*switch_library)(library_t *)) {
    int command, A = 0, B = 0;
    if (parse_int(&str, 0, &command) != STATUS_OK || command > 2) return STATUS_BAD_ARGS;

    if (command == 1) {
        if (parse_int(&str, 1, &A) != STATUS_OK) return STATUS_BAD_ARGS;
        if (parse_int(&str, 1, &B) != STATUS_OK) return STATUS_BAD_ARGS;
    } else if (command == 2) {
        if (parse_int(&str, 1, &A) != STATUS_OK) return STATUS_BAD_ARGS;
    }

    while (isspace((unsigned char)*str)) ++str;
    if (*str != '\0') return STATUS_BAD_ARGS;

    if (command == 0) {
        if (!switch_library) return STATUS_BAD_ARGS;
        status_t status = switch_library(library);
        if (status != STATUS_OK) return status;
        printf("Implementation: %d\n", library->implementation);
    } else if (command == 1) {
        printf("%d\n", library->gcf(A, B));
    } else {
        printf("%.9g\n", library->e(A));
    }
    return STATUS_OK;
}

status_t run_program(library_t *library, status_t (*switch_library)(library_t *)) {
    fprintf(stderr, "Commands: 1 A B (GCF), 2 x (E), EOF to exit.\n");
    if (switch_library) fprintf(stderr, "0 switches the implementation.\n");

    char *line = NULL;
    size_t capacity = 0;
    ssize_t length;
    status_t status = STATUS_OK;

    while ((length = getline(&line, &capacity, stdin)) != -1) {
        if ((size_t)length != strlen(line)) {
            fprintf(stderr, "Invalid command.\n");
            continue;
        }
        status = execute_command(line, library, switch_library);
        if (status == STATUS_BAD_ARGS) {
            fprintf(stderr, "Invalid command or arguments (expected positive integers).\n");
            status = STATUS_OK;
        }
        if (status != STATUS_OK) break;
        if (fflush(stdout) == EOF) {
            perror("Writing output failed");
            status = STATUS_IO_ERROR;
            break;
        }
    }

    if (status == STATUS_OK && !feof(stdin)) {
        perror("Reading input failed");
        status = STATUS_IO_ERROR;
    }
    free(line);
    return status;
}
