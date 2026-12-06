/*
 * tianshu-key —— 物理按键手势守护
 * 直接读 /dev/input/event* 的原始事件，识别：
 *   单击 / 双击 / 三击 / 长按 / 双键组合
 * 命中规则后 fork 一个 shell 执行用户配置的命令。
 *
 * 编译: gcc -static -O2 -s -o tianshu-key tianshu-key.c
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <linux/input.h>

#define CONF     "/data/adb/tianshu/keys.conf"
#define LOGF     "/data/adb/tianshu/keys.log"
#define MAXDEV   24
#define MAXRULE  48
#define CMDLEN   512

#define TAP_GAP   320   /* 连击窗口 ms */
#define HOLD_MS   600   /* 长按阈值 ms */
#define COMBO_WIN 260   /* 双键同时按下窗口 ms */

enum { A_TAP = 1, A_DOUBLE, A_TRIPLE, A_HOLD, A_COMBO };

struct rule {
    int  act;
    int  c1, c2;
    char cmd[CMDLEN];
};

static struct rule rules[MAXRULE];
static int nrules = 0;

struct kstate {
    int  down;
    long down_ms;
    long last_ms;
    int  count;
    int  pending;
    int  hold_fired;
};
static struct kstate ks[KEY_MAX + 1];

/* 键名表 */
struct kn { int code; const char *name; };
static const struct kn KEYTAB[] = {
    {KEY_POWER,       "POWER"},
    {KEY_VOLUMEUP,    "VOLUMEUP"},
    {KEY_VOLUMEDOWN,  "VOLUMEDOWN"},
    {KEY_HOME,        "HOME"},
    {KEY_BACK,        "BACK"},
    {KEY_MENU,        "MENU"},
    {KEY_SEARCH,      "SEARCH"},
    {KEY_CAMERA,      "CAMERA"},
    {KEY_MEDIA,       "MEDIA"},
    {KEY_PLAYPAUSE,   "PLAYPAUSE"},
    {KEY_NEXTSONG,    "NEXTSONG"},
    {KEY_PREVIOUSSONG,"PREVSONG"},
    {KEY_MUTE,        "MUTE"},
    {KEY_F1,"F1"},{KEY_F2,"F2"},{KEY_F3,"F3"},{KEY_F4,"F4"},
    {KEY_F5,"F5"},{KEY_F6,"F6"},{KEY_F7,"F7"},{KEY_F8,"F8"},
    {KEY_F9,"F9"},{KEY_F10,"F10"},{KEY_F11,"F11"},{KEY_F12,"F12"},
    {0, NULL}
};

static int name2code(const char *n) {
    for (int i = 0; KEYTAB[i].name; i++)
        if (!strcasecmp(KEYTAB[i].name, n)) return KEYTAB[i].code;
    if (!strncasecmp(n, "KEY_", 4)) {
        for (int i = 0; KEYTAB[i].name; i++)
            if (!strcasecmp(KEYTAB[i].name, n + 4)) return KEYTAB[i].code;
    }
    return -1;
}
static const char *code2name(int c) {
    for (int i = 0; KEYTAB[i].name; i++)
        if (KEYTAB[i].code == c) return KEYTAB[i].name;
    return "?";
}
static int name2act(const char *n) {
    if (!strcmp(n, "tap"))    return A_TAP;
    if (!strcmp(n, "double")) return A_DOUBLE;
    if (!strcmp(n, "triple")) return A_TRIPLE;
    if (!strcmp(n, "hold"))   return A_HOLD;
    if (!strcmp(n, "combo"))  return A_COMBO;
    return 0;
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void klog(const char *msg) {
    FILE *f = fopen(LOGF, "a");
    if (!f) return;
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d %s\n",
            tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
            tm.tm_hour, tm.tm_min, tm.tm_sec, msg);
    fclose(f);
}

/* ---------- 配置 ---------- */
static void trim(char *s) {
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && (s[n-1] == '\n' || s[n-1] == '\r' || s[n-1] == ' ' || s[n-1] == '\t'))
        s[--n] = 0;
}

static int load_rules(void) {
    nrules = 0;
    FILE *f = fopen(CONF, "r");
    if (!f) return 0;
    char line[1024];
    while (fgets(line, sizeof(line), f) && nrules < MAXRULE) {
        trim(line);
        if (!line[0] || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *lhs = line, *rhs = eq + 1;
        trim(lhs); trim(rhs);
        if (!*rhs) continue;

        char *colon = strchr(lhs, ':');
        if (!colon) continue;
        *colon = 0;
        int act = name2act(lhs);
        if (!act) continue;
        char *keys = colon + 1;

        int c1 = -1, c2 = -1;
        char *plus = strchr(keys, '+');
        if (plus) {
            *plus = 0;
            c1 = name2code(keys);
            c2 = name2code(plus + 1);
            if (act != A_COMBO || c1 < 0 || c2 < 0) continue;
        } else {
            c1 = name2code(keys);
            if (c1 < 0 || act == A_COMBO) continue;
        }
        rules[nrules].act = act;
        rules[nrules].c1 = c1;
        rules[nrules].c2 = c2;
        snprintf(rules[nrules].cmd, CMDLEN, "%s", rhs);
        nrules++;
    }
    fclose(f);
    return nrules;
}

/* ---------- 执行 ---------- */
static void run_cmd(const char *cmd) {
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); }
        execl("/system/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
}

