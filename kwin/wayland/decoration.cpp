/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#include "decoration.h"
#include "internal.h"
#include "server.h"

#include <qapplication.h>
#include <qevent.h>
#include <qwidget.h>

#include <kconfig.h>
#include <kglobal.h>
#include <kiconloader.h>

#include <linux/input-event-codes.h>

namespace KWinWayland
{

// ---------------------------------------------------------------- options, plugins

DecoOptions::DecoOptions()
    {
    d = new KDecorationOptionsPrivate; // as KWin's Options
    d->defaultKWinSettings();
    updateSettings();
    }

// KWin's Options::windowOperation() for the maximize button's commands
static KDecorationDefines::WindowOperation maxButtonOperation( const QString& name )
    {
    if( name == "Maximize (vertical only)" )
        return KDecorationDefines::VMaximizeOp;
    if( name == "Maximize (horizontal only)" )
        return KDecorationDefines::HMaximizeOp;
    return KDecorationDefines::MaximizeOp;
    }

DecoOptions::~DecoOptions()
    {
    delete d;
    }

unsigned long DecoOptions::updateSettings()
    {
    KConfig* config = KGlobal::config();
    unsigned long changed = d->updateKWinSettings( config );
    // what KWin's Options reads besides (kwinrc [Windows])
    config->setGroup( "Windows" );
    d->OpMaxButtonLeftClick = maxButtonOperation(
        config->readEntry( "MaximizeButtonLeftClickCommand", "Maximize" ));
    d->OpMaxButtonMiddleClick = maxButtonOperation(
        config->readEntry( "MaximizeButtonMiddleClickCommand", "Maximize (vertical only)" ));
    d->OpMaxButtonRightClick = maxButtonOperation(
        config->readEntry( "MaximizeButtonRightClickCommand", "Maximize (horizontal only)" ));
    return changed;
    }

Decorations::Decorations( Server* s )
    : KDecorationPlugins( KGlobal::config()), server( s ), ok( true )
    {
    defaultPlugin = "kwin3_plastik";
    loadPlugin( "" ); // kwinrc [Style] PluginLib
    if( ok && factory() == NULL )
        ok = false;
    if( ok )
        server->log( "DECORATIONS %s", currentPlugin().latin1());
    }

bool Decorations::provides( Requirement )
    {
    return false;
    }

void Decorations::error( const QString& error_msg )
    {
    // KWin exits here; the compositor goes on without decorations
    server->log( "ERROR decorations: %s", error_msg.utf8().data());
    ok = false;
    }

// ---------------------------------------------------------------- Decoration

Decoration::Decoration( View* v, Decorations* plugins )
    : view( v ), deco( NULL ), bridge( NULL ), internal( NULL )
    {
    bridge = new DecoBridge( this );
    deco = plugins->createDecoration( bridge );
    if( deco == NULL )
        return;
    deco->init();
    layout();
    }

void Decoration::show()
    {
    // Qt maps its window at once (Server::internalMapped() attaches it):
    // only once the view knows its decoration
    if( deco != NULL )
        deco->widget()->show();
    }

Decoration::~Decoration()
    {
    // the node lives in the client's frame tree, which may go away next
    if( internal != NULL )
        internal->detach();
    delete deco; // its widget: Qt unmaps the InternalWindow
    delete bridge;
    }

WId Decoration::widgetId() const
    {
    return deco != NULL ? deco->widget()->winId() : 0;
    }

void Decoration::borders( int& left, int& right, int& top, int& bottom ) const
    {
    left = right = top = bottom = 0;
    if( deco != NULL )
        deco->borders( left, right, top, bottom );
    }

QRect Decoration::frameRect() const
    {
    wlr_box g = view->geometry();
    int l, r, t, b;
    borders( l, r, t, b );
    return QRect( g.x - l, g.y - t, g.width + l + r, g.height + t + b );
    }

void Decoration::layout()
    {
    if( deco == NULL )
        return;
    QRect f = frameRect();
    QWidget* w = deco->widget();
    if( w->size() != f.size())
        deco->resize( f.size());
    if( w->pos() != f.topLeft())
        w->move( f.topLeft());
    if( internal != NULL )
        {
        // the compositor places the node itself, now: Qt's own move
        // reaches it only with the next round of the event loop
        internal->geometry.x = f.x();
        internal->geometry.y = f.y();
        internal->geometry.width = f.width();
        internal->geometry.height = f.height();
        internal->reparent( view->frame, view->x, view->y );
        }
    }

void Decoration::attach( InternalWindow* w )
    {
    internal = w;
    w->decoration = this;
    layout();
    // under the client's surfaces, in the client's frame
    wlr_scene_node_lower_to_bottom( &w->node->node );
    }

// ---------------------------------------------------------------- DecoBridge

DecoBridge::DecoBridge( Decoration* dd )
    : d( dd )
    {
    }

bool DecoBridge::isActive() const
    {
    return d->view->server->activeView() == d->view;
    }

bool DecoBridge::isCloseable() const
    {
    return true;
    }

bool DecoBridge::isMaximizable() const
    {
    return isResizable();
    }

KDecorationDefines::MaximizeMode DecoBridge::maximizeMode() const
    {
    return d->view->maximized ? MaximizeFull : MaximizeRestore;
    }

bool DecoBridge::isMinimizable() const
    {
    return true;
    }

bool DecoBridge::providesContextHelp() const
    {
    return false;
    }

int DecoBridge::desktop() const
    {
    return d->view->desktop; // -1: NET::OnAllDesktops
    }

bool DecoBridge::isModal() const
    {
    return false;
    }

bool DecoBridge::isShadeable() const
    {
    return false; // later: a shaded window keeps only its title bar
    }

bool DecoBridge::isShade() const
    {
    return false;
    }

bool DecoBridge::isSetShade() const
    {
    return false;
    }

bool DecoBridge::keepAbove() const
    {
    return d->view->keepAbove();
    }

bool DecoBridge::keepBelow() const
    {
    return d->view->keepBelow();
    }

bool DecoBridge::isMovable() const
    {
    return true;
    }

bool DecoBridge::isResizable() const
    {
    const wlr_xdg_toplevel_state& s = d->view->toplevel->current;
    // fixed size: the same minimum and maximum
    return !( s.min_width > 0 && s.min_width == s.max_width
              && s.min_height > 0 && s.min_height == s.max_height );
    }

NET::WindowType DecoBridge::windowType( unsigned long supported_types ) const
    {
    if( d->view->toplevel->parent != NULL && ( supported_types & NET::DialogMask ))
        return NET::Dialog;
    return NET::Normal;
    }

QIconSet DecoBridge::icon() const
    {
    // the application's icon by its id (KApplication sends its name)
    QString name = d->view->appId();
    if( name.isEmpty())
        name = "unknown";
    return KGlobal::iconLoader()->loadIconSet( name, KIcon::Small );
    }

QString DecoBridge::caption() const
    {
    return d->view->title();
    }

void DecoBridge::processMousePressEvent( QMouseEvent* e )
    {
    if( e->type() != QEvent::MouseButtonPress )
        return;
    Server* server = d->view->server;
    server->focusView( d->view );
    if( e->button() == Qt::RightButton )
        {
        // KDE's default for the title bar's right button: the operations menu
        server->showWindowMenu( d->view, e->globalX(), e->globalY());
        return;
        }
    if( e->button() != Qt::LeftButton )
        return;
    Position pos = d->deco->mousePosition( e->pos());
    if( pos == PositionCenter )
        {
        // the title bar: a drag moves the window once the pointer has gone
        // past the drag distance, as KWin does (a double click comes to the
        // decoration as such: titlebarDblClickOperation())
        server->pendingMove( d->view );
        return;
        }
    uint32_t edges = 0;
    if( pos & PositionLeft )
        edges |= WLR_EDGE_LEFT;
    if( pos & PositionRight )
        edges |= WLR_EDGE_RIGHT;
    if( pos & PositionTop )
        edges |= WLR_EDGE_TOP;
    if( pos & PositionBottom )
        edges |= WLR_EDGE_BOTTOM;
    server->beginInteractive( d->view, false, edges );
    }

void DecoBridge::showWindowMenu( const QRect& r )
    {
    // the decoration's menu button: the menu under it
    d->view->server->showWindowMenu( d->view, r.left(), r.bottom() + 1 );
    }

void DecoBridge::showWindowMenu( QPoint p )
    {
    d->view->server->showWindowMenu( d->view, p.x(), p.y());
    }

void DecoBridge::performWindowOperation( WindowOperation op )
    {
    Server* server = d->view->server;
    server->log( "DECORATION %d operation %d", d->view->id, int( op ) - int( MaximizeOp ));
    switch( op )
        {
        case MaximizeOp:
        case HMaximizeOp: // partial maximizing: stage F2; for now the whole area
        case VMaximizeOp:
            server->maximize( d->view, !d->view->maximized );
            break;
        case NoOp:
            break;
        case RestoreOp:
            server->maximize( d->view, false );
            break;
        case MinimizeOp:
            server->minimize( d->view );
            break;
        case MoveOp:
        case UnrestrictedMoveOp:
            server->beginInteractive( d->view, true, 0 );
            break;
        case ResizeOp:
        case UnrestrictedResizeOp:
            server->beginInteractive( d->view, false, WLR_EDGE_RIGHT | WLR_EDGE_BOTTOM );
            break;
        case CloseOp:
            closeWindow();
            break;
        case KeepAboveOp:
            server->setKeepAbove( d->view, !d->view->keepAbove());
            break;
        case OnAllDesktopsOp:
            server->setViewDesktop( d->view, d->view->isOnAllDesktops()
                ? server->currentDesktop( server->screenOf( d->view )) : -1 );
            break;
        case KeepBelowOp:
            server->setKeepBelow( d->view, !d->view->keepBelow());
            break;
        case OperationsOp:
            {
            wlr_box g = d->view->geometry();
            server->showWindowMenu( d->view, g.x, g.y );
            break;
            }
        default:
            break; // desktops, shade, keep above/below, fullscreen: later stages
        }
    }

void DecoBridge::setMask( const QRegion&, int )
    {
    // rounded corners: the scene has no shapes; what the decoration paints
    // outside its mask stays visible (to do: an alpha channel from the mask)
    }

bool DecoBridge::isPreview() const
    {
    return false;
    }

QRect DecoBridge::geometry() const
    {
    return d->frameRect();
    }

QRect DecoBridge::iconGeometry() const
    {
    return QRect();
    }

QRegion DecoBridge::unobscuredRegion( const QRegion& r ) const
    {
    return r;
    }

QWidget* DecoBridge::workspaceWidget() const
    {
    return QApplication::desktop();
    }

WId DecoBridge::windowId() const
    {
    return d->view->id;
    }

void DecoBridge::closeWindow()
    {
    wlr_xdg_toplevel_send_close( d->view->toplevel );
    }

void DecoBridge::maximize( MaximizeMode mode )
    {
    d->view->server->maximize( d->view, mode != MaximizeRestore );
    }

void DecoBridge::minimize()
    {
    d->view->server->minimize( d->view );
    }

void DecoBridge::showContextHelp()
    {
    }

void DecoBridge::setDesktop( int desktop )
    {
    d->view->server->setViewDesktop( d->view, desktop );
    }

void DecoBridge::titlebarDblClickOperation()
    {
    // KWin's Options: TitlebarDoubleClickCommand (default Maximize); the
    // others (shade, lower, ...) come with stage F2
    KConfig* config = KGlobal::config();
    config->setGroup( "Windows" );
    QString command = config->readEntry( "TitlebarDoubleClickCommand", "Maximize" );
    if( command.startsWith( "Maximize" ))
        performWindowOperation( MaximizeOp );
    else if( command == "Minimize" )
        performWindowOperation( MinimizeOp );
    else if( command == "Close" )
        performWindowOperation( CloseOp );
    }

void DecoBridge::titlebarMouseWheelOperation( int )
    {
    }

void DecoBridge::setShade( bool )
    {
    }

void DecoBridge::setKeepAbove( bool on )
    {
    d->view->server->setKeepAbove( d->view, on );
    }

void DecoBridge::setKeepBelow( bool on )
    {
    d->view->server->setKeepBelow( d->view, on );
    }

int DecoBridge::currentDesktop() const
    {
    return d->view->server->currentDesktop( d->view->server->screenOf( d->view ));
    }

QWidget* DecoBridge::initialParentWidget() const
    {
    return NULL;
    }

Qt::WFlags DecoBridge::initialWFlags() const
    {
    // a top-level without a frame of its own: Qt's internal platform hands
    // it to the compositor as it is
    return Qt::WStyle_Customize | Qt::WStyle_NoBorder | Qt::WResizeNoErase | Qt::WRepaintNoErase;
    }

void DecoBridge::helperShowHide( bool )
    {
    }

void DecoBridge::grabXServer( bool )
    {
    }

} // namespace
