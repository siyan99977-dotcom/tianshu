/*
 * tianshu-db —— 极简 SQLite CLI，输出 JSON
 * 用途：天枢模块读写 LSPosed 配置库（modules_config.db）
 * 编译: gcc -static -O2 -s -o tianshu-db tianshu-db.c -lsqlite3 -lpthread -ldl -lm
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sqlite3.h>

static void esc(const unsigned char *s) {
    putchar('"');
    if (s) {
        for (; *s; s++) {
            switch (*s) {
            case '"':  fputs("\\\"", stdout); break;
            case '\\': fputs("\\\\", stdout); break;
            case '\n': fputs("\\n", stdout);  break;
            case '\r': fputs("\\r", stdout);  break;
            case '\t': fputs("\\t", stdout);  break;
            default:
                if (*s < 0x20) printf("\\u%04x", *s);
                else putchar(*s);
            }
        }
    }
    putchar('"');
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <db-path> <sql> [more-sql ...]\n", argv[0]);
        return 2;
    }
    sqlite3 *db = NULL;
    int rc = sqlite3_open_v2(argv[1], &db,
                             SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "open failed: %s\n", sqlite3_errmsg(db));
        sqlite3_close(db);
        return 3;
    }
    sqlite3_busy_timeout(db, 5000);

    int rows = 0, total_changes = 0;
    printf("[");

    for (int a = 2; a < argc; a++) {
        const char *sql = argv[a];
        const char *tail = sql;
        while (tail && *tail) {
            sqlite3_stmt *st = NULL;
            rc = sqlite3_prepare_v2(db, tail, -1, &st, &tail);
            if (rc != SQLITE_OK) {
                fprintf(stderr, "sql error: %s\n", sqlite3_errmsg(db));
                sqlite3_close(db);
                printf("]\n");
                return 4;
            }
            if (!st) { if (tail == sql) break; continue; }

            int ncol = sqlite3_column_count(st);
            while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
                if (rows) putchar(',');
                rows++;
                putchar('{');
                for (int i = 0; i < ncol; i++) {
                    if (i) putchar(',');
                    esc((const unsigned char *)sqlite3_column_name(st, i));
                    putchar(':');
                    switch (sqlite3_column_type(st, i)) {
                    case SQLITE_INTEGER:
                        printf("%lld", (long long)sqlite3_column_int64(st, i));
                        break;
                    case SQLITE_FLOAT:
                        printf("%.17g", sqlite3_column_double(st, i));
                        break;
                    case SQLITE_NULL:
                        fputs("null", stdout);
                        break;
                    case SQLITE_BLOB:
                        printf("\"<blob:%d>\"", sqlite3_column_bytes(st, i));
                        break;
                    default:
                        esc(sqlite3_column_text(st, i));
                    }
                }
                putchar('}');
            }
            if (rc != SQLITE_DONE) {
                fprintf(stderr, "step error: %s\n", sqlite3_errmsg(db));
                sqlite3_finalize(st);
                sqlite3_close(db);
                printf("]\n");
                return 5;
            }
            total_changes += sqlite3_changes(db);
            sqlite3_finalize(st);
            if (tail == sql) break;
            sql = tail;
        }
    }

    if (rows == 0 && total_changes > 0) {
        printf("{\"changes\":%d}]\n", total_changes);
    } else {
        printf("]\n");
    }
    sqlite3_close(db);
    return 0;
}
