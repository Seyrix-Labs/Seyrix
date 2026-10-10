#include <seyrix/console.h>
static const struct console_cell blank = {' ',7,0,0};
static void dirty_all(struct console_model *m)
{ for (unsigned int r=0;r<m->rows;++r) { m->dirty[r]=true; } }
uint64_t console_model_live(const struct console_model *m)
{ return m->current >= m->rows ? m->current-m->rows+1 : 0; }
static void clear_line(struct console_model *m, uint64_t line)
{ for (unsigned int c=0;c<m->columns;++c) { m->lines[(line%m->capacity)*m->columns+c]=blank; } }
bool console_model_init(struct console_model *m,unsigned int columns,unsigned int rows)
{
    if (!m || !m->lines || !columns || columns>CONSOLE_COLUMNS || !rows || rows>CONSOLE_ROWS ||
        m->storage_cells<console_model_storage_cells(columns,rows)) { return false; }
    m->columns=columns; m->rows=rows; m->oldest=m->current=m->view=0;
    m->column=0; m->reviewing=m->pending_wrap=false;
    m->capacity=CONSOLE_HISTORY+rows+1;
    clear_line(m,0); dirty_all(m); return true;
}
static void next_line(struct console_model *m)
{
    ++m->current; m->column=0; m->pending_wrap=false; clear_line(m,m->current);
    if (m->current-m->oldest>=m->capacity) { m->oldest=m->current-m->capacity+1; }
    uint64_t previous=m->view;
    if (!m->reviewing) { m->view=console_model_live(m); }
    else if (m->view<m->oldest) { m->view=m->oldest; }
    if (previous!=m->view) { dirty_all(m); }
    else if (m->current>=m->view && m->current-m->view<m->rows) { m->dirty[m->current-m->view]=true; }
}
static void changed(struct console_model *m)
{ if (m->current>=m->view && m->current-m->view<m->rows) { m->dirty[m->current-m->view]=true; } }
void console_model_put(struct console_model *m,char ch)
{
    if (!m->columns) { return; }
    unsigned char c=(unsigned char)ch;
    if (c=='\r') { m->column=0; m->pending_wrap=false; return; }
    if (c=='\n') { next_line(m); return; }
    if (c=='\b') {
        if (m->pending_wrap) { m->pending_wrap=false; }
        else if (m->column) { --m->column; }
        else if (m->current>m->oldest) {
            --m->current; m->column=m->columns-1;
            if (!m->reviewing && m->view>console_model_live(m)) { m->view=console_model_live(m); dirty_all(m); }
        }
        else { return; }
        m->lines[(m->current%m->capacity)*m->columns+m->column]=blank; changed(m); return;
    }
    if (c=='\t') {
        unsigned int spaces=8-(m->pending_wrap ? m->columns : m->column)%8;
        while (spaces--) { console_model_put(m,' '); } return;
    }
    if (c<32 || c>126) { return; }
    if (m->pending_wrap) { next_line(m); }
    m->lines[(m->current%m->capacity)*m->columns+m->column]=(struct console_cell){c,7,0,0}; changed(m);
    if (m->column+1==m->columns) { m->pending_wrap=true; }
    else { ++m->column; }
}
void console_model_navigate(struct console_model *m,enum console_navigation key)
{
    if (!m->columns) { return; }
    uint64_t live=console_model_live(m), step=m->rows;
    if (m->view>live) { m->view=live; }
    if (key==CONSOLE_UP || key==CONSOLE_DOWN) { step=1; }
    switch (key) {
    case CONSOLE_HOME: m->view=m->oldest; m->reviewing=true; break;
    case CONSOLE_END: m->view=live; m->reviewing=false; break;
    case CONSOLE_UP: case CONSOLE_PAGE_UP:
        m->view=m->view-m->oldest<step ? m->oldest : m->view-step; m->reviewing=true; break;
    case CONSOLE_DOWN: case CONSOLE_PAGE_DOWN:
        m->view=live-m->view<step ? live : m->view+step; /* End alone leaves review mode. */
        break;
    default: return;
    }
    dirty_all(m);
}
struct console_cell console_model_cell(const struct console_model *m,unsigned int row,unsigned int column)
{
    uint64_t line=m->view+row;
    if (row>=m->rows || column>=m->columns || line<m->oldest || line>m->current) { return blank; }
    return m->lines[(line%m->capacity)*m->columns+column];
}
