#include "ns_layout.h"
#include "ns_key.h"
#include "ns_scale.h"
#include "ns_type.h"
#include <string.h>

/* Fixed tag-chip width: wide enough for "CRITICAL" in a caption-size font
 * at 96 DPI, scaled like every other size in this file. Not one of the
 * named grid tokens (it isn't reused elsewhere), but kept a multiple of 4
 * to stay on the same grid. */
#define NS_TAG_W 64

/* Minimum text width worth keeping next to a copy icon: SZ_ICON. Below it
 * the copy rect is dropped (zeroed) and the text gets its space back. */
static int copy_fits(int text_w_with_copy, int dpi)
{
    return text_w_with_copy >= ns_scale(SZ_ICON, dpi);
}

static int point_in(NsRect r, int x, int y)
{
    return r.w > 0 && r.h > 0 &&
           x >= r.x && x < r.x + r.w &&
           y >= r.y && y < r.y + r.h;
}

void ns_button_layout(NsRect r, int has_icon, int dpi, NsButtonLayout *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));

    int pad = ns_scale(SP_SM, dpi);

    if (has_icon) {
        int icon_sz = ns_scale(SZ_ICON, dpi);
        out->icon.x = r.x + pad;
        out->icon.y = r.y + (r.h - icon_sz) / 2;
        out->icon.w = icon_sz;
        out->icon.h = icon_sz;

        out->label.x = out->icon.x + icon_sz + pad;
        out->label.y = r.y;
        out->label.w = (r.x + r.w) - out->label.x - pad;
        out->label.h = r.h;
    } else {
        out->label.x = r.x + pad;
        out->label.y = r.y;
        out->label.w = r.w - 2 * pad;
        out->label.h = r.h;
    }
    if (out->label.w < 0) out->label.w = 0;
    if (out->label.h < 0) out->label.h = 0;
}

void ns_card_layout(NsRect r, int dpi, NsCardLayout *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));

    int pad = ns_scale(SP_MD, dpi);
    out->inset.x = r.x + pad;
    out->inset.y = r.y + pad;
    out->inset.w = r.w - 2 * pad;
    out->inset.h = r.h - 2 * pad;
    if (out->inset.w < 0) out->inset.w = 0;
    if (out->inset.h < 0) out->inset.h = 0;

    int header_h = ns_scale(SZ_CTRL_H, dpi);
    if (header_h > out->inset.h) header_h = out->inset.h;

    out->header.x = out->inset.x;
    out->header.y = out->inset.y;
    out->header.w = out->inset.w;
    out->header.h = header_h;

    int gap = ns_scale(SP_SM, dpi);
    out->body.x = out->inset.x;
    out->body.y = out->inset.y + header_h + gap;
    out->body.w = out->inset.w;

    int inset_bottom = out->inset.y + out->inset.h;
    if (out->body.y > inset_bottom) out->body.y = inset_bottom;
    out->body.h = inset_bottom - out->body.y;
    if (out->body.h < 0) out->body.h = 0;
}

void approval_card_layout(NsRect r, int n, const int *cmd_text_w,
                          const int *checked, const int *held,
                          int text_h, int dpi, ApprovalCardLayout *out)
{
    approval_card_layout_ex(r, n, cmd_text_w, checked, held, text_h, dpi, 1, NULL, out);
}

int approval_callout_height(int wrapped_h, int line_h, int gap)
{
    int lines = line_h > 0 ? (wrapped_h + line_h - 1) / line_h : 0;
    if (lines < 1) lines = 1;
    if (lines > APPROVAL_CALLOUT_LINES) lines = APPROVAL_CALLOUT_LINES;
    return lines * line_h + gap;
}

NsRect approval_callout_rect(int x, int right, int min_x, int max_right,
                             int lead_w, int y, int h)
{
    if (right - x < lead_w) {
        x = right - lead_w;
        if (x < min_x) x = min_x;
        if (right - x < lead_w) right = x + lead_w;
        if (right > max_right) right = max_right;
    }
    NsRect r = { x, y, right > x ? right - x : 0, h };
    return r;
}

