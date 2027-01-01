/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/go.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <tam.h>

#define FILE_MAX 16384

static void free_entry(struct tb_go_entry *e) {
    for (size_t i = 0; i < TB_GO_ARGV_MAX + 1; i++) {
        free(e->argv[i]);
        e->argv[i] = NULL;
    }
}

void tb_go_init(struct tb_go_menu *m) {
    memset(m, 0, sizeof(*m));
}

void tb_go_free(struct tb_go_menu *m) {
    for (size_t i = 0; i < m->count && i < TB_GO_MAX; i++) {
        free_entry(&m->entries[i]);
    }
    memset(m, 0, sizeof(*m));
}

static bool is_executable_file(const char *path) {
    struct stat st;
    return access(path, X_OK) == 0 && stat(path, &st) == 0 &&
        S_ISREG(st.st_mode);
}

static bool command_available(const char *name, const char *path_env) {
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    if (strchr(name, '/') != NULL) {
        return is_executable_file(name);
    }
    const char *p = path_env != NULL ? path_env : getenv("PATH");
    while (p != NULL && *p != '\0') {
        size_t len = strcspn(p, ":");
        char full[4096];
        int n = snprintf(full, sizeof(full), "%.*s/%s", (int)len, p, name);
        if (len > 0 && p[0] == '/' && n > 0 && (size_t)n < sizeof(full) &&
            is_executable_file(full)) {
            return true;
        }
        p += len;
        p += *p == ':';
    }
    return false;
}

static bool push_entry(struct tb_go_menu *m, enum tb_go_kind kind,
    const char *label, const char *const *argv, size_t argc) {
    if (m->count >= TB_GO_MAX || label == NULL || label[0] == '\0') {
        return false;
    }
    struct tb_go_entry *e = &m->entries[m->count];
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    snprintf(e->label, sizeof(e->label), "%s", label);
    if (kind == TB_GO_COMMAND || kind == TB_GO_RUN) {
        if (argc == 0 || argc > TB_GO_ARGV_MAX) {
            return false;
        }
        for (size_t i = 0; i < argc; i++) {
            e->argv[i] = strdup(argv[i]);
            if (e->argv[i] == NULL) {
                free_entry(e);
                return false;
            }
        }
        e->argv[argc] = NULL;
    }
    m->count++;
    return true;
}

/* Split a command string into argv words, supporting single and double quotes.
 * Returns the word count, or -1 on unterminated quote or too many words. */
static int split_command(const char *cmd, char *out[TB_GO_ARGV_MAX + 1]) {
    int argc = 0;
    const char *p = cmd;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        if (argc >= TB_GO_ARGV_MAX) {
            goto fail;
        }
        char buf[1024];
        size_t len = 0;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            if (*p == '\'' || *p == '"') {
                char q = *p++;
                while (*p != '\0' && *p != q) {
                    if (q == '"' && *p == '\\' && p[1] != '\0') {
                        p++;
                    }
                    if (len + 1 < sizeof(buf)) {
                        buf[len++] = *p;
                    }
                    p++;
                }
                if (*p != q) {
                    goto fail;
                }
                p++;
            } else {
                if (*p == '\\' && p[1] != '\0') {
                    p++;
                }
                if (len + 1 < sizeof(buf)) {
                    buf[len++] = *p;
                }
                p++;
            }
        }
        buf[len] = '\0';
        out[argc] = strdup(buf);
        if (out[argc] == NULL) {
            goto fail;
        }
        argc++;
    }
    out[argc] = NULL;
    return argc;

fail:
    for (int i = 0; i < argc; i++) {
        free(out[i]);
        out[i] = NULL;
    }
    return -1;
}

struct default_item {
    enum tb_go_kind kind;
    const char *label;
    const char *check;
    const char *argv[4];
    const char *when;
};

