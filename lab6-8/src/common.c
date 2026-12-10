#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <zmq.h>
#include "common.h"

int64_t now_ms(void) {
    struct timespec value;
    clock_gettime(CLOCK_MONOTONIC, &value);
    return (int64_t)value.tv_sec * 1000 + value.tv_nsec / 1000000;
}

static void endpoint(char *buffer, size_t size, const char *directory, int slot) {
    snprintf(buffer, size, "ipc://%s/%d", directory, slot);
}

int open_transport(transport_t *transport, const char *directory, int slot) {
    memset(transport, 0, sizeof(*transport));
    snprintf(transport->directory, sizeof(transport->directory), "%s", directory);
    transport->context = zmq_ctx_new();
    if (!transport->context) return -1;
    transport->input = zmq_socket(transport->context, ZMQ_PULL);
    if (!transport->input) return -1;
    int linger = 0;
    zmq_setsockopt(transport->input, ZMQ_LINGER, &linger, sizeof(linger));
    char address[192];
    endpoint(address, sizeof(address), directory, slot);
    return zmq_bind(transport->input, address);
}

int send_message(transport_t *transport, int slot, const void *data, size_t size) {
    if (slot < 0 || slot > MAX_NODES) return -1;
    if (!transport->output[slot]) {
        void *socket = zmq_socket(transport->context, ZMQ_PUSH);
        if (!socket) return -1;
        int linger = 0, timeout = 0, limit = 16;
        zmq_setsockopt(socket, ZMQ_LINGER, &linger, sizeof(linger));
        zmq_setsockopt(socket, ZMQ_SNDTIMEO, &timeout, sizeof(timeout));
        zmq_setsockopt(socket, ZMQ_SNDHWM, &limit, sizeof(limit));
        char address[192];
        endpoint(address, sizeof(address), transport->directory, slot);
        if (zmq_connect(socket, address) != 0) {
            zmq_close(socket);
            return -1;
        }
        transport->output[slot] = socket;
    }
    return zmq_send(transport->output[slot], data, size, ZMQ_DONTWAIT) < 0 ? -1 : 0;
}

void close_transport(transport_t *transport) {
    for (int i = 0; i <= MAX_NODES; ++i)
        if (transport->output[i]) zmq_close(transport->output[i]);
    if (transport->input) zmq_close(transport->input);
    if (transport->context) zmq_ctx_term(transport->context);
}