NsRect approval_card_callout_rect(NsRect r, int tick_boxes, int lead_w, int dpi,
                                  int y, int h)
{
    const int pad = ns_scale(SP_MD, dpi), edge = ns_scale(STROKE_RULE, dpi);
    int x = r.x + pad;
    if (tick_boxes) x += ns_scale(SZ_ICON, dpi) + ns_scale(SP_SM, dpi);
    return approval_callout_rect(x, r.x + r.w - pad, r.x + edge, r.x + r.w - edge,
                                 lead_w, y, h);
}

void approval_card_layout_ex(NsRect r, int n, const int *cmd_text_w,
                             const int *checked, const int *held,
                             int text_h, int dpi, int tick_boxes,
                             const ApprovalCallout *callouts,
                             ApprovalCardLayout *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (n <= 0) return;
    if (n > APPROVAL_MAX_CMDS) n = APPROVAL_MAX_CMDS;

    int pad     = ns_scale(SP_MD, dpi);
    int gap_sm  = ns_scale(SP_SM, dpi);
    int tag_h   = ns_scale(SZ_TAG_H, dpi);
    int tag_w   = ns_scale(NS_TAG_W, dpi);
    int ctrl_h  = ns_scale(SZ_CTRL_H, dpi);
    int chk_sz  = ns_scale(SZ_ICON, dpi);
    int btn_w   = ns_scale(SZ_BTN_MIN_W, dpi);
    int depth   = ns_key_depth(dpi);   /* the keys' lip and shadow are inside their rects */

    const int line_h = approval_row_height(text_h, dpi);

    NsRect area;
    area.x = r.x + pad;
    area.y = r.y + pad;
    area.w = r.w - 2 * pad;
    area.h = r.h - 2 * pad;
    if (area.w < 0) area.w = 0;
    if (area.h < 0) area.h = 0;

    /* Header row ("N commands · M held") above the rows. */
    out->header.x = area.x;
    out->header.y = area.y;
    out->header.w = area.w;
    out->header.h = ctrl_h;

    int rows_top = area.y + ctrl_h + gap_sm;

    int visible_n = n;
    out->scrollable = (n > APPROVAL_VISIBLE_MAX) ? 1 : 0;
    if (out->scrollable) visible_n = APPROVAL_VISIBLE_MAX;

    out->n_rows = n;
    out->first_visible = 0;

    int viewport_h = visible_n * line_h;
    for (int i = 0; callouts && i < visible_n; i++) viewport_h += callouts[i].h;

    out->viewport.x = area.x;
    out->viewport.y = rows_top;
    out->viewport.w = area.w;
    out->viewport.h = viewport_h;

    int run_enabled = 0;
    int row_top = rows_top;

    for (int i = 0; i < n; i++) {
        ApprovalRowLayout *row = &out->rows[i];
        if (i >= visible_n) {
            memset(row, 0, sizeof(*row));
        } else {
            /* The command's line is centred in the whole row, or in the part
             * above the call-out when the row has one. */
            const ApprovalCallout co = callouts ? callouts[i] : (ApprovalCallout){ 0, 0 };
            const int row_h = co.lead_w > 0 ? line_h : line_h + co.h;

            /* checkbox at left */
            if (tick_boxes) {
                row->checkbox.w = chk_sz;
                row->checkbox.h = chk_sz;
                row->checkbox.x = area.x;
                row->checkbox.y = row_top + (row_h - chk_sz) / 2;
            }

            /* risk tag right-aligned */
            row->tag.w = tag_w;
            row->tag.h = tag_h;
            row->tag.x = area.x + area.w - tag_w;
            row->tag.y = row_top + (row_h - tag_h) / 2;

            /* text fills the space between the checkbox and the copy icon;
             * the copy icon sits SP_XS left of the tag. */
            row->text.x = tick_boxes ? area.x + chk_sz + gap_sm : area.x;
            row->text.y = row_top;
            row->text.h = row_h;

            int xs = ns_scale(SP_XS, dpi);
            int copy_x = row->tag.x - xs - chk_sz;
            int text_w_with_copy = copy_x - xs - row->text.x;
            if (copy_fits(text_w_with_copy, dpi)) {
                row->copy.w = chk_sz;
                row->copy.h = chk_sz;
                row->copy.x = copy_x;
                row->copy.y = row_top + (row_h - chk_sz) / 2;
                row->text.w = text_w_with_copy;
            } else {
                /* Too narrow: drop the copy icon first (stays zeroed) and
                 * give the text the old tag gap back. */
                row->text.w = row->tag.x - gap_sm - row->text.x;
            }
            if (row->text.w < 0) row->text.w = 0;

            row->ellipsis = (cmd_text_w && cmd_text_w[i] > row->text.w) ? 1 : 0;
            row->held = (held && held[i]) ? 1 : 0;
            if (co.lead_w > 0)
                row->callout = approval_card_callout_rect(r, tick_boxes, co.lead_w, dpi,
                                                          row_top + line_h, co.h);
            row_top += line_h + co.h;
        }

        int is_checked = checked && checked[i];
        int is_held = held && held[i];
        if (is_checked && !is_held) run_enabled = 1;
    }
    out->run_enabled = tick_boxes ? run_enabled : 1;

    int actions_y = rows_top + viewport_h + gap_sm;

    /* Deny all (a raised key) then Run N selected (the success key), right-aligned. */
    out->run_selected.w = btn_w;
    out->run_selected.h = ctrl_h + depth;
    out->run_selected.y = actions_y;
    out->run_selected.x = area.x + area.w - btn_w;

    out->deny_all.w = btn_w;
    out->deny_all.h = ctrl_h + depth;
    out->deny_all.y = actions_y;
    out->deny_all.x = out->run_selected.x - gap_sm - btn_w;
}

