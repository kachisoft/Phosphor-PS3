/*
 * Phosphor PS3 by KachiSoft.
 * Display setup and flip sequence adapted from PSL1GHT's graphics/blitting.
 * See licenses/PSL1GHT-MIT.txt.
 */
#include <stdbool.h>
#include <malloc.h>
#include <unistd.h>

#include <io/pad.h>
#include <rsx/rsx.h>
#include <sys/process.h>
#include <sys/file.h>
#include "log.h"
#include <sysutil/sysutil.h>
#include <sysutil/video.h>

#include "registry.h"
#include "ui.h"

SYS_PROCESS_PARAM(1001, 0x100000);

#define REGISTRY_PATH "/dev_flash2/etc/xRegistry.sys"

enum {
    PAD_LEFT = 1u << 0,
    PAD_RIGHT = 1u << 1,
    PAD_APPLY = 1u << 2,
    PAD_EXIT = 1u << 3,
    RSX_IO_SIZE = 8 * 1024 * 1024,
    RSX_COMMAND_SIZE = 1024 * 1024
};

struct display {
    gcmContextData *context;
    videoResolution resolution;
    uint32_t *buffer[2];
    unsigned next, dirty_buffers;
    bool flip_pending;
    bool wide;
};

struct app {
    bool quit, overlay, redraw;
    int stored, focused;
    enum ui_status status;
};

static s32 log_fd = -1;

// Keep the earliest diagnostics independent of the heap and stdio.
void log_value(const char *event, uint32_t value)
{
    if (log_fd < 0)
        return;
    char line[96];
    unsigned n = 0;
    while (*event && n < sizeof line - 12)
        line[n++] = *event++;
    line[n++] = ' ';
    line[n++] = '0';
    line[n++] = 'x';
    for (int bit = 28; bit >= 0; bit -= 4)
        line[n++] = "0123456789abcdef"[(value >> bit) & 15];
    line[n++] = '\n';
    u64 done;
    if (sysLv2FsWrite(log_fd, line, n, &done) || done != n || sysLv2FsFsync(log_fd)) {
        sysLv2FsClose(log_fd);
        log_fd = -1;
    }
}

static int finish(const char *reason, int code)
{
    log_value(reason, code);
    if (log_fd >= 0)
        sysLv2FsClose(log_fd);
    return code;
}

static bool init_display(struct display *d)
{
    log_value("graphics: allocating host bytes", RSX_IO_SIZE);
    void *host = memalign(1024 * 1024, RSX_IO_SIZE);
    log_value("host address", (uintptr_t)host);
    if (!host)
        return false;

    log_value("rsxInit begin", RSX_COMMAND_SIZE);
    int rc = rsxInit(&d->context, RSX_COMMAND_SIZE, RSX_IO_SIZE, host);
    log_value("rsxInit rc", rc);
    if (rc || !d->context)
        return false;

    videoState state;
    rc = videoGetState(VIDEO_PRIMARY, 0, &state);
    log_value("videoGetState rc", rc);
    if (rc)
        return false;
    log_value("resolution ID", state.displayMode.resolution);
    log_value("scan (0 interlaced, 1 progressive)", state.displayMode.scanMode);
    log_value("aspect (1 standard, 2 wide)", state.displayMode.aspect);
    log_value("refresh mask", state.displayMode.refreshRates);
    rc = videoGetResolution(state.displayMode.resolution, &d->resolution);
    log_value("videoGetResolution rc", rc);
    if (rc)
        return false;

    const unsigned width = d->resolution.width;
    const unsigned height = d->resolution.height;
    const unsigned pitch = width * sizeof(uint32_t);
    log_value("width", width);
    log_value("height", height);
    if (!width || !height || width > 1920 || height > 1080)
        return false;

    // Let GameOS preserve the display aspect and scan mode at this resolution.
    videoConfiguration config = {
        .resolution = state.displayMode.resolution,
        .format = VIDEO_BUFFER_FORMAT_XRGB,
        .aspect = VIDEO_ASPECT_AUTO,
        .pitch = pitch
    };
    log_value("videoConfigure XRGB pitch", pitch);
    rc = videoConfigure(VIDEO_PRIMARY, &config, NULL, 0);
    log_value("videoConfigure rc", rc);
    if (rc)
        return false;
    videoState configured;
    rc = videoGetState(VIDEO_PRIMARY, 0, &configured);
    log_value("configured videoGetState rc", rc);
    if (!rc && configured.displayMode.aspect != VIDEO_ASPECT_AUTO)
        state = configured;
    d->wide = state.displayMode.aspect == VIDEO_ASPECT_16_9 ||
              (state.displayMode.aspect == VIDEO_ASPECT_AUTO && height > 576);
    log_value("layout wide", d->wide);
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (unsigned i = 0; i < 2; ++i) {
        u32 offset;
        log_value("allocating framebuffer", i);
        d->buffer[i] = rsxMemalign(64, height * pitch);
        log_value("buffer address", (uintptr_t)d->buffer[i]);
        if (!d->buffer[i])
            return false;
        rc = rsxAddressToOffset(d->buffer[i], &offset);
        log_value("rsxAddressToOffset rc", rc);
        if (rc)
            return false;
        rc = gcmSetDisplayBuffer(i, offset, pitch, width, height);
        log_value("gcmSetDisplayBuffer rc", rc);
        if (rc)
            return false;
    }
    return true;
}

