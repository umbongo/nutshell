#ifndef NUTSHELL_DISPLAY_BUFFER_H
#define NUTSHELL_DISPLAY_BUFFER_H

#include <stdint.h>
#include <stdbool.h>

/* A snapshot of one cell as last painted.  Used for cell-level dirty
 * detection: if the current cell matches the shadow, skip redrawing. */
typedef struct {
    uint32_t codepoint;
    uint32_t fg;       /* resolved COLORREF (0x00BBGGRR) */
    uint32_t bg;       /* resolved COLORREF (0x00BBGGRR) */
    uint8_t  flags;    /* attribute flags (bold, reverse, etc.) */
    uint8_t  marks;    /* 1 when the cell was painted with combining marks, else 0 */
} DisplayCell;

typedef struct {
    DisplayCell *cells;   /* rows * cols flat array (row-major) */
    int rows;
    int cols;
} DisplayBuffer;

/* Initialise a display buffer for the given dimensions.
 * All cells are zeroed (will compare as dirty against any real content). */
void dispbuf_init(DisplayBuffer *db, int rows, int cols);

/* Free the cells array and zero the struct. */
void dispbuf_free(DisplayBuffer *db);

/* Resize the buffer, zeroing all cells (forces full repaint). */
void dispbuf_resize(DisplayBuffer *db, int rows, int cols);

/* Mark the entire buffer as dirty by setting all cells to a sentinel
 * that cannot match real content (codepoint = 0xFFFFFFFF). */
void dispbuf_invalidate(DisplayBuffer *db);

/* Mark one row's cells with the same sentinel. renderer_draw() calls this
 * for a row the paint rectangle did not fully contain (2026-10-14): GDI
 * clipped part of what it drew, so the shadow must not claim those cells
 * were painted. Out-of-range rows are ignored. */
void dispbuf_invalidate_row(DisplayBuffer *db, int row);

/* Compare a cell against the shadow.  Returns true if the cell is clean
 * (i.e., codepoint, fg, bg, flags and marks all match). A cell with marks
 * (marks != 0) is never clean, so it is repainted with its row; a cell that
 * lost its marks fails the comparison through the stored byte. */
static inline bool dispbuf_cell_clean(const DisplayBuffer *db,
                                       int row, int col,
                                       uint32_t codepoint,
                                       uint32_t fg, uint32_t bg,
                                       uint8_t flags, uint8_t marks)
{
    const DisplayCell *c = &db->cells[row * db->cols + col];
    return c->codepoint == codepoint && c->fg == fg &&
           c->bg == bg && c->flags == flags &&
           marks == 0 && c->marks == 0;
}

/* Update the shadow after drawing a cell. */
static inline void dispbuf_cell_update(DisplayBuffer *db,
                                        int row, int col,
                                        uint32_t codepoint,
                                        uint32_t fg, uint32_t bg,
                                        uint8_t flags, uint8_t marks)
{
    DisplayCell *c = &db->cells[row * db->cols + col];
    c->codepoint = codepoint;
    c->fg = fg;
    c->bg = bg;
    c->flags = flags;
    c->marks = marks;
}

#endif
