/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/card.h"

#include <drm/drm.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>

#define MODE_PREFERRED (1u << 3) /* DRM_MODE_TYPE_PREFERRED */

static int real_ioctl(void *ctx, int fd, unsigned long req, void *arg) {
    (void)ctx;
    return ioctl(fd, req, arg);
}

int tb_card_init(struct tb_card *c, int fd, tam_kms_ioctl_fn ioctl_fn,
    void *ioctl_ctx, char *err, size_t errlen) {
    memset(c, 0, sizeof(*c));
    c->fd = fd;
    c->ioctl_fn = ioctl_fn != NULL ? ioctl_fn : real_ioctl;
    c->ioctl_ctx = ioctl_ctx;
    c->req = calloc(1, sizeof(*c->req));
    if (c->req == NULL) {
        snprintf(err, errlen, "out of memory");
        return -1;
    }
    c->active = true;
    return 0;
}

static void free_output(struct tb_card *c, struct tb_output *o) {
    struct tam_kms_error ignored;
    for (int i = 0; i < 2; i++) {
        (void)tam_kms_dumb_destroy_with(c->fd, &o->buf[i], &ignored,
            c->ioctl_fn, c->ioctl_ctx);
    }
    (void)tam_kms_blob_destroy_with(c->fd, &o->mode_blob, &ignored,
        c->ioctl_fn, c->ioctl_ctx);
    memset(o, 0, sizeof(*o));
}

void tb_card_free(struct tb_card *c) {
    for (size_t i = 0; i < c->count; i++) {
        free_output(c, &c->outputs[i]);
    }
    c->count = 0;
    tam_kms_snapshot_free(c->snap);
    c->snap = NULL;
    free(c->req);
    c->req = NULL;
}

/* Another program may have changed the routing while we were away, so every
 * modeset starts from what the kernel says now. */
static int refresh(struct tb_card *c, char *err, size_t errlen) {
    struct tam_kms_snapshot *snap = NULL;
    struct tam_kms_error kerr;
    if (tam_kms_snapshot_read_with(c->fd, &snap, &kerr, c->ioctl_fn,
            c->ioctl_ctx) != TAM_KMS_OK) {
        snprintf(err, errlen, "cannot read the displays: %s", kerr.message);
        return -1;
    }
    tam_kms_snapshot_free(c->snap);
    c->snap = snap;
    return 0;
}

static const struct tam_kms_mode *pick_mode(
    const struct tam_kms_connector *conn) {
    for (size_t i = 0; i < conn->mode_count; i++) {
        if ((conn->modes[i].type & MODE_PREFERRED) != 0) {
            return &conn->modes[i];
        }
    }
    return conn->mode_count > 0 ? &conn->modes[0] : NULL;
}

/* A connector we can show something on, and in which mode. */
static const struct tam_kms_mode *usable(
    const struct tam_kms_connector *conn) {
    return conn->connection == TAM_KMS_CONN_CONNECTED && !conn->non_desktop
        ? pick_mode(conn) : NULL;
}

static int add_output(struct tb_card *c,
    const struct tam_kms_connector *conn, const struct tam_kms_mode *mode,
    char *err, size_t errlen);

/* The connectors we can show something on, left to right: one pass for each
 * listed name, then one for everything else. */
static size_t wanted(const struct tb_card *c, const char *only,
    const struct tb_order *order,
    const struct tam_kms_connector *list[TB_CARD_MAX_OUTPUTS]) {
    bool taken[TAM_KMS_MAX_CONNECTORS] = {false};
    size_t n = 0;
    for (size_t pass = 0; pass <= order->count; pass++) {
        for (size_t i = 0; i < c->snap->connector_count &&
                 n < TB_CARD_MAX_OUTPUTS; i++) {
            const struct tam_kms_connector *conn = &c->snap->connectors[i];
            if (taken[i] || usable(conn) == NULL ||
                (only != NULL && strcmp(only, conn->name) != 0) ||
                (pass < order->count &&
                    strcmp(order->names[pass], conn->name) != 0)) {
                continue;
            }
            taken[i] = true;
            list[n++] = conn;
        }
    }
    return n;
}

