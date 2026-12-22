#ifndef COMMON_H
#define COMMON_H

#include <stdint.h>
#include <stddef.h>

#define LOGIN_SIZE 32
#define TEXT_SIZE 2049
#define FRAME_SIZE 2304
#define HEARTBEAT_MS 3000
#define TIMEOUT_MS 15000

typedef struct {
    unsigned char data[255];
    size_t size;
} route_t;

typedef struct {
    void *context, *socket;
} transport_t;

typedef enum { SAVE, HISTORY, SEARCH, ROW, DONE, ERROR_DB } operation_t;
typedef struct {
    operation_t op;
    uint64_t session;
    char user[LOGIN_SIZE], peer[LOGIN_SIZE];
    char text[FRAME_SIZE];
} request_t;

int64_t now_ms(void);
int install_handlers(void (*handler)(int));
int parse_login(char login[LOGIN_SIZE], const char *name);
int open_transport(transport_t *transport, const char *address, int server);
void close_transport(transport_t *transport);
int send_message(void *socket, const route_t *route, const char *text);
int receive_message(void *socket, route_t *route, char *text);

#endif
