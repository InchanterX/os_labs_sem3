#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef enum {
    STATUS_OK = 0,
    STATUS_BAD_ARGS,
    STATUS_NO_MEMORY,
    STATUS_IO_ERROR,
    STATUS_PROCESS_ERROR,
    STATUS_TIME_ERROR
} status_t;

typedef struct {
    const char *text;
    const char *pattern;
    size_t pattern_length;
    size_t from;
    size_t to;
    size_t *positions;
    size_t *result_count;
} task_t;

char *input_data(FILE *std_in_stream, size_t *out_length) {
    if (!std_in_stream || !out_length) return NULL;

    size_t size = 128;
    size_t length = 0;
    char *buffer = malloc(size);
    if (!buffer) return NULL;

    int piece;
    while ((piece = fgetc(std_in_stream)) != EOF && piece != '\n') {
        if (length + 1 >= size) {
            size *= 2;
            char *new = realloc(buffer, size);
            if (!new) {
                free(buffer);
                return NULL;
            }
            buffer = new;
        }
        buffer[length++] = (char)piece;
    }

    if (ferror(std_in_stream)) {
        free(buffer);
        return NULL;
    }

    if (length > 0 && buffer[length - 1] == '\r') --length;

    buffer[length] = '\0';
    *out_length = length;
    return buffer;
}

static int is_equal(const char *text, const char *pattern, size_t pattern_length) {
    for (size_t i = 0; i < pattern_length; ++i) {
        if (text[i] != pattern[i]) return 0;
    }
    return 1;
}

static void worker(const task_t *task) {
    size_t found = 0;
    for (size_t i = task->from; i < task->to; ++i) {
        if (is_equal(task->text + i, task->pattern, task->pattern_length)) task->positions[found++] = i;
    }
    *task->result_count = found;
}

static status_t parse_ll(const char *str, long long min, long long max, long long *out) {
    char *end = NULL;

    errno = 0;
    long long value = strtoll(str, &end, 10);

    if (end == str) return STATUS_BAD_ARGS;
    if (*end != '\0') return STATUS_BAD_ARGS;
    if (errno == ERANGE) return STATUS_BAD_ARGS;
    if (value < min || value > max) return STATUS_BAD_ARGS;
    *out = value;
    return STATUS_OK;
}

static void print_usage(const char *program_name) {
    fprintf(stderr, "Usage: %s -t <processes>\n", program_name);
}

static double elapsed_seconds(const struct timespec *start, const struct timespec *end) {
    return (double)(end->tv_sec - start->tv_sec) + (double)(end->tv_nsec - start->tv_nsec) / 1e9;
}

static status_t read_strings(char **text, size_t *text_length, char **pattern, size_t *pattern_length) {
    fprintf(stderr, "Input string to search in: ");
    *text = input_data(stdin, text_length);
    if (!*text) {
        perror("Reading input string failed");
        return STATUS_IO_ERROR;
    }

    fprintf(stderr, "Input string to search for: ");
    *pattern = input_data(stdin, pattern_length);
    if (!*pattern) {
        perror("Reading search string failed");
        free(*text);
        *text = NULL;
        return STATUS_IO_ERROR;
    }
    return STATUS_OK;
}

static status_t run_processes(const task_t *tasks, long long count, double *elapsed) {
    pid_t *processes = malloc((size_t)count * sizeof *processes);
    if (!processes) return STATUS_NO_MEMORY;

    struct timespec t_start, t_end;
    if (clock_gettime(CLOCK_MONOTONIC, &t_start) == -1) {
        perror("clock_gettime");
        free(processes);
        return STATUS_TIME_ERROR;
    }

    status_t status = STATUS_OK;
    long long created = 0;
    for (long long i = 0; i < count; ++i) {
        pid_t pid = fork();
        if (pid == -1) {
            perror("fork");
            status = STATUS_PROCESS_ERROR;
            break;
        }
        if (pid == 0) {
            worker(&tasks[i]);
            _exit(STATUS_OK);
        }
        processes[created++] = pid;
    }

    for (long long i = 0; i < created; ++i) {
        int child_status;
        pid_t result;
        do {
            result = waitpid(processes[i], &child_status, 0);
        } while (result == -1 && errno == EINTR);

        if (result == -1) {
            perror("waitpid");
            status = STATUS_PROCESS_ERROR;
        } else if (!WIFEXITED(child_status) || WEXITSTATUS(child_status) != STATUS_OK) {
            if (WIFSIGNALED(child_status)) fprintf(stderr, "Process %ld terminated by signal %d.\n", (long)processes[i], WTERMSIG(child_status));
            else fprintf(stderr, "Process %ld failed.\n", (long)processes[i]);
            status = STATUS_PROCESS_ERROR;
        }
    }

    if (clock_gettime(CLOCK_MONOTONIC, &t_end) == -1) {
        perror("clock_gettime");
        status = STATUS_TIME_ERROR;
    }

    free(processes);
    if (status == STATUS_OK) *elapsed = elapsed_seconds(&t_start, &t_end);
    return status;
}

