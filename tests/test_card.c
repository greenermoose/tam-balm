/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The display logic against a fake card with two displays. */
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/card.h"

enum { CONN_A = 31, CONN_B = 32, CRTC_A = 41, CRTC_B = 42, PLANE_A = 51,
    PLANE_B = 52 };

enum prop { P_CRTC_ID = 1, P_ACTIVE, P_MODE_ID, P_GAMMA, P_TYPE, P_FB_ID,
    P_SRC_X, P_SRC_Y, P_SRC_W, P_SRC_H, P_CRTC_X, P_CRTC_Y, P_CRTC_W,
    P_CRTC_H, P_COUNT };

static const char *const prop_names[P_COUNT] = {
    [P_CRTC_ID] = "CRTC_ID", [P_ACTIVE] = "ACTIVE", [P_MODE_ID] = "MODE_ID",
    [P_GAMMA] = "GAMMA_LUT", [P_TYPE] = "type", [P_FB_ID] = "FB_ID",
    [P_SRC_X] = "SRC_X", [P_SRC_Y] = "SRC_Y", [P_SRC_W] = "SRC_W",
    [P_SRC_H] = "SRC_H", [P_CRTC_X] = "CRTC_X", [P_CRTC_Y] = "CRTC_Y",
    [P_CRTC_W] = "CRTC_W", [P_CRTC_H] = "CRTC_H",
};

struct fake {
    bool master, can_master, b_connected;
    bool a_gone;
    uint16_t a_width; /* of the preferred mode; 0 for the usual one */
    int commit_errno;
    int modesets, flips, tests;
    uint64_t user_data;
    uint32_t next_id;
    int live_buffers, live_fbs, live_blobs;
    uint32_t shown_fb[2];   /* by plane */
    uint32_t active[2];     /* by CRTC */
};

static void give(uint64_t ptr, uint32_t *count, const uint32_t *ids,
    uint32_t n) {
    if (ptr != 0 && *count >= n) {
        memcpy((void *)(uintptr_t)ptr, ids, n * sizeof(*ids));
    }
    *count = n;
}

static int get_connector(struct fake *f, struct drm_mode_get_connector *c) {
    bool a = c->connector_id == CONN_A;
    c->connector_type = DRM_MODE_CONNECTOR_DisplayPort;
    c->connector_type_id = a ? 1 : 2;
    c->connection = (a ? !f->a_gone : f->b_connected) ? 1 : 2;
    c->mm_width = a ? 344 : 160;
    c->mm_height = a ? 194 : 90;
    uint32_t enc = a ? 61 : 62;
    uint32_t encoders = c->count_encoders;
    give(c->encoders_ptr, &encoders, &enc, 1);
    c->count_encoders = encoders;
    struct drm_mode_modeinfo modes[2] = {
        {.clock = 1000, .hdisplay = 64, .vdisplay = 32, .vrefresh = 60,
            .name = "64x32"},
        {.clock = 1000, .hdisplay = a ? (f->a_width != 0 ? f->a_width : 32) : 48, .vdisplay = 16,
            .vrefresh = 60, .type = DRM_MODE_TYPE_PREFERRED, .name = "best"},
    };
    if (c->modes_ptr != 0 && c->count_modes >= 2) {
        memcpy((void *)(uintptr_t)c->modes_ptr, modes, sizeof(modes));
    }
    c->count_modes = 2;
    return 0;
}

static int get_properties(struct drm_mode_obj_get_properties *p) {
    uint32_t ids[16];
    uint64_t values[16] = {0};
    uint32_t n = 0;
    if (p->obj_id == CONN_A || p->obj_id == CONN_B) {
        /* As the kernel's own console leaves them. */
        values[n] = p->obj_id == CONN_A ? CRTC_A : CRTC_B;
        ids[n++] = P_CRTC_ID;
    } else if (p->obj_id == CRTC_A || p->obj_id == CRTC_B) {
        ids[n++] = P_ACTIVE;
        ids[n++] = P_MODE_ID;
        ids[n++] = P_GAMMA;
    } else {
        ids[n++] = P_TYPE;
        values[0] = 1; /* primary */
        ids[n++] = P_CRTC_ID;
        for (uint32_t i = P_FB_ID; i < P_COUNT; i++) {
            ids[n++] = i;
        }
    }
    if (p->props_ptr != 0 && p->count_props >= n) {
        memcpy((void *)(uintptr_t)p->props_ptr, ids, n * sizeof(ids[0]));
        memcpy((void *)(uintptr_t)p->prop_values_ptr, values,
            n * sizeof(values[0]));
    }
    p->count_props = n;
    return 0;
}

