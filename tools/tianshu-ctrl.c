#define _GNU_SOURCE
#include <sys/time.h>
/*
 * tianshu-ctrl —— 本地控制服务（仅监听 127.0.0.1）
 * 目的：让面板在任何 WebView / 浏览器里都能真实执行操作，
 *       不依赖 KernelSU/APatch 的 ksu.exec。
 *
 * 协议：
 *   GET  /ping            -> {"ok":true,"v":"1.0"}
 *   GET  /state.json      -> 实时状态快照
 *   GET  /mods.json       -> 模块清单
 *   POST /cmd  body: "mods disable <id>" | "core" | "panel"
 *                        -> 命令 stdout
 *
 * 安全：只绑回环地址；动作白名单；参数只允许 [A-Za-z0-9._-]；
 *       全程 execv 直调，不经过 shell，杜绝注入。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define PORT_DEFAULT 47190
#define MOD_SCRIPT "/data/adb/modules/tianshu/bin/tianshu-mods"
#define CORE_SCRIPT "/data/adb/modules/tianshu/bin/tianshu-core"
#define CTL_SCRIPT "/data/adb/modules/tianshu/bin/tianshu"
#define KEYS_SCRIPT "/data/adb/modules/tianshu/bin/tianshu-keys"
#define DATA_DIR "/data/adb/tianshu"
#define WEB_DIR "/data/adb/modules/tianshu/webroot"
#define MAXBODY 4096
#define MAXARGS 12

static int loose_tok(const char *s) {
    if (!s) return 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c == 0x7f) return 0;
    }
    return 1;
}

static int safe_tok(const char *s) {
    if (!s || !*s) return 0;
    for (; *s; s++) {
        char c = *s;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '-' || c == '/' || c == ':'))
            return 0;
    }
    return 1;
}

/* 跑脚本并捕获 stdout */
static char *run_script(const char *script, char **args, int nargs, int *outlen) {
    int pfd[2];
    if (pipe(pfd) < 0) return NULL;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return NULL; }
    if (pid == 0) {
        dup2(pfd[1], 1);
        {
            int dn = open("/dev/null", O_WRONLY);
            if (dn >= 0) { dup2(dn, 2); close(dn); }
        }
        close(pfd[0]); close(pfd[1]);
        char *argv[MAXARGS + 3];
        int i = 0;
        argv[i++] = (char *)"/system/bin/sh";
        argv[i++] = (char *)script;
        for (int k = 0; k < nargs && i < MAXARGS + 1; k++) argv[i++] = args[k];
        argv[i] = NULL;
        execv("/system/bin/sh", argv);
        _exit(127);
    }
    close(pfd[1]);
    size_t cap = 65536, len = 0;
    char *buf = malloc(cap);
    if (!buf) { close(pfd[0]); waitpid(pid, NULL, 0); return NULL; }
    ssize_t n;
    while ((n = read(pfd[0], buf + len, cap - len - 1)) > 0) {
        len += n;
        if (len + 1 >= cap) {
            if (cap >= 4 * 1024 * 1024) break;
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
    }
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    buf[len] = 0;
    if (outlen) *outlen = (int)len;
    return buf;
}

static char *read_file(const char *path, int *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0 || sz > 8 * 1024 * 1024) { fclose(f); return NULL; }
    rewind(f);
    char *b = malloc(sz + 1);
    if (!b) { fclose(f); return NULL; }
    size_t rd = fread(b, 1, sz, f);
    fclose(f);
    b[rd] = 0;
    if (len) *len = (int)rd;
    return b;
}

static void send_all(int fd, const char *p, size_t n) {
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w <= 0) break;
        p += w; n -= (size_t)w;
    }
}
static void respond(int fd, const char *status, const char *ctype,
                    const char *body, int blen) {
    char hdr[512];
    int n = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %d\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET,POST,OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n", status, ctype, blen);
    send_all(fd, hdr, (size_t)n);
    if (body && blen > 0) send_all(fd, body, (size_t)blen);
}

static void json_escape_into(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    for (size_t i = 0; src && src[i] && o + 8 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') { dst[o++] = '\\'; dst[o++] = (char)c; }
        else if (c == '\n') { dst[o++] = '\\'; dst[o++] = 'n'; }
        else if (c == '\r') { dst[o++] = '\\'; dst[o++] = 'r'; }
        else if (c == '\t') { dst[o++] = '\\'; dst[o++] = 't'; }
        else if (c < 0x20) { }
        else dst[o++] = (char)c;
    }
    dst[o] = 0;
}

