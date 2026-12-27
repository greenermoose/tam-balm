/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/macros.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONTEXT "editor" /* actions for wherever text is typed */

/* The message goes to the status line, which is drawn as a terminal's text,
 * and may quote the file. */
static void set_error(struct tb_macros *m, const char *text) {
    snprintf(m->error, sizeof(m->error), "%s", text);
    for (char *p = m->error; *p != '\0'; p++) {
        if ((unsigned char)*p < 0x20 || (unsigned char)*p >= 0x7f) {
            *p = '?';
        }
    }
}

int tb_macros_load(struct tb_macros *m) {
    tam_actions_t *next = NULL;
    struct tam_action_diag_list diags = {0};
    int rc = tam_actions_load_default(NULL, &next, &diags);
    m->error[0] = '\0';
    if (rc == 0) {
        tam_actions_free(m->set);
        m->set = next;
    } else {
        char text[640] = "cannot read the action files";
        for (size_t i = 0; i < diags.count; i++) {
            const struct tam_action_diag *d = &diags.items[i];
            if (d->level == TAM_ACTION_DIAG_ERROR) {
                const char *name = strrchr(d->file, '/');
                snprintf(text, sizeof(text), "%s:%u: %s",
                    name != NULL ? name + 1 : d->file, (unsigned)d->line,
                    d->message[0] != '\0' ? d->message :
                    tam_actions_diag_code_name(d->code));
                break;
            }
        }
        set_error(m, text);
    }
    tam_action_diag_list_free(&diags);
    return rc == 0 ? 0 : -1;
}

/* The user's own file, found as tam_actions_load_default finds it. */
static char *user_file(void) {
    const char *given = getenv("TAMLINUX_ACTIONS_FILE");
    if (given != NULL && given[0] != '\0') {
        return strdup(given);
    }
    char *base = tam_xdg_base(TAM_XDG_CONFIG);
    char *path = base != NULL ? tam_path_join(base, "tamlinux/actions") : NULL;
    free(base);
    return path;
}

static void on_change(int id, unsigned events, void *data) {
    struct tb_macros *m = data;
    (void)id;
    (void)events;
    (void)tb_macros_load(m);
    m->changed(m->ctx);
}

int tb_macros_watch(struct tb_macros *m, tam_loop_t *loop,
    void (*changed)(void *ctx), void *ctx) {
    char *path = user_file();
    m->changed = changed;
    m->ctx = ctx;
    m->watch = path != NULL ? tam_watch_new(loop, 1) : NULL;
    int rc = m->watch != NULL &&
        tam_watch_add_file(m->watch, path, on_change, m) > 0 ? 0 : -1;
    if (rc < 0) {
        tam_watch_free(m->watch);
        m->watch = NULL;
    }
    free(path);
    return rc;
}

void tb_macros_free(struct tb_macros *m) {
    tam_watch_free(m->watch);
    tam_actions_free(m->set);
    memset(m, 0, sizeof(*m));
}

const struct tam_action_entry *tb_macros_find(const struct tb_macros *m,
    const struct tam_vte_kbd *kbd, uint32_t code) {
    unsigned mods = tam_vte_kbd_mods(kbd);
    if (m->set == NULL || tam_vte_key_is_modifier(code) ||
        (mods & TAM_VTE_MOD_ALTGR) != 0) {
        return NULL;
    }
    /* As in tam-pane: by the key's place first, then by what it types on
     * its own in this layout. */
    struct tam_action_key key = {.keycode = code + 8}; /* XKB's number */
    key.mods = ((mods & TAM_VTE_MOD_META) != 0 ? TAM_ACTION_MOD_META : 0u) |
        ((mods & TAM_VTE_MOD_CTRL) != 0 ? TAM_ACTION_MOD_CTRL : 0u) |
        ((mods & TAM_VTE_MOD_ALT) != 0 ? TAM_ACTION_MOD_ALT : 0u) |
        ((mods & TAM_VTE_MOD_SHIFT) != 0 ? TAM_ACTION_MOD_SHIFT : 0u);
    const struct tam_action_entry *e =
        tam_actions_lookup_chord(m->set, CONTEXT, &key);
    struct tam_keymap map;
    struct tam_keymap_spec spec = {.layouts = kbd->layout->name};
    if (e == NULL && tam_keymap_compile(&map, &spec, NULL) == TAM_KEYMAP_OK) {
        key.keycode = 0;
        key.keysym = tam_keysym_to_lower(
            tam_keymap_key_sym_by_level(&map, code, 0, 0));
        if (key.keysym != TAM_KEYSYM_NO_SYMBOL) {
            e = tam_actions_lookup_chord(m->set, CONTEXT, &key);
        }
    }
    return e;
}
