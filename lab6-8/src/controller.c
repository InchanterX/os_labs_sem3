#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zmq.h>
#include "common.h"

extern char **environ;

typedef struct { int id, parent, present; pid_t pid; } node_t;
typedef enum { CHECK, SUM, CREATE, REMOVE } action_t;
typedef struct pending {
    header_t header;
    action_t action;
    int new_id;
    int64_t deadline;
    struct pending *next;
} pending_t;

static node_t nodes[MAX_NODES + 1];
static int used;
static uint64_t sequence;
static pending_t *pending;
static transport_t transport;
static char executable[4096];
static volatile sig_atomic_t stopping;

static void stop(int signal_number) {
    (void)signal_number;
    stopping = 1;
}

static int find_node(int id) {
    if (id == -1) return 0;
    for (int i = 1; i <= used; ++i)
        if (nodes[i].present && nodes[i].id == id) return i;
    return -1;
}

static int number(char **text, int64_t *result) {
    while (isspace((unsigned char)**text)) ++*text;
    char *end;
    errno = 0;
    intmax_t value = strtoimax(*text, &end, 10);
    if (end == *text || errno == ERANGE || value < INT64_MIN || value > INT64_MAX ||
        (*end && !isspace((unsigned char)*end))) return -1;
    *text = end;
    *result = (int64_t)value;
    return 0;
}

static int end_of_line(char *text) {
    while (isspace((unsigned char)*text)) ++text;
    return *text == '\0';
}

static int id_number(char **text, int *id) {
    int64_t value;
    if (number(text, &value) || value < INT_MIN || value > INT_MAX) return -1;
    *id = (int)value;
    return 0;
}

static int reserved(int id) {
    if (find_node(id) >= 0) return 1;
    for (pending_t *item = pending; item; item = item->next)
        if (item->action == CREATE && item->new_id == id) return 1;
    return 0;
}

static int removing(int slot) {
    for (pending_t *item = pending; item; item = item->next) {
        if (item->action != REMOVE) continue;
        for (int current = slot; current; current = nodes[current].parent)
            if (current == item->header.route[item->header.depth]) return 1;
    }
    return 0;
}

static void create_node(int id, int parent) {
    if (used == MAX_NODES) {
        puts("Error: Node limit reached");
        return;
    }
    int slot = used + 1;
    int ready_pipe[2];
    if (pipe(ready_pipe)) { printf("Error: %s\n", strerror(errno)); return; }
    char slot_text[32], ready_text[32];
    snprintf(slot_text, sizeof(slot_text), "%d", slot);
    snprintf(ready_text, sizeof(ready_text), "%d", ready_pipe[1]);
    char *arguments[] = {executable, transport.directory, slot_text, ready_text, NULL};
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error) {
        close(ready_pipe[0]); close(ready_pipe[1]);
        printf("Error: %s\n", strerror(error)); return;
    }
    error = posix_spawn_file_actions_addclose(&actions, ready_pipe[0]);
    pid_t pid;
    if (!error) error = posix_spawn(&pid, executable, &actions, NULL, arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(ready_pipe[1]);
    if (error) {
        close(ready_pipe[0]);
        printf("Error: %s\n", strerror(error));
        return;
    }
    used = slot;
    struct pollfd ready = {ready_pipe[0], POLLIN, 0};
    char value = 0;
    int success = poll(&ready, 1, TIMEOUT_MS) > 0 &&
        (ready.revents & POLLIN) && read(ready_pipe[0], &value, 1) == 1 && value == 1;
    close(ready_pipe[0]);
    if (!success) {
        kill(pid, SIGTERM);
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
        puts("Error: Node startup failed");
        return;
    }
    nodes[slot] = (node_t){id, parent, 1, pid};
    printf("Ok: %ld\n", (long)pid);
}

static void unavailable(const pending_t *item) {
    if (item->action == CHECK) puts("Ok: 0");
    else if (item->action == CREATE) puts("Error: Parent is unavailable");
    else if (item->action == REMOVE) puts("Error: Node is unavailable");
    else printf("Error:%d: Node is unavailable\n", item->header.target);
}

static int submit(int slot, action_t action, int new_id, void *data, size_t size) {
    pending_t *item = calloc(1, sizeof(*item));
    if (!item) return -1;
    item->action = action;
    item->new_id = new_id;
    item->deadline = now_ms() + (action == SUM ? 30000 : TIMEOUT_MS);
    header_t *header = data;
    header->request = ++sequence;
    header->target = nodes[slot].id;
    header->operation = action == SUM ? OP_EXEC : OP_PING;
    int reverse[MAX_NODES], depth = 0;
    for (int current = slot; current; current = nodes[current].parent)
        reverse[depth++] = current;
    header->depth = depth;
    header->route[0] = 0;
    for (int i = 0; i < depth; ++i) header->route[i + 1] = reverse[depth - i - 1];
    header->position = 1;
    item->header = *header;
    if (send_message(&transport, header->route[1], data, size) != 0) {
        unavailable(item);
        free(item);
        return 0;
    }
    item->next = pending;
    pending = item;
    return 0;
}