static const struct default_item defaults[] = {
    { TB_GO_DESKTOP, "Desktop",     "tam-desktop", { "tam-desktop", NULL } },
    { TB_GO_COMMAND, "Files",       "tam-file",    { "tam-file", "--tui", NULL } },
    { TB_GO_COMMAND, "Viewer",      "tam-view",    { "tam-view", "--tui", NULL } },
    { TB_GO_COMMAND, "Editor",      "tam-edit",    { "tam-edit", "--tui", NULL } },
    { TB_GO_COMMAND, "Hex viewer",  "tam-dump",    { "tam-dump", "--tui", NULL } },
    { TB_GO_COMMAND, "Spreadsheet", "tam-grid",    { "tam-grid", NULL } },
    { TB_GO_COMMAND, "Calculator",  "tam-math",    { "tam-math", "--tui", NULL } },
    { TB_GO_COMMAND, "Guide",       "tam",         { "tam", "show", NULL } },
    { TB_GO_COMMAND, "Power",       "tam-meter",   { "tam-meter", "top", NULL } },
};

/* As in the desktop's System menu. */
static const struct default_item system_items[] = {
    { TB_GO_LOCK, "Lock", "tam-hide", { NULL }, NULL },
    { TB_GO_RUN, "Suspend", "tam-system-suspend",
        { "tam-system-suspend", "suspend-then-hibernate", NULL },
        "! tam-toggle-enabled suspend-off" },
    { TB_GO_RUN, "Hibernate", "tam-system-suspend",
        { "tam-system-suspend", "hibernate", NULL },
        "tam-hibernation-available" },
    { TB_GO_RESTART, "Restart", "tam-system-reboot", { NULL }, NULL },
    { TB_GO_SHUT_DOWN, "Shut Down", "tam-system-shutdown", { NULL }, NULL },
};

static void add_items(struct tb_go_menu *m, const char *path_env,
    const struct default_item *items, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const struct default_item *it = &items[i];
        if (!command_available(it->check, path_env)) {
            continue;
        }
        size_t argc = 0;
        while (it->argv[argc] != NULL) {
            argc++;
        }
        if (push_entry(m, it->kind, it->label, it->argv, argc)) {
            m->entries[m->count - 1].when = it->when;
        }
    }
}

static void add_defaults(struct tb_go_menu *m, const char *path_env) {
    add_items(m, path_env, defaults, sizeof(defaults) / sizeof(defaults[0]));
}

static void add_system(struct tb_go_menu *m, const char *path_env) {
    add_items(m, path_env, system_items,
        sizeof(system_items) / sizeof(system_items[0]));
}

void tb_go_settle(struct tb_go_menu *m) {
    size_t kept = 0;
    for (size_t i = 0; i < m->count; i++) {
        struct tb_go_entry *e = &m->entries[i];
        char command[256];
        if (e->when != NULL) {
            snprintf(command, sizeof(command), "{ %s; } >/dev/null 2>&1",
                e->when);
            bool can = system(command) == 0;
            e->when = NULL;
            if (!can) {
                free_entry(e);
                continue;
            }
        }
        if (kept != i) {
            m->entries[kept] = *e;
        }
        kept++;
    }
    m->count = kept;
}

struct custom_item {
    char section[TB_GO_LABEL_MAX];
    char label[TB_GO_LABEL_MAX];
    char command[512];
    char check[128];
    bool has_check;
};

struct ini_state {
    bool use_defaults;
    bool bad;
    struct custom_item items[TB_GO_MAX];
    size_t count;
};

static struct custom_item *find_or_add(struct ini_state *st,
    const char *section) {
    for (size_t i = 0; i < st->count; i++) {
        if (strcmp(st->items[i].section, section) == 0) {
            return &st->items[i];
        }
    }
    if (st->count >= TB_GO_MAX) {
        st->bad = true;
        return NULL;
    }
    struct custom_item *it = &st->items[st->count++];
    memset(it, 0, sizeof(*it));
    snprintf(it->section, sizeof(it->section), "%s", section);
    return it;
}

static int on_pair(void *user, const char *section, const char *name,
    const char *value) {
    struct ini_state *st = user;
    if (strcmp(section, "go") == 0) {
        if (strcmp(name, "defaults") == 0) {
            if (strcmp(value, "true") == 0 || strcmp(value, "1") == 0 ||
                strcmp(value, "yes") == 0) {
                st->use_defaults = true;
            } else if (strcmp(value, "false") == 0 || strcmp(value, "0") == 0 ||
                strcmp(value, "no") == 0) {
                st->use_defaults = false;
            } else {
                st->bad = true;
            }
        } else {
            st->bad = true;
        }
        return 0;
    }
    if (section[0] == '\0') {
        st->bad = true;
        return 0;
    }
    struct custom_item *it = find_or_add(st, section);
    if (it == NULL) {
        return 0;
    }
    if (strcmp(name, "label") == 0) {
        snprintf(it->label, sizeof(it->label), "%s", value);
    } else if (strcmp(name, "command") == 0) {
        snprintf(it->command, sizeof(it->command), "%s", value);
    } else if (strcmp(name, "check") == 0) {
        snprintf(it->check, sizeof(it->check), "%s", value);
        it->has_check = true;
    } else {
        st->bad = true;
    }
    return 0;
}

