#define _XOPEN_SOURCE 700
#include "common.h"
#include <errno.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int channel;

static int database_path(const char *input, char path[PATH_MAX]) {
    size_t length = strnlen(input, PATH_MAX);
    if (!length || length == PATH_MAX || !strcmp(input, ":memory:") ||
        !strncmp(input, "file:", 5)) return 0;
    for (size_t i = 0; i < length; ++i)
        if ((unsigned char)input[i] < 32 || input[i] == 127) return 0;

    // The database may be new, so resolve only its existing parent directory.
    const char *slash = strrchr(input, '/');
    const char *name = slash ? slash + 1 : input;
    if (!*name || !strcmp(name, ".") || !strcmp(name, "..") ||
        strlen(name) > NAME_MAX) return 0;

    char parent[PATH_MAX] = ".";
    if (slash) {
        size_t prefix = (size_t)(name - input);
        memcpy(parent, input, prefix);
        parent[prefix] = 0;
    }
    char directory[PATH_MAX];
    if (!realpath(parent, directory)) return 0;
    const char *separator = !strcmp(directory, "/") ? "" : "/";
    int written = snprintf(path, PATH_MAX, "%s%s%s", directory, separator, name);
    if (written < 0 || written >= PATH_MAX) return 0;

    struct stat info;
    if (lstat(path, &info) == 0) return S_ISREG(info.st_mode);
    return errno == ENOENT;
}

static int create_schema(sqlite3 *db) {
    const char *statements[] = {
        "CREATE TABLE IF NOT EXISTS messages("
        "id INTEGER PRIMARY KEY, sent TEXT DEFAULT CURRENT_TIMESTAMP,"
        "sender TEXT NOT NULL, recipient TEXT NOT NULL, body TEXT NOT NULL)",
        "CREATE INDEX IF NOT EXISTS by_sender ON messages(sender)",
        "CREATE INDEX IF NOT EXISTS by_recipient ON messages(recipient)"
    };
    for (size_t i = 0; i < sizeof(statements) / sizeof(statements[0]); ++i) {
        sqlite3_stmt *stmt = NULL;
        if (sqlite3_prepare_v2(db, statements[i], -1, &stmt, NULL) != SQLITE_OK)
            return 0;
        int rc = sqlite3_step(stmt);
        if (sqlite3_finalize(stmt) != SQLITE_OK || rc != SQLITE_DONE) return 0;
    }
    return 1;
}

static int reply(request_t *item, operation_t op, const char *text) {
    item->op = op;
    if (text) snprintf(item->text, sizeof(item->text), "%s", text);
    return send(channel, item, sizeof(*item), MSG_NOSIGNAL) == (ssize_t)sizeof(*item);
}

static int execute(sqlite3 *db, request_t *item) {
    if ((item->op != SAVE && item->op != HISTORY && item->op != SEARCH) ||
        !memchr(item->user, 0, sizeof(item->user)) ||
        !memchr(item->peer, 0, sizeof(item->peer)) ||
        !memchr(item->text, 0, TEXT_SIZE))
        return reply(item, ERROR_DB, "Error: invalid storage request");
    const char *insert = "INSERT INTO messages(sender,recipient,body) VALUES(?1,?2,?3)";
    const char *query =
        "SELECT datetime(sent,'localtime'),sender,recipient,body FROM messages "
        "WHERE ((sender=?1 AND (?2='' OR recipient=?2)) "
        "OR (recipient=?1 AND (?2='' OR sender=?2))) "
        "AND instr(body,?3)>0 ORDER BY id";
    int save = item->op == SAVE;
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, save ? insert : query, -1, &stmt, NULL);
    if (rc == SQLITE_OK) rc = sqlite3_bind_text(stmt, 1, item->user, -1, SQLITE_STATIC);
    if (rc == SQLITE_OK) rc = sqlite3_bind_text(stmt, 2, item->peer, -1, SQLITE_STATIC);
    if (rc == SQLITE_OK) rc = sqlite3_bind_text(stmt, 3, item->text, -1, SQLITE_TRANSIENT);
    size_t count = 0;
    int disconnected = 0;
    if (rc == SQLITE_OK) {
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            const unsigned char *sent = sqlite3_column_text(stmt, 0);
            const unsigned char *sender = sqlite3_column_text(stmt, 1);
            const unsigned char *recipient = sqlite3_column_text(stmt, 2);
            const unsigned char *body = sqlite3_column_text(stmt, 3);
            if (!sent || !sender || !recipient || !body) {
                rc = SQLITE_ERROR;
                break;
            }
            int sent_len = sqlite3_column_bytes(stmt, 0);
            int sender_len = sqlite3_column_bytes(stmt, 1);
            int recipient_len = sqlite3_column_bytes(stmt, 2);
            int body_len = sqlite3_column_bytes(stmt, 3);
            if (sent_len != 19 || sender_len <= 0 || sender_len >= LOGIN_SIZE ||
                recipient_len <= 0 || recipient_len >= LOGIN_SIZE ||
                body_len <= 0 || body_len >= TEXT_SIZE) {
                rc = SQLITE_MISMATCH;
                break;
            }
            int length = snprintf(item->text, sizeof(item->text),
                                  "[%.*s] %.*s -> %.*s: %.*s", sent_len, sent,
                                  sender_len, sender, recipient_len, recipient, body_len, body);
            if (length < 0 || length >= (int)sizeof(item->text)) {
                rc = SQLITE_TOOBIG;
                break;
            }
            if (!reply(item, ROW, NULL)) {
                disconnected = 1;
                break;
            }
            ++count;
        }
    }
    int final_rc = sqlite3_finalize(stmt);
    if (disconnected) return 0;
    if (rc != SQLITE_DONE || final_rc != SQLITE_OK) {
        fprintf(stderr, "SQLite: %s\n", sqlite3_errstr(rc == SQLITE_DONE ? final_rc : rc));
        return reply(item, ERROR_DB, "Error: database operation failed");
    }
    if (save) return reply(item, SAVE, NULL);
    snprintf(item->text, sizeof(item->text), "Results: %zu", count);
    return reply(item, DONE, NULL);
}

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    char *end;
    errno = 0;
    long fd = strtol(argv[2], &end, 10);
    if (errno || end == argv[2] || *end || fd < 0 || fd > INT_MAX) return 1;
    channel = (int)fd;
    sqlite3 *db = NULL;
    int result = 1;
    char path[PATH_MAX];
    if (!database_path(argv[1], path)) {
        fprintf(stderr, "Invalid database path: expected a regular file in an existing directory\n");
        close(channel);
        return 1;
    }
    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOFOLLOW;
    if (sqlite3_open_v2(path, &db, flags, NULL) != SQLITE_OK || !create_schema(db)) {
        fprintf(stderr, "SQLite: %s\n", db ? sqlite3_errmsg(db) : "out of memory");
    } else if (send(channel, "R", 1, MSG_NOSIGNAL) == 1) {
        request_t item;
        ssize_t n;
        while ((n = recv(channel, &item, sizeof(item), 0)) == (ssize_t)sizeof(item))
            if (!execute(db, &item)) break;
        if (n == 0) result = 0;
    }
    close(channel);
    if (db && sqlite3_close(db) != SQLITE_OK) {
        fprintf(stderr, "SQLite close failed\n");
        return 1;
    }
    return result;
}
