/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_WAYLAND_INTERNALTEST_H
#define KWIN_WAYLAND_INTERNALTEST_H

/*
 KWIN_WAYLAND_TEST_INTERNAL=1: a window of KWin's own Qt (the internal
 platform) for the tests: a button that logs its clicks and opens a
 popup menu, whose items are logged too.
*/

#include <qwidget.h>

class QPopupMenu;

namespace KWinWayland
{

class Server;

class InternalTest : public QWidget
    {
    Q_OBJECT
    public:
        InternalTest( Server* s );
    private slots:
        void clicked();
        void activated( int id );
    private:
        Server* server;
        QPopupMenu* menu;
    };

} // namespace

#endif
