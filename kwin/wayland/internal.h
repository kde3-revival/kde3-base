/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_WAYLAND_INTERNAL_H
#define KWIN_WAYLAND_INTERNAL_H

/*
 KWin's own Qt windows inside the compositor (stage F1): Qt runs on its
 "internal" platform (qtinternal.h), every top-level of this process is an
 InternalWindow here, a wlr_scene_buffer with a copy of what Qt painted.
 Qt's coordinates are the layout's.  The pointer goes to them through
 Server (internalAt(), the grabbing popup); the keyboard follows later
 (tab box, menus).
*/

#include <qintdict.h>

#include "wlr.h"
#include "qtinternal.h"

namespace KWinWayland
{

class Server;
class InternalWindows;
class Decoration;

class InternalWindow
    {
    public:
        InternalWindow( InternalWindows* o, int i );
        ~InternalWindow();
        int id;
        int parent; // the window it belongs to (0: none)
        bool popup, grab;
        bool mapped;
        wlr_box geometry; // layout coordinates
        wlr_scene_buffer* node;
        // where the node lives: the internal layer, or a tree of a client
        // (a decoration); position() is relative to that tree
        wlr_scene_tree* tree;
        int tree_x, tree_y; // the tree's position in the layout
        Decoration* decoration; // it is the widget of this decoration (NULL: no)
        void reparent( wlr_scene_tree* t, int tx, int ty );
        // back to the internal layer (the tree it was in goes away), hidden
        void detach();
        void updatePosition();
    private:
        InternalWindows* owner;
    };

class InternalWindows
    {
    public:
        InternalWindows( Server* s );
        ~InternalWindows();
        // Qt has the internal platform (a kde3-qt with the Wayland back end)
        static bool available();
        // before QApplication; false: Qt refused
        bool install( int screen_width, int screen_height );
        InternalWindow* find( int id ) const;
        // the window whose buffer is this node, or NULL
        InternalWindow* fromNode( wlr_scene_node* node ) const;
        // the topmost mapped popup that wants all the pointer input
        InternalWindow* grabbingPopup() const;
        // the pointer is over w (NULL: none of ours) at layout x, y
        void pointerMotion( InternalWindow* w, double lx, double ly );
        void pointerButton( int button, bool pressed );
        void pointerWheel( int delta, bool horizontal );
        InternalWindow* pointerWindow() const { return ptr; }
        // the compositor takes the pointer (a move or resize from a
        // decoration): Qt gets the release and a leave
        void releasePointer();
        const char* cursorName() const { return cursor_name; }
        Server* server;
        wlr_scene_tree* layer; // above the clients
    private:
        static void map( void* data, int id, int parent, int popup, int grab, int x, int y, int w, int h );
        static void unmap( void* data, int id );
        static void geometry( void* data, int id, int x, int y, int w, int h );
        static void update( void* data, int id, const unsigned char* pixels, int w, int h, int stride );
        static void cursor( void* data, const char* name );
        Qt3InternalPlatform platform;
        QIntDict< InternalWindow > windows;
        InternalWindow* ptr; // the pointer is over it
        const char* cursor_name;
        int buttons; // pressed over ptr: it keeps the pointer (implicit grab)
    };

} // namespace

#endif
