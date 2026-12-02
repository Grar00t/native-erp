#include "sheet.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *text; } Cell;
typedef struct { char *name; Cell *cells; unsigned rows, cols, caprows, capcols; } Sheet;
struct SheetBook { Sheet *sheets; int count, cap; };

static void *xrealloc(void *p, size_t n) { return n && n < (size_t)1 << 30 ? realloc(p, n) : NULL; }
static char *xstrdup(const char *s) {
    size_t n = strlen(s ? s : "") + 1; char *p = malloc(n); if (p) memcpy(p, s ? s : "", n); return p;
}
static int valid_xml_text(const char *s) {
    for (const unsigned char *p=(const unsigned char *)s; *p; ++p)
        if (*p < 32 && *p != 9 && *p != 10 && *p != 13)
            return 0;
    return 1;
}
SheetBook *sheet_book_new(void) { return calloc(1, sizeof(SheetBook)); }
void sheet_book_free(SheetBook *b) {
    if (!b) return;
    for (int i = 0; i < b->count; ++i) {
        Sheet *s = b->sheets + i; free(s->name);
        for (unsigned r = 0; r < s->caprows; ++r) for (unsigned c = 0; c < s->capcols; ++c) free(s->cells[(size_t)r*s->capcols+c].text);
        free(s->cells);
    }
    free(b->sheets); free(b);
}
int sheet_add(SheetBook *b, const char *name) {
    if (!b || !name || !*name || !valid_xml_text(name) || strlen(name) > 31 || strchr(name, '[') || strchr(name, ']') || strchr(name, ':') || strchr(name, '*') || strchr(name, '?') || strchr(name, '/') || strchr(name, '\\')) return -1;
    for (int i = 0; i < b->count; ++i) if (!strcmp(b->sheets[i].name, name)) return -1;
    if (b->count == b->cap) { int nc = b->cap ? b->cap*2 : 4; Sheet *p = xrealloc(b->sheets, (size_t)nc*sizeof *p); if (!p) return -1; b->sheets=p; b->cap=nc; }
    Sheet *s = b->sheets + b->count; memset(s, 0, sizeof *s); s->name = xstrdup(name);
    if (!s->name) return -1; return b->count++;
}
int sheet_count(const SheetBook *b) { return b ? b->count : 0; }
const char *sheet_name(const SheetBook *b, int i) { return b && i >= 0 && i < b->count ? b->sheets[i].name : NULL; }
static int grow(Sheet *s, unsigned row, unsigned col) {
    unsigned nr = row+1 > s->caprows ? row+1 : s->caprows, nc = col+1 > s->capcols ? col+1 : s->capcols;
    if (!nr) nr=1; if (!nc) nc=1;
    if (nr == s->caprows && nc == s->capcols) return 1;
    if (nr > 100000 || nc > 16384 || (size_t)nr*nc > 2000000) return 0;
    Cell *p = calloc((size_t)nr*nc, sizeof *p); if (!p) return 0;
    for (unsigned r=0;r<s->caprows;++r) for (unsigned c=0;c<s->capcols;++c) p[(size_t)r*nc+c]=s->cells[(size_t)r*s->capcols+c];
    free(s->cells); s->cells=p; s->caprows=nr; s->capcols=nc; return 1;
}
int sheet_set(SheetBook *b, int si, unsigned row, unsigned col, const char *text) {
    if (!b || si < 0 || si >= b->count || !text || !valid_xml_text(text) || strlen(text) > 32767) return 0;
    Sheet *s=b->sheets+si; if (!grow(s,row,col)) return 0;
    Cell *cell=s->cells+(size_t)row*s->capcols+col; char *p=xstrdup(text); if (!p) return 0;
    free(cell->text); cell->text=p;
    if (row+1>s->rows) s->rows=row+1; if (col+1>s->cols) s->cols=col+1; return 1;
}
const char *sheet_get(const SheetBook *b, int si, unsigned row, unsigned col) {
    if (!b || si<0 || si>=b->count) return NULL; const Sheet *s=b->sheets+si;
    return row<s->caprows && col<s->capcols && s->cells[(size_t)row*s->capcols+col].text ? s->cells[(size_t)row*s->capcols+col].text : "";
}
void sheet_dimensions(const SheetBook *b, int si, unsigned *rows, unsigned *cols) {
    if (rows) *rows=0; if (cols) *cols=0; if (!b || si<0 || si>=b->count) return;
    if (rows) *rows=b->sheets[si].rows; if (cols) *cols=b->sheets[si].cols;
}
typedef struct { char *p; size_t n, cap; int bad; } Buf;
static void putn(Buf *b, const void *p, size_t n) {
    if (b->bad) return; if (b->n+n+1 < b->n || b->n+n+1 > (size_t)1<<31) { b->bad=1; return; }
    if (b->n+n+1 > b->cap) { size_t nc=b->cap?b->cap*2:1024; while(nc<b->n+n+1) nc*=2; char *q=xrealloc(b->p,nc); if(!q){b->bad=1;return;} b->p=q;b->cap=nc; }
    memcpy(b->p+b->n,p,n); b->n+=n; b->p[b->n]=0;
}
static void putsz(Buf *b, const char *s) { putn(b,s,strlen(s)); }
static void xml(Buf *b, const char *s) { for(;*s;++s) { const char *e = *s=='<'?"&lt;":*s=='>'?"&gt;":*s=='&'?"&amp;":*s=='\"'?"&quot;":NULL; if(e)putsz(b,e);else putn(b,s,1); } }
static void u16(Buf*b,uint16_t v){putn(b,&v,2);} static void u32(Buf*b,uint32_t v){putn(b,&v,4);}
static uint32_t crc32_bytes(const unsigned char *p,size_t n) {
    uint32_t c=~0u; for(size_t i=0;i<n;++i){c^=p[i];for(int k=0;k<8;++k)c=(c>>1)^(0xedb88320u&-(int)(c&1));} return ~c;
}
static void csv_cell(Buf *b, const char *s) {
    int quote = strpbrk(s, ",\"\r\n") != NULL; if (quote) putsz(b,"\"");
    for(;*s;++s){ if(*s=='\"') putsz(b,"\"\""); else putn(b,s,1); }
    if(quote)putsz(b,"\"");
}
static char *finish(Buf *b, ExportReceipt *out) {
    if (b->bad || !b->p) { free(b->p); return NULL; } char *p=b->p; size_t n=b->n; free(b); return export_finish(p,n,out) ? p : NULL;
}
int sheet_csv_export(const SheetBook *book, int si, ExportReceipt *out) {
    if (!book || si<0 || si>=book->count || !out) return 0; const Sheet *s=book->sheets+si;
    Buf *b=calloc(1,sizeof *b); if(!b)return 0;
    for(unsigned r=0;r<s->rows;++r){ for(unsigned c=0;c<s->cols;++c){ if(c)putsz(b,","); csv_cell(b,sheet_get(book,si,r,c)); } putsz(b,"\r\n"); }
    return finish(b,out) != NULL;
}
typedef struct { char *name,*data; size_t len; uint32_t crc,off; } Ent;
static int ent(Ent **list,int *n,int *cap,char *name,char *data,size_t len){
    if(!name||!data){free(name);free(data);return 0;}
    if(*n==*cap){int nc=*cap?*cap*2:8;Ent*p=xrealloc(*list,(size_t)nc*sizeof *p);if(!p){free(name);free(data);return 0;}*list=p;*cap=nc;}
    Ent *e=*list+(*n)++; e->name=name;e->data=data;e->len=len;e->crc=crc32_bytes((unsigned char*)data,len);e->off=0;return 1;
}
static char *membuf(Buf *b,size_t *n){ if(b->bad||!b->p){free(b->p);free(b);*n=0;return NULL;} *n=b->n;char*p=b->p;free(b);return p; }
static char *xmlbuf(const char *s,size_t*n){Buf*b=calloc(1,sizeof*b);putsz(b,s);return membuf(b,n);}
static char *sheet_xml(const SheetBook *book,const Sheet *s,size_t*n){
    Buf*b=calloc(1,sizeof*b);putsz(b,"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>");
    for(unsigned r=0;r<s->rows;++r){char tmp[64];snprintf(tmp,sizeof tmp,"<row r=\"%u\">",r+1);putsz(b,tmp);
      for(unsigned c=0;c<s->cols;++c){const char*v=sheet_get(book,(int)(s-book->sheets),r,c);if(!*v)continue;char ref[16],ct[256];unsigned x=c;int pos=0;do{ref[pos++]=(char)('A'+x%26);x=x/26-1;}while(x!=(unsigned)-1 && pos<6);
        for(int a=0,b2=pos-1;a<b2;a++,b2--){char z=ref[a];ref[a]=ref[b2];ref[b2]=z;}ref[pos]=0;snprintf(ct,sizeof ct,"<c r=\"%s%u\" t=\"inlineStr\"><is><t>",ref,r+1);putsz(b,ct);xml(b,v);putsz(b,"</t></is></c>");}
      putsz(b,"</row>");}
    putsz(b,"</sheetData></worksheet>");return membuf(b,n);
}
int sheet_xlsx_export(const SheetBook *book, ExportReceipt *out) {
    if(!book||!book->count||!out)return 0; Ent *es=NULL;int ne=0,ce=0,ok=1; size_t n; char *p;
    Buf *ct=calloc(1,sizeof*ct);putsz(ct,"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/><Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/><Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>");
    for(int i=0;i<book->count;++i){char tmp[160];snprintf(tmp,sizeof tmp,"<Override PartName=\"/xl/worksheets/sheet%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>",i+1);putsz(ct,tmp);}
    putsz(ct,"</Types>");p=membuf(ct,&n);ok = ent(&es,&ne,&ce,xstrdup("[Content_Types].xml"),p,n) && ok;
    p=xmlbuf("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>",&n);ok = ent(&es,&ne,&ce,xstrdup("_rels/.rels"),p,n) && ok;
    Buf *wb=calloc(1,sizeof*wb),*wr=calloc(1,sizeof*wr);putsz(wb,"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets>");putsz(wr,"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
    for(int i=0;i<book->count;++i){char tmp[512];snprintf(tmp,sizeof tmp,"<sheet name=\"");putsz(wb,tmp);xml(wb,book->sheets[i].name);snprintf(tmp,sizeof tmp,"\" sheetId=\"%d\" r:id=\"rId%d\"/>",i+1,i+1);putsz(wb,tmp);snprintf(tmp,sizeof tmp,"<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet%d.xml\"/>",i+1,i+1);putsz(wr,tmp);}
    putsz(wb,"</sheets></workbook>");putsz(wr,"<Relationship Id=\"rIdStyles\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/></Relationships>");p=membuf(wb,&n);ok = ent(&es,&ne,&ce,xstrdup("xl/workbook.xml"),p,n) && ok;p=membuf(wr,&n);ok = ent(&es,&ne,&ce,xstrdup("xl/_rels/workbook.xml.rels"),p,n) && ok;
    p=xmlbuf("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"/>",&n);ok = ent(&es,&ne,&ce,xstrdup("xl/styles.xml"),p,n) && ok;
    for(int i=0;i<book->count;++i){p=sheet_xml(book,book->sheets+i,&n);char nm[64];snprintf(nm,sizeof nm,"xl/worksheets/sheet%d.xml",i+1);ok = ent(&es,&ne,&ce,xstrdup(nm),p,n) && ok;}
    char *zip=NULL;Buf*z=calloc(1,sizeof*z);if(!ok||!z)goto fail;for(int i=0;i<ne;++i){Ent*e=es+i;e->off=(uint32_t)z->n;u32(z,0x04034b50);u16(z,20);u16(z,0);u16(z,0);u16(z,0);u16(z,0);u32(z,e->crc);u32(z,(uint32_t)e->len);u32(z,(uint32_t)e->len);u16(z,(uint16_t)strlen(e->name));u16(z,0);putsz(z,e->name);putn(z,e->data,e->len);}
    size_t cd=z->n;for(int i=0;i<ne;++i){Ent*e=es+i;u32(z,0x02014b50);u16(z,20);u16(z,20);u16(z,0);u16(z,0);u16(z,0);u16(z,0);u32(z,e->crc);u32(z,(uint32_t)e->len);u32(z,(uint32_t)e->len);u16(z,(uint16_t)strlen(e->name));u16(z,0);u16(z,0);u16(z,0);u16(z,0);u32(z,0);u32(z,e->off);putsz(z,e->name);}size_t cds=z->n-cd;u32(z,0x06054b50);u16(z,0);u16(z,0);u16(z,(uint16_t)ne);u16(z,(uint16_t)ne);u32(z,(uint32_t)cds);u32(z,(uint32_t)cd);u16(z,0);
    zip=membuf(z,&n);
    if(!zip)goto fail; if(!export_finish(zip,n,out))goto fail; for(int i=0;i<ne;++i){free(es[i].name);free(es[i].data);}free(es);return 1;
fail: for(int i=0;i<ne;++i){free(es[i].name);free(es[i].data);}free(es);return 0;
}