static void fire(int act, int c1, int c2, long t) {
    const char *an = act == A_TAP ? "tap" : act == A_DOUBLE ? "double" :
                     act == A_TRIPLE ? "triple" : act == A_HOLD ? "hold" : "combo";
    for (int i = 0; i < nrules; i++) {
        struct rule *r = &rules[i];
        if (r->act != act) continue;
        int hit = 0;
        if (act == A_COMBO)
            hit = (r->c1 == c1 && r->c2 == c2) || (r->c1 == c2 && r->c2 == c1);
        else
            hit = (r->c1 == c1);
        if (!hit) continue;

        char msg[768];
        if (act == A_COMBO)
            snprintf(msg, sizeof(msg), "[%s %s+%s] %s",
                     an, code2name(c1), code2name(c2), r->cmd);
        else
            snprintf(msg, sizeof(msg), "[%s %s] %s", an, code2name(c1), r->cmd);
        klog(msg);
        run_cmd(r->cmd);
        return;
    }
}

/* ---------- 事件状态机 ---------- */
static void on_key(int code, int val, long t) {
    if (code < 0 || code > KEY_MAX) return;

    if (val == 1) {                      /* down */
        ks[code].down = 1;
        ks[code].down_ms = t;
        ks[code].hold_fired = 0;

        /* 组合：另一键在窗口内也处于按下 */
        for (int i = 0; i <= KEY_MAX; i++) {
            if (i == code || !ks[i].down) continue;
            if ((t - ks[i].down_ms) > COMBO_WIN) continue;
            if (ks[i].hold_fired) continue;
            fire(A_COMBO, code, i, t);
            ks[code].pending = 0; ks[code].count = 0;
            ks[i].pending = 0;    ks[i].count = 0;
            ks[code].hold_fired = 1;
            ks[i].hold_fired = 1;
            return;
        }

        if (ks[code].pending && (t - ks[code].last_ms) <= TAP_GAP)
            ks[code].count++;
        else
            ks[code].count = 1;
        ks[code].last_ms = t;
        ks[code].pending = 1;

    } else if (val == 0) {               /* up */
        ks[code].down = 0;
    }
}

static void check_timers(long t) {
    for (int c = 0; c <= KEY_MAX; c++) {
        if (ks[c].pending && (t - ks[c].last_ms) >= TAP_GAP) {
            int n = ks[c].count;
            ks[c].pending = 0;
            ks[c].count = 0;
            if (ks[c].hold_fired) continue;
            if (n == 1)      fire(A_TAP, c, -1, t);
            else if (n == 2) fire(A_DOUBLE, c, -1, t);
            else if (n >= 3) fire(A_TRIPLE, c, -1, t);
        }
        if (ks[c].down && !ks[c].hold_fired && (t - ks[c].down_ms) >= HOLD_MS) {
            ks[c].hold_fired = 1;
            ks[c].pending = 0;
            ks[c].count = 0;
            fire(A_HOLD, c, -1, t);
        }
    }
}

/* ---------- 设备 ---------- */
static int g_devs[MAXDEV];
static int g_ndev = 0;

static void open_devs(void) {
    for (int i = 0; i < 40 && g_ndev < MAXDEV; i++) {
        char p[64];
        snprintf(p, sizeof(p), "/dev/input/event%d", i);
        int fd = open(p, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;

        unsigned long prop[1] = {0};
        if (ioctl(fd, EVIOCGPROP(sizeof(prop)), prop) >= 0 &&
            (prop[0] & (1UL << INPUT_PROP_DIRECT))) {   /* 触摸屏：跳过 */
            close(fd);
            continue;
        }
        unsigned long keys[(KEY_MAX / 8) + 1];
        memset(keys, 0, sizeof(keys));
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) < 0) {
            close(fd);
            continue;
        }
        int has = 0;
        for (int k = 0; k <= KEY_MAX; k++) {
            unsigned long word = keys[k / (8 * sizeof(unsigned long))];
            if (word & (1UL << (k % (8 * sizeof(unsigned long))))) { has = 1; break; }
        }
        if (!has) { close(fd); continue; }

        g_devs[g_ndev++] = fd;
    }
}

static void restore_fg(void) {
    signal(SIGCHLD, SIG_IGN);
}

static void on_hup(int s) { (void)s; load_rules(); }

int main(int argc, char **argv) {
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("usage: tianshu-key [--list-devices]\n");
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--list-devices")) {
        open_devs();
        for (int i = 0; i < g_ndev; i++) printf("fd=%d ok\n", g_devs[i]);
        return 0;
    }

    restore_fg();
    signal(SIGPIPE, SIG_IGN);
    signal(SIGHUP, on_hup);

    load_rules();
    open_devs();
    if (g_ndev == 0) {
        klog("no input device opened");
        return 1;
    }
    {
        char m[128];
        snprintf(m, sizeof(m), "start: %d devices, %d rules", g_ndev, nrules);
        klog(m);
    }
    {
        FILE *pf = fopen("/data/adb/tianshu/keys.pid", "w");
        if (pf) { fprintf(pf, "%d\n", (int)getpid()); fclose(pf); }
    }

    struct pollfd pfds[MAXDEV];
    for (;;) {
        for (int i = 0; i < g_ndev; i++) {
            pfds[i].fd = g_devs[i];
            pfds[i].events = POLLIN;
            pfds[i].revents = 0;
        }
        int r = poll(pfds, (nfds_t)g_ndev, 50);
        if (r > 0) {
            long t = now_ms();
            for (int i = 0; i < g_ndev; i++) {
                if (!(pfds[i].revents & POLLIN)) continue;
                struct input_event ev[32];
                ssize_t n;
                while ((n = read(g_devs[i], ev, sizeof(ev))) > 0) {
                    int cnt = (int)(n / sizeof(struct input_event));
                    for (int k = 0; k < cnt; k++) {
                        if (ev[k].type == EV_KEY)
                            on_key(ev[k].code, ev[k].value, t);
                    }
                }
            }
        }
        check_timers(now_ms());
    }
    return 0;
}