static int commit(struct fake *f, struct drm_mode_atomic *at) {
    if (!f->master) {
        errno = EACCES;
        return -1;
    }
    if (f->commit_errno != 0) {
        errno = f->commit_errno;
        return -1;
    }
    const uint32_t *objs = (const uint32_t *)(uintptr_t)at->objs_ptr;
    const uint32_t *counts = (const uint32_t *)(uintptr_t)at->count_props_ptr;
    const uint32_t *props = (const uint32_t *)(uintptr_t)at->props_ptr;
    const uint64_t *values = (const uint64_t *)(uintptr_t)at->prop_values_ptr;
    size_t k = 0;
    for (uint32_t i = 0; i < at->count_objs; i++) {
        for (uint32_t j = 0; j < counts[i]; j++, k++) {
            if (props[k] == P_FB_ID) {
                f->shown_fb[objs[i] - PLANE_A] = (uint32_t)values[k];
            } else if (props[k] == P_ACTIVE) {
                f->active[objs[i] - CRTC_A] = (uint32_t)values[k];
            }
        }
    }
    if ((at->flags & DRM_MODE_ATOMIC_ALLOW_MODESET) != 0) {
        f->modesets++;
    } else {
        CHECK((at->flags & DRM_MODE_PAGE_FLIP_EVENT) != 0);
        CHECK((at->flags & DRM_MODE_ATOMIC_NONBLOCK) != 0);
        f->flips++;
        f->user_data = at->user_data;
    }
    return 0;
}

static int fake_ioctl(void *ctx, int fd, unsigned long req, void *arg) {
    struct fake *f = ctx;
    (void)fd;
    switch (req) {
    case DRM_IOCTL_MODE_GETRESOURCES: {
        struct drm_mode_card_res *r = arg;
        static const uint32_t conns[] = {CONN_A, CONN_B};
        static const uint32_t crtcs[] = {CRTC_A, CRTC_B};
        give(r->connector_id_ptr, &r->count_connectors, conns, 2);
        give(r->crtc_id_ptr, &r->count_crtcs, crtcs, 2);
        return 0;
    }
    case DRM_IOCTL_MODE_GETCONNECTOR:
        return get_connector(f, arg);
    case DRM_IOCTL_MODE_GETENCODER:
        ((struct drm_mode_get_encoder *)arg)->possible_crtcs = 3;
        return 0;
    case DRM_IOCTL_MODE_GETPLANERESOURCES: {
        struct drm_mode_get_plane_res *r = arg;
        static const uint32_t planes[] = {PLANE_A, PLANE_B};
        give(r->plane_id_ptr, &r->count_planes, planes, 2);
        return 0;
    }
    case DRM_IOCTL_MODE_GETPLANE: {
        struct drm_mode_get_plane *p = arg;
        static const uint32_t format = 0x34325258u; /* XR24 */
        p->possible_crtcs = p->plane_id == PLANE_A ? 1 : 2;
        give(p->format_type_ptr, &p->count_format_types, &format, 1);
        return 0;
    }
    case DRM_IOCTL_MODE_OBJ_GETPROPERTIES:
        return get_properties(arg);
    case DRM_IOCTL_MODE_GETPROPERTY: {
        struct drm_mode_get_property *p = arg;
        if (p->prop_id == 0 || p->prop_id >= P_COUNT) {
            errno = ENOENT;
            return -1;
        }
        snprintf(p->name, sizeof(p->name), "%s", prop_names[p->prop_id]);
        return 0;
    }
    case DRM_IOCTL_MODE_ATOMIC:
        return commit(f, arg);
    case DRM_IOCTL_MODE_CREATEPROPBLOB:
        ((struct drm_mode_create_blob *)arg)->blob_id = ++f->next_id;
        f->live_blobs++;
        return 0;
    case DRM_IOCTL_MODE_DESTROYPROPBLOB:
        f->live_blobs--;
        return 0;
    case DRM_IOCTL_MODE_CREATE_DUMB: {
        struct drm_mode_create_dumb *d = arg;
        d->pitch = d->width * 4;
        d->size = (uint64_t)d->pitch * d->height;
        d->handle = ++f->next_id;
        f->live_buffers++;
        return 0;
    }
    case DRM_IOCTL_MODE_DESTROY_DUMB:
        f->live_buffers--;
        return 0;
    case DRM_IOCTL_MODE_ADDFB2:
        ((struct drm_mode_fb_cmd2 *)arg)->fb_id = ++f->next_id;
        f->live_fbs++;
        return 0;
    case DRM_IOCTL_MODE_RMFB:
#ifdef DRM_IOCTL_MODE_CLOSEFB
    case DRM_IOCTL_MODE_CLOSEFB:
#endif
        f->live_fbs--;
        return 0;
    case DRM_IOCTL_AUTH_MAGIC:
        errno = f->master ? EINVAL : EACCES;
        return -1;
    case DRM_IOCTL_SET_MASTER:
        if (!f->can_master) {
            errno = EBUSY;
            return -1;
        }
        f->master = true;
        return 0;
    default:
        return 0; /* capabilities, version, map offset 0 */
    }
}

