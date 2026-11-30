/*
 * glvnd EGL vendor for Brave only: it wraps OmacVM's vendor (else Mesa's) and changes one import
 * hint. Chromium imports a VA-API frame as one NV12 dma-buf EGLImage and sends
 * EGL_ITU_REC601_EXT for limited-range BT.709 video, so Mesa converts with the wrong matrix.
 * Chromium sends the same hint for real BT.601 video, so the player rule decides: 720 lines or
 * more is BT.709. Full-range imports, P010 and every other call stay unchanged.
 * EGL_YUV709_LOG=1 prints the first imports of NV12 and P010 frames on stderr.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

typedef int32_t EGLint;
typedef intptr_t EGLAttrib;
typedef unsigned int EGLenum;
typedef unsigned int EGLBoolean;
typedef void *EGLDisplay, *EGLContext, *EGLClientBuffer, *EGLImage;

#define EGL_NONE 0x3038
#define EGL_HEIGHT 0x3056
#define EGL_LINUX_DMA_BUF_EXT 0x3270
#define EGL_LINUX_DRM_FOURCC_EXT 0x3271
#define EGL_YUV_COLOR_SPACE_HINT_EXT 0x327B
#define EGL_SAMPLE_RANGE_HINT_EXT 0x327C
#define EGL_ITU_REC601_EXT 0x327F
#define EGL_ITU_REC709_EXT 0x3280
#define EGL_YUV_NARROW_RANGE_EXT 0x3283
#define FOURCC_NV12 0x3231564E
#define FOURCC_P010 0x30313050
#define MAX_ATTRIBS 256

/* glvnd's __EGLapiImports (vendor ABI major 0): only the first four members are used */
struct imports {
    void *get_platform_display, *get_supports_api, *get_vendor_string;
    void *(*get_proc_address)(const char *name);
};
typedef EGLBoolean (*main_fn)(uint32_t version, const void *exports, void *vendor,
                              struct imports *imports);
typedef EGLImage (*create_khr_fn)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint *);
typedef EGLImage (*create_fn)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLAttrib *);

static void *(*next_gpa)(const char *);
static int logged;

static void log_import(long fourcc, long height, long hint, long range, int changed)
{
    const char *on = getenv("EGL_YUV709_LOG");

    if (on && *on == '1' && __atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 8)
        fprintf(stderr, "egl-yuv709: %.4s height %ld hint 0x%lx range 0x%lx%s\n", (char *)&fourcc,
                height, hint, range, changed ? " -> BT.709" : "");
}
static create_khr_fn next_create_khr;
static create_fn next_create;

#define REWRITE(T)                                                                          \
    static int rewrite_##T(EGLenum target, const T *a, T *out)                              \
    {                                                                                       \
        int n, hint = -1, ok;                                                               \
        T fourcc = 0, height = 0, range = 0, value = -1;                                    \
        if (target != EGL_LINUX_DMA_BUF_EXT || !a)                                          \
            return 0;                                                                       \
        for (n = 0; a[n] != EGL_NONE; n += 2) {                                             \
            if (n + 2 >= MAX_ATTRIBS)                                                       \
                return 0;                                                                   \
            if (a[n] == EGL_LINUX_DRM_FOURCC_EXT) fourcc = a[n + 1];                        \
            if (a[n] == EGL_HEIGHT) height = a[n + 1];                                      \
            if (a[n] == EGL_SAMPLE_RANGE_HINT_EXT) range = a[n + 1];                        \
            if (a[n] == EGL_YUV_COLOR_SPACE_HINT_EXT) {                                     \
                value = a[n + 1];                                                           \
                hint = value == EGL_ITU_REC601_EXT ? n : -1;                                \
            }                                                                               \
        }                                                                                   \
        ok = fourcc == FOURCC_NV12 && height >= 720 && hint >= 0 &&                         \
             range == EGL_YUV_NARROW_RANGE_EXT;                                             \
        if (fourcc == FOURCC_NV12 || fourcc == FOURCC_P010)                                 \
            log_import((long)fourcc, (long)height, (long)value, (long)range, ok);           \
        if (!ok)                                                                            \
            return 0;                                                                       \
        memcpy(out, a, sizeof(T) * (n + 1));                                                \
        out[hint + 1] = EGL_ITU_REC709_EXT;                                                 \
        return 1;                                                                           \
    }
REWRITE(EGLint)
REWRITE(EGLAttrib)

static EGLImage create_image_khr(EGLDisplay d, EGLContext c, EGLenum t, EGLClientBuffer b,
                                 const EGLint *a)
{
    EGLint out[MAX_ATTRIBS];
    return next_create_khr(d, c, t, b, rewrite_EGLint(t, a, out) ? out : a);
}

static EGLImage create_image(EGLDisplay d, EGLContext c, EGLenum t, EGLClientBuffer b,
                             const EGLAttrib *a)
{
    EGLAttrib out[MAX_ATTRIBS];
    return next_create(d, c, t, b, rewrite_EGLAttrib(t, a, out) ? out : a);
}

static void *get_proc_address(const char *name)
{
    void *p = next_gpa(name);

    if (p && !strcmp(name, "eglCreateImageKHR")) {
        __atomic_store_n(&next_create_khr, (create_khr_fn)p, __ATOMIC_RELEASE);
        return (void *)create_image_khr;
    }
    if (p && !strcmp(name, "eglCreateImage")) {
        __atomic_store_n(&next_create, (create_fn)p, __ATOMIC_RELEASE);
        return (void *)create_image;
    }
    return p;
}

static int chain(const char *lib, uint32_t version, const void *exports, void *vendor,
                 struct imports *imports)
{
    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    main_fn m = h ? (main_fn)dlsym(h, "__egl_Main") : NULL;

    return m && m(version, exports, vendor, imports) && imports->get_proc_address;
}

__attribute__((visibility("default")))
EGLBoolean __egl_Main(uint32_t version, const void *exports, void *vendor, struct imports *imports)
{
    if (version >> 16 != 0)
        return 0;
    if (!chain("/usr/lib64/libEGL_omacvm.so.0", version, exports, vendor, imports) &&
        !chain("libEGL_mesa.so.0", version, exports, vendor, imports))
        return 0;
    next_gpa = imports->get_proc_address;
    imports->get_proc_address = get_proc_address;
    return 1;
}
