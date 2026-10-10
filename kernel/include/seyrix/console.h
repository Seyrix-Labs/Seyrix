#ifndef SEYRIX_CONSOLE_H
#define SEYRIX_CONSOLE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define CONSOLE_COLUMNS (16384u / 12u)
#define CONSOLE_ROWS (16384u / 16u)
#define CONSOLE_HISTORY 2000u
#define CONSOLE_LINES (CONSOLE_HISTORY + CONSOLE_ROWS + 1u)
/* Palette indices retain colors without storing packed device pixels. */
struct console_cell { uint8_t character, foreground, background, attributes; };
enum console_navigation { CONSOLE_PAGE_UP=1, CONSOLE_PAGE_DOWN, CONSOLE_UP,
    CONSOLE_DOWN, CONSOLE_HOME, CONSOLE_END };
struct console_model {
    struct console_cell *lines;
    size_t storage_cells;
    uint64_t oldest, current, view;
    unsigned int columns, rows, column, capacity;
    bool reviewing, pending_wrap, dirty[CONSOLE_ROWS];
};
bool console_model_init(struct console_model *, unsigned int, unsigned int);
static inline size_t console_model_storage_cells(unsigned int columns,unsigned int rows)
{ return (size_t)(CONSOLE_HISTORY+rows+1)*columns; }
void console_model_put(struct console_model *, char);
void console_model_navigate(struct console_model *, enum console_navigation);
uint64_t console_model_live(const struct console_model *);
struct console_cell console_model_cell(const struct console_model *, unsigned int, unsigned int);
#endif
