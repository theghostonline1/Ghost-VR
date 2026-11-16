/* Mac test for winebus's PS5 bus (pc/winebus): the real bus_ps5.c, hid.c and
 * unixlib.c, built for the host, against a stand-in libScePad and user
 * service found the way the bus finds them on the console (module list,
 * sceKernelDlsym by name). A script plugs a racing wheel, a flight stick and
 * a guitar into users' special ports, moves them and pulls them out; every
 * device and input report the bus sends is written to the file named on the
 * command line, which check_special.py reads as DirectInput would. */
#include "config.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "ddk/hidtypes.h"
#include "wine/debug.h"
#include "unix_private.h"

/* ntdll's debug output, to stdout */
int WINAPI __wine_dbg_output(const char *str) { fputs(str, stdout); fflush(stdout); return strlen(str); }
int WINAPI __wine_dbg_header(enum __wine_debug_class cls, struct __wine_debug_channel *channel, const char *function)
{
    static const char *const classes[] = {"fixme", "err", "warn", "trace"};
    if (cls >= 3) return -1;  /* no traces */
    return printf("%s:%s:%s ", classes[cls], channel->name, function);
}

/* The title's pad sink: one DualSense, neutral. */
struct title_pad_state { UINT32 connected, packet; UINT16 buttons; UINT8 lt, rt; INT16 lx, ly, rx, ry; };
__attribute__((visibility("default"))) int pw_wine_pad(struct title_pad_state *s)
{
    memset(s, 0, sizeof(*s));
    s->connected = 1;
    return 1;
}

/* --- the console's libScePad and user service, simulated -------------------------------- */
struct sce_pad_data
{
    UINT32 buttons; BYTE lx, ly, rx, ry, l2, r2; UINT16 reserved0;
    float q[4], a[3], w[3]; BYTE touch[24]; INT32 connected; UINT64 timestamp;
    BYTE extension[16]; BYTE connected_count, reserved1[2]; BYTE unique_length, unique[12];
};
struct sce_pad_info
{
    float pixel_density; UINT16 rx, ry; BYTE dzl, dzr, connection_type, connected_count, connected, r0[3];
    INT32 device_class; BYTE r1[8];
};
struct sce_pad_ext_info { INT32 device_class; BYTE r0[4]; BYTE capability, r1; UINT16 max_wheel_angle; BYTE r2[8]; };
struct sce_pad_class_data { INT32 device_class; BYTE valid, r0[3]; BYTE u[16]; };

static pthread_mutex_t sim_cs = PTHREAD_MUTEX_INITIALIZER;
static struct sim_port { INT32 user; INT32 handle; int connected; INT32 device_class; struct sce_pad_data data; } sim[4] =
{
    {0x10000101, -1}, {0x10000102, -1}, {-1, -1}, {-1, -1},
};
static int opens, opens_refused;

