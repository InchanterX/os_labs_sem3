#include "common.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <zmq.h>

static volatile sig_atomic_t stopping;

static void stop(int sig) {
    (void)sig;
    stopping = 1;
}

static int connect_user(void *socket, const char *name) {
    char text[FRAME_SIZE];
    snprintf(text, sizeof(text), "login %s", name);
    if (send_message(socket, NULL, text)) {
        perror("login");
        return 0;
    }
    zmq_pollitem_t input = {socket, 0, ZMQ_POLLIN, 0};
    if (zmq_poll(&input, 1, 5000) <= 0 || receive_message(socket, NULL, text)) {
        fprintf(stderr, "No login response\n");
        return 0;
    }
    puts(text);
    return !strcmp(text, "OK login");
}

static void help(void) {
    puts("send LOGIN TEXT\nhistory LOGIN\nsearch LOGIN TEXT\nsearch * TEXT\nhelp\nquit");
}

static int chat(void *socket) {
    zmq_pollitem_t inputs[] = {
        {socket, 0, ZMQ_POLLIN, 0}, {NULL, STDIN_FILENO, ZMQ_POLLIN, 0}
    };
    int64_t last_reply = now_ms(), next_ping = last_reply + HEARTBEAT_MS;
    char line[FRAME_SIZE];
    size_t used = 0;
    help();
    while (!stopping) {
        if (zmq_poll(inputs, 2, 500) < 0) {
            if (errno == EINTR) continue;
            perror("poll");
            return 1;
        }
        int64_t now = now_ms();
        if (inputs[0].revents & ZMQ_POLLIN) {
            char text[FRAME_SIZE];
            if (receive_message(socket, NULL, text)) return 1;
            last_reply = now;
            if (strcmp(text, "pong")) puts(text);
            if (!strcmp(text, "Error: login required")) return 1;
        }
        if (now - last_reply > TIMEOUT_MS) {
            fprintf(stderr, "Server timeout\n");
            return 1;
        }
        if (now >= next_ping) {
            if (send_message(socket, NULL, "ping")) return 1;
            next_ping = now + HEARTBEAT_MS;
        }
        if (inputs[1].revents) {
            char buffer[1024];
            ssize_t n = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            for (ssize_t i = 0; i < n; ++i) {
                if (buffer[i] != '\n') {
                    if (used < sizeof(line)) line[used++] = buffer[i];
                    continue;
                }
                if (used == sizeof(line)) {
                    puts("Error: line too long");
                } else if (used) {
                    line[used] = 0;
                    if (!strcmp(line, "quit")) return 0;
                    if (!strcmp(line, "help")) help();
                    else if (send_message(socket, NULL, line)) {
                        perror("send");
                        return 1;
                    }
                }
                used = 0;
            }
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 3 || !valid_login(argv[1])) {
        fprintf(stderr, "Usage: %s LOGIN [endpoint] (1-31 letters A-Z, a-z, digits, _ or -)\n",
                argv[0]);
        return 1;
    }
    const char *address = argc == 3 ? argv[2] : "tcp://127.0.0.1:5555";
    struct sigaction action = {.sa_handler = stop};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    transport_t transport = {0};
    if (open_transport(&transport, address, 0)) {
        perror("ZeroMQ");
        return 1;
    }
    int result = 1;
    if (connect_user(transport.socket, argv[1])) {
        result = chat(transport.socket);
        send_message(transport.socket, NULL, "quit");
    }
    close_transport(&transport);
    return result;
}