int tb_card_open_output(struct tb_card *c, const char *name, char *err,
    size_t errlen) {
    if (c->count >= TB_CARD_MAX_OUTPUTS) {
        snprintf(err, errlen, "too many displays");
        return -1;
    }
    if (refresh(c, err, errlen) < 0) {
        return -1;
    }
    const struct tam_kms_connector *best = NULL;
    const struct tam_kms_mode *best_mode = NULL;
    size_t best_pixels = 0;
    for (size_t i = 0; i < c->snap->connector_count; i++) {
        const struct tam_kms_connector *conn = &c->snap->connectors[i];
        const struct tam_kms_mode *mode = usable(conn);
        if (mode == NULL ||
            (name != NULL && strcmp(name, conn->name) != 0)) {
            continue;
        }
        size_t pixels = (size_t)mode->hdisplay * mode->vdisplay;
        if (pixels > best_pixels) {
            best = conn;
            best_mode = mode;
            best_pixels = pixels;
        }
    }
    if (best == NULL) {
        snprintf(err, errlen, "%s%s", name != NULL ? "no connected display "
            "is called " : "no display is connected", name != NULL ? name : "");
        return -1;
    }

    return add_output(c, best, best_mode, err, errlen);
}

int tb_card_open_all(struct tb_card *c, const struct tb_order *order,
    char *err, size_t errlen) {
    if (refresh(c, err, errlen) < 0) {
        return -1;
    }
    const struct tam_kms_connector *list[TB_CARD_MAX_OUTPUTS];
    size_t n = wanted(c, NULL, order, list);
    snprintf(err, errlen, "no display is connected");
    for (size_t i = 0; i < n; i++) {
        if (add_output(c, list[i], usable(list[i]), err, errlen) < 0) {
            fprintf(stderr, "tam-balm: %s\n", err);
        }
    }
    return c->count > 0 ? 0 : -1;
}

/* The same picture timings, whatever the kernel calls them. */
static bool same_mode(const struct tam_kms_mode *a,
    const struct tam_kms_mode *b) {
    return memcmp(a, b, offsetof(struct tam_kms_mode, type)) == 0;
}

int tb_card_sync(struct tb_card *c, const char *only,
    const struct tb_order *order, bool *changed, char *err, size_t errlen) {
    *changed = false;
    if (refresh(c, err, errlen) < 0) {
        return -1;
    }
    const struct tam_kms_connector *list[TB_CARD_MAX_OUTPUTS];
    size_t n = wanted(c, only, order, list);
    struct tb_output old[TB_CARD_MAX_OUTPUTS];
    size_t old_count = c->count;
    memcpy(old, c->outputs, sizeof(old));

    /* Free what is gone first, so its memory can serve what is new. */
    int from[TB_CARD_MAX_OUTPUTS];
    bool kept[TB_CARD_MAX_OUTPUTS] = {false};
    for (size_t i = 0; i < n; i++) {
        from[i] = -1;
        for (size_t j = 0; j < old_count; j++) {
            if (old[j].connector_id == list[i]->id &&
                same_mode(&old[j].mode, usable(list[i]))) {
                from[i] = (int)j;
                kept[j] = true;
            }
        }
    }
    for (size_t j = 0; j < old_count; j++) {
        if (!kept[j]) {
            free_output(c, &old[j]);
            *changed = true;
        }
    }
    c->count = 0;
    for (size_t i = 0; i < n; i++) {
        if (from[i] >= 0) {
            *changed |= (size_t)from[i] != c->count;
            c->outputs[c->count++] = old[from[i]];
        } else if (add_output(c, list[i], usable(list[i]), err, errlen) == 0) {
            *changed = true;
        } else {
            fprintf(stderr, "tam-balm: %s\n", err);
        }
    }
    return 0;
}

void tb_card_drop(struct tb_card *c, uint32_t connector_id) {
    for (size_t i = 0; i < c->count; i++) {
        if (c->outputs[i].connector_id != connector_id) {
            continue;
        }
        free_output(c, &c->outputs[i]);
        memmove(&c->outputs[i], &c->outputs[i + 1],
            (c->count - i - 1) * sizeof(c->outputs[0]));
        c->count--;
        return;
    }
}