/* The file of names: through a link too, and saying when it is no use. */
static void check_order_file(void) {
    char dir[] = "/tmp/tam-balm-order-XXXXXX", file[64], link[64];
    CHECK(mkdtemp(dir) != NULL);
    snprintf(file, sizeof(file), "%s/displays", dir);
    snprintf(link, sizeof(link), "%s/link", dir);
    struct tb_order order = {.count = 3};
    CHECK(tb_order_load(&order, file) == 0 && order.count == 0);
    CHECK(tb_order_load(&order, NULL) == 0 && order.count == 0);
    FILE *f = fopen(file, "w");
    CHECK(f != NULL && fputs("HDMI-A-1\nDP-1\n", f) >= 0 && fclose(f) == 0);
    CHECK(tb_order_load(&order, file) == 0 && order.count == 2);
    CHECK(symlink(file, link) == 0);
    CHECK(tb_order_load(&order, link) == 0 && order.count == 2 &&
        strcmp(order.names[0], "HDMI-A-1") == 0);
    CHECK(unlink(file) == 0 && mkdir(file, 0700) == 0);
    CHECK(tb_order_load(&order, file) == -1 && order.count == 0);
    CHECK(rmdir(file) == 0 && unlink(link) == 0 && rmdir(dir) == 0);
}

/* As at the start: 0 when there is a display to use. */
static int open_displays(struct tb_card *c, const char *only,
    const struct tb_order *order) {
    char err[256];
    bool changed;
    return tb_card_sync(c, only, order, &changed, err, sizeof(err)) == 0 &&
        c->count > 0 ? 0 : -1;
}