int approval_row_height(int text_h, int dpi)
{
    int ctrl_h = ns_scale(SZ_CTRL_H, dpi);
    int min_h = text_h + 2 * ns_scale(SP_XS, dpi);
    return (min_h > ctrl_h) ? min_h : ctrl_h;
}

void settled_row_layout(NsRect r, int cmd_text_w, int chip_w, int text_h,
                        int dpi, ApprovalRowLayout *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));

    int row_h  = approval_row_height(text_h, dpi);
    int gap_sm = ns_scale(SP_SM, dpi);
    int tag_h  = ns_scale(SZ_TAG_H, dpi);

    int xs     = ns_scale(SP_XS, dpi);
    int icon   = ns_scale(SZ_ICON, dpi);

    if (chip_w < 0) chip_w = 0;

    /* Right edge the copy icon must stay clear of: the chip (minus SP_XS) or,
     * with no chip, the row's own right edge. */
    int copy_edge;
    if (chip_w > 0) {
        out->tag.w = chip_w;
        out->tag.h = tag_h;
        out->tag.x = r.x + r.w - chip_w;
        out->tag.y = r.y + (row_h - tag_h) / 2;
        copy_edge = out->tag.x - xs;
        out->text.w = out->tag.x - gap_sm - r.x;
    } else {
        /* out->tag stays zeroed -- no chip drawn. */
        copy_edge = r.x + r.w;
        out->text.w = r.w;
    }

    int copy_x = copy_edge - icon;
    int text_w_with_copy = copy_x - xs - r.x;
    if (copy_fits(text_w_with_copy, dpi)) {
        out->copy.x = copy_x;
        out->copy.y = r.y + (row_h - icon) / 2;
        out->copy.w = icon;
        out->copy.h = icon;
        out->text.w = text_w_with_copy;
    }
    if (out->text.w < 0) out->text.w = 0;

    out->text.x = r.x;
    out->text.y = r.y;
    out->text.h = row_h;

    out->ellipsis = (cmd_text_w > out->text.w) ? 1 : 0;
    out->held = 0;
    /* out->checkbox stays zeroed -- settled rows aren't interactive. */
}

