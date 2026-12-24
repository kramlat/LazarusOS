/* finder_commands.h - the Finder's menu commands. Menus come from 'fmn2' resources (scripts/mkfmn2.pl); each item
 * carries one of these stable IDs, and the Menu Manager side resolves (menuID, item) to it - nothing in the Finder
 * dispatches on an item's position. */
#ifndef FINDER_COMMANDS_H
#define FINDER_COMMANDS_H
#define FCMD(a,b,c,d) ((((unsigned)(a)) << 24) | (((unsigned)(b)) << 16) | (((unsigned)(c)) << 8) | (unsigned)(d))
enum {
    /* File */
    kCmdNewFolder = FCMD('n','e','w','f'), kCmdNewMenu = FCMD('n','e','w',' '), kCmdOpen = FCMD('o','p','e','n'), kCmdPrint = FCMD('p','r','n','t'), kCmdClose = FCMD('c','l','o','s'),
    kCmdGetInfo = FCMD('i','n','f','o'), kCmdSharing = FCMD('s','h','a','r'), kCmdSecurity = FCMD('s','e','c','u'), kCmdDuplicate = FCMD('d','u','p','l'),
    kCmdMakeAlias = FCMD('a','l','i','s'), kCmdPutAway = FCMD('p','u','t','a'), kCmdFind = FCMD('f','i','n','d'), kCmdFindAgain = FCMD('f','g','a','n'),
    kCmdWallpaper = FCMD('w','a','l','l'),
    kCmdTrash = FCMD('t','r','s','h'), kCmdLabelSub = FCMD('l','a','b','l'), kCmdAddFavorites = FCMD('f','a','v','s'), kCmdShowOriginal = FCMD('s','h','o','r'),
    kCmdPageSetup = FCMD('p','g','s','u'), kCmdPrintWindow = FCMD('p','r','t','w'), kCmdGetInfoGeneral = FCMD('g','i','n','f'), kCmdMemory = FCMD('m','e','m','i'),
    /* Edit */
    kCmdUndo = FCMD('u','n','d','o'), kCmdCut = FCMD('c','u','t',' '), kCmdCopy = FCMD('c','o','p','y'), kCmdPaste = FCMD('p','a','s','t'),
    kCmdClear = FCMD('c','l','e','a'), kCmdSelectAll = FCMD('s','e','l','a'), kCmdShowClipboard = FCMD('s','h','c','b'), kCmdPreferences = FCMD('p','r','e','f'),
    /* View */
    kCmdViewIcon = FCMD('v','i','c','n'), kCmdViewName = FCMD('v','w','n','m'), kCmdViewSize = FCMD('v','w','s','z'),
    kCmdViewKind = FCMD('v','w','k','d'), kCmdViewLabel = FCMD('v','w','l','b'), kCmdViewDate = FCMD('v','w','d','t'),
    kCmdViewButtons = FCMD('v','b','t','n'), kCmdViewList = FCMD('v','l','s','t'), kCmdViewWindow = FCMD('v','w','i','n'), kCmdViewPopup = FCMD('v','p','o','p'), kCmdArrange = FCMD('a','r','n','g'), kCmdResetColumns = FCMD('r','c','o','l'),
    kCmdViewOptions = FCMD('v','o','p','t'), kCmdViewPerms = FCMD('v','p','r','m'),
    kCmdViewOwner = FCMD('v','w','o','w'), kCmdViewGroup = FCMD('v','w','g','r'), kCmdViewAccess = FCMD('v','w','a','c'), kCmdSortModified = FCMD('s','m','o','d'), kCmdSortCreated = FCMD('s','c','r','e'),
    /* Label: 'lbl0' is None, 'lbl1'..'lbl7' the labels */
    kCmdLabel0 = FCMD('l','b','l','0'),
    /* Special */
    kCmdCleanUp = FCMD('c','l','u','p'), kCmdEmptyTrash = FCMD('e','m','p','t'), kCmdEject = FCMD('e','j','c','t'),
    kCmdEraseDisk = FCMD('e','r','a','s'), kCmdRestart = FCMD('r','e','s','t'), kCmdShutDown = FCMD('s','h','u','t'), kCmdSleep = FCMD('s','l','e','p'), kCmdHibernate = FCMD('h','i','b','e'), kCmdLogOff = FCMD('l','o','g','o')
};
/* The command behind (menuID, item), 0 for a rule or an item that is not the Finder's. */
unsigned FinderMenu_Command(short menuID, short item);
#endif
