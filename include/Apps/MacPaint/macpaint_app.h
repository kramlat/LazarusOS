/* The ring-3 toolbox entry points MacPaint calls (resolved by the PEF import
 * library, hence the user-side signatures: windows and controls are opaque). */
#ifndef LAZARUS_MACPAINT_APP_H
#define LAZARUS_MACPAINT_APP_H

#include "SystemTypes.h"

extern void* NewWindow(void* storage, const Rect* bounds, ConstStr255Param title, Boolean visible, short procID, void* behind, Boolean goAway, long refCon);
extern void  DisposeWindow(void* w);
extern void  SelectWindow(void* w);
extern void* FrontWindow(void);
extern void  SetPort(void* w);
extern void  EraseRect(const Rect* r);
extern void  FrameRect(const Rect* r);
extern void  PaintRect(const Rect* r);
extern void  InvertRect(const Rect* r);
extern void  InvalRect(const Rect* r);
extern void  MoveTo(short h, short v);
extern void  DrawString(ConstStr255Param s);
extern void  TextFont(short f);
extern void  TextSize(short s);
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
extern void  SizeWindow(void* w, short width, short height, Boolean update);
extern void  DrawGrowIcon(void* w);
extern void  SetWTitle(void* w, ConstStr255Param t);
extern void  GetWindowPortBounds(void* w, Rect* r);
extern void  GlobalToLocal(Point* pt);
extern void  GetMouse(Point* p);
extern Boolean StillDown(void);
extern long  NewControl(void* w, const Rect* bounds, ConstStr255Param title, Boolean visible, short value, short min, short max, short procID, long refCon);
extern void  DisposeControl(long ctl);
extern void  DrawControls(void* w);
extern short FindControl(Point pt, void* w, long* ctl);
extern short TrackControl(long ctl, Point start, void* action);
extern short GetControlValue(long ctl);
extern void  SetControlValue(long ctl, short v);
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
extern short LZStandardGetFile(const unsigned long* types, short n, StandardFileReply* reply);
extern short LZStandardPutFormat(const void* args);
extern short LZConfirm3(ConstStr255Param msg);
extern long  LZGetOpenDoc(long* out, unsigned char* name);
extern void  LZCopyBits1(const void* args);
extern short HOpenDF(short vRefNum, long dirID, ConstStr255Param name, char perm, short* ref);
extern short HCreate(short vRefNum, long dirID, ConstStr255Param name, unsigned long creator, unsigned long type);
extern short FSRead(short ref, long* count, void* buf);
extern short FSWrite(short ref, long* count, const void* buf);
extern short FSClose(short ref);
extern short GetEOF(short ref, long* eof);
extern short SetEOF(short ref, long eof);
extern void  SysBeep(short duration);
extern long  LZScrap(long op, void* args);               /* the Clipboard: 1 zero it, 2 put, 3 get */
extern long  LZPictPixels(const void* args);             /* a PICT decoded to w by h pixels (0xFFRRGGBB) */

#endif /* LAZARUS_MACPAINT_APP_H */
