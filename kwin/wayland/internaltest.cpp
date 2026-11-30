/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#include "internaltest.h"
#include "server.h"

#include <qlayout.h>
#include <qlabel.h>
#include <qpopupmenu.h>
#include <qpushbutton.h>

namespace KWinWayland
{

InternalTest::InternalTest( Server* s )
    : QWidget( 0, "kwin internal test", WStyle_Customize | WStyle_NoBorder ), server( s )
    {
    QVBoxLayout* l = new QVBoxLayout( this, 8, 6 );
    l->addWidget( new QLabel( QString::fromUtf8( "Fereastră internă KWin (Qt3) — ăâîșț" ), this ));
    QPushButton* b = new QPushButton( "&Meniu", this );
    l->addWidget( b );
    connect( b, SIGNAL( clicked()), SLOT( clicked()));
    menu = new QPopupMenu( this );
    menu->insertItem( "Unu", 1 );
    menu->insertItem( "Doi", 2 );
    menu->insertItem( QString::fromUtf8( "Trei — ăâîșț" ), 3 );
    connect( menu, SIGNAL( activated( int )), SLOT( activated( int )));
    setGeometry( 20, 20, 260, 80 );
    }

void InternalTest::clicked()
    {
    server->log( "INTERNAL CLICK" );
    menu->popup( mapToGlobal( QPoint( 0, height())));
    }

void InternalTest::activated( int id )
    {
    server->log( "INTERNAL MENU %d", id );
    }

} // namespace

#include "internaltest.moc"
