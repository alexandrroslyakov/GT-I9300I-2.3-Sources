#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

void __aeabi_memclr(void *p, size_t n) { volatile char *c = (volatile char *)p; while (n--) *c++ = 0; }
void __aeabi_memclr4(void *p, size_t n) { __aeabi_memclr(p, n); }
void __aeabi_memclr8(void *p, size_t n) { __aeabi_memclr(p, n); }
void *memset(void *p, int v, size_t n) { volatile char *c = (volatile char *)p; while (n--) *c++ = (char)v; return p; }
void *memcpy(void *d, const void *s, size_t n) { volatile char *dd = (volatile char *)d; const volatile char *ss = (const volatile char *)s; while (n--) *dd++ = *ss++; return d; }

/* own unsigned division (no libgcc / libc dependency); shift-subtract, no '/' inside */
unsigned __aeabi_uidiv(unsigned n, unsigned d) {
    unsigned q = 0, r = 0;
    int i;
    if (d == 0) return 0;
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) { r -= d; q |= (1u << i); }
    }
    return q;
}

#define SYS_openat      322
#define SYS_close       6
#define SYS_ioctl       54
#define SYS_mmap2       192
#define SYS_munmap      91
#define SYS_getpid      20
#define SYS_write       4

#define AT_FDCWD        -100
#define O_RDWR          02
#define PROT_READ       0x1
#define PROT_WRITE      0x2
#define MAP_SHARED      0x01
#define MAP_PRIVATE     0x02
#define MAP_ANONYMOUS   0x20

static inline long sys_call(long n, long a, long b, long c, long d, long e, long f) {
    register long r7 __asm__("r7") = n;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r3 __asm__("r3") = d;
    register long r4 __asm__("r4") = e;
    register long r5 __asm__("r5") = f;
    __asm__ __volatile__("svc 0"
    : "=r"(r0)
    : "r"(r7), "0"(r0), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5)
    : "memory");
    return r0;
}

#define HARDWARE_MODULE_TAG 0x48574d54
#define HARDWARE_DEVICE_TAG 0x48574454
#define HAL_PIXEL_FORMAT_RGBA_8888 1
#define GRALLOC_USAGE_HW_FB 0x00001000

typedef struct native_handle {
    int version;
    int numFds;
    int numInts;
    int data[0];
} native_handle_t;

typedef struct private_handle_t {
    native_handle_t nativeHandle;
    int fd;
    int magic;
    int flags;
    int size;
    int offset;
    int base;
    int pid;
} private_handle_t;

struct hw_module_t;
struct hw_device_t;

typedef struct hw_module_methods_t {
    int (*open)(const struct hw_module_t *module, const char *id, struct hw_device_t **device);
} hw_module_methods_t;

typedef struct hw_module_t {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char *id;
    const char *name;
    const char *author;
    struct hw_module_methods_t *methods;
    void *dso;
    uint32_t reserved[32 - 7];
} hw_module_t;

typedef struct hw_device_t {
    uint32_t tag;
    uint32_t version;
    struct hw_module_t *module;
    uint32_t reserved[12];
    int (*close)(struct hw_device_t *device);
} hw_device_t;

typedef struct gralloc_module_t {
    hw_module_t common;
    int (*registerBuffer)(const struct gralloc_module_t *module, const native_handle_t *handle);
    int (*unregisterBuffer)(const struct gralloc_module_t *module, const native_handle_t *handle);
    int (*lock)(const struct gralloc_module_t *module, const native_handle_t *handle,
                int usage, int l, int t, int w, int h, void **vaddr);
    int (*unlock)(const struct gralloc_module_t *module, const native_handle_t *handle);
    int (*perform)(const struct gralloc_module_t *module, int operation, ...);
    void *reserved_proc[7];
} gralloc_module_t;

typedef struct alloc_device_t {
    hw_device_t common;
    int (*alloc)(struct alloc_device_t *dev, int w, int h, int format, int usage,
                 const native_handle_t **handle, int *stride);
    int (*free)(struct alloc_device_t *dev, const native_handle_t *handle);
    void *reserved_proc[7];
} alloc_device_t;

