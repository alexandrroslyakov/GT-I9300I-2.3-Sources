#include <stdint.h>
#include <stddef.h>

#define SYS_openat      322
#define SYS_close       6
#define SYS_read        3
#define SYS_write       4
#define SYS_poll        168
#define SYS_nanosleep   162

#define AT_FDCWD        -100
#define O_RDONLY        0
#define O_WRONLY        1
#define O_NONBLOCK      04000
#define POLLIN          0x0001

#define HARDWARE_MODULE_TAG 0x48574D54
#define HARDWARE_DEVICE_TAG 0x48574454
#define SENSORS_HARDWARE_MODULE_ID "sensors"
#define SENSORS_HARDWARE_POLL "poll"

#define SENSOR_TYPE_ACCELEROMETER 1
#define ID_A 0

struct pollfd { int fd; short events; short revents; };
struct timespec { long sec, nsec; };
struct input_event {
    uint32_t sec;
    uint32_t usec;
    uint16_t type;
    uint16_t code;
    int32_t  value;
};

struct hw_module_t;
struct hw_device_t;

struct hw_module_methods_t {
    int (*open)(const struct hw_module_t* module, const char* id, struct hw_device_t** device);
};

struct hw_module_t {
    uint32_t tag;
    uint32_t version;
    const char *id;
    const char *name;
    const char *author;
    struct hw_module_methods_t* methods;
    void* dso;
    uint32_t reserved[32 - 7];
};

struct hw_device_t {
    uint32_t tag;
    uint32_t version;
    struct hw_module_t* module;
    uint32_t reserved[12];
    int (*close)(struct hw_device_t* device);
};

struct sensor_t {
    const char* name;
    const char* vendor;
    int         version;
    int         handle;
    int         type;
    float       maxRange;
    float       resolution;
    float       power;
    int32_t     minDelay;
    void*       reserved[8];
};

typedef struct {
    union {
        float v[3];
        struct { float x, y, z; };
        struct { float azimuth, pitch, roll; };
    };
    int8_t status;
    uint8_t reserved[3];
} sensors_vec_t;

typedef struct {
    int32_t version;
    int32_t sensor;
    int32_t type;
    int32_t reserved0;
    int64_t timestamp;
    union {
        float           data[16];
        sensors_vec_t   acceleration;
    };
    uint32_t reserved1[4];
} sensors_event_t;

struct sensors_poll_device_t {
    struct hw_device_t common;
    int (*activate)(struct sensors_poll_device_t *dev, int handle, int enabled);
    int (*setDelay)(struct sensors_poll_device_t *dev, int handle, int64_t ns);
    int (*poll)(struct sensors_poll_device_t *dev, sensors_event_t* data, int count);
};

struct sensors_module_t {
    struct hw_module_t common;
    int (*get_sensors_list)(struct sensors_module_t* module, struct sensor_t const** list);
};