int approval_card_hit(const ApprovalCardLayout *l, int x, int y, int *row_out)
{
    if (row_out) *row_out = -1;
    if (!l) return HIT_NONE;

    if (point_in(l->header, x, y)) return HIT_HEADER;
    if (point_in(l->deny_all, x, y)) return HIT_DENY_ALL;
    if (point_in(l->run_selected, x, y)) return HIT_RUN_SELECTED;

    int n = l->n_rows;
    if (n > APPROVAL_MAX_CMDS) n = APPROVAL_MAX_CMDS;

    for (int i = 0; i < n; i++) {
        const ApprovalRowLayout *row = &l->rows[i];
        if (point_in(row->checkbox, x, y)) { if (row_out) *row_out = i; return HIT_CHECKBOX; }
        if (point_in(row->copy, x, y)) { if (row_out) *row_out = i; return HIT_COPY; }
        if (point_in(row->tag, x, y)) { if (row_out) *row_out = i; return HIT_TAG; }
        if (point_in(row->text, x, y) || point_in(row->callout, x, y)) {
            if (row_out) *row_out = i;
            return HIT_TEXT;
        }
    }
    return HIT_NONE;
}

/* Cell k's painted width: max(1, stop_text_w[k] + 2*pad_sm). A NULL
 * stop_text_w, or a negative entry, counts as 0. */
static int policy_cell_w(const int stop_text_w[NS_POLICY_STOPS], int k, int pad_sm)
{
    int text_w = (stop_text_w && stop_text_w[k] > 0) ? stop_text_w[k] : 0;
    int w = text_w + 2 * pad_sm;
    return (w > 1) ? w : 1;
}

int ns_policy_width(const int stop_text_w[NS_POLICY_STOPS], int dpi)
{
    int pad_sm = ns_scale(SP_SM, dpi);
    int gap = ns_scale(SZ_KEY_GAP, dpi);
    int total = (NS_POLICY_STOPS - 1) * gap;
    for (int k = 0; k < NS_POLICY_STOPS; k++) {
        total += policy_cell_w(stop_text_w, k, pad_sm);
    }
    return total;
}

void ns_policy_layout(NsRect r, const int stop_text_w[NS_POLICY_STOPS],
                      int clip_right, int hit_h, int dpi,
                      NsPolicyLayout *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));

    int pad_sm = ns_scale(SP_SM, dpi);
    int gap = ns_scale(SZ_KEY_GAP, dpi);
    int H = (hit_h > r.h) ? hit_h : r.h;
    /* Centred on the key's face, as the caller centres the face in its row,
     * and never short of the key's own rect. */
    int hit_top = r.y + (r.h - ns_key_depth(dpi) - H) / 2;
    if (hit_top < r.y + r.h - H) hit_top = r.y + r.h - H;

    int x = r.x;
    for (int k = 0; k < NS_POLICY_STOPS; k++) {
        int w = policy_cell_w(stop_text_w, k, pad_sm);

        out->cell[k].x = x;
        out->cell[k].y = r.y;
        out->cell[k].w = w;
        out->cell[k].h = r.h;

        if (x + w <= clip_right) {
            out->hit[k].x = x;
            out->hit[k].y = hit_top;
            /* The click target runs across the gap that follows the key, so
             * the strip has no dead column between two keys. */
            out->hit[k].w = (k < NS_POLICY_STOPS - 1) ? w + gap : w;
            out->hit[k].h = H;
        }
        x += w + gap;
    }
    out->total_w = x - gap - r.x;
    out->clip_right = clip_right;
}

int ns_policy_hit(const NsPolicyLayout *l, int x, int y, int *stop_out)
{
    if (stop_out) *stop_out = -1;
    if (!l) return HIT_NONE;

    for (int k = 0; k < NS_POLICY_STOPS; k++) {
        if (point_in(l->hit[k], x, y)) {
            if (stop_out) *stop_out = k;
            return HIT_POLICY_ALLOWED;
        }
    }
    return HIT_NONE;
}