typedef struct framebuffer_device_t {
    hw_device_t common;
    const uint32_t flags;
    const uint32_t width;
    const uint32_t height;
    const int stride;
    const int format;
    const float xdpi;
    const float ydpi;
    const float fps;
    const int minSwapInterval;
    const int maxSwapInterval;
    int reserved[8];
    int (*setSwapInterval)(struct framebuffer_device_t *window, int interval);
    int (*setUpdateRect)(struct framebuffer_device_t *window, int left, int top, int width, int height);
    int (*post)(struct framebuffer_device_t *dev, const native_handle_t *buffer);
    int (*compositionComplete)(struct framebuffer_device_t *dev);
    void *reserved_proc[8];
} framebuffer_device_t;

static int g_fb_fd = -1;
static void *g_fb_base = NULL;
static uint32_t g_fb_smem_len = 0;
static struct fb_var_screeninfo g_vinfo;
static struct fb_fix_screeninfo g_finfo;
static int g_stride_px = 736;

static int g_fb_real = 0;       /* 1 = mmap of real fb0 succeeded */
static int g_post_count = 0;
static int g_log_fd = -2;

/* log into logcat (tag gralloc_mdss) with raw syscalls: no libc needed */
static void alog(const char *msg, long val) {
    char buf[200];
    int n = 0, i;
    if (g_log_fd == -2)
        g_log_fd = (int)sys_call(SYS_openat, AT_FDCWD, (long)"/dev/log/main", 01, 0, 0, 0);
    if (g_log_fd < 0) return;
    buf[n++] = 4;                                   /* ANDROID_LOG_INFO */
    { const char *t = "gralloc_mdss"; while (*t) buf[n++] = *t++; buf[n++] = 0; }
    while (*msg && n < 150) buf[n++] = *msg++;
    buf[n++] = '=';
    {
        char tmp[16]; int k = 0; unsigned long u;
        if (val < 0) { buf[n++] = '-'; u = (unsigned long)(-val); } else u = (unsigned long)val;
        if (u == 0) tmp[k++] = '0';
        while (u && k < 15) { tmp[k++] = (char)('0' + (u % 10)); u /= 10; }
        for (i = k - 1; i >= 0; i--) buf[n++] = tmp[i];
    }
    buf[n++] = 0;
    sys_call(SYS_write, g_log_fd, (long)buf, n, 0, 0, 0);
}

#define IS_ERR(p) ((unsigned long)(p) > (unsigned long)-4096L)