static bool wait_for_flip(struct display *d)
{
    if (!d->flip_pending)
        return true;
    for (unsigned i = 0; i < 1000; ++i) {
        if (gcmGetFlipStatus() == 0) {
            d->flip_pending = false;
            return true;
        }
        usleep(1000);
    }
    log_value("flip timeout, status", gcmGetFlipStatus());
    return false;
}

static bool show_screen(struct display *d, const struct app *app)
{
    if (!wait_for_flip(d))
        return false;
    unsigned mask = 1u << d->next;
    if (d->dirty_buffers & mask) {
        ui_render(d->buffer[d->next], d->resolution.width, d->resolution.height,
                  d->resolution.width, d->wide, app->stored, app->focused, app->status);
        d->dirty_buffers &= ~mask;
    }
    static bool first = true;
    if (first) {
        log_value("first frame rendered, submitting flip", 0);
        first = false;
    }
    __asm__ volatile ("sync" ::: "memory");
    gcmResetFlipStatus();
    int rc = gcmSetFlip(d->context, d->next);
    if (rc) {
        log_value("gcmSetFlip rc", rc);
        return false;
    }
    rsxFlushBuffer(d->context);
    gcmSetWaitFlip(d->context);
    d->flip_pending = true;
    d->next ^= 1;
    return true;
}

static void system_event(u64 event, u64 param, void *data)
{
    (void)param;
    struct app *app = data;
    if (event == SYSUTIL_EXIT_GAME)
        app->quit = true;
    else if (event == SYSUTIL_DRAW_BEGIN)
        app->overlay = true;
    else if (event == SYSUTIL_DRAW_END) {
        app->overlay = false;
        app->redraw = true;
    }
}

static unsigned pressed_buttons(void)
{
    static unsigned previous[MAX_PORT_NUM];
    static bool seen[MAX_PORT_NUM];
    padInfo info;
    if (ioPadGetInfo(&info))
        return 0;

    unsigned pressed = 0;
    for (unsigned i = 0; i < MAX_PORT_NUM; ++i) {
        if (!(info.status[i] & 1)) {
            seen[i] = false;
            continue;
        }
        padData pad;
        if (ioPadGetData(i, &pad) || pad.len <= PAD_BUTTON_OFFSET_DIGITAL2)
            continue;
        unsigned now = 0;
        if (pad.BTN_LEFT || pad.BTN_UP)
            now |= PAD_LEFT;
        if (pad.BTN_RIGHT || pad.BTN_DOWN)
            now |= PAD_RIGHT;
        if (pad.BTN_CROSS)
            now |= PAD_APPLY;
        if (pad.BTN_CIRCLE)
            now |= PAD_EXIT;
        if (seen[i])
            pressed |= now & ~previous[i];
        previous[i] = now;
        seen[i] = true;
    }
    return pressed;
}