static inline long sc(long n, long a, long b, long c, long d, long e, long f) {
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c;
    register long r3 __asm__("r3") = d, r4 __asm__("r4") = e, r5 __asm__("r5") = f;
    __asm__ __volatile__("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5) : "memory");
    return r0;
}

static void write_sysfs(const char *path, const char *val) {
    int fd = (int)sc(SYS_openat, AT_FDCWD, (long)path, O_WRONLY, 0, 0, 0);
    if (fd >= 0) {
        size_t len = 0; while (val[len]) len++;
        sc(SYS_write, fd, (long)val, len, 0, 0, 0);
        sc(SYS_close, fd, 0, 0, 0, 0, 0);
    }
}

static int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static const struct sensor_t sSensorList[] = {
    {
        .name       = "MPU6500 Accelerometer",
        .vendor     = "InvenSense",
        .version    = 1,
        .handle     = ID_A,
        .type       = SENSOR_TYPE_ACCELEROMETER,
        .maxRange   = 19.6133f,
        .resolution = 0.00957f,
        .power      = 0.25f,
        .minDelay   = 10000,
        .reserved   = {0}
    }
};

struct mpu_poll_ctx {
    struct sensors_poll_device_t device;
    int fd;
    int enabled;
    float cur_x, cur_y, cur_z;
};

static int mpu_activate(struct sensors_poll_device_t *dev, int handle, int enabled) {
    struct mpu_poll_ctx *ctx = (struct mpu_poll_ctx *)dev;
    if (handle != ID_A) return -22;
    ctx->enabled = enabled ? 1 : 0;
    write_sysfs("/sys/devices/virtual/input/input5/enable", ctx->enabled ? "1" : "0");
    if (ctx->enabled && ctx->fd < 0) {
        ctx->fd = (int)sc(SYS_openat, AT_FDCWD, (long)"/dev/input/event5", O_RDONLY | O_NONBLOCK, 0, 0, 0);
    }
    return 0;
}

static int mpu_setDelay(struct sensors_poll_device_t *dev, int handle, int64_t ns) {
    (void)dev; (void)handle; (void)ns;
    write_sysfs("/sys/devices/virtual/input/input5/poll_delay", "50000000");
    return 0;
}

static int mpu_poll(struct sensors_poll_device_t *dev, sensors_event_t* data, int count) {
    struct mpu_poll_ctx *ctx = (struct mpu_poll_ctx *)dev;
    if (count <= 0) return -22;

    if (ctx->fd < 0) {
        write_sysfs("/sys/devices/virtual/input/input5/enable", "1");
        ctx->fd = (int)sc(SYS_openat, AT_FDCWD, (long)"/dev/input/event5", O_RDONLY | O_NONBLOCK, 0, 0, 0);
        if (ctx->fd < 0) {
            struct timespec ts = { 0, 200000000L };
            sc(SYS_nanosleep, (long)&ts, 0, 0, 0, 0, 0);
            return 0;
        }
    }

    struct pollfd pfd = { .fd = ctx->fd, .events = POLLIN, .revents = 0 };
    int nevents = 0;

    while (nevents == 0) {
        int r = (int)sc(SYS_poll, (long)&pfd, 1, 500, 0, 0, 0);
        if (r <= 0) continue;

        struct input_event ev;
        while (nevents < count && sc(SYS_read, ctx->fd, (long)&ev, sizeof(ev), 0, 0, 0) == sizeof(ev)) {
            if (ev.type == 2 || ev.type == 3) {
                float val = (float)ev.value * 0.0095768f;
                if (ev.code == 0) ctx->cur_x = val;
                else if (ev.code == 1) ctx->cur_y = val;
                else if (ev.code == 2) ctx->cur_z = val;
            } else if (ev.type == 0 && ev.code == 0) {
                uint8_t *p = (uint8_t *)&data[nevents];
                for (size_t i = 0; i < sizeof(sensors_event_t); i++) p[i] = 0;
                data[nevents].version = sizeof(sensors_event_t);
                data[nevents].sensor = ID_A;
                data[nevents].type = SENSOR_TYPE_ACCELEROMETER;
                data[nevents].timestamp = (int64_t)ev.sec * 1000000000LL + (int64_t)ev.usec * 1000LL;
                data[nevents].acceleration.x = ctx->cur_x;
                data[nevents].acceleration.y = ctx->cur_y;
                data[nevents].acceleration.z = ctx->cur_z;
                data[nevents].acceleration.status = 3;
                nevents++;
            }
        }
    }
    return nevents;
}

static int mpu_close(struct hw_device_t* device) {
    struct mpu_poll_ctx *ctx = (struct mpu_poll_ctx *)device;
    if (ctx && ctx->fd >= 0) {
        sc(SYS_close, ctx->fd, 0, 0, 0, 0, 0);
        ctx->fd = -1;
    }
    return 0;
}

static struct mpu_poll_ctx g_ctx;

static int open_sensors(const struct hw_module_t* module, const char* id, struct hw_device_t** device) {
    if (!streq(id, SENSORS_HARDWARE_POLL)) return -22;
    uint8_t *p = (uint8_t *)&g_ctx;
    for (size_t i = 0; i < sizeof(g_ctx); i++) p[i] = 0;

    g_ctx.device.common.tag     = HARDWARE_DEVICE_TAG;
    g_ctx.device.common.version = 0;
    g_ctx.device.common.module  = (struct hw_module_t*)module;
    g_ctx.device.common.close   = mpu_close;
    g_ctx.device.activate       = mpu_activate;
    g_ctx.device.setDelay       = mpu_setDelay;
    g_ctx.device.poll           = mpu_poll;
    g_ctx.fd                    = -1;
    g_ctx.cur_z                 = 9.81f;

    *device = &g_ctx.device.common;
    return 0;
}

static int sensors_get_list(struct sensors_module_t* module, struct sensor_t const** list) {
    (void)module;
    *list = sSensorList;
    return 1;
}

static struct hw_module_methods_t sensors_module_methods = {
    .open = open_sensors
};

__attribute__((visibility("default")))
struct sensors_module_t HMI = {
    .common = {
        .tag     = HARDWARE_MODULE_TAG,
        .version = 1,
        .id      = SENSORS_HARDWARE_MODULE_ID,
        .name    = "S3 Duos MPU6500 Sensors HAL",
        .author  = "Canvas Port",
        .methods = &sensors_module_methods,
    },
    .get_sensors_list = sensors_get_list
};