static int sim_open(INT32 user, INT32 type, INT32 index, const void *param)
{
    int i;
    pthread_mutex_lock(&sim_cs);
    for (i = 0; i < 4; i++)
        if (sim[i].user == user && sim[i].user >= 0) break;
    if (type != 2 || index || i == 4) { opens_refused++; pthread_mutex_unlock(&sim_cs); return 0x80920001; }
    if (sim[i].handle >= 0) { pthread_mutex_unlock(&sim_cs); return 0x80920004; }
    sim[i].handle = 0x300 + i;
    opens++;
    pthread_mutex_unlock(&sim_cs);
    return sim[i].handle;
}
static struct sim_port *sim_port(INT32 handle)
{
    int i;
    for (i = 0; i < 4; i++) if (sim[i].handle == handle && handle >= 0) return &sim[i];
    return NULL;
}
static int sim_close(INT32 handle)
{
    struct sim_port *p;
    pthread_mutex_lock(&sim_cs);
    if ((p = sim_port(handle))) p->handle = -1;
    pthread_mutex_unlock(&sim_cs);
    return p ? 0 : 0x80920003;
}
static int sim_read_state(INT32 handle, struct sce_pad_data *data)
{
    struct sim_port *p;
    pthread_mutex_lock(&sim_cs);
    if (!(p = sim_port(handle))) { pthread_mutex_unlock(&sim_cs); return 0x80920003; }
    *data = p->data;
    data->connected = p->connected;
    data->unique_length = p->connected ? 12 : 0;
    pthread_mutex_unlock(&sim_cs);
    return 0;
}
static int sim_info(INT32 handle, struct sce_pad_info *info)
{
    struct sim_port *p;
    pthread_mutex_lock(&sim_cs);
    if (!(p = sim_port(handle))) { pthread_mutex_unlock(&sim_cs); return 0x80920003; }
    memset(info, 0, sizeof(*info));
    info->connected = p->connected;
    info->device_class = p->connected ? p->device_class : -1;
    pthread_mutex_unlock(&sim_cs);
    return 0;
}
static int sim_ext_info(INT32 handle, struct sce_pad_ext_info *info)
{
    struct sim_port *p;
    pthread_mutex_lock(&sim_cs);
    if (!(p = sim_port(handle))) { pthread_mutex_unlock(&sim_cs); return 0x80920003; }
    memset(info, 0, sizeof(*info));
    info->device_class = p->device_class;
    if (p->device_class == 6) { info->capability = 1; info->max_wheel_angle = 900; }
    pthread_mutex_unlock(&sim_cs);
    return 0;
}
/* 13.60's parse (scePadDeviceClassParseData): needs 12 device bytes; a wheel
 * is u16s at 0, 2, 4, 6, the gear at 8 and the handbrake at 9 (the console's
 * own byte order is libScePad's business; the bus only reads its output). */
static int sim_parse(INT32 handle, const struct sce_pad_data *data, struct sce_pad_class_data *out)
{
    struct sim_port *p;
    const BYTE *u = data->unique;
    pthread_mutex_lock(&sim_cs);
    p = sim_port(handle);
    memset(out, 0, sizeof(*out));
    out->device_class = p ? p->device_class : -1;
    pthread_mutex_unlock(&sim_cs);
    if (!p) return 0x80920003;
    if (data->unique_length < 12) return 0x80920001;
    out->valid = 1;
    switch (out->device_class)
    {
    case 6:
    {
        float angle = ((int)(u[0] | u[1] << 8) - 0x8000) * 450.0f / 32768;
        UINT16 v[5] = {u[0] | u[1] << 8, u[2] | u[3] << 8, u[4] | u[5] << 8, u[6] | u[7] << 8, u[9] * 257};
        memcpy(out->u, &angle, 4);
        memcpy(out->u + 4, v, 10);
        out->u[14] = u[8];
        break;
    }
    case 8:
        memcpy(out->u, u, 12);
        break;
    default:
        memcpy(out->u, u, 12);
        break;
    }
    return 0;
}
static int sim_login_users(INT32 users[4])
{
    int i;
    pthread_mutex_lock(&sim_cs);
    for (i = 0; i < 4; i++) users[i] = sim[i].user;
    pthread_mutex_unlock(&sim_cs);
    return 0;
}

/* libkernel's module calls */
struct kernel_module_info { UINT64 size; char name[256]; BYTE rest[88]; };
/* SIM_NO_LIST=1: the module list fails, as it may on the console, and the bus has to find the modules
 * the way PS5XR does, by their sandbox path */
