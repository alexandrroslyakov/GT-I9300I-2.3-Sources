#include <stdint.h>
#include <stddef.h>

#define SYS_exit        1
#define SYS_read        3
#define SYS_write       4
#define SYS_close       6
#define SYS_chmod       15
#define SYS_mount       21
#define SYS_sysinfo     116
#define SYS_getdents64  217
#define SYS_openat      322
#define SYS_mkdirat     323
#define SYS_unlinkat    328

#define AT_FDCWD        -100
#define O_RDONLY        0
#define O_RDWR          2
#define O_CREAT         0100
#define O_TRUNC         01000
#define O_DIRECTORY     040000

struct linux_dirent64 {
    uint64_t d_ino;
    int64_t  d_off;
    uint16_t d_reclen;
    uint8_t  d_type;
    char     d_name[];
};

struct sysinfo_data {
    long uptime;
    unsigned long loads[3];
    unsigned long totalram, freeram, sharedram, bufferram;
    unsigned long totalswap, freeswap;
    unsigned short procs, pad;
    unsigned long totalhigh, freehigh;
    unsigned int mem_unit;
};

static inline long sc(long n, long a, long b, long c, long d, long e, long f) {
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c;
    register long r3 __asm__("r3") = d, r4 __asm__("r4") = e, r5 __asm__("r5") = f;
    __asm__ __volatile__("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5) : "memory");
    return r0;
}

static void puts_fd(int fd, const char *s) {
    size_t n = 0; while (s[n]) n++;
    sc(SYS_write, fd, (long)s, n, 0, 0, 0);
}
static void prints(const char *s) { puts_fd(1, s); }

static void print_num(unsigned long v) {
    char b[24]; int i = 0;
    if (v == 0) { prints("0"); return; }
    while (v > 0) { b[i++] = '0' + (v % 10); v /= 10; }
    while (i > 0) sc(SYS_write, 1, (long)&b[--i], 1, 0, 0, 0);
}

static int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static int starts_with(const char *s, const char *p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

static void cmd_ls(const char *path) {
    if (!path || !*path) path = ".";
    int fd = (int)sc(SYS_openat, AT_FDCWD, (long)path, O_RDONLY | O_DIRECTORY, 0, 0, 0);
    if (fd < 0) { prints("ls: cannot open\n"); return; }
    char buf[2048];
    int n;
    while ((n = (int)sc(SYS_getdents64, fd, (long)buf, sizeof(buf), 0, 0, 0)) > 0) {
        for (int p = 0; p < n; ) {
            struct linux_dirent64 *d = (struct linux_dirent64 *)(buf + p);
            p += d->d_reclen;
            if (d->d_name[0] == '.' && (d->d_name[1] == 0 || (d->d_name[1] == '.' && d->d_name[2] == 0))) continue;
            prints(d->d_name);
            if (d->d_type == 4) prints("/");
            prints("  ");
        }
    }
    prints("\n");
    sc(SYS_close, fd, 0, 0, 0, 0, 0);
}

static void cmd_cat(const char *path) {
    if (!path || !*path) { prints("usage: cat <file>\n"); return; }
    int fd = (int)sc(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0, 0, 0);
    if (fd < 0) { prints("cat: cannot open\n"); return; }
    char buf[1024];
    long n;
    while ((n = sc(SYS_read, fd, (long)buf, sizeof(buf), 0, 0, 0)) > 0) {
        sc(SYS_write, 1, (long)buf, n, 0, 0, 0);
    }
    prints("\n");
    sc(SYS_close, fd, 0, 0, 0, 0, 0);
}

static void cmd_sysinfo(void) {
    struct sysinfo_data si;
    if (sc(SYS_sysinfo, (long)&si, 0, 0, 0, 0, 0) == 0) {
        unsigned long unit = si.mem_unit ? si.mem_unit : 1;
        prints("Uptime: "); print_num(si.uptime); prints("s | Procs: "); print_num(si.procs);
        prints("\nRAM Free: "); print_num((si.freeram * unit) / (1024 * 1024));
        prints(" MB / Total: "); print_num((si.totalram * unit) / (1024 * 1024)); prints(" MB\n");
    }
}

void _start(void) {
    prints("==========================================\n");
    prints("   S3 Duos (GT-I9300I) Custom C-Shell     \n");
    prints("   Built-in: ls, cat, rm, mkdir,          \n");
    prints("             sysinfo, mountsd, exit       \n");
    prints("==========================================\n");

    char line[512];
    while (1) {
        prints("s3duos:/ # ");
        int pos = 0;
        while (pos < 510) {
            char c;
            long r = sc(SYS_read, 0, (long)&c, 1, 0, 0, 0);
            if (r <= 0) sc(SYS_exit, 0, 0, 0, 0, 0, 0);
            if (c == '\n' || c == '\r') break;
            line[pos++] = c;
        }
        line[pos] = 0;
        if (pos == 0) continue;

        if (streq(line, "exit") || streq(line, "quit")) break;
        else if (streq(line, "ls")) cmd_ls(".");
        else if (starts_with(line, "ls ")) cmd_ls(line + 3);
        else if (starts_with(line, "cat ")) cmd_cat(line + 4);
        else if (starts_with(line, "rm ")) sc(SYS_unlinkat, AT_FDCWD, (long)(line + 3), 0, 0, 0, 0);
        else if (starts_with(line, "mkdir ")) sc(SYS_mkdirat, AT_FDCWD, (long)(line + 6), 0755, 0, 0, 0);
        else if (streq(line, "sysinfo")) cmd_sysinfo();
        else if (streq(line, "mountsd")) {
            sc(SYS_mount, (long)"/dev/block/loop0", (long)"/mnt/sdcard", (long)"vfat", 0, (long)"uid=1000,gid=1015,umask=0002", 0);
            prints("mountsd done\n");
        } else {
            prints("unknown cmd\n");
        }
    }
    sc(SYS_exit, 0, 0, 0, 0, 0, 0);
}
