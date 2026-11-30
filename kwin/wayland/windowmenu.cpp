/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#include "windowmenu.h"
#include "server.h"
#include "decoration.h"

#include <qaccel.h>
#include <qpopupmenu.h>

#include <kiconloader.h>
#include <kglobalsettings.h>
#include <klocale.h>

namespace KWinWayland
{

static const int ToDesktopId = 1; // the window operations start at 5000

// KWin's default shortcuts (kwinbindings.cpp), shown in the menu as KWin
// shows its configured ones
static QString shortcut( int key )
    {
    return key != 0 ? '\t' + QString( QAccel::keyToString( key )) : QString::null;
    }

WindowMenu::WindowMenu( Server* s )
    : QObject( NULL, "kwin window menu" ), server( s ), popup( NULL ), advanced( NULL ), desktops( NULL ),
      view( NULL )
    {
    }

WindowMenu::~WindowMenu()
    {
    delete popup;
    }

void WindowMenu::build()
    {
    if( popup != NULL )
        return;
    popup = new QPopupMenu( NULL, "kwin window menu" );
    popup->setCheckable( true );
    popup->setFont( KGlobalSettings::menuFont());
    connect( popup, SIGNAL( activated( int )), SLOT( activated( int )));

    advanced = new QPopupMenu( popup );
    advanced->setCheckable( true );
    connect( advanced, SIGNAL( activated( int )), SLOT( activated( int )));
    advanced->insertItem( SmallIconSet( "up" ), i18n( "Keep &Above Others" ), KDecorationDefines::KeepAboveOp );
    advanced->insertItem( SmallIconSet( "down" ), i18n( "Keep &Below Others" ), KDecorationDefines::KeepBelowOp );
    advanced->insertItem( SmallIconSet( "window_fullscreen" ), i18n( "&Fullscreen" ), KDecorationDefines::FullScreenOp );
    popup->insertItem( i18n( "Ad&vanced" ), advanced );

    // KWin's "To Desktop" (Workspace::desktopPopupAboutToShow())
    desktops = new QPopupMenu( popup );
    desktops->setCheckable( true );
    desktops->setFont( KGlobalSettings::menuFont());
    connect( desktops, SIGNAL( activated( int )), SLOT( desktopActivated( int )));
    connect( desktops, SIGNAL( aboutToShow()), SLOT( desktopsAboutToShow()));
    popup->insertItem( i18n( "To &Desktop" ), desktops, ToDesktopId );

    popup->insertItem( SmallIconSet( "move" ), i18n( "&Move" ) + shortcut( Qt::ALT + Qt::Key_F7 ), KDecorationDefines::MoveOp );
    popup->insertItem( i18n( "Re&size" ) + shortcut( Qt::ALT + Qt::Key_F8 ), KDecorationDefines::ResizeOp );
    popup->insertItem( i18n( "Mi&nimize" ), KDecorationDefines::MinimizeOp );
    popup->insertItem( i18n( "Ma&ximize" ), KDecorationDefines::MaximizeOp );
    popup->insertSeparator();
    popup->insertItem( SmallIconSet( "fileclose" ), i18n( "&Close" ) + shortcut( Qt::ALT + Qt::Key_F4 ), KDecorationDefines::CloseOp );
    }

void WindowMenu::show( View* v, int x, int y )
    {
    if( v == NULL || !v->mapped )
        return;
    build();
    view = v;
    // as Workspace::clientPopupAboutToShow()
    DecoBridge* bridge = v->decoration != NULL ? v->decoration->bridge : NULL;
    bool resizable = bridge == NULL || bridge->isResizable();
    popup->setItemEnabled( KDecorationDefines::ResizeOp, resizable && !v->maximized );
    popup->setItemEnabled( KDecorationDefines::MoveOp, !v->maximized );
    popup->setItemEnabled( KDecorationDefines::MaximizeOp, resizable );
    popup->setItemChecked( KDecorationDefines::MaximizeOp, v->maximized );
    advanced->setItemChecked( KDecorationDefines::KeepAboveOp, v->keepAbove());
    advanced->setItemChecked( KDecorationDefines::KeepBelowOp, v->keepBelow());
    advanced->setItemChecked( KDecorationDefines::FullScreenOp, v->toplevel->current.fullscreen );
    // as KWin: only with more than one desktop
    popup->setItemVisible( ToDesktopId, server->numberOfDesktops() > 1 );
    server->log( "WINDOWMENU %d %d,%d", v->id, x, y );
    popup->popup( QPoint( x, y ));
    }

void WindowMenu::desktopsAboutToShow()
    {
    desktops->clear();
    if( view == NULL )
        return;
    desktops->insertItem( i18n( "&All Desktops" ), 0 );
    desktops->setItemChecked( 0, view->isOnAllDesktops());
    desktops->insertSeparator( -1 );
    for( int i = 1; i <= server->numberOfDesktops(); ++i )
        {
        QString name( "%1  %2" );
        if( i < 10 )
            name.prepend( '&' );
        int id = desktops->insertItem( name.arg( i ).arg( server->desktopName( i ).replace( '&', "&&" )), i );
        desktops->setItemChecked( id, !view->isOnAllDesktops() && view->desktop == i );
        }
    }

void WindowMenu::desktopActivated( int d )
    {
    View* v = view;
    view = NULL;
    if( v == NULL )
        return;
    server->log( "WINDOWMENU %d desktop %d", v->id, d );
    if( d == 0 ) // all desktops, or back to the one shown
        server->setViewDesktop( v, v->isOnAllDesktops() ? server->currentDesktop( server->screenOf( v )) : -1 );
    else
        server->setViewDesktop( v, d );
    }

void WindowMenu::forget( View* v )
    {
    if( view == v )
        {
        view = NULL;
        if( popup != NULL && popup->isVisible())
            popup->close();
        }
    }

bool WindowMenu::isShown() const
    {
    return popup != NULL && popup->isVisible();
    }

void WindowMenu::activated( int op )
    {
    View* v = view;
    view = NULL;
    if( v == NULL )
        return;
    server->log( "WINDOWMENU %d operation %d", v->id, op - int( KDecorationDefines::MaximizeOp ));
    switch( op )
        {
        case KDecorationDefines::MoveOp:
            server->beginKeyboardMove( v, true );
            break;
        case KDecorationDefines::ResizeOp:
            server->beginKeyboardMove( v, false );
            break;
        case KDecorationDefines::MinimizeOp:
            server->minimize( v );
            break;
        case KDecorationDefines::MaximizeOp:
            server->maximize( v, !v->maximized );
            break;
        case KDecorationDefines::CloseOp:
            wlr_xdg_toplevel_send_close( v->toplevel );
            break;
        case KDecorationDefines::KeepAboveOp:
            server->setKeepAbove( v, !v->keepAbove());
            break;
        case KDecorationDefines::KeepBelowOp:
            server->setKeepBelow( v, !v->keepBelow());
            break;
        case KDecorationDefines::FullScreenOp:
            server->fullscreen( v, !v->toplevel->current.fullscreen );
            break;
        default:
            break;
        }
    }

} // namespace

#include "windowmenu.moc"