static int init_fb0_like_twrp(void) {
    if (g_fb_base) return 0;
    if (g_fb_fd < 0) {
        g_fb_fd = (int)sys_call(SYS_openat, AT_FDCWD, (long)"/dev/graphics/fb0", O_RDWR, 0, 0, 0);
    }
    alog("fb0 open fd", g_fb_fd);
    void *ptr = (void *)-1L;
    if (g_fb_fd >= 0) {
        /* same order as TWRP minui: GET var, PUT var, GET fix, mmap, then unblank */
        sys_call(SYS_ioctl, g_fb_fd, FBIOGET_VSCREENINFO, (long)&g_vinfo, 0, 0, 0);
        g_vinfo.yres_virtual = g_vinfo.yres * 2;
        g_vinfo.bits_per_pixel = 32;
        g_vinfo.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
        alog("PUT_VSCREENINFO ret", sys_call(SYS_ioctl, g_fb_fd, FBIOPUT_VSCREENINFO, (long)&g_vinfo, 0, 0, 0));
        sys_call(SYS_ioctl, g_fb_fd, FBIOGET_VSCREENINFO, (long)&g_vinfo, 0, 0, 0);
        sys_call(SYS_ioctl, g_fb_fd, FBIOGET_FSCREENINFO, (long)&g_finfo, 0, 0, 0);
        if (g_finfo.line_length > 0) g_stride_px = g_finfo.line_length / 4;
        alog("smem_len", g_finfo.smem_len);
        alog("line_length", g_finfo.line_length);
        alog("yres_virtual", g_vinfo.yres_virtual);

        if (g_finfo.smem_len > 0) {
            ptr = (void *)sys_call(SYS_mmap2, 0, g_finfo.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, g_fb_fd, 0);
            alog("fb mmap full ret", (long)ptr);
            if (!IS_ERR(ptr)) g_fb_smem_len = g_finfo.smem_len;
        }
        if (IS_ERR(ptr) && g_finfo.line_length > 0) {
            /* fallback: map a single frame only */
            uint32_t one = (g_finfo.line_length * 1280 + 4095) & ~4095U;
            ptr = (void *)sys_call(SYS_mmap2, 0, one, PROT_READ | PROT_WRITE, MAP_SHARED, g_fb_fd, 0);
            alog("fb mmap 1frame ret", (long)ptr);
            if (!IS_ERR(ptr)) g_fb_smem_len = one;
        }
        if (!IS_ERR(ptr)) g_fb_real = 1;
        alog("FBIOBLANK unblank ret", sys_call(SYS_ioctl, g_fb_fd, FBIOBLANK, 0, 0, 0, 0));
    }
    if (IS_ERR(ptr)) {
        /* real fb failed: render into RAM (nothing will be visible) */
        g_fb_smem_len = (uint32_t)(g_stride_px * 2560 * 4);
        ptr = (void *)sys_call(SYS_mmap2, 0, g_fb_smem_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        alog("ANON FALLBACK in use", 1);
    }
    if (IS_ERR(ptr)) return -1;
    g_fb_base = ptr;
    return 0;
}

static private_handle_t *create_handle(int fd, int size, int flags, void *base, int offset) {
    private_handle_t *h = (private_handle_t *)sys_call(
        SYS_mmap2, 0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if ((long)h < 0 && (long)h >= -4095) return NULL;
    __aeabi_memclr(h, sizeof(private_handle_t));
    h->nativeHandle.version = sizeof(native_handle_t);
    if (fd >= 0) { h->nativeHandle.numFds = 1; h->nativeHandle.numInts = 6; }
    else         { h->nativeHandle.numFds = 0; h->nativeHandle.numInts = 7; }
    h->fd = fd;
    h->magic = 0x3141592;
    h->flags = flags;
    h->size = size;
    h->offset = offset;
    h->base = (int)(uintptr_t)base;
    h->pid = (int)sys_call(SYS_getpid, 0, 0, 0, 0, 0, 0);
    return h;
}

static int map_shared_here(private_handle_t *h) {
    int mypid = (int)sys_call(SYS_getpid, 0, 0, 0, 0, 0, 0);
    if (h->flags & 1) return 0;                       /* framebuffer buffers: SurfaceFlinger only */
    if (h->pid == mypid) return 0;                    /* allocator process: base is valid */
    if (h->flags & 2) return 0;                       /* already mapped in this process */
    if (h->fd < 0) return -22;
    void *p = (void *)sys_call(SYS_mmap2, 0, h->size, PROT_READ | PROT_WRITE, MAP_SHARED, h->fd, 0);
    if (IS_ERR(p)) { alog("client mmap FAILED", (long)p); return -12; }
    h->base = (int)(uintptr_t)p;
    h->flags |= 2;
    return 0;
}

static int gralloc_register_buffer(const gralloc_module_t *mod, const native_handle_t *handle) {
    private_handle_t *h = (private_handle_t *)handle;
    if (!h || h->magic != 0x3141592) return -22;
    return map_shared_here(h);
}

static int gralloc_unregister_buffer(const gralloc_module_t *mod, const native_handle_t *handle) {
    private_handle_t *h = (private_handle_t *)handle;
    if (!h || h->magic != 0x3141592) return -22;
    if ((h->flags & 2) && h->base) {
        sys_call(SYS_munmap, h->base, h->size, 0, 0, 0, 0);
        h->base = 0;
        h->flags &= ~2;
    }
    return 0;
}

static int gralloc_lock(const gralloc_module_t *mod, const native_handle_t *handle,
                        int usage, int l, int t, int w, int h_rect, void **vaddr) {
    private_handle_t *h = (private_handle_t *)handle;
    if (!h || h->magic != 0x3141592) return -1;
    if (map_shared_here(h) < 0) return -1;
    *vaddr = (void *)((uintptr_t)h->base + h->offset);
    return 0;
}

static int gralloc_unlock(const gralloc_module_t *mod, const native_handle_t *handle) {
                            return 0;
                        }

                        static int gralloc_perform(const gralloc_module_t *mod, int operation, ...) {
                            return -1;
                        }

                        static int gralloc_alloc(alloc_device_t *dev, int w, int h, int format, int usage,
                                                 const native_handle_t **handle, int *stride) {
                            if (usage & GRALLOC_USAGE_HW_FB) {
                                if (init_fb0_like_twrp() < 0) return -1;
                                static int idx = 0;
                                int frame_sz = g_stride_px * 1280 * 2;
                                int off = (idx % 2) * frame_sz;
                                if (off + frame_sz > (int)g_fb_smem_len) off = 0;
                                idx++;
                                private_handle_t *buf = create_handle(-1, frame_sz, 1, g_fb_base, off);
                                if (!buf) return -1;
                                *handle = &buf->nativeHandle;
                                *stride = g_stride_px;
                                return 0;
                            }

                            int aligned_w = (w + 15) & ~15;
                            int bpp = (format == 4) ? 2 : 4;
                            size_t size = (size_t)aligned_w * h * bpp;
                            if (size < 4096) size = 4096;
                            size = (size + 4095) & ~4095;

                            /* shareable memory: other processes (launcher, wallpaper ...) map the same fd */
                            int afd = (int)sys_call(SYS_openat, AT_FDCWD, (long)"/dev/ashmem", O_RDWR, 0, 0, 0);
                            if (afd < 0) { alog("ashmem open FAILED", afd); return -1; }
                            if (sys_call(SYS_ioctl, afd, 0x40047703UL /* ASHMEM_SET_SIZE */, (long)size, 0, 0, 0) < 0) {
                                sys_call(SYS_close, afd, 0, 0, 0, 0, 0);
                                return -1;
                            }
                            void *ptr = (void *)sys_call(SYS_mmap2, 0, size, PROT_READ | PROT_WRITE, MAP_SHARED, afd, 0);
                            if (IS_ERR(ptr)) { sys_call(SYS_close, afd, 0, 0, 0, 0, 0); return -1; }

                            private_handle_t *buf = create_handle(afd, (int)size, 0, ptr, 0);
                            if (!buf) return -1;
                            *handle = &buf->nativeHandle;
                            *stride = aligned_w;
                            return 0;
                                                 }

                                                 static int gralloc_free(alloc_device_t *dev, const native_handle_t *handle) {
                                                     private_handle_t *h = (private_handle_t *)handle;
                                                     if (!h || h->magic != 0x3141592) return -1;
                                                     if (!(h->flags & 1)) {
                                                         if (h->base) sys_call(SYS_munmap, h->base, h->size, 0, 0, 0, 0);
                                                         if (h->fd >= 0) sys_call(SYS_close, h->fd, 0, 0, 0, 0, 0);
                                                     }
                                                     sys_call(SYS_munmap, (long)h, 4096, 0, 0, 0, 0);
                                                     return 0;
                                                 }

                                                 static int alloc_close(hw_device_t *dev) {
                                                     sys_call(SYS_munmap, (long)dev, 4096, 0, 0, 0, 0);
                                                     return 0;
                                                 }

                                                 static int fb_setSwapInterval(framebuffer_device_t *window, int interval) { return 0; }
                                                 static int fb_setUpdateRect(framebuffer_device_t *window, int left, int top, int width, int height) { return 0; }

                                                 
#define ION_IOC_MAGIC   73
struct ion_alloc_s { size_t len; size_t align; unsigned int heap_id_mask; unsigned int flags; int handle; };
struct ion_fd_s    { int handle; int fd; };
#define ION_IOC_ALLOC_S _IOWR(ION_IOC_MAGIC, 0, struct ion_alloc_s)
#define ION_IOC_SHARE_S _IOWR(ION_IOC_MAGIC, 4, struct ion_fd_s)

struct mdp_rect_s { uint32_t x, y, w, h; };
/* real kernel layout: msmfb_img is only width/height/format (12 bytes) */
struct msmfb_img_s { uint32_t width, height, format; };
struct mdp_overlay_s {
    struct msmfb_img_s src;                 /* +0x00 */
    struct mdp_rect_s src_rect;             /* +0x0c */
    struct mdp_rect_s dst_rect;             /* +0x1c */
    uint32_t z_order;                       /* +0x2c */
    uint32_t is_fg;                         /* +0x30 */
    uint32_t alpha;                         /* +0x34 */
    uint32_t transp_mask;                   /* +0x38 */
    uint32_t extra_pad;                     /* +0x3c  Samsung kernel padding */
    uint32_t flags;                         /* +0x40 */
    uint32_t id;                            /* +0x44  0xffffffff = new request, kernel writes id back */
    uint8_t  pad[712 - 72];                 /* total 712 bytes */
};
struct msmfb_play_s {
    uint32_t id;
    uint32_t offset;
    int      memory_id;
    uint8_t  pad[104 - 12];
};

static int g_ion_buf_fd = -1;
static void *g_ion_buf_ptr = NULL;
static int g_ov_id = -1;
static int g_ion_tried = 0;

static int setup_mdss_pipe(void) {
    if (g_ion_buf_fd < 0 || g_fb_fd < 0) return -1;
    sys_call(SYS_ioctl, g_fb_fd, FBIOBLANK, 0, 0, 0, 0);
    uint32_t fmts[4];
    fmts[0] = 0; fmts[1] = 5; fmts[2] = 6; fmts[3] = 4;
    for (int f = 0; f < 4; f++) {
        struct mdp_overlay_s ov;
        __aeabi_memclr(&ov, sizeof(ov));
        ov.src.width = 736;
        ov.src.height = 1280;
        ov.src.format = fmts[f];
        ov.src_rect.x = 0; ov.src_rect.y = 0; ov.src_rect.w = 720; ov.src_rect.h = 1280;
        ov.dst_rect.x = 0; ov.dst_rect.y = 0; ov.dst_rect.w = 720; ov.dst_rect.h = 1280;
        ov.z_order = 0;
        ov.is_fg = 0;
        ov.alpha = 0xff;
        ov.transp_mask = 0xffffffffU;
        ov.extra_pad = 0;
        ov.flags = 0;
        ov.id = 0xffffffffU;
        long r = sys_call(SYS_ioctl, g_fb_fd, 0xc2c86d87UL, (long)&ov, 0, 0, 0);
        if (r == 0) {
            g_ov_id = (int)ov.id;
            return 0;
        }
    }
    return -1;
}

static void init_mdss_overlay(void) {
    if (g_ion_tried) return;
    static int ion_fails = 0;
    int ifd = (int)sys_call(SYS_openat, AT_FDCWD, (long)"/dev/ion", O_RDWR, 0, 0, 0);
    if (ifd < 0) {
        /* retry on every post until /dev/ion becomes openable (e.g. after: adb shell chmod 666 /dev/ion) */
        if (ion_fails++ == 0) {
            uint32_t st[40];
            __aeabi_memclr(st, sizeof(st));
            alog("ion open fd", ifd);
            alog("my uid", sys_call(199, 0, 0, 0, 0, 0, 0));      /* getuid32 */
            alog("my gid", sys_call(200, 0, 0, 0, 0, 0, 0));      /* getgid32 */
            alog("stat /dev/ion ret", sys_call(195, (long)"/dev/ion", (long)st, 0, 0, 0, 0)); /* stat64 */
            alog("ion mode&07777 (dec)", (long)(st[4] & 07777));  /* 384=0600 432=0660 436=0664 438=0666 */
            alog("ion owner uid", (long)st[6]);
            alog("ion owner gid", (long)st[7]);
        }
        return;
    }
    g_ion_tried = 1;
    alog("ion open fd", ifd);
    size_t sz = 736 * 1280 * 2;      /* two frames: CPU writes one while MDP scans the other */
    unsigned int masks[7];
    masks[0] = (1U<<25); masks[1] = (1U<<21); masks[2] = (1U<<22); masks[3] = (1U<<20);
    masks[4] = (1U<<27); masks[5] = (1U<<0);  masks[6] = 0x0FFFFFFFU;
    for (int i = 0; i < 7; i++) {
        struct ion_alloc_s al;
        __aeabi_memclr(&al, sizeof(al));
        al.len = sz;
        al.align = 4096;
        al.heap_id_mask = masks[i];
        long r = sys_call(SYS_ioctl, ifd, ION_IOC_ALLOC_S, (long)&al, 0, 0, 0);
        alog("ion alloc mask", (long)masks[i]);
        alog("ion alloc ret", r);
        if (r == 0) {
            struct ion_fd_s sh;
            __aeabi_memclr(&sh, sizeof(sh));
            sh.handle = al.handle;
            long r2 = sys_call(SYS_ioctl, ifd, ION_IOC_SHARE_S, (long)&sh, 0, 0, 0);
            alog("ion share ret", r2);
            if (r2 == 0) {
                void *p = (void *)sys_call(SYS_mmap2, 0, sz, PROT_READ | PROT_WRITE, MAP_SHARED, sh.fd, 0);
                alog("ion mmap ret", (long)p);
                if (!IS_ERR(p)) {
                    g_ion_buf_fd = sh.fd;
                    g_ion_buf_ptr = p;
                    break;
                }
            }
        }
    }
    if (g_ion_buf_fd < 0 || g_fb_fd < 0) { alog("ion buffer FAILED", 1); return; }

    setup_mdss_pipe();
}

static int fb_post(framebuffer_device_t *dev, const native_handle_t *buffer) {
    private_handle_t *h = (private_handle_t *)buffer;
    if (!h || h->magic != 0x3141592) return 0;
    if (g_fb_fd < 0) return 0;

    if (g_fb_real) {
        /* buffer already lives in fb0 memory: just flip to its page */
        uint32_t line = g_finfo.line_length ? g_finfo.line_length : (uint32_t)(g_stride_px * 4);
        g_vinfo.yoffset = (uint32_t)h->offset / line;
        g_vinfo.activate = FB_ACTIVATE_VBL;
        long r = sys_call(SYS_ioctl, g_fb_fd, FBIOPUT_VSCREENINFO, (long)&g_vinfo, 0, 0, 0);
        if (r < 0) r = sys_call(SYS_ioctl, g_fb_fd, FBIOPAN_DISPLAY, (long)&g_vinfo, 0, 0, 0);
        if (g_post_count < 6) {
            alog("post yoffset", g_vinfo.yoffset);
            alog("post flip ret", r);
            g_post_count++;
        }
        return 0;
    }


    if (!g_ion_tried) init_mdss_overlay();

    if (g_ion_buf_ptr && g_ov_id >= 0) {
        int page = 0;
        const uint32_t frame_words = 736 * 1280;
        uint32_t *dst = (uint32_t *)g_ion_buf_ptr + page * frame_words;   /* 736 px stride */
        const uint8_t *src_base = (const uint8_t *)((uintptr_t)h->base + h->offset);
        uint32_t src_stride = (uint32_t)(g_stride_px * 2);
        for (uint32_t y = 0; y < 1280; y++) {
            uint32_t row_end = y * src_stride + 720 * 4;
            if ((int)(y * src_stride + 1440) > h->size) break;                      /* never read past the buffer */
            const uint32_t *srow = (const uint32_t *)(src_base + y * src_stride);
            uint32_t *drow = dst + y * 736;
            const uint8_t *sp = (const uint8_t *)srow;
            uint8_t *dp = (uint8_t *)drow;
            uint16_t *drow16 = (uint16_t *)g_ion_buf_ptr + y * 736;
            dp = (uint8_t *)drow16;
            for (uint32_t b = 0; b < 1408; b += 64) {
                __asm__ __volatile__(
                    "vld1.16 {q0, q1}, [%0]!\n\t"
                    "vld1.16 {q2, q3}, [%0]!\n\t"
                    "vst1.16 {q0, q1}, [%1]!\n\t"
                    "vst1.16 {q2, q3}, [%1]!\n\t"
                    : "+r"(sp), "+r"(dp) : : "q0", "q1", "q2", "q3", "memory"
                );
            }
            __asm__ __volatile__("vld1.16 {q0, q1}, [%0]!\n\tvst1.16 {q0, q1}, [%1]!\n\t" : "+r"(sp), "+r"(dp) : : "q0", "q1", "memory");
        }

        struct msmfb_play_s pl;
        __aeabi_memclr(&pl, sizeof(pl));
        pl.id = (uint32_t)g_ov_id;
        pl.offset = (uint32_t)page * frame_words * 4;
        pl.memory_id = g_ion_buf_fd;
        long rp = sys_call(SYS_ioctl, g_fb_fd, 0x40686d89UL, (long)&pl, 0, 0, 0);
        if (rp < 0 && setup_mdss_pipe() == 0) {
            pl.id = (uint32_t)g_ov_id;
            rp = sys_call(SYS_ioctl, g_fb_fd, 0x40686d89UL, (long)&pl, 0, 0, 0);
        }

        /* MSMFB_DISPLAY_COMMIT (448 bytes): flags=1 (OVERLAY), wait_for_finish=1, then fb_var_screeninfo at +8 */
        uint32_t cb[112];
        __aeabi_memclr(cb, sizeof(cb));
        cb[0] = 1;
        cb[1] = 1;
        memcpy(&cb[2], &g_vinfo, sizeof(g_vinfo) < 160 ? sizeof(g_vinfo) : 160);
        long rc = sys_call(SYS_ioctl, g_fb_fd, 0x41c06da4UL, (long)cb, 0, 0, 0);
        if (g_post_count < 6) {
            alog("overlay_play ret", rp);
            alog("commit ret", rc);
            g_post_count++;
        }
    } else {
        g_vinfo.yoffset = (h->offset > 0) ? 1280 : 0;
        g_vinfo.activate = FB_ACTIVATE_VBL;
        sys_call(SYS_ioctl, g_fb_fd, FBIOPAN_DISPLAY, (long)&g_vinfo, 0, 0, 0);
    }
    return 0;
}

static int fb_compositionComplete(framebuffer_device_t *dev) { return 0; }
                                                 static int fb_close(hw_device_t *dev) { sys_call(SYS_munmap, (long)dev, 4096, 0, 0, 0, 0); return 0; }

                                                 static int gralloc_device_open(const hw_module_t *module, const char *name, hw_device_t **device) {
    alog("BUILD split-v11-rgb565 device_open", 1);
                                                     if (name[0] == 'g' && name[1] == 'p' && name[2] == 'u') {
                                                         alloc_device_t *dev = (alloc_device_t *)sys_call(
                                                             SYS_mmap2, 0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                                                         if ((long)dev < 0 && (long)dev >= -4095) return -1;
                                                         __aeabi_memclr(dev, sizeof(alloc_device_t));
                                                         dev->common.tag = HARDWARE_DEVICE_TAG;
                                                         dev->common.module = (hw_module_t *)module;
                                                         dev->common.close = alloc_close;
                                                         dev->alloc = gralloc_alloc;
                                                         dev->free = gralloc_free;
                                                         *device = &dev->common;
                                                         return 0;
                                                     }
                                                     if (name[0] == 'f' && name[1] == 'b') {
                                                         if (init_fb0_like_twrp() < 0) return -1;
                                                         framebuffer_device_t *dev = (framebuffer_device_t *)sys_call(
                                                             SYS_mmap2, 0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                                                         if ((long)dev < 0 && (long)dev >= -4095) return -1;
                                                         __aeabi_memclr(dev, sizeof(framebuffer_device_t));

                                                         dev->common.tag = HARDWARE_DEVICE_TAG;
                                                         dev->common.module = (hw_module_t *)module;
                                                         dev->common.close = fb_close;

                                                         *(uint32_t *)&dev->width = 720;
                                                         *(uint32_t *)&dev->height = 1280;
                                                         *(int *)&dev->stride = g_stride_px;
                                                         *(int *)&dev->format = 4;
                                                         *(float *)&dev->xdpi = 304.8f;
                                                         *(float *)&dev->ydpi = 306.7f;
                                                         *(float *)&dev->fps = 60.0f;
                                                         *(int *)&dev->minSwapInterval = 1;
                                                         *(int *)&dev->maxSwapInterval = 1;

                                                         dev->setSwapInterval = fb_setSwapInterval;
                                                         dev->setUpdateRect = NULL;
                                                         dev->post = fb_post;
                                                         dev->compositionComplete = fb_compositionComplete;

                                                         *device = &dev->common;
                                                         return 0;
                                                     }
                                                     return -1;
                                                 }

                                                 static struct hw_module_methods_t gralloc_module_methods = {
                                                     .open = gralloc_device_open
                                                 };

                                                 __attribute__((visibility("default")))
                                                 gralloc_module_t HMI = {
                                                     .common = {
                                                         .tag = HARDWARE_MODULE_TAG,
                                                         .module_api_version = 1,
                                                         .hal_api_version = 0,
                                                         .id = "gralloc",
                                                         .name = "TWRP-style FB0 Gralloc",
                                                         .author = "Custom Port",
                                                         .methods = &gralloc_module_methods,
                                                     },
                                                     .registerBuffer = gralloc_register_buffer,
                                                     .unregisterBuffer = gralloc_unregister_buffer,
                                                     .lock = gralloc_lock,
                                                     .unlock = gralloc_unlock,
                                                     .perform = gralloc_perform,
                                                 };
