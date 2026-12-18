#include "plugin/process.h"
#include "augma-build-config.h"
#include "core/config.h"
#include "core/log.h"
#include "core/i18n.h"
#include <dirent.h>
#include <errno.h>
#include <json-c/json.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_PLUGINS 32

typedef struct {
    AugmaSettingDesc desc;
    char executable[512];
    bool enabled;
    bool restart;
    bool stopping;
    bool failed;
    bool interactive;
    bool suspend_on_osd;
    char activation[64];
    unsigned capabilities;
    int cpu_quota_percent;
    int cpu_core;
    pid_t pid;
} ProcessPlugin;

struct AugmaProcessPlugins {
    AugmaLoop *loop;
    char state_dir[256];
    char locale[64];
    AugmaSettingsProvider provider;
    ProcessPlugin plugins[MAX_PLUGINS];
    size_t count;
    bool playing;
    bool osd_visible;
    uint16_t network_id, service_id;
    int reap_timer;
    AugmaPluginSessionHost *session;
    ProcessPlugin *session_plugin;
    AugmaPluginSessionCallbacks callbacks;
};

static void plugin_stop(ProcessPlugin *p) {
    p->restart = false;
    p->failed = false;
    if (p->pid > 0 && !p->stopping) { kill(p->pid, SIGTERM); p->stopping = true; }
}

static void plugin_start(AugmaProcessPlugins *m, ProcessPlugin *p) {
    if (!m->playing || !p->enabled || p->interactive || (p->suspend_on_osd && m->osd_visible)) return;
    if (p->pid > 0) { if (p->stopping) p->restart = true; return; }
    p->restart = false;
    char nid[8], sid[8];
    snprintf(nid, sizeof(nid), "%u", m->network_id);
    snprintf(sid, sizeof(sid), "%u", m->service_id);
    pid_t pid = fork();
    if (pid == 0) {
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, NULL);
        signal(SIGTERM, SIG_DFL);
        setenv("AUGMA_LOCALE", m->locale, 1);
        execl(p->executable, p->executable, "--network-id", nid, "--service-id", sid, (char *)NULL);
        _exit(127);
    }
    if (pid > 0) p->pid = pid;
    else AUGMA_ERR("plugins", "cannot launch %s: %s", p->desc.id, strerror(errno));
}

static void reap(void *ud) {
    AugmaProcessPlugins *m = ud;
    for (size_t i = 0; i < m->count; i++) {
        ProcessPlugin *p = &m->plugins[i];
        if (p->pid <= 0) continue;
        int status;
        if (waitpid(p->pid, &status, WNOHANG) == p->pid) {
            bool restart = p->restart;
            if (!p->stopping && (!WIFEXITED(status) || WEXITSTATUS(status) != 0)) {
                p->failed = true;
                AUGMA_ERR("plugins", "%s exited with status %d", p->desc.id, status);
            }
            p->pid = 0;
            p->stopping = false;
            if (restart) plugin_start(m, p);
        }
    }
}

static size_t count(void *self) { return ((AugmaProcessPlugins *)self)->count; }
static const AugmaSettingDesc *describe(void *self, size_t i) {
    AugmaProcessPlugins *m = self;
    return i < m->count ? &m->plugins[i].desc : NULL;
}
static bool get(void *self, const char *id, AugmaSettingValue *v) {
    AugmaProcessPlugins *m = self;
    for (size_t i = 0; i < m->count; i++) if (!strcmp(id, m->plugins[i].desc.id)) {
        memset(v, 0, sizeof(*v)); v->i = m->plugins[i].enabled; return true;
    }
    return false;
}
static bool status(void *self, AugmaSettingCategory cat, AugmaSettingStatus *out) {
    AugmaProcessPlugins *m = self;
    if (cat != AUGMA_CAT_PLUGIN) return false;
    for (size_t i = 0; i < m->count; i++) if (m->plugins[i].failed) {
        memset(out, 0, sizeof(*out));
        out->visible = true;
        out->style = AUGMA_BADGE_ERR;
        out->progress_pct = -1;
        snprintf(out->code, sizeof(out->code), "ERR_PLUGIN_EXIT");
        snprintf(out->text, sizeof(out->text), _("plugin.exit.stopped"), m->plugins[i].desc.label);
        return true;
    }
    return false;
}
static void set(void *self, const char *id, const AugmaSettingValue *v,
                AugmaSettingResultCb cb, void *ud) {
    AugmaProcessPlugins *m = self;
    for (size_t i = 0; i < m->count; i++) if (!strcmp(id, m->plugins[i].desc.id)) {
        ProcessPlugin *p = &m->plugins[i];
        struct json_object *state = augma_state_load_section(m->state_dir, "plugins");
        if (!state) state = json_object_new_object();
        json_object_object_add(state, id, json_object_new_boolean(v->i != 0));
        bool ok = augma_state_save_section(m->state_dir, "plugins", state);
        json_object_put(state);
        if (ok) {
            p->enabled = v->i != 0;
            if (!p->enabled && p == m->session_plugin) augma_process_plugins_close(m);
            if (p->enabled) plugin_start(m, p); else plugin_stop(p);
        }
        if (cb) cb(ud, id, ok, NULL, ok ? _("plugin.settings.saved") : _("plugin.settings.save_failed"));
        return;
    }
}