static void finish(pending_t *item, const header_t *reply) {
    int slot = item->header.route[item->header.depth];
    if (item->action == CHECK) puts("Ok: 1");
    else if (item->action == CREATE) create_node(item->new_id, slot);
    else if (item->action == REMOVE) {
        if (nodes[slot].pid <= 0) { unavailable(item); return; }
        /* Existing requests through this node must finish before topology changes. */
        for (pending_t *other = pending; other; other = other->next) {
            if (other == item) continue;
            for (int i = 1; i <= other->header.depth; ++i) {
                if (other->header.route[i] == slot) {
                    puts("Error: Node is busy");
                    return;
                }
            }
        }
        if (kill(nodes[slot].pid, SIGTERM) != 0 && errno != ESRCH) {
            printf("Error: %s\n", strerror(errno));
            return;
        }
        while (waitpid(nodes[slot].pid, NULL, 0) < 0 && errno == EINTR) {}
        nodes[slot].pid = 0;
        nodes[slot].present = 0;
        for (int i = 1; i <= used; ++i)
            if (nodes[i].parent == slot) nodes[i].parent = nodes[slot].parent;
        puts("Ok");
    } else if (reply->error) {
        printf("Error:%d: %s\n", reply->target,
            reply->error == 2 ? "Sum overflow" : "Invalid arguments");
    } else printf("Ok:%d: %" PRId64 "\n", reply->target, reply->result);
}

static void receive_replies(void) {
    header_t reply;
    while (zmq_recv(transport.input, &reply, sizeof(reply), ZMQ_DONTWAIT) == (int)sizeof(reply)) {
        pending_t **link = &pending;
        while (*link && (*link)->header.request != reply.request) link = &(*link)->next;
        if (!*link || !reply.reply) continue;
        pending_t *item = *link;
        finish(item, &reply);
        *link = item->next;
        free(item);
    }
}

static void expire_requests(void) {
    int64_t now = now_ms();
    pending_t **link = &pending;
    while (*link) {
        pending_t *item = *link;
        if (now < item->deadline) { link = &item->next; continue; }
        unavailable(item);
        *link = item->next;
        free(item);
    }
}

static void wait_requests(int all) {
    while (!stopping) {
        int waiting = 0;
        for (pending_t *item = pending; item; item = item->next)
            if (all || item->action == CREATE || item->action == REMOVE) waiting = 1;
        if (!waiting) break;
        zmq_pollitem_t input = {transport.input, 0, ZMQ_POLLIN, 0};
        zmq_poll(&input, 1, 50);
        receive_replies();
        expire_requests();
    }
}

