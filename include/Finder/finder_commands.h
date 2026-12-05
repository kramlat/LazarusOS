/* finder_commands.h - the Finder's menu commands. Menus come from 'fmn2' resources (scripts/mkfmn2.pl); each item
 * carries one of these stable IDs, and the Menu Manager side resolves (menuID, item) to it - nothing in the Finder
 * dispatches on an item's position. */
#ifndef FINDER_COMMANDS_H
#define FINDER_COMMANDS_H
#define FCMD(a,b,c,d) ((((unsigned)(a)) << 24) | (((unsigned)(b)) << 16) | (((unsigned)(c)) << 8) | (unsigned)(d))
enum {
    /* File */
    kCmdNewFolder = FCMD('n','e','w','f'), kCmdOpen = FCMD('o','p','e','n'), kCmdPrint = FCMD('p','r','n','t'), kCmdClose = FCMD('c','l','o','s'),
    kCmdGetInfo = FCMD('i','n','f','o'), kCmdSharing = FCMD('s','h','a','r'), kCmdDuplicate = FCMD('d','u','p','l'),
    kCmdMakeAlias = FCMD('a','l','i','s'), kCmdPutAway = FCMD('p','u','t','a'), kCmdFind = FCMD('f','i','n','d'), kCmdFindAgain = FCMD('f','g','a','n'),
    /* Edit */
    kCmdUndo = FCMD('u','n','d','o'), kCmdCut = FCMD('c','u','t',' '), kCmdCopy = FCMD('c','o','p','y'), kCmdPaste = FCMD('p','a','s','t'),
    kCmdClear = FCMD('c','l','e','a'), kCmdSelectAll = FCMD('s','e','l','a'),
    /* View */
    kCmdViewIcon = FCMD('v','w','i','c'), kCmdViewName = FCMD('v','w','n','m'), kCmdViewSize = FCMD('v','w','s','z'),
    kCmdViewKind = FCMD('v','w','k','d'), kCmdViewLabel = FCMD('v','w','l','b'), kCmdViewDate = FCMD('v','w','d','t'),
    /* Label: 'lbl0' is None, 'lbl1'..'lbl7' the labels */
    kCmdLabel0 = FCMD('l','b','l','0'),
    /* Special */
    kCmdCleanUp = FCMD('c','l','u','p'), kCmdEmptyTrash = FCMD('e','m','p','t'), kCmdEject = FCMD('e','j','c','t'),
    kCmdEraseDisk = FCMD('e','r','a','s'), kCmdRestart = FCMD('r','e','s','t'), kCmdShutDown = FCMD('s','h','u','t')
};
/* The command behind (menuID, item), 0 for a rule or an item that is not the Finder's. */
unsigned FinderMenu_Command(short menuID, short item);
#endif