AugmaProcessPlugins *augma_process_plugins_new(AugmaLoop *loop, const char *state_dir, const char *locale,
                                               const AugmaPluginSessionCallbacks *callbacks) {
    AugmaProcessPlugins *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->loop = loop;
    snprintf(m->locale, sizeof(m->locale), "%s", locale);
    if (callbacks) m->callbacks = *callbacks;
    snprintf(m->state_dir, sizeof(m->state_dir), "%s", state_dir);
    m->provider = (AugmaSettingsProvider){ .name = "external-plugins", .self = m,
        .count = count, .describe = describe, .get = get, .set = set, .status = status };
    const char *data = getenv("AUGMA_DATADIR");
    if (!data) data = AUGMA_DATADIR;
    char dirpath[512];
    snprintf(dirpath, sizeof(dirpath), "%s/plugins", data);
    DIR *dir = opendir(dirpath);
    if (!dir) return m;
    struct json_object *state = augma_state_load_section(state_dir, "plugins");
    struct dirent *ent;
    while ((ent = readdir(dir)) && m->count < MAX_PLUGINS) {
        size_t n = strlen(ent->d_name);
        if (n < 6 || strcmp(ent->d_name + n - 5, ".json")) continue;
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dirpath, ent->d_name);
        struct json_object *obj = json_object_from_file(path), *id, *label, *exec, *kind, *activation, *caps, *option;
        if (!obj) continue;
        if (!json_object_object_get_ex(obj, "id", &id) ||
            !json_object_object_get_ex(obj, "label", &label) ||
            !json_object_object_get_ex(obj, "exec", &exec) ||
            !json_object_object_get_ex(obj, "type", &kind) ||
            (strcmp(json_object_get_string(kind), "live-overlay-v1") &&
             strcmp(json_object_get_string(kind), "interactive-v1"))) { json_object_put(obj); continue; }
        bool interactive = !strcmp(json_object_get_string(kind), "interactive-v1");
        if (interactive && !json_object_object_get_ex(obj, "activation", &activation)) { json_object_put(obj); continue; }
        ProcessPlugin *p = &m->plugins[m->count++];
        p->interactive = interactive;
        p->cpu_core = -1;
        if (json_object_object_get_ex(obj, "cpu_quota_percent", &option))
            p->cpu_quota_percent = json_object_get_int(option);
        if (json_object_object_get_ex(obj, "cpu_core", &option))
            p->cpu_core = json_object_get_int(option);
        if (interactive) snprintf(p->activation, sizeof(p->activation), "%s", json_object_get_string(activation));
        if (interactive && json_object_object_get_ex(obj, "capabilities", &caps)) {
            for (size_t i = 0; i < json_object_array_length(caps); i++) {
                const char *cap = json_object_get_string(json_object_array_get_idx(caps, i));
                if (!strcmp(cap, "broadcast-feed")) p->capabilities |= AUGMA_PLUGIN_FEED;
                else if (!strcmp(cap, "remote-input")) p->capabilities |= AUGMA_PLUGIN_KEYS;
                else if (!strcmp(cap, "video-rect")) p->capabilities |= AUGMA_PLUGIN_VIDEO;
            }
        }
        snprintf(p->desc.id, sizeof(p->desc.id), "plugin.%s", json_object_get_string(id));
        struct json_object *domain, *label_key;
        const char *label_text = json_object_get_string(label);
        if (json_object_object_get_ex(obj, "text_domain", &domain) &&
            json_object_object_get_ex(obj, "label_key", &label_key)) {
            const char *name = json_object_get_string(domain);
            bindtextdomain(name, AUGMA_LOCALEDIR);
            bind_textdomain_codeset(name, "UTF-8");
            label_text = dgettext(name, json_object_get_string(label_key));
        }
        snprintf(p->desc.label, sizeof(p->desc.label), "%s", label_text);
        snprintf(p->executable, sizeof(p->executable), "%s", json_object_get_string(exec));
        p->desc.category = AUGMA_CAT_PLUGIN;
        p->desc.type = AUGMA_SET_TOGGLE;
        p->desc.order = 100;
        if (json_object_object_get_ex(obj, "quick_tools", &option) && json_object_get_boolean(option))
            p->desc.flags |= AUGMA_SETTING_F_QUICK_TOOLS;
        p->suspend_on_osd = json_object_object_get_ex(obj, "suspend_on_osd", &option) && json_object_get_boolean(option);
        bool enabled_by_default = p->interactive;
        if (json_object_object_get_ex(obj, "default_enabled", &option))
            enabled_by_default = json_object_get_boolean(option);
        struct json_object *value;
        p->enabled = state && json_object_object_get_ex(state, p->desc.id, &value) ? json_object_get_boolean(value) : enabled_by_default;
        json_object_put(obj);
    }
    if (state) json_object_put(state);
    closedir(dir);
    if (loop) m->reap_timer = augma_loop_add_timer(loop, 250, true, reap, m);
    return m;
}

