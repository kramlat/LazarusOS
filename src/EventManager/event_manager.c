/**
 * @file event_manager.c
 * @brief Canonical Event Manager Implementation for System 7.1
 *
 * This is the single authoritative implementation of GetNextEvent and EventAvail.
 * All other files should call these functions, not reimplement them.
 *
 * This file consolidates the working queue-based implementation from sys71_stubs.c
 * with proper Event Manager structure and debug logging.
 */

#include <string.h>
#include "../../include/MacTypes.h"
#include "../../include/EventManager/EventTypes.h"
#include "../../include/EventManager/EventManager.h"
#include "../../include/ProcessMgr/ProcessMgr.h"
#include "../../include/QuickDraw/QDRegions.h"
#include "EventManager/EventLogging.h"
#include "EventManager/event_manager.h"
#include "Platform/x86_64/ps2.h"
#include "DeskManager/DeskManagerCore.h"
#include "DeskManager/DeskManager.h"
#include "QuickDraw/QuickDraw.h"
#include "PS2Controller.h"

/* External serial print for debug logging */

/* Simple event queue implementation */
#define MAX_EVENTS 32
static struct {
    EventRecord events[MAX_EVENTS];
    int head;
    int tail;
    int count;
} g_eventQueue __attribute__((unused)) = {0};

/* Mouse and timing state */
static Point g_mousePos = {100, 100};

/* GetMouse is provided by PS2Controller.c */


/* GetPS2Modifiers is provided by PS2Controller.c */

/* TickCount is provided by sys71_stubs.c */

/* InitEvents is provided by sys71_stubs.c - we just use the queue here */

/**
 * WaitNextEvent - Core of cooperative multitasking
 * Applications call this to yield control and allow other processes to run
 *
 * This is the heart of System 7's cooperative multitasking. Applications
 * call WaitNextEvent in their event loop, which allows the Process Manager
 * to switch to other processes while waiting for events.
 *
 * @param eventMask Mask of events to retrieve
 * @param theEvent Event record to fill
 * @param sleep Maximum ticks to wait for an event
 * @param mouseRgn Region where mouse can move without generating null events.
 *                 If the mouse moves outside this region, a null event is
 *                 generated immediately to wake the application.
 */
Boolean WaitNextEvent(short eventMask, EventRecord* theEvent, UInt32 sleep, RgnHandle mouseRgn) {
    Boolean eventAvailable = false;
    UInt32 startTime = TickCount();
    ProcessControlBlock* nextProcess;
    Point initialMousePos;
    Point currentMousePos;

    /* Save initial mouse position for mouseRgn tracking */
    GetMouse(&initialMousePos);

    /* Check for immediate events */
    eventAvailable = GetNextEvent(eventMask, theEvent);
    if (eventAvailable) {
        return true;
    }

    /* Cooperative yield - give other processes a chance to run */
    if (gMultiFinderActive) {
        OSErr err = Scheduler_GetNextProcess(&nextProcess);
        if (err == noErr && nextProcess != gCurrentProcess) {
            Context_Switch(nextProcess);
        }
    }

    /* Wait for events or timeout */
    do {
        /* Check if mouse has moved outside the mouseRgn */
        if (mouseRgn != NULL) {
            GetMouse(&currentMousePos);
            /* If mouse moved outside the region, generate null event immediately */
            if (!PtInRgn(currentMousePos, mouseRgn)) {
                EVT_LOG_TRACE("WaitNextEvent: Mouse left region at (%d,%d), generating null event\n",
                             currentMousePos.h, currentMousePos.v);
                theEvent->what = nullEvent;
                theEvent->message = 0;
                theEvent->when = TickCount();
                theEvent->modifiers = GetPS2Modifiers();
                theEvent->where = currentMousePos;
                return true;
            }
        }

        eventAvailable = GetNextEvent(eventMask, theEvent);
        if (eventAvailable) {
            break;
        }

        /* Run system tasks (clock update, DA idle) during wait */
        {

            SystemTask();
        }

        /* Yield to other processes during wait */
        if (gMultiFinderActive) {
            Scheduler_GetNextProcess(&nextProcess);
            if (nextProcess != gCurrentProcess) {
                Context_Switch(nextProcess);
            }
        }

    } while (sleep > 0 && (TickCount() - startTime) < sleep);

    /* Generate null event if no real event occurred */
    if (!eventAvailable) {
        theEvent->what = nullEvent;
        theEvent->message = 0;
        theEvent->when = TickCount();
        theEvent->modifiers = GetPS2Modifiers();
        GetMouse(&theEvent->where);
        eventAvailable = true;
    }

    return eventAvailable;
}

/* Button is provided by PS2Controller.c */

/* StillDown is provided by control_stubs.c */

/* GetKeys is provided by KeyboardEvents.c */

/* UpdateMouseState is provided by ModernInput.c */

/**
 * GenerateSystemEvent - Internal function to generate system events
 * Used by other system components to post events
 */
void GenerateSystemEvent(short eventType, int message, Point where, short modifiers) {
    EVT_LOG_DEBUG("GenerateSystemEvent: type=%d, msg=0x%x, where=(%d,%d), mod=0x%04x\n",
                  eventType, message, where.h, where.v, modifiers);

    /* Update cached mouse position if provided */
    if (where.h != 0 || where.v != 0) {
        g_mousePos = where;
    } else {
        /* Get current mouse position */
        GetMouse(&g_mousePos);
    }

    /* Post the event */
    PostEvent(eventType, message);
}