static int no_list(void) { return getenv("SIM_NO_LIST") != NULL; }
const char *sceKernelGetFsSandboxRandomWord(void) { return "sim0000001"; }
int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, UINT32 flags, void *opt, int *res)
{
    if (!strcmp(path, "/sim0000001/common/lib/libScePad.sprx")) return 0x24;
    if (!strcmp(path, "/sim0000001/common/lib/libSceUserService.sprx")) return 0x25;
    return 0x80020002;
}
int sceKernelGetModuleList(INT32 *handles, size_t count, size_t *actual)
{
    static const INT32 list[] = {0x1, 0x24, 0x25};
    if (no_list()) { *actual = 0; return 0x80020016; }
    size_t i;
    for (i = 0; i < 3 && i < count; i++) handles[i] = list[i];
    *actual = 3;
    return 0;
}
int sceKernelGetModuleInfo(INT32 handle, struct kernel_module_info *info)
{
    const char *name = handle == 0x24 ? "libScePad.sprx" : handle == 0x25 ? "libSceUserService.sprx" : "libkernel.sprx";
    if (info->size != 352) return 0x80020016;
    strcpy(info->name, name);
    return 0;
}
int sceKernelDlsym(INT32 handle, const char *name, void **address)
{
    static const struct { INT32 module; const char *name; void *fn; } exports[] =
    {
        {0x24, "scePadOpen", sim_open}, {0x24, "scePadClose", sim_close}, {0x24, "scePadReadState", sim_read_state},
        {0x24, "scePadGetControllerInformation", sim_info},
        {0x24, "scePadDeviceClassGetExtendedInformation", sim_ext_info},
        {0x24, "scePadDeviceClassParseData", sim_parse}, {0x25, "sceUserServiceGetLoginUserIdList", sim_login_users},
    };
    size_t i;
    for (i = 0; i < ARRAY_SIZE(exports); i++)
        if (exports[i].module == handle && !strcmp(exports[i].name, name)) { *address = exports[i].fn; return 0; }
    return 0x80020002;
}

/* --- the PE side, as far as the test needs it ------------------------------------------ */
extern NTSTATUS ps5_bus_init(void *args);
extern NTSTATUS ps5_bus_wait(void *args);
extern NTSTATUS ps5_bus_stop(void *args);
static FILE *out;
static double t0;
static double now_s(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec / 1e9 - t0; }
static char step_name[64] = "start";

static void hex(FILE *f, const BYTE *b, UINT n) { UINT i; for (i = 0; i < n; i++) fprintf(f, "%02x", b[i]); }

static void *bus_thread(void *arg)
{
    struct bus_event *event = calloc(1, offsetof(struct bus_event, input_report.buffer[0x10000]));
    NTSTATUS status;
    event->type = BUS_EVENT_TYPE_NONE;
    while ((status = ps5_bus_wait(event)) == STATUS_PENDING)
    {
        struct unix_device *iface = (struct unix_device *)(UINT_PTR)event->device;
        switch (event->type)
        {
        case BUS_EVENT_TYPE_DEVICE_CREATED:
        {
            BYTE desc[4096];
            UINT len = 0, i;
            char product[64];
            for (i = 0; i < 63 && event->device_created.desc.product[i]; i++) product[i] = event->device_created.desc.product[i];
            product[i] = 0;
            iface->vtbl->get_report_descriptor(iface, desc, sizeof(desc), &len);
            fprintf(out, "created %llx %04x:%04x \"%s\" gamepad=%d step=%s descriptor=", (unsigned long long)event->device,
                    event->device_created.desc.vid, event->device_created.desc.pid, product,
                    event->device_created.desc.is_gamepad, step_name);
            hex(out, desc, len);
            fputc('\n', out);
            iface->vtbl->start(iface);
            break;
        }
        case BUS_EVENT_TYPE_DEVICE_REMOVED:
            fprintf(out, "removed %llx step=%s\n", (unsigned long long)event->device, step_name);
            iface->vtbl->stop(iface);
            break;
        case BUS_EVENT_TYPE_INPUT_REPORT:
            fprintf(out, "report %llx step=%s t=%.3f data=", (unsigned long long)event->device, step_name, now_s());
            hex(out, event->input_report.buffer, event->input_report.length);
            fputc('\n', out);
            break;
        }
        fflush(out);
    }
    return NULL;
}