static bool has_quit(const struct tb_go_menu *m) {
    for (size_t i = 0; i < m->count; i++) {
        if (m->entries[i].kind == TB_GO_QUIT) {
            return true;
        }
    }
    return false;
}

int tb_go_load(struct tb_go_menu *m, const char *config_path,
    const char *path_env) {
    tb_go_free(m);
    struct ini_state *st = calloc(1, sizeof(*st));
    if (st == NULL) {
        add_defaults(m, path_env);
        add_system(m, path_env);
        (void)push_entry(m, TB_GO_QUIT, "Quit to shell", NULL, 0);
        return -1;
    }
    st->use_defaults = true;

    int rc = 0;
    if (config_path != NULL) {
        size_t len = 0;
        char *text = tam_fs_read(config_path, FILE_MAX, &len);
        if (text == NULL) {
            if (errno != ENOENT) {
                rc = -1;
            }
        } else {
            if (strlen(text) != len ||
                tam_ini_parse_string(text, on_pair, st) != 0 || st->bad) {
                rc = -1;
            }
            free(text);
        }
    }

    if (st->use_defaults) {
        add_defaults(m, path_env);
    }

    for (size_t i = 0; i < st->count; i++) {
        const struct custom_item *it = &st->items[i];
        const char *label = it->label[0] != '\0' ? it->label : it->section;
        if (it->command[0] == '\0') {
            rc = -1;
            continue;
        }
        if (strcmp(it->command, "quit") == 0) {
            (void)push_entry(m, TB_GO_QUIT, label, NULL, 0);
            continue;
        }
        char *words[TB_GO_ARGV_MAX + 1] = {0};
        int argc = split_command(it->command, words);
        if (argc <= 0) {
            rc = -1;
            continue;
        }
        const char *check = it->has_check ? it->check : words[0];
        bool ok = (strcmp(check, "none") == 0) ||
            command_available(check, path_env);
        if (ok) {
            enum tb_go_kind kind = strcmp(words[0], "tam-desktop") == 0
                ? TB_GO_DESKTOP : TB_GO_COMMAND;
            const char *cwords[TB_GO_ARGV_MAX + 1];
            for (int w = 0; w < argc; w++) {
                cwords[w] = words[w];
            }
            cwords[argc] = NULL;
            (void)push_entry(m, kind, label, cwords, (size_t)argc);
        }
        for (int w = 0; w < argc; w++) {
            free(words[w]);
        }
    }

    if (st->use_defaults) {
        add_system(m, path_env);
    }
    if (!has_quit(m)) {
        if (m->count >= TB_GO_MAX) {
            free_entry(&m->entries[TB_GO_MAX - 1]);
            m->count = TB_GO_MAX - 1;
        }
        (void)push_entry(m, TB_GO_QUIT, "Quit to shell", NULL, 0);
    }

    free(st);
    return rc;
}

void tb_go_open(struct tb_go_menu *m, size_t display) {
    if (m->count == 0) {
        m->open = false;
        return;
    }
    m->open = true;
    m->display = display;
    m->selected = 0;
}

void tb_go_close(struct tb_go_menu *m) {
    m->open = false;
}

void tb_go_move(struct tb_go_menu *m, int delta) {
    if (!m->open || m->count == 0) {
        return;
    }
    if (delta < 0) {
        m->selected = m->selected == 0 ? m->count - 1 : m->selected - 1;
    } else if (delta > 0) {
        m->selected = (m->selected + 1) % m->count;
    }
}

void tb_go_select(struct tb_go_menu *m, size_t index) {
    if (m->open && index < m->count) {
        m->selected = index;
    }
}