int main(void) {
    char err[256] = "";
    struct tb_order order = {0};
    /* A plain file stands in for the card, so mappings are real. */
    FILE *file = tmpfile();
    CHECK(file != NULL && ftruncate(fileno(file), 64 * 1024) == 0);
    struct fake f = {.master = true, .can_master = true, .b_connected = true};
    struct tb_card c;
    CHECK(tb_card_init(&c, fileno(file), fake_ioctl, &f, err,
        sizeof(err)) == 0);

    CHECK(open_displays(&c, "DP-9", &order) < 0 && f.live_buffers == 0);
    /* One display by name, in its preferred mode. */
    CHECK(open_displays(&c, "DP-2", &order) == 0 && c.count == 1);
    struct tb_output *o = &c.outputs[0];
    CHECK(strcmp(o->name, "DP-2") == 0 && o->mode.hdisplay == 48);
    CHECK(tb_output_dpi(o) == 96); /* 160 x 90 mm is not a real size */
    CHECK(f.live_buffers == 2 && f.live_fbs == 2 && f.live_blobs == 1);

    /* Drawn first, lit after, so the first picture is not black. */
    CHECK(tb_card_draw_index(&c, o) == 0);
    CHECK(tb_card_present(&c, o) == 0 && f.flips == 0);
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_OK);
    /* On the controller it already had, so the display need not retrain. */
    CHECK(f.modesets == 1 && o->lit && o->crtc_id == CRTC_B);
    CHECK(f.shown_fb[1] == o->buf[0].fb.fb_id && f.active[1] == 1);
    CHECK(f.shown_fb[0] == 0 && f.active[0] == 0); /* the other is off */

    /* One frame at a time, alternating buffers. */
    CHECK(tb_card_draw_index(&c, o) == 1);
    CHECK(tb_card_present(&c, o) == 0 && f.flips == 1);
    CHECK(f.shown_fb[1] == o->buf[1].fb.fb_id);
    CHECK(tb_card_draw_index(&c, o) == -1);
    CHECK(tb_card_present(&c, o) < 0 && errno == EBUSY && f.flips == 1);
    CHECK(tb_card_on_flip(&c, f.user_data + 1) == NULL);
    CHECK(tb_card_on_flip(&c, f.user_data) == o);
    CHECK(tb_card_on_flip(&c, f.user_data) == NULL);
    CHECK(tb_card_draw_index(&c, o) == 0);

    /* Leaving with a frame on its way: nothing is sent while away, the late
     * event is ignored, and the newest picture is what comes back. */
    CHECK(tb_card_present(&c, o) == 0);
    uint64_t late = f.user_data;
    tb_card_pause(&c);
    f.master = false;
    int flips = f.flips, modesets = f.modesets;
    CHECK(tb_card_draw_index(&c, o) == -1);
    CHECK(tb_card_present(&c, o) == 0);
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_WAIT);
    CHECK(tb_card_on_flip(&c, late) == NULL);
    CHECK(f.flips == flips && f.modesets == modesets);

    /* Back, but the other program still has the card; then it is ours. */
    tb_card_resume(&c);
    f.can_master = false;
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_WAIT);
    CHECK(!o->lit && f.modesets == modesets);
    f.can_master = true;
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_OK);
    CHECK(f.modesets == modesets + 1);
    CHECK(f.shown_fb[1] == o->buf[0].fb.fb_id);
    CHECK(tb_card_draw_index(&c, o) == 1);

    /* A modeset the kernel refuses is reported, not retried for ever. */
    f.commit_errno = EINVAL;
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_FAILED);
    CHECK(err[0] != '\0');
    f.commit_errno = 0;

    tb_card_free(&c);
    CHECK(f.live_buffers == 0 && f.live_fbs == 0 && f.live_blobs == 0);

    /* The one that is plugged in, at its true size. */
    f.b_connected = false;
    CHECK(tb_card_init(&c, fileno(file), fake_ioctl, &f, err,
        sizeof(err)) == 0);
    CHECK(open_displays(&c, NULL, &order) == 0 && c.count == 1);
    CHECK(strcmp(c.outputs[0].name, "DP-1") == 0);
    struct tb_output laptop = {.mm_width = 344, .mm_height = 194,
        .mode = {.hdisplay = 1920, .vdisplay = 1080}};
    CHECK(tb_output_dpi(&laptop) == 142);
    tb_card_free(&c);
    /* Every display, left to right: listed names first, then the rest. */
    f.b_connected = true;
    static const char list[] = "# mine\n\n  DP-2 \nDP-9\nDP-1\n";
    tb_order_parse(&order, list, sizeof(list) - 1);
    CHECK(order.count == 3 && strcmp(order.names[0], "DP-2") == 0);
    check_order_file();
    CHECK(tb_card_init(&c, fileno(file), fake_ioctl, &f, err,
        sizeof(err)) == 0);
    CHECK(open_displays(&c, NULL, &order) == 0);
    CHECK(c.count == 2 && strcmp(c.outputs[0].name, "DP-2") == 0 &&
        strcmp(c.outputs[1].name, "DP-1") == 0);
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_OK);
    CHECK(c.outputs[0].lit && c.outputs[1].lit);
    CHECK(f.shown_fb[1] == c.outputs[0].buf[0].fb.fb_id &&
        f.shown_fb[0] == c.outputs[1].buf[0].fb.fb_id);
    /* Each flips on its own, and each event names its display. */
    CHECK(tb_card_present(&c, &c.outputs[0]) == 0);
    uint64_t first = f.user_data;
    CHECK(tb_card_present(&c, &c.outputs[1]) == 0);
    CHECK(tb_card_on_flip(&c, f.user_data) == &c.outputs[1]);
    CHECK(tb_card_draw_index(&c, &c.outputs[0]) == -1);
    CHECK(tb_card_on_flip(&c, first) == &c.outputs[0]);

    /* One blanks: it is off and takes no frames, the other goes on. */
    uint32_t crtc = c.outputs[0].crtc_id;
    c.outputs[0].blank = true;
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_OK);
    CHECK(!c.outputs[0].lit && c.outputs[1].lit);
    CHECK(f.shown_fb[1] == 0 && f.active[1] == 0 && f.active[0] == 1);
    int before = f.flips;
    CHECK(tb_card_present(&c, &c.outputs[0]) == 0 && f.flips == before);
    c.outputs[1].blank = true;
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_OK);
    CHECK(f.active[0] == 0 && f.active[1] == 0);
    /* And back, where it was. */
    c.outputs[0].blank = c.outputs[1].blank = false;
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_OK);
    CHECK(c.outputs[0].lit && c.outputs[1].lit &&
        c.outputs[0].crtc_id == crtc && f.active[1] == 1);
    tb_card_free(&c);
    CHECK(f.live_buffers == 0 && f.live_fbs == 0 && f.live_blobs == 0);

    order.count = 0;
    CHECK(tb_card_init(&c, fileno(file), fake_ioctl, &f, err,
        sizeof(err)) == 0);
    CHECK(open_displays(&c, NULL, &order) == 0);
    CHECK(c.count == 2 && strcmp(c.outputs[0].name, "DP-1") == 0);
    tb_card_free(&c);
    /* Plugging and unplugging while running: DP-1 is left of DP-2. */
    f.b_connected = true;
    bool changed = true;
    CHECK(tb_card_init(&c, fileno(file), fake_ioctl, &f, err,
        sizeof(err)) == 0);
    CHECK(open_displays(&c, NULL, &order) == 0);
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_OK);
    uint32_t a_fb = c.outputs[0].buf[0].fb.fb_id;
    uint32_t a_gen = c.outputs[0].generation;
    CHECK(tb_card_sync(&c, NULL, &order, &changed, err, sizeof(err)) == 0);
    CHECK(!changed && c.count == 2);

    f.b_connected = false;
    CHECK(tb_card_sync(&c, NULL, &order, &changed, err, sizeof(err)) == 0);
    CHECK(changed && c.count == 1 && f.live_buffers == 2);
    CHECK(c.outputs[0].lit && c.outputs[0].buf[0].fb.fb_id == a_fb &&
        c.outputs[0].generation == a_gen);
    f.b_connected = true;
    CHECK(tb_card_sync(&c, NULL, &order, &changed, err, sizeof(err)) == 0);
    CHECK(changed && c.count == 2 && !c.outputs[1].lit);
    CHECK(tb_card_light(&c, err, sizeof(err)) == TB_LIGHT_OK);
    CHECK(c.outputs[0].lit && c.outputs[1].lit);

    /* The left one goes and comes back to its place. */
    f.a_gone = true;
    CHECK(tb_card_sync(&c, NULL, &order, &changed, err, sizeof(err)) == 0);
    CHECK(changed && c.count == 1 && strcmp(c.outputs[0].name, "DP-2") == 0);
    f.a_gone = false;
    CHECK(tb_card_sync(&c, NULL, &order, &changed, err, sizeof(err)) == 0);
    CHECK(changed && c.count == 2 && strcmp(c.outputs[0].name, "DP-1") == 0 &&
        strcmp(c.outputs[1].name, "DP-2") == 0);

    /* Another resolution on the same connector: new buffers. */
    a_gen = c.outputs[0].generation;
    f.a_width = 40;
    CHECK(tb_card_sync(&c, NULL, &order, &changed, err, sizeof(err)) == 0);
    CHECK(changed && c.outputs[0].mode.hdisplay == 40 &&
        c.outputs[0].generation != a_gen && f.live_buffers == 4);
    f.a_width = 0;

    /* None at all, then one again. */
    f.a_gone = true;
    f.b_connected = false;
    CHECK(tb_card_sync(&c, NULL, &order, &changed, err, sizeof(err)) == 0);
    CHECK(changed && c.count == 0 && f.live_buffers == 0);
    f.b_connected = true;
    CHECK(tb_card_sync(&c, "DP-1", &order, &changed, err, sizeof(err)) == 0);
    CHECK(!changed && c.count == 0); /* only DP-1 is watched */
    CHECK(tb_card_sync(&c, NULL, &order, &changed, err, sizeof(err)) == 0);
    CHECK(changed && c.count == 1);
    tb_card_drop(&c, c.outputs[0].connector_id);
    CHECK(c.count == 0);
    tb_card_free(&c);
    CHECK(f.live_buffers == 0 && f.live_fbs == 0 && f.live_blobs == 0);
    fclose(file);
    CHECK_DONE("test_card");
}
