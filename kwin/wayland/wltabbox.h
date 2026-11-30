/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_WAYLAND_WLTABBOX_H
#define KWIN_WAYLAND_WLTABBOX_H

/*
 KWin's TabBox (tabbox.cpp, the windows mode) for Wayland clients: the
 list Alt+Tab shows, the windows in the order of the focus chain (the
 most recently active first), the current one highlighted, minimized
 ones in parentheses with a faded icon, as KWin draws it.  The compositor
 handles the keys, as KWin does with its keyboard grab (Server::tabBoxKey);
 the widget, a window of Qt's internal platform, only shows the list and
 takes a click on an entry.
*/

#include <qframe.h>
#include <qptrlist.h>

namespace KWinWayland
{

class Server;
class View;

class WlTabBox : public QFrame
    {
    Q_OBJECT
    public:
        WlTabBox( Server* s );
        // the list to show, centred in area (the output under the pointer),
        // with current the highlighted entry
        void showList( const QPtrList< View >& list, View* current, const QRect& area );
        void setCurrent( View* v );
        View* current() const { return current_view; }
        // a view went away while the list is shown
        void forget( View* v );
    protected:
        virtual void drawContents( QPainter* p );
        virtual void mouseReleaseEvent( QMouseEvent* e );
    private:
        void layout( const QRect& area );
        Server* server;
        QPtrList< View > views;
        View* current_view;
        int line_height;
        bool mini_icons;
        QString no_tasks;
    };

} // namespace

#endif
