/* UserAPI.h - the Toolbox as the kernel exports it to ring-3 programs (include/Platform/UserToolbox.h lists the call numbers).
 * One declaration per call, here and nowhere else: a program includes this header instead of repeating `extern` lines.
 * These are the 64-bit user-mode ABI: counts are `long`, handles are `long` or `void*`, unlike the kernel's own Toolbox. */
#ifndef PLATFORM_USERAPI_H
#define PLATFORM_USERAPI_H

#include "SystemTypes.h"

extern void* NewWindow(void* storage, const Rect* bounds, ConstStr255Param title, Boolean visible, short procID, void* behind, Boolean goAway, long refCon);
extern void  DisposeWindow(void* w);
extern void  SelectWindow(void* w);
extern void* FrontWindow(void);
extern void  SetPort(void* w);
extern void  EraseRect(const Rect* r);
extern void  InvalRect(const Rect* r);
extern void  ValidRect(const Rect* r);
extern void  MoveTo(short h, short v);
extern void  LineTo(short h, short v);
extern void  DrawString(ConstStr255Param s);
extern void  TextFont(short f);
extern void  TextSize(short s);
extern void  TextFace(short s);
extern void  BeginUpdate(void* w);
extern void  EndUpdate(void* w);
extern Boolean WaitNextEvent(short mask, EventRecord* e, long sleep, void* rgn);
extern short FindWindow(Point pt, void** w);
extern void  DragWindow(void* w, Point start, const Rect* bounds);
extern Boolean TrackGoAway(void* w, Point start);
extern Boolean TrackBox(void* w, Point start, short part);
extern void  ZoomWindow(void* w, short part, Boolean front);
extern void  LZShadeWindow(void* w);
extern long  GrowWindow(void* w, Point start, const Rect* limits);
extern void  MoveWindow(void* w, short h, short v, Boolean front);
extern void  SizeWindow(void* w, short width, short height, Boolean update);
extern void  DrawGrowIcon(void* w);
extern void  SetWTitle(void* w, ConstStr255Param t);
extern void  GetWindowPortBounds(void* w, Rect* r);
extern long  LZWinPos(void* w);   /* the frame's global left << 16 | top, or -1 (UT_WINPOS) */
extern void  GlobalToLocal(Point* pt);
extern long  NewControl(void* w, const Rect* bounds, ConstStr255Param title, Boolean visible, short value, short min, short max, short procID, long refCon);
extern void  DisposeControl(long ctl);
extern void  DrawControls(void* w);
extern short FindControl(Point pt, void* w, long* ctl);
extern short TrackControl(long ctl, Point start, void* action);
extern short GetControlValue(long ctl);
extern void  SetControlValue(long ctl, short v);
extern void  SetControlMaximum(long ctl, short v);
extern void  SetControlPageSize(long ctl, short v);
extern long  NewMenu(short menuID, ConstStr255Param title);
extern void  AppendMenu(long menu, ConstStr255Param data);
extern void  InsertMenu(long menu, short beforeID);
extern void  DrawMenuBar(void);
extern long  MenuSelect(Point start);
extern long  MenuKey(short ch);
extern void  HiliteMenu(short menuID);
extern void  EnableItem(long menu, short item);
extern void  DisableItem(long menu, short item);
extern void  CheckItem(long menu, short item, Boolean on);
extern long  TENew(const Rect* dest, const Rect* view);
extern void  TEDispose(long te);
extern void  TESetText(const void* text, long len, long te);
extern long  LZTEGetText(long te, void* buf, long max);
extern void  TEKey(short key, long te);
extern void  TEClick(Point pt, Boolean extend, long te);
extern void  TEUpdate(const Rect* r, long te);
extern void  TEActivate(long te);
extern void  TEDeactivate(long te);
extern void  TEIdle(long te);
extern void  TESetSelect(long start, long end, long te);
extern void  LZTEGetSelect(long te, long* out);
extern void  TECut(long te);
extern void  TECopy(long te);
extern void  TEPaste(long te);
extern void  TEDelete(long te);
extern void  TEScroll(short dh, short dv, long te);
extern void  TESelView(long te);
extern void  LZTESetRects(long te, const Rect* dest, const Rect* view);
extern void  LZTEInfo(long te, long* out);
extern void  LZTESetStyle(long te, short font, short size, short face);
extern short LZStandardGetFile(const unsigned long* types, short n, StandardFileReply* reply);
extern short LZStandardPutFile(ConstStr255Param prompt, ConstStr255Param name, StandardFileReply* reply);
extern short LZConfirm3(ConstStr255Param msg);
extern long  LZGetOpenDoc(long* out, unsigned char* name);
extern short HOpenRF(short vRefNum, long dirID, ConstStr255Param name, char perm, short* ref);
extern short SetFPos(short ref, short mode, long offset);
extern short LZGetBootVRef(void);
extern short HOpenDF(short vRefNum, long dirID, ConstStr255Param name, char perm, short* ref);
extern short HCreate(short vRefNum, long dirID, ConstStr255Param name, unsigned long creator, unsigned long type);
#define LZ_HAVE_HCREATE 1
extern short FSRead(short ref, long* count, void* buf);
extern short FSWrite(short ref, long* count, const void* buf);
extern short FSClose(short ref);
extern short GetEOF(short ref, long* eof);
extern short SetEOF(short ref, long eof);
extern void  SysBeep(short duration);
extern short LZDrawPicture(const void* args);
extern long  LZScrap(long op, void* args);
extern short StringWidth(ConstStr255Param s);
extern void  FrameRect(const Rect* r);
extern short LZGetSystemFolder(short* vRefNum, long* dirID);
extern void  GetMouse(Point* p);
extern Boolean Button(void);
extern void  InvertRect(const Rect* r);
extern Boolean StillDown(void);
extern void  SetMenuItemText(long menu, short item, ConstStr255Param text);
extern short LZConfirm(ConstStr255Param message, ConstStr255Param ok, ConstStr255Param cancel);
extern long  LZGetAppFile(long* out, unsigned char* name);
extern long  LZPictPixels(const void* args);
extern short LZDrawPixels(const void* args);
extern long  LZSetting(long key, long value, long set);
extern long  LZThemeFrame(long kind, const Rect* r, long arg);   /* the Appearance theme's edit text frame (0), list box frame (1), well (2) and bevel button (3, arg = pressed): see the UT_THEMEFRAME case in the Toolbox bridge */
extern long  LZPlaySound(const void* snd, long len);   /* play a 'snd ' resource (up to 128 KB); 0, or -1 (UT_PLAYSND) */
extern long  LZClipDrag(unsigned long flavor, const Rect* outline, const void* data, long len);   /* drag an item's outline (global rect); a drop on the desktop or a folder makes a clipping (UT_CLIPDRAG) */
extern long  LZTextRGB(unsigned long argb);   /* the colour of text and lines from now on (UT_TEXTRGB); 0xFF000000 is black again */
extern long  LZScreenSize(void);              /* the main screen: width << 16 | height (UT_SCREENSIZE) */
extern long  LZLogin(ConstStr255Param name, ConstStr255Param password);   /* check a name and password against Posix Files:etc; 0 and the session is that user's, or -1 (UT_LOGIN) */
extern long  LZGetDrop(unsigned long* flavor, void* buffer, long max);   /* the item dropped on this program's window (after a 'drop' event, message 0x64726F70): its length, or 0 (UT_GETDROP) */
extern long  LZAppleMenu(long set, long packed);   /* the Apple Menu Options, packed: submenus | remember << 1 | documents << 8 | applications << 16 | servers << 24 (UT_APPLEMENU in the Toolbox bridge) */
extern long  LZFontList(long index, char* buf, long size);   /* the installed fonts: name into buf, the font ID as the result, -1 past the last (UT_FONTLIST in the Toolbox bridge) */
extern long  LZVolCheck(long op, long a, char* buf, long size);   /* the volume checker: see the UT_VOLCHECK case in the Toolbox bridge */
extern long  LZClock(long set, long secs);                          /* the system's date and time, seconds since 1904; set = 1 makes it read secs */
extern long  LZLabelName(long index, char* buf, long size);
extern long  LZLabelEdit(long op, long label, const char* name, unsigned long argb);
extern long  LZFillRGB(const Rect* r, unsigned long argb);
extern Boolean GetColor(Point where, ConstStr255Param prompt, const RGBColor* inColor, RGBColor* outColor);

#endif /* PLATFORM_USERAPI_H */