static void set_step(const char *name) { pthread_mutex_lock(&sim_cs); snprintf(step_name, sizeof(step_name), "%s", name); pthread_mutex_unlock(&sim_cs); }
static void wheel(int port, UINT16 steer, UINT16 accel, UINT16 brake, UINT16 clutch, BYTE gear, BYTE handbrake, UINT32 buttons)
{
    BYTE *u = sim[port].data.unique;
    pthread_mutex_lock(&sim_cs);
    u[0] = steer; u[1] = steer >> 8; u[2] = accel; u[3] = accel >> 8; u[4] = brake; u[5] = brake >> 8;
    u[6] = clutch; u[7] = clutch >> 8; u[8] = gear; u[9] = handbrake;
    sim[port].data.buttons = buttons;
    pthread_mutex_unlock(&sim_cs);
}
static void plug(int port, INT32 device_class, int connected)
{
    pthread_mutex_lock(&sim_cs);
    sim[port].device_class = device_class;
    sim[port].connected = connected;
    pthread_mutex_unlock(&sim_cs);
}

int main(int argc, char **argv)
{
    pthread_t thread;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    t0 = ts.tv_sec + ts.tv_nsec / 1e9;
    out = fopen(argc > 1 ? argv[1] : "special.txt", "w");
    if (ps5_bus_init(NULL)) { printf("ps5_bus_init failed\n"); return 1; }
    pthread_create(&thread, NULL, bus_thread, NULL);
    usleep(700000);
    /* user 1 plugs a wheel in: centred, pedals up, neutral */
    set_step("wheel-plugged");
    wheel(0, 0x8000, 0, 0, 0, 0, 0, 0);
    plug(0, 6, 1);
    usleep(700000);
    /* a right turn, full throttle, a little brake and clutch, third gear,
     * handbrake half, cross + L1 (paddle) + PS, d-pad up-right */
    set_step("wheel-driving");
    wheel(0, 0xc000, 0xffff, 0x1000, 0x2000, 3, 0x80, 0x4000 | 0x0400 | 0x10000 | 0x10 | 0x20);
    usleep(100000);
    /* the system menu has the controller */
    set_step("wheel-intercepted");
    wheel(0, 0xc000, 0xffff, 0x1000, 0x2000, 3, 0x80, 0x80000000u | 0x4000);
    usleep(100000);
    /* user 2 plugs a flight stick in and pushes forward-left with throttle */
    set_step("flight-plugged");
    pthread_mutex_lock(&sim_cs);
    memcpy(sim[1].data.unique, "\x00\x40\x00\x20\x90\xc0\x01\x70\x10\x20\x55\x66", 12);
    sim[1].data.buttons = 0x4000 | 0x40;
    pthread_mutex_unlock(&sim_cs);
    plug(1, 8, 1);
    usleep(700000);
    /* the wheel is pulled out */
    set_step("wheel-unplugged");
    plug(0, 6, 0);
    usleep(700000);
    /* a guitar on user 1's port: sticks, triggers, whammy and tilt */
    set_step("guitar-plugged");
    pthread_mutex_lock(&sim_cs);
    memset(&sim[0].data, 0, sizeof(sim[0].data));
    sim[0].data.lx = 0x10; sim[0].data.ly = 0x20; sim[0].data.rx = 0x30; sim[0].data.ry = 0x40;
    sim[0].data.l2 = 0x50; sim[0].data.r2 = 0x60; sim[0].data.buttons = 0x2000;
    memcpy(sim[0].data.unique, "\x07\xa0\x33\x00\x00\x00\x00\x00\x00\x00\x00\x00", 12);
    pthread_mutex_unlock(&sim_cs);
    plug(0, 1, 1);
    usleep(700000);
    /* user 3 signs in with nothing on their special port */
    set_step("user3-signin");
    pthread_mutex_lock(&sim_cs);
    sim[2].user = 0x10000103;
    pthread_mutex_unlock(&sim_cs);
    usleep(700000);
    set_step("end");
    ps5_bus_stop(NULL);
    pthread_join(thread, NULL);
    fprintf(out, "opens %d refused %d\n", opens, opens_refused);
    fclose(out);
    return 0;
}
