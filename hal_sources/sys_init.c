#include <stdint.h>
#include <stddef.h>

#define SYS_openat      322
#define SYS_close       6
#define SYS_write       4
#define SYS_mount       21
#define SYS_chmod       15
#define SYS_mkdirat     323
#define SYS_execve      11
#define SYS_exit        1

#define AT_FDCWD        -100
#define O_RDWR          2
#define O_CREAT         0100
#define O_TRUNC         01000
#define MS_RDONLY       1
#define MS_REMOUNT      32
#define MS_BIND         4096

static inline long sc(long n, long a, long b, long c, long d, long e, long f) {
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c;
    register long r3 __asm__("r3") = d, r4 __asm__("r4") = e, r5 __asm__("r5") = f;
    __asm__ __volatile__("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5) : "memory");
    return r0;
}

static void write_str(const char *path, const char *s) {
    int fd = (int)sc(SYS_openat, AT_FDCWD, (long)path, O_RDWR | O_CREAT | O_TRUNC, 0644, 0, 0);
    if (fd < 0) return;
    size_t len = 0;
    while (s[len]) len++;
    sc(SYS_write, fd, (long)s, len, 0, 0, 0);
    sc(SYS_close, fd, 0, 0, 0, 0, 0);
}

static void cpu_perf(void) {
    write_str("/sys/devices/system/cpu/cpu1/online", "1");
    write_str("/sys/devices/system/cpu/cpu2/online", "1");
    write_str("/sys/devices/system/cpu/cpu3/online", "1");
    write_str("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", "performance");
    write_str("/sys/devices/system/cpu/cpu1/cpufreq/scaling_governor", "performance");
    write_str("/sys/devices/system/cpu/cpu2/cpufreq/scaling_governor", "performance");
    write_str("/sys/devices/system/cpu/cpu3/cpufreq/scaling_governor", "performance");
}

void _start(void) {
    write_str("/sys/fs/selinux/enforce", "0");
    sc(SYS_chmod, (long)"/sys/class/sec/tsp/input/enabled", 0666, 0, 0, 0, 0);
    sc(SYS_chmod, (long)"/sys/class/leds/lcd-backlight/brightness", 0666, 0, 0, 0, 0);

    sc(SYS_mount, (long)"/dev/block/mmcblk0p11", (long)"/efs", (long)"ext4", 0, 0, 0);
    sc(SYS_mount, (long)"rootfs", (long)"/", (long)"rootfs", MS_REMOUNT, 0, 0);
    sc(SYS_mkdirat, AT_FDCWD, (long)"/firmware", 0755, 0, 0, 0);
    sc(SYS_mkdirat, AT_FDCWD, (long)"/persist", 0755, 0, 0, 0);
    sc(SYS_mount, (long)"/dev/block/mmcblk0p1", (long)"/firmware", (long)"vfat", MS_RDONLY, (long)"uid=1000,gid=1000,dmask=000,fmask=111", 0);
    sc(SYS_mount, (long)"/dev/block/mmcblk0p21", (long)"/persist", (long)"ext4", 0, 0, 0);

    sc(SYS_mkdirat, AT_FDCWD, (long)"/data/media/0", 0775, 0, 0, 0);
    sc(SYS_mount, (long)"/data/media/0", (long)"/mnt/sdcard", 0, MS_BIND, 0, 0);

    cpu_perf();

    const char *argv[] = { "/system/bin/touch_bridge.real", 0 };
    const char *envp[] = { "PATH=/sbin:/system/bin:/system/xbin", 0 };
    sc(SYS_execve, (long)"/system/bin/touch_bridge.real", (long)argv, (long)envp, 0, 0, 0);
    sc(SYS_exit, 0, 0, 0, 0, 0, 0);
}
