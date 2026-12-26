#include "tab_manager.h"
#include "ns_key.h"
#include "ns_scale.h"
#include <string.h>
#include <stdio.h>

void tabmgr_init(TabManager *m)
{
    memset(m, 0, sizeof(TabManager));
    m->active_index = -1;
    m->next_id      = 1;
}

int tabmgr_add(TabManager *m, const char *title, void *user_data)
{
    if (m->count >= TABS_MAX) return -1;
    int idx = m->count++;
    memset(&m->tabs[idx], 0, sizeof m->tabs[idx]);   /* a reused slot inherits nothing */
    snprintf(m->tabs[idx].title, sizeof(m->tabs[idx].title), "%s",
             title ? title : "");
    m->tabs[idx].user_data = user_data;
    m->tabs[idx].status    = TAB_IDLE;
    m->tabs[idx].id        = m->next_id++;
    if (m->active_index < 0) m->active_index = 0;
    return idx;
}

int tabmgr_remove(TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return 0;

    int was_active = (m->active_index == index);

    for (int i = index; i < m->count - 1; i++) {
        m->tabs[i] = m->tabs[i + 1];
    }
    m->count--;

    if (m->count == 0) {
        m->active_index = -1;
        return 0;                       /* no survivor to select */
    }
    if (was_active) {
        /* Closed tab was active: prefer the previous one; at 0 stay there —
         * the old tab[1] is now tab[0].  Either way a *different* tab is
         * now active and the caller must select it. */
        if (m->active_index > 0) m->active_index--;
        return 1;
    }
    if (m->active_index > index) {
        /* A tab left of the active one went: the active tab slid down one
         * slot but is still the same tab. */
        m->active_index--;
    }
    return 0;
}

void tabmgr_set_active(TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return;
    m->active_index = index;
}

int tabmgr_get_active(const TabManager *m)
{
    return m->active_index;
}

void *tabmgr_get_user_data(const TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return NULL;
    return m->tabs[index].user_data;
}

void tabmgr_set_status(TabManager *m, int index, TabStatus status)
{
    if (index < 0 || index >= m->count) return;
    m->tabs[index].status = status;
    if (status != TAB_CONNECTED) {
        m->tabs[index].stalled_bytes = 0;
        m->tabs[index].unanswered_ms = 0;
    }
}

void tabmgr_set_stalled(TabManager *m, int index, size_t queued)
{
    if (index < 0 || index >= m->count) return;
    m->tabs[index].stalled_bytes = queued;
}

size_t tabmgr_get_stalled(const TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return 0;
    return m->tabs[index].stalled_bytes;
}

void tabmgr_set_unanswered(TabManager *m, int index, unsigned long silent_ms)
{
    if (index < 0 || index >= m->count) return;
    m->tabs[index].unanswered_ms = silent_ms;
}

unsigned long tabmgr_get_unanswered(const TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return 0;
    return m->tabs[index].unanswered_ms;
}

int tabmgr_warning(const TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return 0;
    const TabEntry *e = &m->tabs[index];
    return e->status == TAB_CONNECTED && (e->stalled_bytes > 0 || e->unanswered_ms > 0);
}

TabStatus tabmgr_get_status(const TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return TAB_IDLE;
    return m->tabs[index].status;
}

int tabmgr_count(const TabManager *m)
{
    return m->count;
}

int tabmgr_get_id(const TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return -1;
    return m->tabs[index].id;
}

int tabmgr_navigate(TabManager *m, int delta)
{
    if (m->count == 0) return -1;
    int idx = m->active_index + delta;
    idx = idx % m->count;
    if (idx < 0) idx += m->count;
    m->active_index = idx;
    return idx;
}

int tabmgr_find(const TabManager *m, const void *user_data)
{
    for (int i = 0; i < m->count; i++) {
        if (m->tabs[i].user_data == user_data) return i;
    }
    return -1;
}

void tabmgr_set_connect_info(TabManager *m, int index,
                              const char *username, const char *host,
                              unsigned long long connect_ms)
{
    if (index < 0 || index >= m->count) return;
    TabEntry *e = &m->tabs[index];
    snprintf(e->username, sizeof(e->username), "%s", username ? username : "");
    snprintf(e->host,     sizeof(e->host),     "%s", host     ? host     : "");
    e->connect_ms = connect_ms;
}

void tabmgr_set_logging(TabManager *m, int index, int logging)
{
    if (index < 0 || index >= m->count) return;
    m->tabs[index].logging = logging;
}

int tabmgr_get_logging(const TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return 0;
    return m->tabs[index].logging;
}

void tabmgr_set_admin(TabManager *m, int index, int admin)
{
    if (index < 0 || index >= m->count) return;
    m->tabs[index].admin = admin ? 1 : 0;
}

int tabmgr_get_admin(const TabManager *m, int index)
{
    if (index < 0 || index >= m->count) return 0;
    return m->tabs[index].admin;
}

/* ---- Button tooltip text (pure layout, no Win32 dependency) -------------- */
#define BTN_BASE  24
#define GAP_BASE  2
#define PAD_BASE  4

/* Simple integer MulDiv for non-Win32 builds */
static int tab_scale(int val, int dpi) { return val * dpi / 96; }

void tabs_btn_geometry(int client_width, int dpi, int ai_visible,
                       TabsBtnGeom *out)
{
    if (!out) return;
    int btn = tab_scale(BTN_BASE, dpi);
    int gap = tab_scale(GAP_BASE, dpi);
    int pad = tab_scale(PAD_BASE, dpi);

    out->btn = btn;
    out->btn_h = btn + ns_key_depth(dpi);   /* the keys' lip and shadow are inside their rects */
    out->ai_visible = ai_visible ? 1 : 0;
    out->add_x = pad;
    /* The AI button is the rightmost; without it the arrows move right and
     * take its slot. */
    int x = client_width - btn - pad;
    if (ai_visible) {
        out->ai_x = x;
        x -= btn + gap;
    } else {
        out->ai_x = -1;
    }
    out->right_x = x;
    out->left_x  = x - btn - gap;
}

void tabs_log_key_rect(int dpi, int tab_x, int tab_y, int tab_h, NsRect *out)
{
    if (!out) return;
    int indW   = ns_scale(INDICATOR_W_BASE, dpi);
    int indGap = ns_scale(INDICATOR_GAP_BASE, dpi);
    int indH   = tab_h - ns_scale(10, dpi);
    if (indH < ns_scale(4, dpi)) indH = ns_scale(4, dpi);
    int indY   = tab_y + (tab_h - indH) / 2;
    int depth  = ns_key_depth(dpi);
    out->x = tab_x + indGap + indW + indGap;
    out->y = indY - depth / 2;
    out->w = indW;
    out->h = indH + depth;
}

const char *tabs_btn_tooltip_at(int mx, int client_width, int dpi,
                                int ai_visible)
{
    TabsBtnGeom g;
    tabs_btn_geometry(client_width, dpi, ai_visible, &g);

    /* [+] button */
    if (mx >= g.add_x && mx <= g.add_x + g.btn)
        return "Session Manager";

    if (g.ai_visible && mx >= g.ai_x && mx <= g.ai_x + g.btn)
        return "AI Assist\nOpen the AI assistant.\nAsk questions or let it run commands\non your terminal.";
    if (mx >= g.left_x && mx <= g.left_x + g.btn)
        return "Previous tab";
    if (mx >= g.right_x && mx <= g.right_x + g.btn)
        return "Next tab";

    return NULL;
}
