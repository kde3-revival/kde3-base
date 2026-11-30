/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_WAYLAND_WINDOWMENU_H
#define KWIN_WAYLAND_WINDOWMENU_H

/*
 KWin's window operations menu (useractions.cpp: Workspace::clientPopup())
 for Wayland clients: the right button on the title bar, the decoration's
 menu button, Alt+F3.  The same items, icons and texts (the kwin
 catalogue translates them), for what kwin_wayland can do so far; desktops,
 shading, window rules and shortcuts come with the rest of stage F2.
 A QPopupMenu of Qt's internal platform: the compositor gives it the
 pointer and the keyboard while it is open.
*/

#include <qobject.h>
#include <qguardedptr.h>

class QPopupMenu;

namespace KWinWayland
{

class Server;
class View;

class WindowMenu : public QObject
    {
    Q_OBJECT
    public:
        WindowMenu( Server* s );
        ~WindowMenu();
        // for v at pos (layout coordinates)
        void show( View* v, int x, int y );
        // v goes away: nothing to do for it any more
        void forget( View* v );
        bool isShown() const;
    private slots:
        void activated( int op );
        void desktopActivated( int desktop );
        void desktopsAboutToShow();
    private:
        void build();
        Server* server;
        QPopupMenu* popup;
        QPopupMenu* advanced;
        QPopupMenu* desktops;
        View* view;
    };

} // namespace

#endif