static void print_result(const task_t *tasks, long long count, double elapsed) {
    size_t total = 0;
    for (long long i = 0; i < count; ++i) {
        for (size_t j = 0; j < *tasks[i].result_count; ++j) {
            printf(total == 0 ? "%zu" : " %zu", tasks[i].positions[j]);
            ++total;
        }
    }
    if (total == 0) printf("No occurrences found.\n");
    else printf("\n");
    printf("Occurrences: %zu\n", total);
    printf("Processes: %lld, time: %.6f s\n", count, elapsed);
}

static status_t close_shared_file(FILE *file, size_t *shared, size_t mapping_size, status_t status) {
    if (shared != MAP_FAILED && munmap(shared, mapping_size) == -1) {
        perror("munmap");
        status = STATUS_IO_ERROR;
    }
    if (fclose(file) == EOF) {
        perror("fclose");
        status = STATUS_IO_ERROR;
    }
    return status;
}

static status_t search(const char *text, size_t text_length, const char *pattern, size_t pattern_length, long long processes_count) {
    if (pattern_length == 0) {
        fprintf(stderr, "Search string must not be empty.\n");
        return STATUS_BAD_ARGS;
    }
    if (pattern_length > text_length) {
        printf("No occurrences found.\n");
        return STATUS_OK;
    }

    size_t positions_count = text_length - pattern_length + 1;
    if ((size_t)processes_count > positions_count) processes_count = (long long)positions_count;

    size_t count = (size_t)processes_count;
    if (count > SIZE_MAX / sizeof(size_t) || positions_count > SIZE_MAX / sizeof(size_t) - count) {
        fprintf(stderr, "Shared results are too large.\n");
        return STATUS_NO_MEMORY;
    }

    size_t mapping_size = (count + positions_count) * sizeof(size_t);
    off_t file_size = (off_t)mapping_size;
    if (file_size <= 0 || (uintmax_t)file_size != (uintmax_t)mapping_size) {
        fprintf(stderr, "Shared file is too large.\n");
        return STATUS_IO_ERROR;
    }

    FILE *shared_file = tmpfile();
    if (!shared_file) {
        perror("tmpfile");
        return STATUS_IO_ERROR;
    }

    int fd = fileno(shared_file);
    if (fd == -1 || ftruncate(fd, file_size) == -1) {
        perror("Preparing shared file");
        return close_shared_file(shared_file, MAP_FAILED, mapping_size, STATUS_IO_ERROR);
    }

    size_t *shared = mmap(NULL, mapping_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (shared == MAP_FAILED) {
        perror("mmap");
        return close_shared_file(shared_file, MAP_FAILED, mapping_size, STATUS_IO_ERROR);
    }

    size_t *result_counts = shared;
    size_t *result_positions = shared + count;
    memset(result_counts, 0, count * sizeof(*result_counts));

    task_t *tasks = calloc(count, sizeof *tasks);
    if (!tasks) {
        fprintf(stderr, "Memory allocation for tasks failed.\n");
        return close_shared_file(shared_file, shared, mapping_size, STATUS_NO_MEMORY);
    }

    size_t chunk = positions_count / (size_t)processes_count;
    size_t remainder = positions_count % (size_t)processes_count;
    size_t position = 0;

    for (long long i = 0; i < processes_count; ++i) {
        size_t size = chunk + ((size_t)i < remainder ? 1 : 0);

        tasks[i].text = text;
        tasks[i].pattern = pattern;
        tasks[i].pattern_length = pattern_length;
        tasks[i].from = position;
        tasks[i].to = position + size;
        tasks[i].positions = result_positions + position;
        tasks[i].result_count = &result_counts[i];
        position += size;
    }

    double elapsed = 0;
    status_t status = run_processes(tasks, processes_count, &elapsed);
    if (status == STATUS_OK) print_result(tasks, processes_count, elapsed);

    free(tasks);
    return close_shared_file(shared_file, shared, mapping_size, status);
}

int main(int argc, char *argv[]) {
    long long processes_count = 0;
    int opt;

    while ((opt = getopt(argc, argv, "t:h")) != -1) {
        switch (opt) {
        case 't':
            if (parse_ll(optarg, 1, 1024, &processes_count) != STATUS_OK) {
                fprintf(stderr, "Invalid process count: '%s' (expected 1..1024).\n", optarg);
                return STATUS_BAD_ARGS;
            }
            break;
        case 'h':
            print_usage(argv[0]);
            return STATUS_OK;
        default:
            print_usage(argv[0]);
            return STATUS_BAD_ARGS;
        }
    }

    if (optind < argc) {
        fprintf(stderr, "Unexpected argument: '%s'.\n", argv[optind]);
        print_usage(argv[0]);
        return STATUS_BAD_ARGS;
    }
    if (processes_count == 0) {
        print_usage(argv[0]);
        return STATUS_BAD_ARGS;
    }

    char *input_string = NULL;
    char *search_string = NULL;
    size_t input_length = 0;
    size_t search_length = 0;

    status_t status = read_strings(&input_string, &input_length, &search_string, &search_length);
    if (status == STATUS_OK) status = search(input_string, input_length, search_string, search_length, processes_count);

    free(search_string);
    free(input_string);

    if (fflush(stdout) == EOF || ferror(stdout)) {
        fprintf(stderr, "Error writing to stdout.\n");
        if (status == STATUS_OK) status = STATUS_IO_ERROR;
    }

    return status;
}
