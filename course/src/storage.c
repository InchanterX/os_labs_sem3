#include "common.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int channel;

static int reply(request_t *item, operation_t op, const char *text) {
    item->op = op;
    if (text) snprintf(item->text, sizeof(item->text), "%s", text);
    return send(channel, item, sizeof(*item), MSG_NOSIGNAL) == (ssize_t)sizeof(*item);
}

static int execute(sqlite3 *db, request_t *item) {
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
    int count = 0;
    if (rc == SQLITE_OK) {
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            snprintf(item->text, sizeof(item->text), "[%s] %s -> %s: %s",
                     sqlite3_column_text(stmt, 0), sqlite3_column_text(stmt, 1),
                     sqlite3_column_text(stmt, 2), sqlite3_column_text(stmt, 3));
            if (!reply(item, ROW, NULL)) {
                sqlite3_finalize(stmt);
                return 0;
            }
            ++count;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        fprintf(stderr, "SQLite: %s\n", sqlite3_errmsg(db));
        return reply(item, ERROR_DB, "Error: database operation failed");
    }
    if (save) return reply(item, SAVE, NULL);
    snprintf(item->text, sizeof(item->text), "Results: %d", count);
    return reply(item, DONE, NULL);
}

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    char *end;
    long fd = strtol(argv[2], &end, 10);
    if (end == argv[2] || *end || fd < 0 || fd > INT_MAX) return 1;
    channel = (int)fd;
    sqlite3 *db = NULL;
    const char *schema =
        "CREATE TABLE IF NOT EXISTS messages("
        "id INTEGER PRIMARY KEY, sent TEXT DEFAULT CURRENT_TIMESTAMP,"
        "sender TEXT NOT NULL, recipient TEXT NOT NULL, body TEXT NOT NULL);"
        "CREATE INDEX IF NOT EXISTS by_sender ON messages(sender);"
        "CREATE INDEX IF NOT EXISTS by_recipient ON messages(recipient);";
    if (sqlite3_open(argv[1], &db) != SQLITE_OK ||
        sqlite3_exec(db, schema, NULL, NULL, NULL) != SQLITE_OK) {
        fprintf(stderr, "SQLite: %s\n", sqlite3_errmsg(db));
        sqlite3_close(db);
        return 1;
    }
    request_t item;
    if (send(channel, "R", 1, MSG_NOSIGNAL) == 1) {
        while (recv(channel, &item, sizeof(item), 0) == (ssize_t)sizeof(item))
            if (!execute(db, &item)) break;
    }
    close(channel);
    sqlite3_close(db);
    return 0;
}