static int add_output(struct tb_card *c,
    const struct tam_kms_connector *best,
    const struct tam_kms_mode *best_mode, char *err, size_t errlen) {
    struct tb_output *o = &c->outputs[c->count];
    memset(o, 0, sizeof(*o));
    o->connector_id = best->id;
    o->generation = ++c->generation;
    /* So an event meant for earlier buffers matches nothing here. */
    o->flip_serial = o->generation << 16;
    snprintf(o->name, sizeof(o->name), "%s", best->name);
    o->mm_width = best->mm_width;
    o->mm_height = best->mm_height;
    o->mode = *best_mode;
    struct tam_kms_error kerr;
    bool ok = tam_kms_blob_create_mode_with(c->fd, &o->mode, &o->mode_blob,
        &kerr, c->ioctl_fn, c->ioctl_ctx) == TAM_KMS_OK;
    for (int i = 0; i < 2 && ok; i++) {
        ok = tam_kms_dumb_create_with(c->fd, o->mode.hdisplay,
            o->mode.vdisplay, &o->buf[i], &kerr, c->ioctl_fn,
            c->ioctl_ctx) == TAM_KMS_OK;
    }
    if (!ok) {
        snprintf(err, errlen, "cannot set up display %s: %s (%s)", o->name,
            kerr.message, strerror(kerr.system_errno));
        free_output(c, o);
        return -1;
    }
    c->count++;
    return 0;
}

int tb_card_draw_index(const struct tb_card *c, const struct tb_output *o) {
    if (!c->active || o->flip_pending) {
        return -1;
    }
    return o->lit ? o->front ^ 1 : o->front;
}

static struct tam_kms_output_config config_for(const struct tb_output *o,
    int buffer) {
    return (struct tam_kms_output_config){
        .connector_id = o->connector_id,
        .crtc_id = o->crtc_id,
        .primary_plane_id = o->plane_id,
        .mode_blob_id = o->mode_blob.id,
        .fb_id = o->buf[buffer].fb.fb_id,
        .src_w = o->mode.hdisplay,
        .src_h = o->mode.vdisplay,
        .crtc_w = o->mode.hdisplay,
        .crtc_h = o->mode.vdisplay,
    };
}

int tb_card_present(struct tb_card *c, struct tb_output *o) {
    if (!c->active || !o->lit) {
        return 0;
    }
    if (o->flip_pending) {
        errno = EBUSY;
        return -1;
    }
    struct tam_kms_output_config cfg = config_for(o, o->front ^ 1);
    struct tam_kms_error kerr;
    uint32_t serial = o->flip_serial + 1;
    uint64_t user_data = ((uint64_t)o->connector_id << 32) | serial;
    if (tam_kms_build_pageflip(c->snap, &cfg, c->req, &kerr) != TAM_KMS_OK ||
        tam_kms_apply_with(c->fd, c->req, TAM_KMS_APPLY_NONBLOCK |
            TAM_KMS_APPLY_PAGE_FLIP_EVENT, user_data, &kerr, c->ioctl_fn,
            c->ioctl_ctx) != TAM_KMS_OK) {
        errno = kerr.system_errno != 0 ? kerr.system_errno : EINVAL;
        return -1;
    }
    o->flip_serial = serial;
    o->flip_pending = true;
    return 0;
}

/* The buffer on its way to the screen becomes the one to show, and the
 * event that would have said so is no longer waited for. */
static void settle_flip(struct tb_output *o) {
    if (o->flip_pending) {
        o->front ^= 1;
        o->flip_pending = false;
        o->flip_serial++;
    }
}

struct tb_output *tb_card_on_flip(struct tb_card *c, uint64_t user_data) {
    uint32_t connector_id = (uint32_t)(user_data >> 32);
    uint32_t serial = (uint32_t)user_data;
    for (size_t i = 0; i < c->count; i++) {
        struct tb_output *o = &c->outputs[i];
        if (o->connector_id == connector_id && o->flip_pending &&
            o->flip_serial == serial) {
            o->front ^= 1;
            o->flip_pending = false;
            return o;
        }
    }
    return NULL;
}

/* Only the card's master may set modes. Magic 0 is never valid, so the
 * master gets EINVAL and everyone else EACCES. */
static bool is_master(struct tb_card *c) {
    struct drm_auth auth = {0};
    return c->ioctl_fn(c->ioctl_ctx, c->fd, DRM_IOCTL_AUTH_MAGIC, &auth) == 0 ||
        errno != EACCES;
}

static bool become_master(struct tb_card *c) {
    /* This cannot take the card from another program: it fails instead. */
    return is_master(c) || (c->ioctl_fn(c->ioctl_ctx, c->fd,
        DRM_IOCTL_SET_MASTER, NULL) == 0 && is_master(c));
}

