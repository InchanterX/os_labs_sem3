#ifndef COMMON_H
#define COMMON_H

#include <stddef.h>
#include <stdint.h>

#define MAX_NODES 1024
#define MAX_NUMBERS 100000000
#define TIMEOUT_MS 3000

typedef enum { OP_PING, OP_EXEC } operation_t;
typedef struct {
    uint64_t request;
    int operation, target, depth, position, reply, error;
    int route[MAX_NODES + 1];
    int64_t result;
    size_t count;
} header_t;

typedef struct {
    void *context, *input;
    void *output[MAX_NODES + 1];
    char directory[128];
} transport_t;

int64_t now_ms(void);
int open_transport(transport_t *transport, const char *directory, int slot);
void close_transport(transport_t *transport);
int send_message(transport_t *transport, int slot, const void *data, size_t size);
int worker(const char *directory, int slot, int ready_fd);

#endif
