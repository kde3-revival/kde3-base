/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_WAYLAND_KDE3WM_H
#define KWIN_WAYLAND_KDE3WM_H

/*
 kde3_wm_v1 (protocols/kde3-shell-v1.xml): what taskbars, pagers and
 kdelibs' KWinModule saw on X11 through the root window and the windows'
 NETWM properties, and the requests they sent the window manager.

 Nothing is sent from the places where things change: once per round of
 the event loop (Server::aboutToBlock()) every client gets what differs
 from what it was sent last, so a group of changes always ends with done.
*/

#include <qptrlist.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qvaluelist.h>

#include "wlr.h"

namespace KWinWayland
{

class Server;
class View;
class WmClient;

// what a client was told about a window
struct WmWindowState
    {
    WmWindowState();
    bool operator==( const WmWindowState& o ) const;
    QString title, app_id;
    int pid;
    uint32_t type, states;
    int desktop;
    int geometry[ 8 ]; // x, y, width, height, frame left, top, right, bottom
    uint32_t transient_for;
    int strut[ 12 ]; // _NET_WM_STRUT_PARTIAL (kde3_window_v1 version 2)
    };

// one kde3_window_v1
class WmWindow
    {
    public:
        WmClient* client; // NULL: its kde3_wm_v1 is gone
        wl_resource* resource;
        View* view; // NULL: closed (the client hasn't destroyed it yet)
        WmWindowState sent;
    };

// what a client was told about the desktops and the stack
struct WmRootState
    {
    WmRootState();
    int count;
    QStringList names;
    uint32_t current;
    QValueList< int > screens; // x, y, width, height, desktop per output
    bool per_output; // desktops per output (since 3)
    uint32_t active;
    QValueList< uint32_t > stacking;
    QValueList< int > areas; // x, y, width, height per desktop (_NET_WORKAREA)
    };

// one kde3_wm_v1
class Kde3Wm;
class WmClient
    {
    public:
        Kde3Wm* wm;
        wl_resource* resource;
        QPtrList< WmWindow > windows;
        WmRootState sent;
        bool fresh; // nothing sent yet
    };

class Kde3Wm
    {
    public:
        Kde3Wm( Server* s );
        ~Kde3Wm();
        // send every client what changed (Server::aboutToBlock())
        void flush();
        // v is being destroyed: its windows are closed now
        void viewGone( View* v );
        // the windows the clients see, the bottom one first
        QPtrList< View > listed() const;

        // for the protocol's callbacks
        void bind( wl_client* client, uint32_t version, uint32_t id );
        void clientGone( WmClient* c );
        void windowGone( WmWindow* w );
        Server* server;
    private:
        void flushClient( WmClient* c );
        WmWindowState stateOf( View* v ) const;
        WmRootState rootState() const;
        void sendWindow( WmWindow* w, const WmWindowState& s, bool all );
        QPtrList< WmClient > clients;
        wl_global* global;
    };

} // namespace

#endif
