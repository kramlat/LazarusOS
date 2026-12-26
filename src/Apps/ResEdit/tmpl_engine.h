/*
 * tmpl_engine.h - the template interpreter of ResEdit 5.0.
 *
 * A 'TMPL' resource describes the layout of another resource: a list of (label, four-character code) entries, the label a
 * Pascal string, the code one of the field types below. The interpreter reads a resource's bytes through such a template into
 * a list of cells (one per field, the lists and the keyed cases expanded), lets the program edit the cells, and writes them
 * back as bytes. It knows nothing of windows: it takes bytes and gives bytes and text, so it can be tested on the host.
 *
 * Field types:  numbers   DBYT DWRD DLNG (signed)  UBYT UWRD ULNG (unsigned)  HBYT HWRD HLNG (hex)  FIXD (16.16)
 *               text      CHAR TNAM PSTR WSTR LSTR CSTR ESTR OSTR  Pnnn Cnnn (fixed size)
 *               bytes     HEXD (the rest)  Hnnn (nnn bytes)  FBYT FWRD FLNG (fill)  AWRD ALNG (align)
 *               flags     BOOL BFLG  BBIT BB01..BB08 (bit fields, packed from the high bit)
 *               shapes    RECT PNT  COLR
 *               counts    OCNT ZCNT (word, one- and zero-based) LCNT LZCT (long)
 *               lists     LSTC (counted)  LSTB (to the end of the resource)  LSTZ (ends with a zero byte)  LSTE (end)
 *               switches  KBYT KWRD KLNG KUBT KUWD KULG KCHR KTYP  with CASE entries named "Label=value", ended by KEYE
 *               layout    DVDR (a divider, no data)
 */
#ifndef RESEDIT_TMPL_ENGINE_H
#define RESEDIT_TMPL_ENGINE_H

#define TMPL_MAXF   128         /* fields in a template */
#define TMPL_MAXC   4096        /* cells in an edited resource */
#define TMPL_ARENA  65536       /* bytes of text and data the cells hold */
#define TMPL_LABEL  40

typedef struct TField {
    unsigned char code;         /* TC_ */
    unsigned char bits;         /* bit fields: how many */
    short n;                    /* fixed sizes (Hnnn, Pnnn, Cnnn, fill, align) */
    short match;                /* list begin <-> end, key <-> end, case -> the next case or the end */
    char label[TMPL_LABEL];
} TField;

typedef struct TCell {
    unsigned char code;         /* TC_: what it holds (the field's, or an ITEM/LEND/KEND marker) */
    unsigned char depth;
    short tmpl;                 /* the field it comes from */
    long val;                   /* numbers; a list's item count; a key */
    long boff, blen, bcap;      /* text and data: where in the arena, how long, and how much room the slot has */
} TCell;

typedef struct TDoc {
    TField f[TMPL_MAXF]; int nf;
    TCell c[TMPL_MAXC]; int nc;
    unsigned char arena[TMPL_ARENA]; long atop;
    long tailOff, tailLen;      /* bytes after the last field, kept so that nothing is lost */
    int bad;                    /* the template could not be used, or the resource did not fit: not for editing */
    const char* err;
} TDoc;

/* the template's bytes into fields; 0 when it cannot be used (TDoc.err says why) */
int  tmpl_parse(TDoc* t, const unsigned char* tmpl, long len);
/* the resource's bytes into cells; 0 when it did not fit (the document is then bad) */
int  tmpl_decode(TDoc* t, const unsigned char* data, long len);
/* the cells as bytes; the length, or -1 when max is too small */
long tmpl_encode(TDoc* t, unsigned char* out, long max);

/* what a row shows */
int  tmpl_row_visible(const TDoc* t, int cell);                      /* fill, align and the end markers are not rows */
void tmpl_cell_label(const TDoc* t, int cell, char* out, int max);
void tmpl_cell_text(const TDoc* t, int cell, char* out, int max);
enum { TE_NONE = 0, TE_TEXT, TE_TOGGLE };
int  tmpl_cell_edit(const TDoc* t, int cell);                        /* how a row is edited */
int  tmpl_cell_set(TDoc* t, int cell, const char* text);             /* 1 when the text was a good value */
void tmpl_cell_toggle(TDoc* t, int cell);
int  tmpl_cell_on(const TDoc* t, int cell);                          /* a toggle's state */
enum { TK_FIELD = 0, TK_ITEM, TK_LIST, TK_DIVIDER };
int  tmpl_cell_kind(const TDoc* t, int cell);                        /* how a row looks: a field, an item's heading, a list's heading, a divider */

/* lists */
int  tmpl_can_insert(const TDoc* t, int cell);                       /* the row is in a list */
int  tmpl_insert_item(TDoc* t, int cell);                            /* a new item after the one the row is in; its first cell, or -1 */
int  tmpl_can_delete(const TDoc* t, int cell);
int  tmpl_delete_item(TDoc* t, int cell);                            /* the row to select afterwards, or -1 */

#endif