const AugmaSettingsProvider *augma_process_plugins_settings(AugmaProcessPlugins *m) { return m ? &m->provider : NULL; }
static ProcessPlugin *interactive_for(AugmaProcessPlugins *m, const char *activation) {
    if (!m) return NULL;
    for (size_t i = 0; i < m->count; i++)
        if (m->plugins[i].interactive && m->plugins[i].enabled && !strcmp(m->plugins[i].activation, activation))
            return &m->plugins[i];
    return NULL;
}
bool augma_process_plugins_can_activate(AugmaProcessPlugins *m, const char *activation) {
    return interactive_for(m, activation) != NULL;
}
bool augma_process_plugins_needs_feed(AugmaProcessPlugins *m, const char *activation) {
    ProcessPlugin *p = interactive_for(m, activation);
    return p && (p->capabilities & AUGMA_PLUGIN_FEED);
}
bool augma_process_plugins_open(AugmaProcessPlugins *m, const char *activation,
                                const AugmaPluginSession *metadata, AugmaError *err) {
    ProcessPlugin *p = interactive_for(m, activation);
    if (!p) return false;
    if (m->session) augma_plugin_session_free(m->session);
    m->session = augma_plugin_session_new(m->loop, p->executable, m->locale, p->capabilities,
                                          p->cpu_quota_percent, p->cpu_core, &m->callbacks);
    m->session_plugin = p;
    return augma_plugin_session_open(m->session, metadata, err);
}
bool augma_process_plugins_active(AugmaProcessPlugins *m) { return m && augma_plugin_session_active(m->session); }
bool augma_process_plugins_key(AugmaProcessPlugins *m, AugmaPluginKey key) { return m && augma_plugin_session_key(m->session, key); }
void augma_process_plugins_close(AugmaProcessPlugins *m) { if (m) augma_plugin_session_close(m->session); }
void augma_process_plugins_stop(AugmaProcessPlugins *m) {
    if (!m) return;
    augma_process_plugins_close(m);
    m->playing = false;
    for (size_t i = 0; i < m->count; i++) plugin_stop(&m->plugins[i]);
}
void augma_process_plugins_set_osd_visible(AugmaProcessPlugins *m, bool visible) {
    if (!m || m->osd_visible == visible) return;
    m->osd_visible = visible;
    for (size_t i = 0; i < m->count; i++) {
        ProcessPlugin *p = &m->plugins[i];
        if (!p->suspend_on_osd || p->interactive) continue;
        if (visible) plugin_stop(p); else plugin_start(m, p);
    }
}
void augma_process_plugins_play(AugmaProcessPlugins *m, uint16_t nid, uint16_t sid) {
    if (!m) return;
    m->playing = true; m->network_id = nid; m->service_id = sid;
    for (size_t i = 0; i < m->count; i++) plugin_start(m, &m->plugins[i]);
}
void augma_process_plugins_free(AugmaProcessPlugins *m) {
    if (!m) return;
    augma_process_plugins_stop(m);
    augma_plugin_session_free(m->session);
    for (size_t i = 0; i < m->count; i++) if (m->plugins[i].pid > 0) waitpid(m->plugins[i].pid, NULL, 0);
    if (m->reap_timer > 0) augma_loop_cancel_timer(m->loop, m->reap_timer);
    free(m);
}