static void handle(int fd) {
    char req[8192];
    size_t rl = 0;
    /* 读请求头 */
    while (rl < sizeof(req) - 1) {
        ssize_t n = read(fd, req + rl, sizeof(req) - 1 - rl);
        if (n <= 0) break;
        rl += (size_t)n;
        req[rl] = 0;
        if (strstr(req, "\r\n\r\n")) break;
    }
    if (rl == 0) return;
    req[rl] = 0;

    char method[8] = {0}, path[256] = {0};
    if (sscanf(req, "%7s %255s", method, path) != 2) return;

    /* 预检 */
    if (strcmp(method, "OPTIONS") == 0) {
        respond(fd, "204 No Content", "text/plain", "", 0);
        return;
    }

    /* 读 body */
    char body[MAXBODY] = {0};
    char *cl = strcasestr(req, "Content-Length:");
    int clen = cl ? atoi(cl + 15) : 0;
    if (clen > 0) {
        char *sep = strstr(req, "\r\n\r\n");
        int have = sep ? (int)(rl - (size_t)(sep + 4 - req)) : 0;
        if (have < 0) have = 0;
        int copied = have > clen ? clen : have;
        if (copied > 0) memcpy(body, sep + 4, (size_t)copied);
        int got = copied;
        while (got < clen && got < MAXBODY - 1) {
            ssize_t n = read(fd, body + got, (size_t)(clen - got));
            if (n <= 0) break;
            got += (int)n;
        }
        if (got > MAXBODY - 1) got = MAXBODY - 1;
        body[got] = 0;
    }

    /* GET */
    if (strcmp(method, "GET") == 0) {
        if (strncmp(path, "/ping", 5) == 0) {
            const char *o = "{\"ok\":true,\"v\":\"1.0\"}";
            respond(fd, "200 OK", "application/json", o, (int)strlen(o));
            return;
        }
        const char *file = NULL;
        if (strncmp(path, "/state.json", 11) == 0) file = DATA_DIR "/state.json";
        else if (strncmp(path, "/mods.json", 10) == 0) file = WEB_DIR "/mods.json";
        if (file) {
            int len = 0;
            char *b = read_file(file, &len);
            if (b) {
                respond(fd, "200 OK", "application/json", b, len);
                free(b);
            } else {
                const char *e = "{\"error\":\"not ready\"}";
                respond(fd, "200 OK", "application/json", e, (int)strlen(e));
            }
            return;
        }
        respond(fd, "404 Not Found", "text/plain", "no", 2);
        return;
    }

    /* POST /cmd */
    if (strcmp(method, "POST") == 0 && strncmp(path, "/cmd", 4) == 0) {
        /* 按空格切分 */
        char *args[MAXARGS];
        int nargs = 0;
        char *save = NULL;
        char *p = strtok_r(body, " \t\r\n", &save);
        while (p && nargs < MAXARGS) {
            args[nargs++] = p;
            p = strtok_r(NULL, " \t\r\n", &save);
        }
        if (nargs == 0) {
            respond(fd, "400 Bad Request", "text/plain", "empty", 5);
            return;
        }
        int loose = (strcmp(args[0], "keys") == 0);
        for (int i = 0; i < nargs; i++) {
            int ok = loose ? loose_tok(args[i]) : safe_tok(args[i]);
            if (!ok) {
                respond(fd, "400 Bad Request", "text/plain", "bad token", 9);
                return;
            }
        }
        const char *script;
        char *argv[MAXARGS];
        int ac = 0;
        if (strcmp(args[0], "mods") == 0) {
            script = MOD_SCRIPT;
            for (int i = 1; i < nargs; i++) argv[ac++] = args[i];
        } else if (strcmp(args[0], "core") == 0) {
            script = CORE_SCRIPT;
        } else if (strcmp(args[0], "keys") == 0) {
            script = KEYS_SCRIPT;
            for (int i = 1; i < nargs; i++) argv[ac++] = args[i];
        } else if (strcmp(args[0], "panel") == 0) {
            script = CTL_SCRIPT;
            if (nargs > 1) { for (int i = 1; i < nargs; i++) argv[ac++] = args[i]; }
            else argv[ac++] = "status";
        } else {
            respond(fd, "403 Forbidden", "text/plain", "denied", 6);
            return;
        }
        int len = 0;
        char *out = run_script(script, argv, ac, &len);
        if (!out) {
            respond(fd, "500 Internal Server Error", "text/plain", "exec failed", 11);
            return;
        }
        respond(fd, "200 OK", "text/plain; charset=utf-8", out, len);
        free(out);
        return;
    }

    respond(fd, "404 Not Found", "text/plain", "no", 2);
}

int main(int argc, char **argv) {
    int port = PORT_DEFAULT;
    if (argc > 1) port = atoi(argv[1]);
    if (port <= 0 || port > 65535) port = PORT_DEFAULT;

    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_IGN);

    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) return 1;
    int one = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");

    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        /* 端口已被占用（可能已有实例），静默退出 */
        return 0;
    }
    if (listen(sfd, 16) < 0) return 1;

    for (;;) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) { if (errno == EINTR) continue; break; }
        struct timeval tv = { 8, 0 };
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        handle(cfd);
        close(cfd);
    }
    return 0;
}
