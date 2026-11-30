#ifndef ERP_WIN_H
#define ERP_WIN_H
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <stdint.h>
#include "theme.h"
extern int ar;
extern HFONT ui_font;
extern HINSTANCE instance;
#define T(en, arabic) (ar ? (arabic) : (en))
HWND control(HWND owner, const wchar_t *cls, const wchar_t *text, DWORD style, int id);
const wchar_t *translated(const char *value);
wchar_t *widen(const char *text);
char *utf8(const wchar_t *text);
char *field(HWND hwnd);
int choose_file(HWND owner, int save, const wchar_t *filter, const wchar_t *ext,
                wchar_t path[MAX_PATH]);
void notice(HWND owner, const wchar_t *text);
void show_pdf_file(HWND owner, const wchar_t *path);
void pdf_window(HWND owner);
void rdp_window(HWND owner);
void choose_workspace(HWND owner);
int recovery_window(HWND owner, const wchar_t *current, const wchar_t *initial_message);
void image_window(HWND owner);
#endif