static int modeset(struct tb_card *c, unsigned solve_flags,
    struct tam_kms_error *kerr) {
    struct tam_kms_desired_output want[TB_CARD_MAX_OUTPUTS];
    struct tam_kms_output_config cfg[TB_CARD_MAX_OUTPUTS];
    for (size_t i = 0; i < c->count; i++) {
        want[i].connector_id = c->outputs[i].connector_id;
        want[i].prev_crtc_id = c->outputs[i].crtc_id;
    }
    struct tam_kms_routing routing;
    /* With more displays than the card can drive, light those it can. */
    enum tam_kms_result solved = tam_kms_solve_routing(c->snap, want,
        c->count, solve_flags, &routing, kerr);
    if (solved != TAM_KMS_OK &&
        (solved != TAM_KMS_NO_CRTC || routing.count == 0)) {
        return -1;
    }
    size_t n = 0;
    bool routed[TB_CARD_MAX_OUTPUTS] = {false};
    for (size_t i = 0; i < c->count; i++) {
        struct tb_output *o = &c->outputs[i];
        for (size_t r = 0; r < routing.count; r++) {
            routed[i] |= routing.routes[r].connector_id == o->connector_id;
        }
        /* A blank one keeps its place in the routing, but is off. */
        if (!routed[i] || o->blank) {
            continue;
        }
        cfg[n] = config_for(o, o->front);
        for (size_t r = 0; r < routing.count; r++) {
            const struct tam_kms_route *route = &routing.routes[r];
            if (route->connector_id != o->connector_id) {
                continue;
            }
            cfg[n].crtc_id = route->crtc_id;
            cfg[n].primary_plane_id = route->primary_plane_id;
            /* Undo a night light left by the program before us. */
            for (size_t k = 0; k < c->snap->crtc_count; k++) {
                const struct tam_kms_crtc *crtc = &c->snap->crtcs[k];
                if (crtc->id == route->crtc_id && crtc->props.gamma_lut != 0) {
                    cfg[n].has_gamma_lut = true;
                }
            }
        }
        n++;
    }
    if (tam_kms_build_modeset(c->snap, cfg, n, c->req, kerr) !=
            TAM_KMS_OK ||
        tam_kms_apply_with(c->fd, c->req, 0, 0, kerr, c->ioctl_fn,
            c->ioctl_ctx) != TAM_KMS_OK) {
        return -1;
    }
    n = 0;
    for (size_t i = 0; i < c->count; i++) {
        struct tb_output *o = &c->outputs[i];
        o->lit = routed[i] && !o->blank;
        if (o->lit) {
            o->crtc_id = cfg[n].crtc_id;
            o->plane_id = cfg[n].primary_plane_id;
            n++;
        }
    }
    return 0;
}

enum tb_light tb_card_light(struct tb_card *c, char *err, size_t errlen) {
    if (!c->active || !become_master(c)) {
        snprintf(err, errlen, "another program still has the displays");
        return TB_LIGHT_WAIT;
    }
    if (refresh(c, err, errlen) < 0) {
        return TB_LIGHT_FAILED;
    }
    for (size_t i = 0; i < c->count; i++) {
        settle_flip(&c->outputs[i]);
    }
    struct tam_kms_error kerr = {0};
    if (modeset(c, 0, &kerr) == 0 ||
        modeset(c, TAM_KMS_SOLVE_IGNORE_HISTORY, &kerr) == 0) {
        return TB_LIGHT_OK;
    }
    snprintf(err, errlen, "cannot light the display: %s (%s)", kerr.message,
        strerror(kerr.system_errno));
    return kerr.system_errno == EACCES ? TB_LIGHT_WAIT : TB_LIGHT_FAILED;
}

void tb_card_pause(struct tb_card *c) {
    c->active = false;
    for (size_t i = 0; i < c->count; i++) {
        settle_flip(&c->outputs[i]);
        c->outputs[i].lit = false;
    }
}

void tb_card_resume(struct tb_card *c) {
    c->active = true;
}

int tb_output_dpi(const struct tb_output *o) {
    /* Projectors and some televisions report 160 x 90 mm or nothing. */
    if (o->mm_width < 170 || o->mm_height < 90) {
        return 96;
    }
    long dpi = ((long)o->mode.hdisplay * 254 + (long)o->mm_width * 5) /
        ((long)o->mm_width * 10);
    if (dpi < 96) {
        return 96;
    }
    return dpi > 240 ? 240 : (int)dpi;
}
