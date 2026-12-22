#include "common.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zmq.h>

#define MAX_USERS 256

typedef struct {
    uint64_t id;
    route_t route;
    char name[LOGIN_SIZE];
    int64_t last_seen;
} user_t;

static user_t users[MAX_USERS];
static uint64_t sequence;
static volatile sig_atomic_t stopping;

static void stop(int sig) {
    (void)sig;
    stopping = 1;
}

static user_t *by_name(const char *name) {
    for (int i = 0; i < MAX_USERS; ++i)
        if (users[i].id && !strcmp(users[i].name, name)) return &users[i];
    return NULL;
}

static const char *login(const route_t *route, const char *name) {
    if (!valid_login(name)) return "Error: use 1-31 letters A-Z, a-z, digits, _ or -";
    if (by_name(name)) return "Error: login already in use";
    for (int i = 0; i < MAX_USERS; ++i) {
        if (users[i].id) continue;
        users[i].id = ++sequence;
        users[i].route = *route;
        users[i].last_seen = now_ms();
        strcpy(users[i].name, name);
        return "OK login";
    }
    return "Error: server full";
}

static int parse(char *line, request_t *item) {
    char *peer = strchr(line, ' ');
    if (!peer) return 0;
    *peer++ = 0;
    char *text = strchr(peer, ' ');
    if (text) *text++ = 0;
    if (!strcmp(line, "history")) {
        if (text) return 0;
        item->op = HISTORY;
    } else {
        if (!text || !*text || strlen(text) >= TEXT_SIZE) return 0;
        strcpy(item->text, text);
        if (!strcmp(line, "send")) item->op = SAVE;
        else if (!strcmp(line, "search")) item->op = SEARCH;
        else return 0;
    }
    if (item->op == SEARCH && !strcmp(peer, "*")) return 1;
    if (!valid_login(peer)) return 0;
    strcpy(item->peer, peer);
    return 1;
}

static void handle_client(void *socket, int storage) {
    route_t route = {0};
    char line[FRAME_SIZE];
    if (receive_message(socket, &route, line)) return;
    user_t *user = NULL;
    for (int i = 0; i < MAX_USERS; ++i) {
        if (users[i].id && users[i].route.size == route.size &&
            !memcmp(users[i].route.data, route.data, route.size)) {
            user = &users[i];
            break;
        }
    }
    if (!user) {
        const char *answer = !strncmp(line, "login ", 6)
            ? login(&route, line + 6) : "Error: login required";
        send_message(socket, &route, answer);
        return;
    }
    user->last_seen = now_ms();
    if (!strcmp(line, "quit")) {
        user->id = 0;
    } else if (!strcmp(line, "ping")) {
        send_message(socket, &route, "pong");
    } else {
        request_t item = {.session = user->id};
        strcpy(item.user, user->name);
        if (!parse(line, &item))
            send_message(socket, &route, "Error: invalid command, login or message length");
        else if (send(storage, &item, sizeof(item), MSG_DONTWAIT | MSG_NOSIGNAL) < 0)
            send_message(socket, &route, "Error: storage busy, try again");
    }
}

static void handle_result(void *socket, request_t *item) {
    const char *answer = item->text;
    if (item->op == SAVE) {
        user_t *peer = by_name(item->peer);
        char message[FRAME_SIZE + LOGIN_SIZE + 4];
        snprintf(message, sizeof(message), "[%s] %s", item->user, item->text);
        answer = peer && !send_message(socket, &peer->route, message)
            ? "OK saved and queued" : "OK saved to history";
    }
    user_t *user = by_name(item->user);
    if (user && user->id == item->session && send_message(socket, &user->route, answer))
        user->id = 0;
}

static int serve(void *socket, int storage) {
    zmq_pollitem_t inputs[] = {
        {socket, 0, ZMQ_POLLIN, 0}, {NULL, storage, ZMQ_POLLIN, 0}
    };
    while (!stopping) {
        if (zmq_poll(inputs, 2, 1000) < 0) {
            if (errno == EINTR) continue;
            perror("poll");
            return 1;
        }
        int64_t now = now_ms();
        for (int i = 0; i < MAX_USERS; ++i)
            if (users[i].id && now - users[i].last_seen > TIMEOUT_MS) users[i].id = 0;
        if (inputs[1].revents) {
            request_t item;
            if (recv(storage, &item, sizeof(item), 0) != (ssize_t)sizeof(item)) {
                if (stopping) break;
                fprintf(stderr, "Storage disconnected\n");
                return 1;
            }
            handle_result(socket, &item);
        }
        if (inputs[0].revents & ZMQ_POLLIN) handle_client(socket, storage);
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 3) {
        fprintf(stderr, "Usage: %s [endpoint] [database]\n", argv[0]);
        return 1;
    }
    const char *address = argc > 1 ? argv[1] : "tcp://*:5555";
    const char *database = argc > 2 ? argv[2] : "history.db";
    struct sigaction action = {.sa_handler = stop};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) {
        perror("socketpair");
        return 1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        close(pair[0]);
        close(pair[1]);
        return 1;
    }
    if (!pid) {
        close(pair[0]);
        signal(SIGINT, SIG_IGN);
        char fd[32], path[4096];
        snprintf(fd, sizeof(fd), "%d", pair[1]);
        const char *slash = strrchr(argv[0], '/');
        int length = slash ? (int)(slash - argv[0]) : 1;
        if (snprintf(path, sizeof(path), "%.*s/storage", length, slash ? argv[0] : ".")
            >= (int)sizeof(path)) _exit(127);
        execl(path, "storage", database, fd, (char *)NULL);
        perror("exec storage");
        _exit(127);
    }
    close(pair[1]);
    char ready;
    int result = 1;
    transport_t transport = {0};
    if (recv(pair[0], &ready, 1, 0) != 1 || ready != 'R') {
        fprintf(stderr, "Storage startup failed\n");
    } else if (open_transport(&transport, address, 1)) {
        perror("ZeroMQ");
    } else {
        printf("Listening on %s, database %s\n", address, database);
        result = serve(transport.socket, pair[0]);
        close_transport(&transport);
    }
    shutdown(pair[0], SHUT_WR);
    request_t pending;
    while (recv(pair[0], &pending, sizeof(pending), 0) > 0) {}
    close(pair[0]);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
    return result;
}