static void command(char *text) {
    while (isspace((unsigned char)*text)) ++text;
    if (!*text) return;
    char *name = text;
    while (*text && !isspace((unsigned char)*text)) ++text;
    if (*text) *text++ = '\0';
    if (!strcmp(name, "exit") && end_of_line(text)) { stopping = 1; return; }
    int id;
    if (id_number(&text, &id) || id == -1) { puts("Error: Invalid command or arguments"); return; }
    if (!strcmp(name, "create")) {
        int parent;
        if (id_number(&text, &parent) || !end_of_line(text)) {
            puts("Error: Invalid command or arguments"); return;
        }
        if (reserved(id)) { puts("Error: Already exists"); return; }
        int slot = find_node(parent);
        if (slot < 0) { puts("Error: Parent not found"); return; }
        if (!slot) { create_node(id, 0); return; }
        if (removing(slot)) { puts("Error: Parent is being removed"); return; }
        header_t header = {0};
        if (submit(slot, CREATE, id, &header, sizeof(header))) puts("Error: Out of memory");
        wait_requests(0);
        return;
    }
    int is_exec = !strcmp(name, "exec");
    int is_ping = !strcmp(name, "ping");
    int is_remove = !strcmp(name, "remove");
    if ((!is_exec && !is_ping && !is_remove) || (!is_exec && !end_of_line(text))) {
        puts("Error: Invalid command or arguments"); return;
    }
    int slot = find_node(id);
    if (slot < 0) {
        if (is_exec) printf("Error:%d: Not found\n", id);
        else puts("Error: Not found");
        return;
    }
    if (removing(slot)) {
        if (is_exec) printf("Error:%d: Node is being removed\n", id);
        else puts("Error: Node is being removed");
        return;
    }
    if (!is_exec) {
        if (is_remove) wait_requests(1);
        if (stopping) return;
        header_t header = {0};
        if (submit(slot, is_ping ? CHECK : REMOVE, 0, &header, sizeof(header)))
            puts("Error: Out of memory");
        if (is_remove) wait_requests(0);
        return;
    }
    int64_t count;
    if (number(&text, &count) || count < 1 || count > MAX_NUMBERS ||
        (uint64_t)count > (SIZE_MAX - sizeof(header_t)) / sizeof(int64_t)) {
        printf("Error:%d: Invalid arguments\n", id); return;
    }
    size_t size = sizeof(header_t) + (size_t)count * sizeof(int64_t);
    header_t *header = calloc(1, size);
    if (!header) { printf("Error:%d: Out of memory\n", id); return; }
    header->count = (size_t)count;
    unsigned char *values = (unsigned char *)header + sizeof(*header);
    int valid = 1;
    for (size_t i = 0; i < (size_t)count; ++i) {
        int64_t value;
        if (number(&text, &value)) { valid = 0; break; }
        memcpy(values + i * sizeof(value), &value, sizeof(value));
    }
    if (!valid || !end_of_line(text)) printf("Error:%d: Invalid arguments\n", id);
    else if (submit(slot, SUM, 0, header, size)) printf("Error:%d: Out of memory\n", id);
    free(header);
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    struct sigaction action = {0};
    action.sa_handler = stop;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    ssize_t length = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    if (length < 0 || (size_t)length >= sizeof(executable) - 5) return 1;
    executable[length] = '\0';
    char *slash = strrchr(executable, '/');
    if (!slash) return 1;
    strcpy(slash + 1, "node");
    char directory[] = "/tmp/os-lab6-8-XXXXXX";
    if (!mkdtemp(directory)) { perror("mkdtemp"); return 1; }
    if (open_transport(&transport, directory, 0)) {
        perror("ZeroMQ initialization");
        close_transport(&transport);
        rmdir(directory);
        return 1;
    }
    fprintf(stderr, "Commands: create id parent, exec id n k1 ... kn, ping id, remove id, exit.\n");
    char *line = NULL;
    size_t capacity = 0, filled = 0;
    int eof = 0, status = 0;
    while (!stopping && (!eof || pending)) {
        zmq_pollitem_t items[] = {{transport.input, 0, ZMQ_POLLIN, 0},
                                 {NULL, STDIN_FILENO, eof ? 0 : ZMQ_POLLIN, 0}};
        if (zmq_poll(items, 2, 50) < 0 && errno != EINTR) { status = 1; break; }
        receive_replies();
        expire_requests();
        if (!eof && (items[1].revents & (ZMQ_POLLIN | ZMQ_POLLERR))) {
            char buffer[8192];
            ssize_t bytes = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (bytes < 0 && errno == EINTR) continue;
            if (bytes < 0) { perror("read"); status = 1; break; }
            if (!bytes) {
                eof = 1;
                if (filled) { line[filled] = '\0'; command(line); filled = 0; }
            }
            for (ssize_t i = 0; i < bytes && !stopping; ++i) {
                if (filled + 1 >= capacity) {
                    size_t next = capacity ? capacity * 2 : 8192;
                    if (next <= capacity) { status = 1; stopping = 1; break; }
                    char *memory = realloc(line, next);
                    if (!memory) { puts("Error: Out of memory"); status = 1; stopping = 1; break; }
                    line = memory;
                    capacity = next;
                }
                if (buffer[i] == '\n') {
                    line[filled] = '\0';
                    command(line);
                    filled = 0;
                } else if (buffer[i] == '\0') {
                    /* Keep embedded NUL invalid instead of truncating the command. */
                    line[filled++] = '?';
                } else line[filled++] = buffer[i];
            }
        }
        /* Reap terminated children, retaining their IDs for availability checks. */
        pid_t dead;
        while ((dead = waitpid(-1, NULL, WNOHANG)) > 0)
            for (int i = 1; i <= used; ++i) if (nodes[i].pid == dead) nodes[i].pid = 0;
    }
    free(line);
    while (pending) { pending_t *next = pending->next; free(pending); pending = next; }
    for (int i = 1; i <= used; ++i) if (nodes[i].pid > 0) kill(nodes[i].pid, SIGTERM);
    for (int i = 1; i <= used; ++i)
        if (nodes[i].pid > 0) while (waitpid(nodes[i].pid, NULL, 0) < 0 && errno == EINTR) {}
    close_transport(&transport);
    for (int i = 0; i <= used; ++i) {
        char path[192];
        snprintf(path, sizeof(path), "%s/%d", directory, i);
        unlink(path);
    }
    rmdir(directory);
    return status;
}