static enum ui_status status_for(enum registry_result result)
{
    switch (result) {
    case REGISTRY_OK:           return UI_SAVED;
    case REGISTRY_UNCHANGED:    return UI_UNCHANGED;
    case REGISTRY_INVALID:      return UI_INVALID;
    case REGISTRY_WRITE_ERROR:  return UI_WRITE_ERROR;
    case REGISTRY_VERIFY_ERROR: return UI_VERIFY_ERROR;
    case REGISTRY_READ_ERROR:   return UI_READ_ERROR;
    }
    return UI_READ_ERROR;
}

static void apply_selection(struct app *app)
{
    enum registry_result result = registry_apply(REGISTRY_PATH, app->focused);
    if (result == REGISTRY_OK || result == REGISTRY_UNCHANGED)
        app->stored = app->focused;
    else if (registry_read(REGISTRY_PATH, &app->stored) != REGISTRY_OK)
        app->stored = -1;
    app->status = status_for(result);
    app->redraw = true;
}

static void open_log(void)
{
    const int flags = SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC;
    int rc = sysLv2FsOpen("/dev_hdd0/game/PHSP00001/USRDIR/phosphor.log",
                          flags, &log_fd, 0644, NULL, 0);
    if (!rc) {
        log_value("Phosphor v1.0.0 log opened", 0);
        if (log_fd >= 0)
            return;
    }
    if (sysLv2FsOpen("/dev_hdd0/tmp/phosphor.log", flags, &log_fd, 0644, NULL, 0))
        log_fd = -1;
    log_value("Phosphor v1.0.0 fallback, primary open rc", rc);
}

// The linker redirects the CRT's _init call here before SDK constructors run.
extern void __real__init(void);

void __wrap__init(void)
{
    open_log();
    log_value("before SDK constructors", 0);
    __real__init();
    log_value("SDK constructors returned", 0);
}

int main(void)
{
    if (log_fd < 0)
        open_log();
    log_value("main entered", 0);

    struct display display = {.dirty_buffers = 3};
    struct app app = {.stored = -1};
    if (!init_display(&display))
        return finish("exit: graphics initialization failed", 1);

    log_value("ioPadInit ports", MAX_PORT_NUM);
    int rc = ioPadInit(MAX_PORT_NUM);
    log_value("ioPadInit rc", rc);
    if (rc && (u32)rc != PAD_ERROR_ALREADY_INITIALIZED)
        return finish("exit: controller initialization failed", 1);
    rc = sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, system_event, &app);
    log_value("sysUtilRegisterCallback rc", rc);
    if (rc) {
        ioPadEnd();
        return finish("exit: callback registration failed", 1);
    }

    log_value("registry read-only begin", 0);
    enum registry_result result = registry_read(REGISTRY_PATH, &app.stored);
    log_value("registry result (0 ok, 2 read error, 3 invalid)", result);
    if (result == REGISTRY_OK)
        app.focused = app.stored;
    else {
        app.stored = -1;
        app.status = status_for(result);
    }

    log_value("first frame render begin", 0);
    bool video_ok = show_screen(&display, &app);
    if (video_ok) {
        log_value("first frame submitted", 0);
        video_ok = wait_for_flip(&display);
    }
    if (video_ok) {
        log_value("first flip completed", 0);
        log_value("main loop entered", 0);
    }
    while (!app.quit && video_ok) {
        sysUtilCheckCallback();
        if (app.quit)
            break;

        unsigned buttons = pressed_buttons();
        if (!app.overlay) {
            if (buttons & PAD_EXIT)
                break;
            if (!!(buttons & PAD_LEFT) != !!(buttons & PAD_RIGHT)) {
                app.focused = !!(buttons & PAD_RIGHT);
                app.redraw = true;
            }
            if (buttons & PAD_APPLY)
                apply_selection(&app);
            if (app.redraw) {
                app.redraw = false;
                display.dirty_buffers = 3;
            }
        }
        video_ok = show_screen(&display, &app);
    }

    const char *reason = !video_ok ? "exit: frame failed" :
                         app.quit ? "exit: SYSUTIL_EXIT_GAME" : "exit: Circle";
    log_value(reason, !video_ok);
    sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
    ioPadEnd();
    wait_for_flip(&display);
    return finish("main returning", !video_ok);
}
