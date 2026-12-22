#include "common.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zmq.h>

int64_t now_ms(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) < 0) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return (int64_t)value.tv_sec * 1000 + value.tv_nsec / 1000000;
}

int install_handlers(void (*handler)(int)) {
    struct sigaction action = {.sa_handler = handler};
    if (sigemptyset(&action.sa_mask) < 0 ||
        sigaction(SIGINT, &action, NULL) < 0 ||
        sigaction(SIGTERM, &action, NULL) < 0) {
        perror("signal setup");
        return -1;
    }
    return 0;
}

int parse_login(char login[LOGIN_SIZE], const char *name) {
    size_t length = strnlen(name, LOGIN_SIZE);
    if (length == 0 || length == LOGIN_SIZE) return 0;
    const char *allowed = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    if (strspn(name, allowed) != length) return 0;
    memset(login, 0, LOGIN_SIZE);
    memcpy(login, name, length);
    return 1;
}

void close_transport(transport_t *transport) {
    if (transport->socket) zmq_close(transport->socket);
    if (transport->context) zmq_ctx_term(transport->context);
}

int open_transport(transport_t *transport, const char *address, int server) {
    transport->context = zmq_ctx_new();
    if (!transport->context) return -1;
    void *socket = zmq_socket(transport->context, server ? ZMQ_ROUTER : ZMQ_DEALER);
    transport->socket = socket;
    int linger = 500, timeout = 100, mandatory = 1;
    int64_t limit = FRAME_SIZE;
    if (!socket ||
        zmq_setsockopt(socket, ZMQ_LINGER, &linger, sizeof(linger)) ||
        zmq_setsockopt(socket, ZMQ_SNDTIMEO, &timeout, sizeof(timeout)) ||
        zmq_setsockopt(socket, ZMQ_MAXMSGSIZE, &limit, sizeof(limit)) ||
        (server && zmq_setsockopt(socket, ZMQ_ROUTER_MANDATORY, &mandatory, sizeof(mandatory))) ||
        (server ? zmq_bind(socket, address) : zmq_connect(socket, address))) {
        close_transport(transport);
        return -1;
    }
    return 0;
}

int send_message(void *socket, const route_t *route, const char *text) {
    if (route && zmq_send(socket, route->data, route->size, ZMQ_SNDMORE) < 0)
        return -1;
    return zmq_send(socket, text, strlen(text), 0) < 0 ? -1 : 0;
}

static int more(void *socket) {
    int value = 0;
    size_t size = sizeof(value);
    return zmq_getsockopt(socket, ZMQ_RCVMORE, &value, &size) == 0 && value;
}

int receive_message(void *socket, route_t *route, char *text) {
    if (route) {
        int n = zmq_recv(socket, route->data, sizeof(route->data), 0);
        if (n <= 0 || n > (int)sizeof(route->data) || !more(socket)) return -1;
        route->size = (size_t)n;
    }
    int n = zmq_recv(socket, text, FRAME_SIZE - 1, 0);
    if (more(socket)) {
        while (more(socket))
            if (zmq_recv(socket, text, FRAME_SIZE, 0) < 0) break;
        return -1;
    }
    if (n <= 0 || n >= FRAME_SIZE || memchr(text, 0, n)) return -1;
    text[n] = 0;
    for (int i = 0; i < n; ++i)
        if ((unsigned char)text[i] < 32 || text[i] == 127) return -1;
    return 0;
}
