/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#include "server.h"
#include "internal.h"
#include "decoration.h"
#include "windowmenu.h"
#include "wltabbox.h"
#include "kde3-shell-v1-protocol.h"
#include "kde3wm.h"

#include <qapplication.h>
#include <kconfig.h>
#include <kglobal.h>
#include <klocale.h>
#include <qdir.h>
#include <qeventloop.h>
#include <qfile.h>
#include <qimage.h>
#include <qsocketnotifier.h>
#include <qstringlist.h>
#include <qvaluelist.h>

#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace KWinWayland
{

// ---------------------------------------------------------------- Output

Output::Output( Server* s, wlr_output* o )
    : server( s ), output( o ), scene_output( 0 ), background( 0 )
    {
    frame_l.connect( &o->events.frame, this, &Output::frame );
    request_state_l.connect( &o->events.request_state, this, &Output::requestState );
    destroy_l.connect( &o->events.destroy, this, &Output::destroy );
    }

Output::~Output()
    {
    if( background != NULL )
        wlr_scene_node_destroy( &background->node );
    frame_l.disconnect();
    request_state_l.disconnect();
    destroy_l.disconnect();
    }

void Output::frame( void* )
    {
    if( !shot.isEmpty())
        {
        server->takeShot( this );
        }
    else
        wlr_scene_output_commit( scene_output, NULL );
    timespec now;
    clock_gettime( CLOCK_MONOTONIC, &now );
    wlr_scene_output_send_frame_done( scene_output, &now );
    }

// the nested backends ask for a new size when their window is resized
void Output::requestState( void* data )
    {
    const wlr_output_event_request_state* event = static_cast< const wlr_output_event_request_state* >( data );
    wlr_output_commit_state( output, event->state );
    updateBackground();
    // another size (a nested backend's window resized): the layout changed
    server->outputsChanged();
    server->updateWorkAreas();
    }

// KDE 3's default desktop colour, under the windows of the output
void Output::updateBackground()
    {
    wlr_box box;
    wlr_output_layout_get_box( server->output_layout, output, &box );
    if( background == NULL )
        {
        static const float color[ 4 ] = { 0x30 / 255.0f, 0x5a / 255.0f, 0x8c / 255.0f, 1.0f };
        background = wlr_scene_rect_create( server->background_tree, box.width, box.height, color );
        wlr_scene_node_lower_to_bottom( &background->node ); // below a desktop window
        }
    wlr_scene_rect_set_size( background, box.width, box.height );
    wlr_scene_node_set_position( &background->node, box.x, box.y );
    }

void Output::destroy( void* )
    {
    server->outputDestroyed( this );
    }

// ---------------------------------------------------------------- View

View::View( Server* s, wlr_xdg_toplevel* t )
    : id( 0 ), server( s ), toplevel( t ), frame( 0 ), tree( 0 ), xdg_decoration( 0 ), ssd( false ),
      decoration( 0 ), maximized( false ), last_w( 0 ), last_h( 0 ), last_gx( 0 ), last_gy( 0 ), k3( 0 ), k3_has_position( false ),
      k3_x( 0 ), k3_y( 0 ), k3_type( 0 ), k3_states( 0 ), desktop( 1 ), keep_above( false ), keep_below( false ),
      x( 0 ), y( 0 ), mapped( false ),
      minimized( false ), has_restore( false ), home_has_restore( false ), home_maximized( false ),
      home_fullscreen( false ), home_user_moved( false ), pending_move_x( 0 ), pending_move_y( 0 ),
      pending_edges( 0 )
    {
    memset( &restore, 0, sizeof( restore ));
    memset( k3_strut, 0, sizeof( k3_strut ));
    frame = wlr_scene_tree_create( server->windows_tree );
    frame->node.data = this;
    tree = wlr_scene_xdg_surface_create( frame, t->base );
    tree->node.data = this;
    t->base->data = tree; // the parent of its popups
    wlr_scene_node_set_enabled( &frame->node, false ); // shown when mapped
    map_l.connect( &t->base->surface->events.map, this, &View::map );
    unmap_l.connect( &t->base->surface->events.unmap, this, &View::unmap );
    commit_l.connect( &t->base->surface->events.commit, this, &View::commit );
    destroy_l.connect( &t->events.destroy, this, &View::destroy );
    move_l.connect( &t->events.request_move, this, &View::requestMove );
    resize_l.connect( &t->events.request_resize, this, &View::requestResize );
    maximize_l.connect( &t->events.request_maximize, this, &View::requestMaximize );
    fullscreen_l.connect( &t->events.request_fullscreen, this, &View::requestFullscreen );
    minimize_l.connect( &t->events.request_minimize, this, &View::requestMinimize );
    title_l.connect( &t->events.set_title, this, &View::setTitle );
    }

View::~View()
    {
    if( k3 != NULL )
        wl_resource_set_user_data( k3, NULL ); // the client may keep it, inert
    delete decoration;
    wlr_scene_node_destroy( &frame->node );
    }

QString View::title() const
    {
    return QString::fromUtf8( toplevel->title ? toplevel->title : "" );
    }

QString View::appId() const
    {
    return QString::fromUtf8( toplevel->app_id ? toplevel->app_id : "" );
    }

wlr_box View::geometry() const
    {
    wlr_box b = toplevel->base->geometry;
    b.x = x + b.x;
    b.y = y + b.y;
    return b;
    }

void View::setPosition( int nx, int ny )
    {
    x = nx;
    y = ny;
    wlr_scene_node_set_position( &frame->node, x, y );
    if( decoration != NULL )
        decoration->layout();
    sendGeometry();
    }

void View::frameExtents( int& left, int& top, int& right, int& bottom ) const
    {
    left = top = right = bottom = 0;
    if( decoration != NULL )
        decoration->borders( left, right, top, bottom );
    }

void View::sendGeometry()
    {
    if( k3 == NULL || !mapped )
        return;
    wlr_box g = geometry();
    int l, t, r, b;
    frameExtents( l, t, r, b );
    kde3_toplevel_v1_send_geometry( k3, g.x, g.y, g.width, g.height, l, t, r, b );
    }

void View::sendStates()
    {
    if( k3 == NULL )
        return;
    uint32_t s = k3_states & ~( KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE | KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW
        | KDE3_TOPLEVEL_V1_STATE_STICKY );
    if( isOnAllDesktops())
        s |= KDE3_TOPLEVEL_V1_STATE_STICKY;
    if( keep_above )
        s |= KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE;
    if( keep_below )
        s |= KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW;
    kde3_toplevel_v1_send_states( k3, s );
    }

void View::requestPosition( int fx, int fy )
    {
    k3_has_position = true;
    k3_x = fx;
    k3_y = fy;
    if( !mapped || maximized || toplevel->current.fullscreen || server->isGrabbed( this ))
        return; // the placement takes it when the window maps
    int l, t, r, b;
    frameExtents( l, t, r, b );
    const wlr_box& g = toplevel->base->geometry;
    int from = server->screenOf( this );
    setPosition( fx + l - g.x, fy + t - g.y );
    server->log( "MOVED %d %d,%d (application)", id, fx, fy );
    server->viewScreenChanged( this, from );
    if( hasStrut())
        server->updateWorkAreas();
    }

void View::setGeometry( const wlr_box& b )
    {
    const wlr_box& g = toplevel->base->geometry;
    setPosition( b.x - g.x, b.y - g.y );
    wlr_xdg_toplevel_set_size( toplevel, b.width, b.height );
    }

void View::map( void* )
    {
    mapped = true;
    last_gx = toplevel->base->geometry.x;
    last_gy = toplevel->base->geometry.y;
    server->viewMapped( this );
    }

void View::unmap( void* )
    {
    mapped = false;
    server->viewUnmapped( this );
    }

void View::commit( void* )
    {
    if( toplevel->base->initial_commit )
        {
        // the client chooses its size; Alt+drag and the edges change it later
        wlr_xdg_toplevel_set_wm_capabilities( toplevel,
            WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE | WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN
            | WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE );
        wlr_xdg_toplevel_set_size( toplevel, 0, 0 );
        configureDecorationMode();
        return;
        }
    // the window geometry is the window (KWin's client area), the rest of
    // the surface the client's shadows: when the client moves it in its
    // surface, the window stays where it is.  Chrome and GTK drop their
    // shadows when maximized: the window at the work area's corner moved
    // by the old shadow (a strip right and bottom), and back again when
    // restored (+16,+10 each time)
    const wlr_box& sg = toplevel->base->geometry;
    if( mapped && ( sg.x != last_gx || sg.y != last_gy ))
        setPosition( x + last_gx - sg.x, y + last_gy - sg.y );
    last_gx = sg.x;
    last_gy = sg.y;
    // a resize from the left or top edge keeps the opposite edge in place:
    // the position follows the size the client really took
    if( pending_edges != 0 )
        {
        const wlr_box& g = toplevel->base->geometry;
        int nx = x, ny = y;
        if( pending_edges & WLR_EDGE_LEFT )
            nx = pending_move_x - g.width - g.x;
        if( pending_edges & WLR_EDGE_TOP )
            ny = pending_move_y - g.height - g.y;
        setPosition( nx, ny );
        }
    const wlr_box& g = toplevel->base->geometry;
    if( g.width != last_w || g.height != last_h )
        {
        last_w = g.width;
        last_h = g.height;
        if( decoration != NULL )
            decoration->layout();
        sendGeometry();
        if( mapped )
            {
            wlr_box b = geometry();
            server->log( "SIZE %d %d,%d %dx%d", id, b.x, b.y, b.width, b.height );
            }
        }
    }

void View::configureDecorationMode()
    {
    if( xdg_decoration == NULL || !toplevel->base->initialized )
        return;
    // KWin decorates when it can, except a window that asks for client side
    // (X11: KWin honours _MOTIF_WM_HINTS without decorations: Qt 3's
    // windows without a frame ask so, a toolkit that draws its own too);
    // without decorations the client's wish (client side if none)
    wlr_xdg_toplevel_decoration_v1_mode mode = server->decorations != NULL
            && xdg_decoration->requested_mode != WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
        ? WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE
        : xdg_decoration->requested_mode != WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_NONE
            ? xdg_decoration->requested_mode : WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
    wlr_xdg_toplevel_decoration_v1_set_mode( xdg_decoration, mode );
    ssd = mode == WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
    if( mapped )
        updateDecoration();
    }

void View::setXdgDecoration( wlr_xdg_toplevel_decoration_v1* d )
    {
    xdg_decoration = d;
    deco_mode_l.connect( &d->events.request_mode, this, &View::decorationRequestMode );
    deco_destroy_l.connect( &d->events.destroy, this, &View::decorationDestroy );
    configureDecorationMode();
    }

void View::decorationRequestMode( void* )
    {
    configureDecorationMode();
    }

void View::decorationDestroy( void* )
    {
    deco_mode_l.disconnect();
    deco_destroy_l.disconnect();
    xdg_decoration = NULL;
    ssd = false;
    if( mapped )
        updateDecoration();
    }

bool View::hasStrut() const
    {
    return k3_strut[ 0 ] > 0 || k3_strut[ 3 ] > 0 || k3_strut[ 6 ] > 0 || k3_strut[ 9 ] > 0;
    }

bool View::isDesktop() const
    {
    return k3_type == KDE3_TOPLEVEL_V1_WINDOW_TYPE_DESKTOP;
    }

bool View::isDock() const
    {
    return k3_type == KDE3_TOPLEVEL_V1_WINDOW_TYPE_DOCK;
    }

void View::updateDecoration()
    {
    // a splash screen has no decoration (KWin: NET::Splash)
    bool want = mapped && ssd && server->decorations != NULL && !toplevel->scheduled.fullscreen
        && k3_type != KDE3_TOPLEVEL_V1_WINDOW_TYPE_SPLASH && !isSpecial()
        && k3_type != KDE3_TOPLEVEL_V1_WINDOW_TYPE_NOTIFICATION;
    if( want && decoration == NULL )
        {
        decoration = new Decoration( this, server->decorations );
        if( !decoration->valid())
            {
            delete decoration;
            decoration = NULL;
            }
        else
            decoration->show();
        }
    else if( !want && decoration != NULL )
        {
        delete decoration;
        decoration = NULL;
        }
    }

void View::destroy( void* )
    {
    deco_mode_l.disconnect();
    deco_destroy_l.disconnect();
    map_l.disconnect();
    unmap_l.disconnect();
    commit_l.disconnect();
    destroy_l.disconnect();
    move_l.disconnect();
    resize_l.disconnect();
    maximize_l.disconnect();
    fullscreen_l.disconnect();
    minimize_l.disconnect();
    title_l.disconnect();
    server->viewDestroyed( this );
    }

void View::requestMove( void* )
    {
    server->beginInteractive( this, true, 0 );
    }

void View::requestResize( void* data )
    {
    const wlr_xdg_toplevel_resize_event* event = static_cast< const wlr_xdg_toplevel_resize_event* >( data );
    server->beginInteractive( this, false, event->edges );
    }

void View::requestMaximize( void* )
    {
    if( !toplevel->base->initialized )
        return;
    server->maximize( this, toplevel->requested.maximized );
    }

void View::requestFullscreen( void* )
    {
    if( !toplevel->base->initialized )
        return;
    server->fullscreen( this, toplevel->requested.fullscreen );
    }

void View::requestMinimize( void* )
    {
    server->minimize( this );
    }

void View::setTitle( void* )
    {
    if( mapped )
        server->log( "TITLE %d %s", id, title().utf8().data());
    if( decoration != NULL )
        decoration->deco->captionChange();
    }

// ---------------------------------------------------------------- Popup

Popup::Popup( Server* s, wlr_xdg_popup* p )
    : server( s ), popup( p )
    {
    wlr_xdg_surface* parent = wlr_xdg_surface_try_from_wlr_surface( p->parent );
    wlr_scene_tree* parent_tree = parent ? static_cast< wlr_scene_tree* >( parent->data ) : NULL;
    if( parent_tree != NULL )
        p->base->data = wlr_scene_xdg_surface_create( parent_tree, p->base );
    commit_l.connect( &p->base->surface->events.commit, this, &Popup::commit );
    map_l.connect( &p->base->surface->events.map, this, &Popup::map );
    unmap_l.connect( &p->base->surface->events.unmap, this, &Popup::unmap );
    destroy_l.connect( &p->events.destroy, this, &Popup::destroy );
    }

void Popup::map( void* )
    {
    server->popupMapped( this );
    }

void Popup::unmap( void* )
    {
    server->popupGone( this );
    }

void Popup::commit( void* )
    {
    if( !popup->base->initial_commit )
        return;
    // keep the popup on the output of its toplevel (in toplevel coordinates)
    wlr_xdg_surface* root = popup->base;
    while( root->role == WLR_XDG_SURFACE_ROLE_POPUP && root->popup->parent != NULL )
        {
        wlr_xdg_surface* parent = wlr_xdg_surface_try_from_wlr_surface( root->popup->parent );
        if( parent == NULL )
            break;
        root = parent;
        }
    View* v = NULL;
    if( root->role == WLR_XDG_SURFACE_ROLE_TOPLEVEL )
        {
        wlr_scene_tree* t = static_cast< wlr_scene_tree* >( root->data );
        if( t != NULL )
            v = static_cast< View* >( t->node.data );
        }
    if( v != NULL )
        {
        wlr_box area = server->outputArea( v );
        area.x -= v->x;
        area.y -= v->y;
        wlr_xdg_popup_unconstrain_from_box( popup, &area );
        }
    wlr_xdg_surface_schedule_configure( popup->base );
    }

void Popup::destroy( void* )
    {
    commit_l.disconnect();
    map_l.disconnect();
    unmap_l.disconnect();
    destroy_l.disconnect();
    server->popupGone( this );
    server->popupDestroyed( this );
    }

// ---------------------------------------------------------------- Keyboard

Keyboard::Keyboard( Server* s, wlr_keyboard* k, bool configure )
    : server( s ), keyboard( k )
    {
    if( configure )
        {
        // the layout from $XKB_DEFAULT_RULES/MODEL/LAYOUT/VARIANT/OPTIONS
        // (kxkbrc in a later stage)
        xkb_context* ctx = xkb_context_new( XKB_CONTEXT_NO_FLAGS );
        xkb_keymap* keymap = xkb_keymap_new_from_names( ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS );
        wlr_keyboard_set_keymap( k, keymap );
        xkb_keymap_unref( keymap );
        xkb_context_unref( ctx );
        // KDE's defaults (kcmkeyboard: delay 600 ms, 25/s)
        wlr_keyboard_set_repeat_info( k, 25, 600 );
        }
    modifiers_l.connect( &k->events.modifiers, this, &Keyboard::modifiers );
    key_l.connect( &k->events.key, this, &Keyboard::key );
    destroy_l.connect( &k->base.events.destroy, this, &Keyboard::destroy );
    wlr_seat_set_keyboard( server->seat, k );
    }

Keyboard::~Keyboard()
    {
    modifiers_l.disconnect();
    key_l.disconnect();
    destroy_l.disconnect();
    }

void Keyboard::modifiers( void* )
    {
    server->internalModifiers( keyboard );
    wlr_seat_set_keyboard( server->seat, keyboard );
    wlr_seat_keyboard_notify_modifiers( server->seat, &keyboard->modifiers );
    }

void Keyboard::key( void* data )
    {
    const wlr_keyboard_key_event* event = static_cast< const wlr_keyboard_key_event* >( data );
    uint32_t keycode = event->keycode + 8; // evdev -> xkb
    const xkb_keysym_t* syms;
    int nsyms = xkb_state_key_get_syms( keyboard->xkb_state, keycode, &syms );
    uint32_t mods = wlr_keyboard_get_modifiers( keyboard );
    bool pressed = event->state == WL_KEYBOARD_KEY_STATE_PRESSED;
    // a move or resize from the window menu holds the keyboard, and so
    // does the TabBox while it is up
    for( int i = 0; i < nsyms; ++i )
        if( server->interactiveKey( syms[ i ], pressed ) || server->tabBoxKey( syms[ i ], pressed ))
            return;
    // a menu of KWin's has the keyboard while it is open (X11: KWin's grab);
    // the client keeps its focus, it only gets no keys meanwhile
    InternalWindow* target = server->keyboardTarget();
    if( target != NULL )
        {
        qt3_internal_keyboard_key( event->keycode, pressed );
        return;
        }
    bool handled = false;
    if( pressed )
        {
        for( int i = 0; i < nsyms && !handled; ++i )
            handled = server->handleShortcut( mods, syms[ i ] );
        }
    if( !handled )
        {
        wlr_seat_set_keyboard( server->seat, keyboard );
        wlr_seat_keyboard_notify_key( server->seat, event->time_msec, event->keycode, event->state );
        }
    }

void Keyboard::destroy( void* )
    {
    server->keyboardDestroyed( this );
    }

// ---------------------------------------------------------------- Server

Server::Server()
    : display( 0 ), backend( 0 ), session( 0 ), renderer( 0 ), allocator( 0 ), scene( 0 ),
      background_tree( 0 ), windows_tree( 0 ),
      scene_layout( 0 ), output_layout( 0 ), xdg_shell( 0 ), cursor( 0 ), cursor_mgr( 0 ),
      seat( 0 ), virtual_keyboard( 0 ), socket( 0 ), notifier( 0 ), control_notifier( 0 ),
      control_fd( -1 ), next_id( 1 ), grab_mode( GrabNone ), grab_view( 0 ), active_view( 0 ), grab_x( 0 ),
      grab_y( 0 ), grab_edges( 0 ), virtual_keyboard_mgr( 0 )
    {
    pending_move_view = NULL;
    profile_layout = false;
    pending_x = pending_y = 0;
    grab_by_click = false;
    keyboard_internal = NULL;
    tabbox = NULL;
    tabbox_active = false;
    tabbox_current = NULL;
    below_tree = dock_tree = above_tree = NULL;
    window_menu = NULL;
    internals = NULL;
    kde3wm = NULL;
    decorations = NULL;
    xdg_decoration_mgr = NULL;
    kde3_shell = NULL;
    memset( &grab_geometry, 0, sizeof( grab_geometry ));
    outputs.setAutoDelete( true );
    keyboards.setAutoDelete( false );
    }

void Server::shutdown()
    {
    delete window_menu; // Qt widgets: while Qt runs
    window_menu = NULL;
    delete tabbox;
    tabbox = NULL;
    delete kde3wm; // its resources inert, before the clients go
    kde3wm = NULL;
    if( display != NULL )
        wl_display_destroy_clients( display );
    delete decorations;
    decorations = NULL;
    delete internals;
    internals = NULL;
    }

Server::~Server()
    {
    delete kde3wm;
    kde3wm = NULL;
    if( display != NULL )
        wl_display_destroy_clients( display );
    // wlroots asserts that nobody listens any more when an object goes away
    new_output_l.disconnect();
    new_input_l.disconnect();
    new_virtual_keyboard_l.disconnect();
    new_toplevel_l.disconnect();
    new_popup_l.disconnect();
    cursor_motion_l.disconnect();
    cursor_motion_absolute_l.disconnect();
    cursor_button_l.disconnect();
    cursor_axis_l.disconnect();
    cursor_frame_l.disconnect();
    request_cursor_l.disconnect();
    request_selection_l.disconnect();
    request_primary_selection_l.disconnect();
    new_toplevel_decoration_l.disconnect();
    delete window_menu;
    window_menu = NULL;
    delete decorations;
    decorations = NULL;
    delete internals;
    internals = NULL;
    keyboards.setAutoDelete( true );
    keyboards.clear();
    if( virtual_keyboard != NULL )
        {
        wlr_keyboard* k = virtual_keyboard->keyboard;
        delete virtual_keyboard;
        wlr_keyboard_finish( k );
        delete k;
        }
    if( cursor_mgr != NULL )
        wlr_xcursor_manager_destroy( cursor_mgr );
    if( cursor != NULL )
        wlr_cursor_destroy( cursor );
    outputs.clear();
    if( backend != NULL )
        wlr_backend_destroy( backend );
    if( scene != NULL )
        wlr_scene_node_destroy( &scene->tree.node );
    if( allocator != NULL )
        wlr_allocator_destroy( allocator );
    if( renderer != NULL )
        wlr_renderer_destroy( renderer );
    if( display != NULL )
        wl_display_destroy( display );
    }

void Server::log( const char* fmt, ... )
    {
    va_list ap;
    va_start( ap, fmt );
    fprintf( stderr, "KWL: " );
    vfprintf( stderr, fmt, ap );
    fprintf( stderr, "\n" );
    va_end( ap );
    }

uint32_t Server::now() const
    {
    timespec t;
    clock_gettime( CLOCK_MONOTONIC, &t );
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
    }

bool Server::start()
    {
    display = wl_display_create();
    wl_event_loop* loop = wl_display_get_event_loop( display );
    backend = wlr_backend_autocreate( loop, &session );
    if( backend == NULL )
        {
        log( "ERROR cannot create the wlroots backend" );
        return false;
        }
    renderer = wlr_renderer_autocreate( backend );
    if( renderer == NULL )
        {
        log( "ERROR cannot create the renderer" );
        return false;
        }
    wlr_renderer_init_wl_display( renderer, display );
    allocator = wlr_allocator_autocreate( backend, renderer );
    if( allocator == NULL )
        {
        log( "ERROR cannot create the allocator" );
        return false;
        }

    wlr_compositor_create( display, 6, renderer );
    wlr_subcompositor_create( display );
    wlr_data_device_manager_create( display );
    wlr_primary_selection_v1_device_manager_create( display );
    wlr_viewporter_create( display );

    output_layout = wlr_output_layout_create( display );
    wlr_xdg_output_manager_v1_create( display, output_layout );
    // screenshots (ksnapshot, grim) for now without asking: stage F5
    // limits them to privileged clients
    wlr_screencopy_manager_v1_create( display );
    // (the standard one: ext-image-copy-capture of an output; Qt's
    // QPixmap::grabWindow() on Wayland)
    wlr_ext_image_copy_capture_manager_v1_create( display, 1 );
    wlr_ext_output_image_capture_source_manager_v1_create( display, 1 );
    virtual_keyboard_mgr = wlr_virtual_keyboard_manager_v1_create( display );
    new_virtual_keyboard_l.connect( &virtual_keyboard_mgr->events.new_virtual_keyboard, this,
        &Server::newVirtualKeyboard );

    new_output_l.connect( &backend->events.new_output, this, &Server::newOutput );

    scene = wlr_scene_create();
    scene_layout = wlr_scene_attach_output_layout( scene, output_layout );
    background_tree = wlr_scene_tree_create( &scene->tree );
    below_tree = wlr_scene_tree_create( &scene->tree );
    windows_tree = wlr_scene_tree_create( &scene->tree );
    dock_tree = wlr_scene_tree_create( &scene->tree );
    above_tree = wlr_scene_tree_create( &scene->tree );

    xdg_shell = wlr_xdg_shell_create( display, 6 );
    new_toplevel_l.connect( &xdg_shell->events.new_toplevel, this, &Server::newToplevel );
    new_popup_l.connect( &xdg_shell->events.new_popup, this, &Server::newPopup );
    kde3wm = new Kde3Wm( this );
    xdg_decoration_mgr = wlr_xdg_decoration_manager_v1_create( display );
    new_toplevel_decoration_l.connect( &xdg_decoration_mgr->events.new_toplevel_decoration, this,
        &Server::newToplevelDecoration );

    cursor = wlr_cursor_create();
    wlr_cursor_attach_output_layout( cursor, output_layout );
    const char* theme = getenv( "XCURSOR_THEME" );
    const char* size = getenv( "XCURSOR_SIZE" );
    cursor_mgr = wlr_xcursor_manager_create( theme, size ? atoi( size ) : 24 );
    cursor_motion_l.connect( &cursor->events.motion, this, &Server::cursorMotion );
    cursor_motion_absolute_l.connect( &cursor->events.motion_absolute, this, &Server::cursorMotionAbsolute );
    cursor_button_l.connect( &cursor->events.button, this, &Server::cursorButton );
    cursor_axis_l.connect( &cursor->events.axis, this, &Server::cursorAxis );
    cursor_frame_l.connect( &cursor->events.frame, this, &Server::cursorFrame );

    new_input_l.connect( &backend->events.new_input, this, &Server::newInput );
    seat = wlr_seat_create( display, "seat0" );
    request_cursor_l.connect( &seat->events.request_set_cursor, this, &Server::requestCursor );
    request_selection_l.connect( &seat->events.request_set_selection, this, &Server::requestSelection );
    request_primary_selection_l.connect( &seat->events.request_set_primary_selection, this,
        &Server::requestPrimarySelection );

    socket = wl_display_add_socket_auto( display );
    if( socket == NULL )
        {
        log( "ERROR cannot create the Wayland socket" );
        return false;
        }
    if( !wlr_backend_start( backend ))
        {
        log( "ERROR cannot start the backend" );
        return false;
        }
    setenv( "WAYLAND_DISPLAY", socket, true );
    // the outputs of the backend are there now: Qt can learn the layout
    wl_event_loop_dispatch( loop, 0 );
    return true;
    }

bool Server::installInternalPlatform()
    {
    if( !InternalWindows::available())
        {
        log( "NOTE Qt has no internal platform: no decorations, no own windows" );
        return false;
        }
    wlr_box box;
    wlr_output_layout_get_box( output_layout, NULL, &box );
    internals = new InternalWindows( this );
    if( !internals->install( box.x + box.width, box.y + box.height ))
        {
        delete internals;
        internals = NULL;
        return false;
        }
    return true;
    }

// kde3-shell v1: its presence says that KWin draws the decorations
static void kde3ShellDestroy( wl_client*, wl_resource* resource )
    {
    wl_resource_destroy( resource );
    }

static View* k3View( wl_resource* resource )
    {
    return static_cast< View* >( wl_resource_get_user_data( resource ));
    }

static void k3Destroy( wl_client*, wl_resource* resource )
    {
    wl_resource_destroy( resource );
    }

static void k3SetPosition( wl_client*, wl_resource* resource, int32_t x, int32_t y )
    {
    View* v = k3View( resource );
    if( v != NULL )
        v->requestPosition( x, y );
    }

static void k3SetWindowType( wl_client*, wl_resource* resource, uint32_t type )
    {
    View* v = k3View( resource );
    if( v != NULL )
        v->k3_type = type;
    }

static void k3SetStates( wl_client*, wl_resource* resource, uint32_t states )
    {
    View* v = k3View( resource );
    if( v == NULL )
        return;
    const uint32_t old = v->k3_states;
    v->k3_states = states;
    if( !v->mapped )
        return; // viewMapped() reads them
    // changed later (KWin::setState() of a mapped window): as KWin follows
    // _NET_WM_STATE changes
    const uint32_t changed = old ^ states;
    if( changed & KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE )
        v->server->setKeepAbove( v, states & KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE );
    if( changed & KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW )
        v->server->setKeepBelow( v, states & KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW );
    if( changed & KDE3_TOPLEVEL_V1_STATE_STICKY )
        v->server->setViewDesktop( v, ( states & KDE3_TOPLEVEL_V1_STATE_STICKY ) ? -1
            : v->server->desktops.current( v->server->screenOf( v )));
    }

static void k3SetStrut( wl_client*, wl_resource* resource, int32_t lw, int32_t ls, int32_t le,
    int32_t rw, int32_t rs, int32_t re, int32_t tw, int32_t ts, int32_t te, int32_t bw, int32_t bs, int32_t be )
    {
    View* v = k3View( resource );
    if( v == NULL )
        return;
    const int s[ 12 ] = { lw, ls, le, rw, rs, re, tw, ts, te, bw, bs, be };
    if( memcmp( s, v->k3_strut, sizeof( s )) == 0 )
        return;
    memcpy( v->k3_strut, s, sizeof( s ));
    v->server->log( "STRUT %d %d %d %d %d", v->id, lw, rw, tw, bw );
    if( v->mapped )
        v->server->updateWorkAreas();
    }

static const struct kde3_toplevel_v1_interface kde3_toplevel_impl =
    { k3Destroy, k3SetPosition, k3SetWindowType, k3SetStates, k3SetStrut };

static void k3ResourceDestroyed( wl_resource* resource )
    {
    View* v = k3View( resource );
    if( v != NULL )
        v->k3 = NULL;
    }

static void kde3ShellGetToplevel( wl_client* client, wl_resource* resource, uint32_t id,
    wl_resource* toplevel_resource )
    {
    wlr_xdg_toplevel* toplevel = wlr_xdg_toplevel_from_resource( toplevel_resource );
    wlr_scene_tree* tree = toplevel != NULL ? static_cast< wlr_scene_tree* >( toplevel->base->data ) : NULL;
    View* v = tree != NULL ? static_cast< View* >( tree->node.data ) : NULL;
    wl_resource* k3 = wl_resource_create( client, &kde3_toplevel_v1_interface,
        wl_resource_get_version( resource ), id );
    if( k3 == NULL )
        {
        wl_client_post_no_memory( client );
        return;
        }
    // one per toplevel: a second one stays inert
    if( v != NULL && v->k3 != NULL )
        v = NULL;
    wl_resource_set_implementation( k3, &kde3_toplevel_impl, v, k3ResourceDestroyed );
    if( v != NULL )
        v->k3 = k3;
    }

static const struct kde3_shell_v1_interface kde3_shell_impl = { kde3ShellDestroy, kde3ShellGetToplevel };

static void kde3ShellBind( wl_client* client, void*, uint32_t version, uint32_t id )
    {
    wl_resource* resource = wl_resource_create( client, &kde3_shell_v1_interface, version, id );
    if( resource == NULL )
        {
        wl_client_post_no_memory( client );
        return;
        }
    wl_resource_set_implementation( resource, &kde3_shell_impl, NULL, NULL );
    }

void Server::loadDecorations()
    {
    if( internals == NULL || getenv( "KWIN_WAYLAND_NO_DECORATIONS" ))
        return;
    new DecoOptions; // KDecoration::options(), for the whole run
    decorations = new Decorations( this );
    if( !decorations->loaded())
        {
        delete decorations;
        decorations = NULL;
        return;
        }
    kde3_shell = wl_global_create( display, &kde3_shell_v1_interface, 4, this, kde3ShellBind );
    }

View* Server::activeView() const
    {
    return active_view;
    }

void Server::newToplevelDecoration( void* data )
    {
    wlr_xdg_toplevel_decoration_v1* d = static_cast< wlr_xdg_toplevel_decoration_v1* >( data );
    wlr_scene_tree* tree = static_cast< wlr_scene_tree* >( d->toplevel->base->data );
    View* v = tree != NULL ? static_cast< View* >( tree->node.data ) : NULL;
    if( v == NULL )
        return;
    v->setXdgDecoration( d );
    }

int Server::quitWhenReadableHandler( int, uint32_t, void* data )
    {
    Server* s = static_cast< Server* >( data );
    s->log( "QUIT %s", s->quit_reason.data());
    qApp->quit();
    return 0;
    }

void Server::quitWhenReadable( int fd, const char* why )
    {
    quit_reason = why;
    wl_event_loop_add_fd( wl_display_get_event_loop( display ), fd, WL_EVENT_READABLE,
        quitWhenReadableHandler, this );
    }

void Server::attachToQt()
    {
    wl_event_loop* loop = wl_display_get_event_loop( display );
    // Qt's event loop drives wlroots' (see server.h)
    notifier = new QSocketNotifier( wl_event_loop_get_fd( loop ), QSocketNotifier::Read, this );
    connect( notifier, SIGNAL( activated( int )), SLOT( dispatch()));
    connect( qApp->eventLoop(), SIGNAL( aboutToBlock()), SLOT( aboutToBlock()));

    const char* control_path = getenv( "KWIN_WAYLAND_CONTROL" );
    if( control_path != NULL && *control_path )
        {
        // O_RDWR: the fifo never reports EOF when a writer goes away
        control_fd = open( control_path, O_RDWR | O_NONBLOCK | O_CLOEXEC );
        if( control_fd < 0 )
            log( "ERROR cannot open KWIN_WAYLAND_CONTROL %s: %s", control_path, strerror( errno ));
        else
            {
            control_notifier = new QSocketNotifier( control_fd, QSocketNotifier::Read, this );
            connect( control_notifier, SIGNAL( activated( int )), SLOT( control()));
            // a keyboard for the test driver, also when there is none
            wlr_keyboard* k = new wlr_keyboard();
            static const wlr_keyboard_impl impl = { "kwin-test-keyboard", NULL };
            wlr_keyboard_init( k, &impl, "kwin-test-keyboard" );
            virtual_keyboard = new Keyboard( this, k );
            updateCapabilities();
            }
        }
    log( "STARTED %s", socket );
    }

void Server::dispatch()
    {
    wl_event_loop_dispatch( wl_display_get_event_loop( display ), 0 );
    }

void Server::aboutToBlock()
    {
    wl_event_loop_dispatch_idle( wl_display_get_event_loop( display ));
    if( kde3wm != NULL )
        kde3wm->flush(); // what changed in this round, to taskbars and pagers
    wl_display_flush_clients( display );
    }

static QString outputId( wlr_output* o );

void Server::newOutput( void* data )
    {
    outputAdded( static_cast< wlr_output* >( data ));
    }

void Server::outputAdded( wlr_output* o )
    {
    if( !test_serial.isEmpty() && o->serial == NULL )
        o->serial = strdup( test_serial.data()); // (wlroots frees it)
    test_serial = QCString();
    wlr_output_init_render( o, allocator, renderer );
    wlr_output_state state;
    wlr_output_state_init( &state );
    wlr_output_state_set_enabled( &state, true );
    wlr_output_mode* mode = wlr_output_preferred_mode( o );
    if( mode != NULL )
        wlr_output_state_set_mode( &state, mode );
    wlr_output_commit_state( o, &state );
    wlr_output_state_finish( &state );

    Output* out = new Output( this, o );
    outputs.append( out );
    wlr_output_layout_output* lo = wlr_output_layout_add_auto( output_layout, o );
    out->scene_output = wlr_scene_output_create( scene, o );
    wlr_scene_output_layout_add_output( scene_layout, lo, out->scene_output );
    out->updateBackground();
    log( "OUTPUT %s %dx%d", o->name, o->width, o->height );
    outputsChanged();
    updateOutputIds();
    }

void Server::outputDestroyed( Output* o )
    {
    log( "OUTPUT GONE %s", o->output->name );
    // out of the scene and the layout now, before the windows move: a
    // surface entering the output during its destroy signal would stay on
    // its bind signal (wlr_output_finish() asserts); wlroots' own listeners
    // may come later
    if( o->scene_output != NULL )
        wlr_scene_output_destroy( o->scene_output );
    o->scene_output = NULL;
    wlr_output_layout_remove( output_layout, o->output );
    outputs.remove( o ); // deletes it
    outputsChanged();
    updateOutputIds();
    }

/*
 The outputs changed (hotplug), KWin's Workspace::updateScreens():
 - a window on an output that moved in the layout (wlroots' automatic
   layout closes the gap of one gone) moves with it;
 - the windows of an output gone go to the first output left, at the same
   place relative to it (kept inside), maximized or full screen there if
   they were, keeping their desktop, and remember their home (the output's
   identity, the place: leaveOutput());
 - an output back: the windows whose home it is go back, unless the user
   moved them meanwhile (returnHome()).
 The desktop and the docks follow the outputs themselves (kdesktop, kicker:
 Qt's QDesktopWidget::resized()).  Zero outputs: nothing moves, the last
 layout stays known.
*/
void Server::outputsChanged()
    {
    applyOutputProfile();
    QMap< QString, wlr_box > boxes;
    for( QPtrListIterator< Output > it( outputs ); it.current(); ++it )
        {
        wlr_box b;
        wlr_output_layout_get_box( output_layout, it.current()->output, &b );
        boxes[ outputId( it.current()->output ) ] = b;
        log( "LAYOUT %s %d,%d %dx%d", it.current()->output->name, b.x, b.y, b.width, b.height );
        }
    if( boxes.isEmpty())
        return;
    const QMap< QString, wlr_box > old = output_boxes;
    output_boxes = boxes;
    wlr_box first;
    wlr_output_layout_get_box( output_layout, outputs.getFirst()->output, &first );
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        {
        View* v = it.current();
        if( !v->mapped || v->isSpecial() || isGrabbed( v ))
            continue; // (the one being moved: where the user takes it)
        // its output in the old layout: the one showing most of it
        wlr_box g = v->geometry();
        QString from;
        long best = 0;
        for( QMap< QString, wlr_box >::ConstIterator o = old.begin(); o != old.end(); ++o )
            {
            wlr_box i, ob = o.data();
            if( !wlr_box_intersection( &i, &g, &ob ))
                continue;
            long area = long( i.width ) * i.height;
            if( area > best )
                {
                best = area;
                from = o.key();
                }
            }
        if( !v->home_id.isEmpty() && boxes.contains( v->home_id ) && v->home_id != from )
            {
            returnHome( v, boxes[ v->home_id ] );
            continue;
            }
        if( from.isEmpty())
            continue;
        if( !boxes.contains( from ))
            {
            leaveOutput( v, from, old[ from ], first );
            continue;
            }
        const wlr_box& was = old[ from ];
        const wlr_box& now = boxes[ from ];
        if( was.x == now.x && was.y == now.y && was.width == now.width && was.height == now.height )
            continue;
        // its output moved in the layout (or has another size): with it
        g.x += now.x - was.x;
        g.y += now.y - was.y;
        if( v->has_restore )
            {
            v->restore.x += now.x - was.x;
            v->restore.y += now.y - was.y;
            }
        placeInside( v, g, now );
        log( "OUTPUTMOVE %d %d,%d", v->id, v->geometry().x, v->geometry().y );
        }
    }

void Server::leaveOutput( View* v, const QString& id, const wlr_box& from, const wlr_box& to )
    {
    wlr_box g = v->geometry();
    if( v->home_id.isEmpty()) // (else it left its home before: that one stays)
        {
        v->home_id = id;
        v->home_geometry = g;
        v->home_geometry.x -= from.x;
        v->home_geometry.y -= from.y;
        v->home_has_restore = v->has_restore;
        v->home_restore = v->restore;
        v->home_restore.x -= from.x;
        v->home_restore.y -= from.y;
        v->home_maximized = v->maximized;
        v->home_fullscreen = v->toplevel->current.fullscreen;
        v->home_user_moved = false;
        }
    g.x += to.x - from.x;
    g.y += to.y - from.y;
    if( v->has_restore )
        {
        v->restore.x += to.x - from.x;
        v->restore.y += to.y - from.y;
        }
    placeInside( v, g, to );
    log( "LEFTOUTPUT %d %s %d,%d", v->id, id.utf8().data(), v->geometry().x, v->geometry().y );
    }

void Server::returnHome( View* v, const wlr_box& output )
    {
    const bool moved = v->home_user_moved;
    const QString id = v->home_id;
    v->home_id = QString::null;
    if( moved )
        {
        log( "HOMEFORGOTTEN %d", v->id );
        return; // the user put it where it is
        }
    if( v->home_has_restore )
        {
        v->restore = v->home_restore;
        v->restore.x += output.x;
        v->restore.y += output.y;
        v->has_restore = true;
        }
    wlr_box g = v->home_geometry;
    g.x += output.x;
    g.y += output.y;
    placeInside( v, g, output );
    log( "HOME %d %s %d,%d", v->id, id.utf8().data(), v->geometry().x, v->geometry().y );
    }

void Server::placeInside( View* v, wlr_box g, const wlr_box& m )
    {
    int l, t, r, b;
    v->frameExtents( l, t, r, b );
    // the frame inside the output: smaller if larger (not below the
    // client's minimum size), else its top left corner inside
    wlr_box f = { g.x - l, g.y - t, g.width + l + r, g.height + t + b };
    const wlr_xdg_toplevel_state& st = v->toplevel->current;
    if( f.width > m.width )
        f.width = QMAX( m.width, st.min_width + l + r );
    if( f.height > m.height )
        f.height = QMAX( m.height, st.min_height + t + b );
    if( f.x + f.width > m.x + m.width )
        f.x = m.x + m.width - f.width;
    if( f.x < m.x )
        f.x = m.x;
    if( f.y + f.height > m.y + m.height )
        f.y = m.y + m.height - f.height;
    if( f.y < m.y )
        f.y = m.y;
    wlr_box c = { f.x + l, f.y + t, f.width - l - r, f.height - t - b };
    wlr_box now = v->geometry();
    if( c.width == now.width && c.height == now.height )
        {
        const wlr_box& sg = v->toplevel->base->geometry;
        v->setPosition( c.x - sg.x, c.y - sg.y );
        }
    else
        v->setGeometry( c );
    refit( v );
    }

// a maximized or full screen window gets that geometry of its output again
void Server::refit( View* v )
    {
    if( v->toplevel->current.fullscreen )
        {
        wlr_box area = outputArea( v );
        wlr_xdg_toplevel_set_size( v->toplevel, area.width, area.height );
        const wlr_box& g = v->toplevel->base->geometry;
        v->setPosition( area.x - g.x, area.y - g.y );
        }
    else if( v->maximized )
        {
        int bl = 0, br = 0, bt = 0, bb = 0;
        if( v->decoration != NULL )
            v->decoration->borders( bl, br, bt, bb );
        wlr_box area = workAreaFor( v );
        wlr_box client = { area.x + bl, area.y + bt, area.width - bl - br, area.height - bt - bb };
        v->setGeometry( client );
        }
    }

// The monitor identity of KDE's display settings (kcontrol/randr,
// displayrc): "SAM-71ea-H4TTB00049" from the EDID (PNP id, product code,
// serial string or number), "connector-DP-5" without one.  The EDID from
// sysfs (the DRM connector card*-<name>).
static QString displayKeyPart( const QString& s )
    {
    QString r;
    for( unsigned int i = 0; i < s.length(); ++i )
        {
        QChar c = s[ i ];
        r += (( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' )
            || c == '.' || c == '-' || c == '_' ) ? c : QChar( '_' );
        }
    return r;
    }

static QString displayKey( wlr_output* o )
    {
    QString fallback = QString::fromLatin1( "connector-" ) + displayKeyPart( QString::fromLatin1( o->name ));
    QDir drm( "/sys/class/drm" );
    QStringList entries = drm.entryList( QString( "card*-%1" ).arg( o->name ));
    if( entries.isEmpty())
        return fallback;
    QFile f( drm.filePath( entries.first() + "/edid" ));
    if( !f.open( IO_ReadOnly ))
        return fallback;
    QByteArray e = f.readAll();
    const unsigned char* d = reinterpret_cast< const unsigned char* >( e.data());
    static const unsigned char header[ 8 ] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
    if( e.size() < 128 || memcmp( d, header, 8 ) != 0 )
        return fallback;
    unsigned int v = ( d[ 8 ] << 8 ) | d[ 9 ];
    char vendor[ 4 ] = { char( '@' + (( v >> 10 ) & 31 )), char( '@' + (( v >> 5 ) & 31 )), char( '@' + ( v & 31 )), 0 };
    unsigned int product = d[ 10 ] | ( d[ 11 ] << 8 );
    unsigned int number = d[ 12 ] | ( d[ 13 ] << 8 ) | ( d[ 14 ] << 16 ) | ( unsigned( d[ 15 ] ) << 24 );
    QString serial;
    for( int i = 54; i + 18 <= 126; i += 18 )
        if( d[ i ] == 0 && d[ i + 1 ] == 0 && d[ i + 3 ] == 0xff )
            {
            QCString text( reinterpret_cast< const char* >( d + i + 5 ), 14 );
            int end = text.find( '\n' );
            serial = QString::fromLatin1( end >= 0 ? text.left( end ) : text ).stripWhiteSpace();
            }
    QString key = displayKeyPart( QString::fromLatin1( vendor )) + QString().sprintf( "-%04x", product );
    if( !serial.isEmpty())
        key += "-" + displayKeyPart( serial );
    else if( number != 0 && number != 0x01010101 )
        key += QString().sprintf( "-%08x", number );
    return key;
    }

/*
 The layout of KDE's display settings (kcontrol's display module, the X11
 session's krandrstartup: displayrc, a profile per set of monitors): the
 profile of the connected monitors places them (Position=x,y) instead of
 wlroots' automatic layout, left to right in the order they came.
*/
void Server::applyOutputProfile()
    {
    // the outputs of the start come before KGlobal's instance (main():
    // outputsChanged() again then)
    if( outputs.isEmpty() || KGlobal::_instance == NULL )
        return;
    QMap< wlr_output*, QString > keys;
    QMap< QString, int > count;
    for( QPtrListIterator< Output > it( outputs ); it.current(); ++it )
        {
        QString k = displayKey( it.current()->output );
        keys[ it.current()->output ] = k;
        count[ k ]++;
        }
    QStringList set;
    for( QMap< wlr_output*, QString >::Iterator it = keys.begin(); it != keys.end(); ++it )
        {
        if( count[ *it ] > 1 ) // the same model without a serial twice: by connector
            *it += "@" + displayKeyPart( QString::fromLatin1( it.key()->name ));
        set.append( *it );
        }
    set.sort();
    KConfig cfg( "displayrc", true, false );
    QString group = "Profile " + set.join( "+" );
    if( !cfg.hasGroup( group ))
        {
        // no profile for these monitors: wlroots' automatic layout again
        // (a monitor of a profile gone: no gap where it was)
        if( profile_layout )
            for( QPtrListIterator< Output > it( outputs ); it.current(); ++it )
                wlr_output_layout_add_auto( output_layout, it.current()->output );
        profile_layout = false;
        return;
        }
    profile_layout = true;
    cfg.setGroup( group );
    for( QMap< wlr_output*, QString >::ConstIterator it = keys.begin(); it != keys.end(); ++it )
        {
        QStringList pos = QStringList::split( ',', cfg.readEntry( *it + ":Position" ));
        if( pos.count() != 2 )
            continue;
        bool okx, oky;
        int x = pos[ 0 ].toInt( &okx ), y = pos[ 1 ].toInt( &oky );
        if( !okx || !oky )
            continue;
        wlr_box b;
        wlr_output_layout_get_box( output_layout, it.key(), &b );
        if( b.x != x || b.y != y )
            {
            wlr_output_layout_add( output_layout, it.key(), x, y );
            log( "PROFILE %s %s %d,%d", it.key()->name, ( *it ).latin1(), x, y );
            }
        }
    }

// KWin's monitor identities (EDID: make, model, serial), else the name
static QString outputId( wlr_output* o )
    {
    if( o->serial != NULL && *o->serial )
        return QString( "%1 %2 %3" ).arg( o->make ? o->make : "" ).arg( o->model ? o->model : "" ).arg( o->serial )
            .simplifyWhiteSpace();
    return QString::fromLatin1( o->name );
    }

void Server::updateOutputIds()
    {
    if( outputs.isEmpty())
        return; // zero outputs: the desktops of the old ones stay known
    QStringList ids, lost, added;
    for( QPtrListIterator< Output > it( outputs ); it.current(); ++it )
        ids.append( outputId( it.current()->output ));
    desktops.setOutputs( ids, &lost, &added );
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        updateVisibility( it.current());
    updateWorkAreas();
    }

void Server::loadDesktopSettings()
    {
    KConfig* c = KGlobal::config();
    KConfigGroupSaver saver( c, "Desktops" );
    int n = QMAX( 1, QMIN( 20, c->readNumEntry( "Number", 4 )));
    desktops.setDesktopCount( n );
    desktops.setIndependent( c->readBoolEntry( "PerMonitor", true ));
    desktop_names.clear();
    for( int i = 1; i <= n; ++i )
        desktop_names.append( c->readEntry( QString( "Name_%1" ).arg( i ), i18n( "Desktop %1" ).arg( i )));
    updateOutputIds();
    log( "DESKTOPS %d%s", n, desktops.independent() ? " per monitor" : "" );
    }

void Server::setDesktopName( int d, const QString& name )
    {
    if( d < 1 || d > numberOfDesktops())
        return;
    desktop_names[ d - 1 ] = name.isEmpty() ? i18n( "Desktop %1" ).arg( d ) : name;
    log( "DESKTOPNAME %d %s", d, desktop_names[ d - 1 ].utf8().data());
    }

void Server::setNumberOfDesktops( int n )
    {
    n = QMAX( 1, QMIN( 20, n ));
    if( n == numberOfDesktops())
        return;
    // the windows of desktops that go: to the last one left (KWin)
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        if( it.current()->desktop > n )
            setViewDesktop( it.current(), n );
    desktops.setDesktopCount( n );
    while( int( desktop_names.count()) < n )
        desktop_names.append( i18n( "Desktop %1" ).arg( desktop_names.count() + 1 ));
    while( int( desktop_names.count()) > n )
        desktop_names.remove( desktop_names.fromLast());
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        updateVisibility( it.current());
    log( "DESKTOPS %d%s", n, desktops.independent() ? " per monitor" : "" );
    }

QString Server::desktopName( int d ) const
    {
    return d >= 1 && d <= int( desktop_names.count()) ? desktop_names[ d - 1 ] : QString::number( d );
    }

int Server::outputIndex( wlr_output* o ) const
    {
    int i = 0;
    for( QPtrListIterator< Output > it( outputs ); it.current(); ++it, ++i )
        if( it.current()->output == o )
            return i;
    return -1;
    }

int Server::screenOf( View* v ) const
    {
    wlr_box g = v->geometry();
    wlr_output* o = wlr_output_layout_output_at( output_layout, g.x + g.width / 2.0, g.y + g.height / 2.0 );
    if( o == NULL )
        o = wlr_output_layout_output_at( output_layout, g.x, g.y );
    int i = o != NULL ? outputIndex( o ) : -1;
    return i >= 0 ? i : desktops.active();
    }

int Server::pointerScreen() const
    {
    wlr_output* o = wlr_output_layout_output_at( output_layout, cursor->x, cursor->y );
    int i = o != NULL ? outputIndex( o ) : -1;
    return i >= 0 ? i : desktops.active();
    }

bool Server::isOnShownDesktop( View* v ) const
    {
    if( v->isOnAllDesktops())
        return true;
    if( !desktops.independent() || desktops.outputCount() < 2 )
        return v->desktop == desktops.activeDesktop();
    return v->desktop == desktops.current( screenOf( v ));
    }

void Server::updateVisibility( View* v )
    {
    if( !v->mapped )
        return;
    bool show = !v->minimized && isOnShownDesktop( v );
    if( show != v->frame->node.enabled )
        log( "VISIBLE %d %d", v->id, show ? 1 : 0 );
    wlr_scene_node_set_enabled( &v->frame->node, show );
    }

// a window gone from view: the most recent one shown on that output gets
// the focus (KWin: activateNextClient)
View* Server::nextShown( int screen, View* except )
    {
    for( QPtrListIterator< View > it( focus_chain ); it.current(); ++it )
        {
        View* v = it.current();
        if( v != except && v->mapped && !v->minimized && !v->isSpecial() && isOnShownDesktop( v )
            && ( screenOf( v ) == screen || !desktops.independent()))
            return v;
        }
    return NULL;
    }

void Server::setCurrentDesktop( int screen, int d )
    {
    if( d < 1 || d > numberOfDesktops())
        return;
    if( !desktops.independent() || desktops.outputCount() < 2 )
        screen = desktops.active();
    desktops.setActive( screen );
    if( !desktops.setCurrent( screen, d ))
        return;
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        updateVisibility( it.current());
    log( "DESKTOP %d %d", screen, d );
    updateWorkAreas();
    View* active = activeView();
    if( active == NULL || !isOnShownDesktop( active ) || ( desktops.independent() && screenOf( active ) != screen ))
        {
        View* next = nextShown( screen, NULL );
        if( next != NULL )
            focusView( next );
        else if( active != NULL && !isOnShownDesktop( active ))
            focusView( NULL );
        }
    }

void Server::setViewDesktop( View* v, int d )
    {
    if( d != -1 && ( d < 1 || d > numberOfDesktops()))
        return;
    if( v->desktop == d )
        return;
    v->desktop = d;
    updateVisibility( v );
    if( v->decoration != NULL )
        v->decoration->deco->desktopChange();
    v->sendStates();
    log( "WINDOWDESKTOP %d %d", v->id, d );
    if( v->hasStrut())
        updateWorkAreas();
    if( v == activeView() && !isOnShownDesktop( v ))
        {
        View* next = nextShown( screenOf( v ), v );
        focusView( next );
        }
    }

void Server::viewScreenChanged( View* v, int from )
    {
    int to = screenOf( v );
    if( !desktops.independent() || from == to || from < 0 )
        return;
    if( v == activeView())
        desktops.setActive( to );
    if( !v->isOnAllDesktops() && v->desktop == desktops.current( from ) && v->desktop != desktops.current( to ))
        setViewDesktop( v, desktops.current( to ));
    else
        updateVisibility( v );
    }

void Server::newInput( void* data )
    {
    wlr_input_device* dev = static_cast< wlr_input_device* >( data );
    switch( dev->type )
        {
        case WLR_INPUT_DEVICE_KEYBOARD:
            keyboards.append( new Keyboard( this, wlr_keyboard_from_input_device( dev )));
            break;
        case WLR_INPUT_DEVICE_POINTER:
            wlr_cursor_attach_input_device( cursor, dev );
            break;
        default:
            break;
        }
    updateCapabilities();
    }

void Server::newVirtualKeyboard( void* data )
    {
    wlr_virtual_keyboard_v1* vk = static_cast< wlr_virtual_keyboard_v1* >( data );
    // the client (wtype) sends its own keymap
    keyboards.append( new Keyboard( this, &vk->keyboard, false ));
    updateCapabilities();
    }

void Server::keyboardDestroyed( Keyboard* k )
    {
    keyboards.removeRef( k );
    delete k;
    updateCapabilities();
    }

void Server::updateCapabilities()
    {
    uint32_t caps = WL_SEAT_CAPABILITY_POINTER;
    if( !keyboards.isEmpty() || virtual_keyboard != NULL )
        caps |= WL_SEAT_CAPABILITY_KEYBOARD;
    wlr_seat_set_capabilities( seat, caps );
    }

void Server::newToplevel( void* data )
    {
    View* v = new View( this, static_cast< wlr_xdg_toplevel* >( data ));
    v->id = next_id++;
    }

void Server::newPopup( void* data )
    {
    new Popup( this, static_cast< wlr_xdg_popup* >( data ));
    }

void Server::popupDestroyed( Popup* p )
    {
    delete p;
    }

static void keyboardEnter( wlr_seat* seat, wlr_surface* surface )
    {
    // (not _notify_: a popup grab keeps the keyboard where it is)
    wlr_keyboard* kb = wlr_seat_get_keyboard( seat );
    if( kb != NULL )
        wlr_seat_keyboard_enter( seat, surface, kb->keycodes, kb->num_keycodes, &kb->modifiers );
    else
        wlr_seat_keyboard_enter( seat, surface, NULL, 0, NULL );
    }

void Server::popupMapped( Popup* p )
    {
    const wlr_box& g = p->popup->base->geometry;
    log( "POPUP MAP %dx%d%s", g.width, g.height, p->popup->seat != NULL ? " grab" : "" );
    if( p->popup->seat == NULL ) // no grab: the keyboard stays
        return;
    keyboardEnter( seat, p->popup->base->surface );
    log( "POPUP KEYBOARD" );
    }

void Server::popupGone( Popup* p )
    {
    if( seat->keyboard_state.focused_surface != p->popup->base->surface )
        return;
    wlr_xdg_popup* parent = wlr_xdg_popup_try_from_wlr_surface( p->popup->parent );
    if( parent != NULL && parent->seat != NULL && parent->base->surface->mapped )
        keyboardEnter( seat, parent->base->surface );
    else if( active_view != NULL && active_view->mapped )
        keyboardEnter( seat, active_view->toplevel->base->surface );
    else
        wlr_seat_keyboard_clear_focus( seat );
    }

wlr_box Server::outputArea( View* v ) const
    {
    wlr_box area;
    memset( &area, 0, sizeof( area ));
    wlr_output* o = NULL;
    if( v != NULL && v->mapped )
        {
        wlr_box g = v->geometry();
        o = wlr_output_layout_output_at( output_layout, g.x + g.width / 2.0, g.y + g.height / 2.0 );
        }
    if( o == NULL )
        o = wlr_output_layout_output_at( output_layout, cursor->x, cursor->y );
    if( o == NULL && !outputs.isEmpty())
        o = outputs.getFirst()->output;
    if( o != NULL )
        wlr_output_layout_get_box( output_layout, o, &area );
    return area;
    }

// KWin's Client::adjustedClientArea() with partial struts: the strip of
// each edge of the layout's box that the strut reserves, in the range it
// spans; a strut intersecting area cuts it on that side
static void applyStrut( const int* s, const wlr_box& root, wlr_box& area )
    {
    if( area.width <= 0 || area.height <= 0 )
        return;
    int left = area.x, top = area.y, right = area.x + area.width - 1, bottom = area.y + area.height - 1;
    for( int edge = 0; edge < 4; ++edge )
        {
        int w = s[ edge * 3 ], start = s[ edge * 3 + 1 ], end = s[ edge * 3 + 2 ];
        if( w <= 0 )
            continue;
        bool full = ( start == 0 && end == 0 ) || end < start; // _NET_WM_STRUT: the whole edge
        wlr_box r;
        if( edge == 0 || edge == 1 ) // left, right: a vertical strip
            {
            r.x = edge == 0 ? root.x : root.x + root.width - w;
            r.width = w;
            r.y = full ? root.y : start;
            r.height = full ? root.height : end - start + 1;
            }
        else // top, bottom
            {
            r.y = edge == 2 ? root.y : root.y + root.height - w;
            r.height = w;
            r.x = full ? root.x : start;
            r.width = full ? root.width : end - start + 1;
            }
        wlr_box cur = { left, top, right - left + 1, bottom - top + 1 }, i;
        if( !wlr_box_intersection( &i, &r, &cur ))
            continue;
        if( edge == 0 )
            left = QMAX( left, r.x + r.width );
        else if( edge == 1 )
            right = QMIN( right, r.x - 1 );
        else if( edge == 2 )
            top = QMAX( top, r.y + r.height );
        else
            bottom = QMIN( bottom, r.y - 1 );
        }
    area.x = left;
    area.y = top;
    area.width = QMAX( 0, right - left + 1 );
    area.height = QMAX( 0, bottom - top + 1 );
    }

wlr_box Server::workArea( int screen, int desktop ) const
    {
    wlr_box area, root;
    memset( &area, 0, sizeof( area ));
    if( screen < 0 || screen >= (int) outputs.count())
        return area;
    wlr_output_layout_get_box( output_layout, const_cast< QPtrList< Output >& >( outputs ).at( screen )->output, &area );
    wlr_output_layout_get_box( output_layout, NULL, &root );
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        {
        View* v = it.current();
        if( v->mapped && !v->minimized && v->hasStrut() && ( v->isOnAllDesktops() || v->desktop == desktop ))
            applyStrut( v->k3_strut, root, area );
        }
    return area;
    }

wlr_box Server::workArea( int desktop ) const
    {
    wlr_box root;
    wlr_output_layout_get_box( output_layout, NULL, &root );
    wlr_box area = root;
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        {
        View* v = it.current();
        if( v->mapped && !v->minimized && v->hasStrut() && ( v->isOnAllDesktops() || v->desktop == desktop ))
            applyStrut( v->k3_strut, root, area );
        }
    return area;
    }

wlr_box Server::workAreaFor( View* v ) const
    {
    int screen = v != NULL && v->mapped ? screenOf( v ) : pointerScreen();
    wlr_box area = workArea( screen, desktops.current( screen ));
    if( area.width <= 0 || area.height <= 0 )
        return outputArea( v );
    return area;
    }

void Server::updateWorkAreas()
    {
    QStringList areas;
    for( int i = 0; i < (int) outputs.count(); ++i )
        {
        wlr_box a = workArea( i, desktops.current( i ));
        areas.append( QString( "%1 %2,%3 %4x%5" ).arg( i ).arg( a.x ).arg( a.y ).arg( a.width ).arg( a.height ));
        }
    if( areas == logged_areas )
        return;
    for( int i = 0; i < (int) areas.count(); ++i )
        if( i >= (int) logged_areas.count() || areas[ i ] != logged_areas[ i ] )
            log( "WORKAREA %s", areas[ i ].latin1());
    logged_areas = areas;
    // maximized windows follow (KWin: checkWorkspacePosition())
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        {
        View* v = it.current();
        if( !v->mapped || !v->maximized || v->toplevel->current.fullscreen )
            continue;
        int bl = 0, br = 0, bt = 0, bb = 0;
        if( v->decoration != NULL )
            v->decoration->borders( bl, br, bt, bb );
        wlr_box area = workAreaFor( v );
        wlr_box client = { area.x + bl, area.y + bt, area.width - bl - br, area.height - bt - bb };
        wlr_box g = v->geometry();
        if( g.x != client.x || g.y != client.y || g.width != client.width || g.height != client.height )
            v->setGeometry( client );
        }
    }

// KWin's placement, the part that needs no rules yet (stage F2): the
// position the application asked for (X11: USPosition), kept on the
// screen; a dialog centred on its main window; a splash centred; the rest
// centred on the output under the pointer, cascaded when that place is
// taken (KWin's Smart placement comes with the rest of F2)
void Server::place( View* v )
    {
    wlr_box area = workAreaFor( NULL );
    const wlr_box& g = v->toplevel->base->geometry;
    int bl, bt, br, bb;
    v->frameExtents( bl, bt, br, bb );
    int fw = g.width + bl + br, fh = g.height + bt + bb; // the frame's size
    int fx, fy; // where the frame goes
    View* parent = NULL;
    if( v->toplevel->parent != NULL )
        {
        wlr_scene_tree* t = static_cast< wlr_scene_tree* >( v->toplevel->parent->base->data );
        parent = t != NULL ? static_cast< View* >( t->node.data ) : NULL;
        if( parent != NULL && !parent->mapped )
            parent = NULL;
        }
    if( v->k3_has_position )
        {
        fx = v->k3_x;
        fy = v->k3_y;
        wlr_output* o = wlr_output_layout_output_at( output_layout, fx + fw / 2.0, fy + fh / 2.0 );
        int screen = o != NULL ? outputIndex( o ) : -1;
        if( screen >= 0 )
            area = workArea( screen, desktops.current( screen ));
        if( area.width <= 0 || area.height <= 0 )
            {
            area = outputArea( NULL );
            if( o != NULL )
                wlr_output_layout_get_box( output_layout, o, &area );
            }
        // a frame wider or taller than its output that fits in the layout
        // (KSnapshot's area selection over all monitors) stays where it
        // asked, as on X11 with several monitors
        wlr_box all;
        wlr_output_layout_get_box( output_layout, NULL, &all );
        if(( fw > area.width || fh > area.height ) && fx >= all.x && fy >= all.y
            && fx + fw <= all.x + all.width && fy + fh <= all.y + all.height )
            area = all;
        log( "PLACE %d %d,%d (application)", v->id, fx, fy );
        }
    else if( parent != NULL && v->k3_type != KDE3_TOPLEVEL_V1_WINDOW_TYPE_SPLASH )
        {
        // KWin: a transient window centred on its main window
        int pl, pt, pr, pb;
        parent->frameExtents( pl, pt, pr, pb );
        wlr_box pg = parent->geometry();
        fx = pg.x - pl + ( pg.width + pl + pr - fw ) / 2;
        fy = pg.y - pt + ( pg.height + pt + pb - fh ) / 2;
        log( "PLACE %d %d,%d (on its main window %d)", v->id, fx, fy, parent->id );
        }
    else
        {
        fx = area.x + ( area.width - fw ) / 2;
        fy = area.y + ( area.height - fh ) / 2;
        if( v->k3_type != KDE3_TOPLEVEL_V1_WINDOW_TYPE_SPLASH )
            for( int i = 0; i < 20; ++i )
                {
                bool taken = false;
                for( QPtrListIterator< View > it( views ); it.current(); ++it )
                    {
                    View* o = it.current();
                    if( o == v || !o->mapped )
                        continue;
                    int ol, ot, orr, ob;
                    o->frameExtents( ol, ot, orr, ob );
                    wlr_box og = o->geometry();
                    if( og.x - ol == fx && og.y - ot == fy )
                        taken = true;
                    }
                if( !taken )
                    break;
                fx += 24;
                fy += 24;
                }
        }
    // KWin keeps windows in the work area: the frame inside, the title bar
    // at least (a window bigger than the area keeps its top left corner in it)
    if( fx + fw > area.x + area.width )
        fx = area.x + area.width - fw;
    if( fy + fh > area.y + area.height )
        fy = area.y + area.height - fh;
    if( fx < area.x )
        fx = area.x;
    if( fy < area.y )
        fy = area.y;
    v->setPosition( fx + bl - g.x, fy + bt - g.y );
    }

void Server::showWindowMenu( View* v, int x, int y )
    {
    if( internals == NULL || v == NULL || v->isSpecial())
        return;
    if( window_menu == NULL )
        window_menu = new WindowMenu( this );
    focusView( v );
    window_menu->show( v, x, y );
    }

static void setLayer( View* v, wlr_scene_tree* layer )
    {
    if( v->isSpecial()) // KWin: desktops and docks keep their layers
        return;
    if( v->frame->node.parent != layer )
        wlr_scene_node_reparent( &v->frame->node, layer );
    wlr_scene_node_raise_to_top( &v->frame->node );
    }

void Server::setKeepAbove( View* v, bool on )
    {
    v->keep_above = on;
    if( on )
        v->keep_below = false;
    setLayer( v, on ? above_tree : v->keep_below ? below_tree : windows_tree );
    if( v->decoration != NULL )
        {
        v->decoration->deco->emitKeepAboveChanged( on );
        if( on )
            v->decoration->deco->emitKeepBelowChanged( false );
        }
    v->sendStates();
    log( "KEEPABOVE %d %d", v->id, on ? 1 : 0 );
    }

void Server::setKeepBelow( View* v, bool on )
    {
    v->keep_below = on;
    if( on )
        v->keep_above = false;
    setLayer( v, on ? below_tree : v->keep_above ? above_tree : windows_tree );
    if( v->decoration != NULL )
        {
        v->decoration->deco->emitKeepBelowChanged( on );
        if( on )
            v->decoration->deco->emitKeepAboveChanged( false );
        }
    v->sendStates();
    log( "KEEPBELOW %d %d", v->id, on ? 1 : 0 );
    }

void Server::beginKeyboardMove( View* v, bool move )
    {
    if( v == NULL || v->maximized )
        return;
    beginInteractive( v, move, move ? 0 : WLR_EDGE_RIGHT | WLR_EDGE_BOTTOM );
    if( grab_mode != GrabNone )
        {
        grab_by_click = true;
        log( "%s %d (keyboard)", move ? "MOVING" : "RESIZING", v->id );
        }
    }

bool Server::interactiveKey( xkb_keysym_t sym, bool pressed )
    {
    if( !grab_by_click || grab_mode == GrabNone || grab_view == NULL )
        return false;
    if( !pressed )
        return true;
    if( sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter || sym == XKB_KEY_space )
        endInteractive( false );
    else if( sym == XKB_KEY_Escape )
        endInteractive( true );
    return true; // the client gets no keys meanwhile
    }

void Server::tabBoxStart( bool forward )
    {
    if( tabbox_active )
        {
        tabBoxStep( forward );
        return;
        }
    // TabBox::createClientList(): the focus chain, the shown windows
    // (minimized ones too; desktops come with the rest of F2)
    tabbox_list.clear();
    // (with desktops: the windows on the desktops shown, as KWin's "shown
    // on their monitors")
    for( QPtrListIterator< View > it( focus_chain ); it.current(); ++it )
        if( it.current()->mapped && !it.current()->isSpecial() && isOnShownDesktop( it.current()))
            tabbox_list.append( it.current());
    if( tabbox_list.isEmpty())
        return;
    tabbox_active = true;
    // KWin starts at the next window (the active one is the first)
    tabbox_current = tabbox_list.getFirst();
    bool stepped = false;
    if( tabbox_current == activeView() || forward == false )
        {
        tabbox_current = NULL;
        tabBoxStep( forward );
        stepped = true;
        }
    if( internals != NULL )
        {
        if( tabbox == NULL )
            tabbox = new WlTabBox( this );
        wlr_box a = outputArea( NULL );
        tabbox->showList( tabbox_list, tabbox_current, QRect( a.x, a.y, a.width, a.height ));
        }
    if( !stepped ) // tabBoxStep() said it
        log( "TABBOX %d", tabbox_current != NULL ? tabbox_current->id : 0 );
    }

void Server::tabBoxStep( bool forward )
    {
    if( tabbox_list.isEmpty())
        return;
    int i = tabbox_current != NULL ? tabbox_list.findRef( tabbox_current ) : -1;
    int n = tabbox_list.count();
    if( i < 0 )
        i = forward ? 1 % n : n - 1;
    else
        i = forward ? ( i + 1 ) % n : ( i + n - 1 ) % n;
    tabbox_current = tabbox_list.at( i );
    if( tabbox != NULL )
        tabbox->setCurrent( tabbox_current );
    log( "TABBOX %d", tabbox_current->id );
    }

void Server::tabBoxEnd()
    {
    tabbox_active = false;
    tabbox_list.clear();
    tabbox_current = NULL;
    if( tabbox != NULL )
        tabbox->hide();
    }

void Server::tabBoxChoose( View* v )
    {
    tabBoxEnd();
    if( v == NULL || !v->mapped )
        return;
    log( "TABBOX CHOOSE %d", v->id );
    activate( v );
    }

void Server::activate( View* v )
    {
    if( v == NULL || !v->mapped )
        return;
    // KWin shows the window's desktop on its output and the window again
    if( !isOnShownDesktop( v ))
        setCurrentDesktop( screenOf( v ), v->desktop );
    if( v->minimized )
        v->minimized = false;
    updateVisibility( v );
    focusView( v );
    }

void Server::unminimize( View* v )
    {
    if( !v->mapped || !v->minimized )
        return;
    v->minimized = false;
    updateVisibility( v );
    log( "UNMINIMIZE %d", v->id );
    }

void Server::raise( View* v )
    {
    views.removeRef( v );
    views.prepend( v );
    wlr_scene_node_raise_to_top( &v->frame->node );
    }

void Server::lower( View* v )
    {
    views.removeRef( v );
    views.append( v );
    wlr_scene_node_lower_to_bottom( &v->frame->node );
    }

bool Server::tabBoxKey( xkb_keysym_t sym, bool pressed )
    {
    if( !tabbox_active )
        return false;
    if( !pressed )
        {
        // letting the modifier go chooses the window (KWin)
        if( sym == XKB_KEY_Alt_L || sym == XKB_KEY_Alt_R || sym == XKB_KEY_Meta_L || sym == XKB_KEY_Meta_R )
            tabBoxChoose( tabbox_current );
        return true;
        }
    switch( sym )
        {
        case XKB_KEY_Tab:
        case XKB_KEY_Right:
        case XKB_KEY_Down:
            {
            wlr_keyboard* k = wlr_seat_get_keyboard( seat );
            bool shift = k != NULL && ( wlr_keyboard_get_modifiers( k ) & WLR_MODIFIER_SHIFT );
            tabBoxStep( !( sym == XKB_KEY_Tab && shift ));
            break;
            }
        case XKB_KEY_ISO_Left_Tab:
        case XKB_KEY_Left:
        case XKB_KEY_Up:
            tabBoxStep( false );
            break;
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            tabBoxChoose( tabbox_current );
            break;
        case XKB_KEY_Escape:
            log( "TABBOX CANCEL" );
            tabBoxEnd();
            break;
        default:
            break;
        }
    return true;
    }

bool Server::isGrabbed( View* v ) const
    {
    return grab_mode != GrabNone && grab_view == v;
    }

void Server::viewMapped( View* v )
    {
    views.removeRef( v );
    views.prepend( v );
    v->updateDecoration();
    if( v->isSpecial())
        {
        // KWin: the desktop window below everything (DesktopLayer), docks
        // above the normal windows (DockLayer); both on all desktops, where
        // the application put them (a desktop window without a position:
        // on the output under the pointer)
        wlr_scene_tree* layer = v->isDesktop() ? background_tree : dock_tree;
        if( v->frame->node.parent != layer )
            wlr_scene_node_reparent( &v->frame->node, layer );
        wlr_scene_node_raise_to_top( &v->frame->node );
        const wlr_box& g = v->toplevel->base->geometry;
        if( v->k3_has_position )
            {
            v->setPosition( v->k3_x - g.x, v->k3_y - g.y );
            log( "PLACE %d %d,%d (application)", v->id, v->k3_x, v->k3_y );
            }
        else if( v->isDesktop() && v->x == 0 && v->y == 0 )
            {
            wlr_box o = outputArea( NULL );
            v->setPosition( o.x - g.x, o.y - g.y );
            }
        v->desktop = -1;
        }
    else
        {
        // the layer the application asked for (Qt: WStyle_StaysOnTop)
        if( v->k3_states & KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE )
            setKeepAbove( v, true );
        else if( v->k3_states & KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW )
            setKeepBelow( v, true );
        if( v->x == 0 && v->y == 0 )
            place( v );
        // a new window goes to the desktop its output shows (KWin), or to all
        v->desktop = ( v->k3_states & KDE3_TOPLEVEL_V1_STATE_STICKY ) ? -1 : desktops.current( screenOf( v ));
        }
    updateVisibility( v );
    // the id kde3_wm_v1 knows it by (KWin::WindowInfo of its own windows)
    if( v->k3 != NULL && wl_resource_get_version( v->k3 ) >= KDE3_TOPLEVEL_V1_WINDOW_ID_SINCE_VERSION )
        kde3_toplevel_v1_send_window_id( v->k3, v->id );
    v->sendGeometry();
    v->sendStates();
    wlr_scene_node_set_enabled( &v->frame->node, true );
    wlr_box g = v->geometry();
    log( "MAP %d %d,%d %dx%d app_id=%s title=%s", v->id, g.x, g.y, g.width, g.height,
        v->appId().utf8().data(), v->title().utf8().data());
    // its main window (xdg_toplevel's parent: a dialog's transient-for)
    if( v->toplevel->parent != NULL )
        {
        wlr_scene_tree* t = static_cast< wlr_scene_tree* >( v->toplevel->parent->base->data );
        View* parent = t != NULL ? static_cast< View* >( t->node.data ) : NULL;
        if( parent != NULL )
            log( "PARENT %d %d", v->id, parent->id );
        }
    if( v->hasStrut())
        updateWorkAreas();
    // KWin gives no focus to a desktop, a dock or a notification when they map
    if( !v->isSpecial() && v->k3_type != KDE3_TOPLEVEL_V1_WINDOW_TYPE_NOTIFICATION )
        focusView( v );
    }

void Server::viewUnmapped( View* v )
    {
    tabbox_list.removeRef( v );
    if( tabbox != NULL )
        tabbox->forget( v );
    if( tabbox_current == v )
        tabbox_current = tabbox_list.getFirst();
    if( window_menu != NULL )
        window_menu->forget( v );
    if( pending_move_view == v )
        pending_move_view = NULL;
    log( "UNMAP %d", v->id );
    if( v->hasStrut())
        updateWorkAreas(); // (without it: unmapped already)
    if( grab_view == v )
        {
        grab_mode = GrabNone;
        grab_view = NULL;
        }
    wlr_scene_node_set_enabled( &v->frame->node, false );
    v->updateDecoration(); // gone while unmapped
    views.removeRef( v );
    // the most recent window shown on its output gets the focus, not one on
    // a desktop hidden now (KWin: activateNextClient)
    if( active_view == NULL || active_view == v )
        focusView( nextShown( screenOf( v ), v ));
    }

void Server::viewDestroyed( View* v )
    {
    if( kde3wm != NULL )
        kde3wm->viewGone( v );
    focus_chain.removeRef( v );
    if( active_view == v )
        active_view = NULL;
    tabbox_list.removeRef( v );
    if( tabbox != NULL )
        tabbox->forget( v );
    if( tabbox_current == v )
        tabbox_current = tabbox_list.getFirst();
    if( window_menu != NULL )
        window_menu->forget( v );
    if( pending_move_view == v )
        pending_move_view = NULL;
    views.removeRef( v );
    if( grab_view == v )
        {
        grab_mode = GrabNone;
        grab_view = NULL;
        }
    delete v;
    }

void Server::focusView( View* v )
    {
    if( v == NULL )
        {
        View* prev_view = active_view;
        active_view = NULL;
        wlr_seat_keyboard_clear_focus( seat );
        if( prev_view != NULL && prev_view->decoration != NULL )
            prev_view->decoration->deco->activeChange();
        return;
        }
    wlr_surface* surface = v->toplevel->base->surface;
    // (already active: the keyboard may be on one of its popups, it stays)
    if( v != active_view || seat->keyboard_state.focused_surface == NULL )
        {
        View* prev_view = active_view;
        if( prev_view != NULL && prev_view != v )
            wlr_xdg_toplevel_set_activated( prev_view->toplevel, false );
        active_view = v;
        wlr_xdg_toplevel_set_activated( v->toplevel, true );
        keyboardEnter( seat, surface );
        log( "FOCUS %d", v->id );
        if( prev_view != NULL && prev_view->decoration != NULL )
            prev_view->decoration->deco->activeChange();
        if( v->decoration != NULL )
            v->decoration->deco->activeChange();
        }
    // the monitor the user works on (KWin's active screen)
    desktops.setActive( screenOf( v ));
    // KWin's focus chain: the most recently active first
    focus_chain.removeRef( v );
    focus_chain.prepend( v );
    // raise
    views.removeRef( v );
    views.prepend( v );
    wlr_scene_node_raise_to_top( &v->frame->node );
    }

// a program of the session's (the compositor's environment: the session's,
// WAYLAND_DISPLAY set) through /bin/sh
void Server::runProgram( const QCString& command )
    {
    if( fork() == 0 )
        {
        setsid();
        execl( "/bin/sh", "/bin/sh", "-c", command.data(), (char*) NULL );
        _exit( 127 );
        }
    }

bool Server::handleShortcut( uint32_t modifiers, xkb_keysym_t sym )
    {
    const uint32_t alt = WLR_MODIFIER_ALT, ctrl = WLR_MODIFIER_CTRL;
    if(( modifiers & ( ctrl | alt )) == ( ctrl | alt ) && sym == XKB_KEY_BackSpace )
        {
        log( "QUIT Ctrl+Alt+Backspace" );
        qApp->quit();
        return true;
        }
    if( sym >= XKB_KEY_XF86Switch_VT_1 && sym <= XKB_KEY_XF86Switch_VT_12 )
        {
        if( session != NULL )
            wlr_session_change_vt( session, sym - XKB_KEY_XF86Switch_VT_1 + 1 );
        return true;
        }
    const uint32_t logo = WLR_MODIFIER_LOGO, shift = WLR_MODIFIER_SHIFT;
    uint32_t m = modifiers & ( ctrl | alt | logo | shift );
    // screenshots, KWin's (kwinbindings.cpp, like GNOME): Print an area,
    // Shift+Print (Ctrl+Print, Win+Print) all screens, Alt+Print the active
    // window (xkb: Sys_Req with Alt); KSnapshot takes it, saves it in the
    // Screenshots folder, puts it on the clipboard
    if( sym == XKB_KEY_Print || sym == XKB_KEY_Sys_Req || sym == XKB_KEY_XF86SelectiveScreenshot )
        {
        const char* mode = NULL;
        if( sym == XKB_KEY_Sys_Req || m == alt )
            mode = "--window";
        else if( m == shift || m == ctrl || m == logo )
            mode = "--fullscreen";
        else if( m == 0 )
            mode = "--region";
        if( mode != NULL )
            {
            log( "SCREENSHOT %s", mode );
            QCString command = "ksnapshot ";
            command += mode;
            runProgram( command );
            return true;
            }
        }
    // virtual desktops (KWin's defaults for keyboards with and without the
    // Win key: Ctrl+F1.., Win+F1.. switch, Win+Alt+F1.. send the active
    // window, Win+Tab walks through the desktops)
    if( sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12 )
        {
        int n = sym - XKB_KEY_F1 + 1;
        if(( m == ctrl || m == logo ) && n <= numberOfDesktops())
            {
            setCurrentDesktop( pointerScreen(), n );
            return true;
            }
        if( m == ( logo | alt ) && n <= numberOfDesktops())
            {
            if( activeView() != NULL )
                setViewDesktop( activeView(), n );
            return true;
            }
        }
    if(( m == logo || m == ( logo | shift )) && ( sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab ))
        {
        int screen = pointerScreen(), n = numberOfDesktops(), d = currentDesktop( screen );
        bool back = m & shift;
        setCurrentDesktop( screen, back ? ( d + n - 2 ) % n + 1 : d % n + 1 );
        return true;
        }
    if(( modifiers & ( ctrl | alt | WLR_MODIFIER_LOGO )) != alt )
        return false;
    if( sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab )
        {
        // KWin: Alt+Tab walks through the windows, Alt+Shift+Tab backwards
        tabBoxStart( sym == XKB_KEY_Tab && !( modifiers & WLR_MODIFIER_SHIFT ));
        return true;
        }
    View* active = activeView();
    if( sym == XKB_KEY_F4 )
        {
        if( active != NULL )
            wlr_xdg_toplevel_send_close( active->toplevel );
        return true;
        }
    if( sym == XKB_KEY_F3 || sym == XKB_KEY_Menu )
        {
        // KWin: the menu at the top left corner of the window's client area
        if( active != NULL )
            {
            wlr_box g = active->geometry();
            showWindowMenu( active, g.x, g.y );
            }
        return true;
        }
    if( sym == XKB_KEY_F7 || sym == XKB_KEY_F8 )
        {
        if( active != NULL )
            beginKeyboardMove( active, sym == XKB_KEY_F7 );
        return true;
        }
    return false;
    }

View* Server::viewAt( double lx, double ly, wlr_surface** surface, double* sx, double* sy,
                      InternalWindow** internal )
    {
    if( internal != NULL )
        *internal = NULL;
    *surface = NULL;
    wlr_scene_node* node = wlr_scene_node_at( &scene->tree.node, lx, ly, sx, sy );
    if( node == NULL || node->type != WLR_SCENE_NODE_BUFFER )
        return NULL;
    if( internals != NULL )
        {
        InternalWindow* w = internals->fromNode( node );
        if( w != NULL )
            {
            if( internal != NULL )
                *internal = w;
            return NULL;
            }
        }
    wlr_scene_buffer* buffer = wlr_scene_buffer_from_node( node );
    wlr_scene_surface* scene_surface = wlr_scene_surface_try_from_buffer( buffer );
    if( scene_surface == NULL )
        return NULL;
    *surface = scene_surface->surface;
    // the view is the data of the tree at the top of this surface's trees
    wlr_scene_tree* tree = node->parent;
    while( tree != NULL && tree->node.data == NULL )
        tree = tree->node.parent;
    return tree != NULL ? static_cast< View* >( tree->node.data ) : NULL;
    }

InternalWindow* Server::keyboardTarget() const
    {
    return internals != NULL ? internals->grabbingPopup() : NULL;
    }

// the keyboard focus of KWin's own windows follows the topmost menu
static void updateInternalKeyboard( Server* s, InternalWindow*& current )
    {
    InternalWindow* target = s->keyboardTarget();
    if( target == current )
        return;
    if( current != NULL )
        qt3_internal_keyboard_leave( current->id );
    current = target;
    if( current != NULL )
        {
        wlr_keyboard* k = wlr_seat_get_keyboard( s->seat );
        if( k != NULL )
            {
            s->internalKeymap( k );
            s->internalModifiers( k );
            }
        qt3_internal_keyboard_enter( current->id );
        }
    }

void Server::internalKeymap( wlr_keyboard* k )
    {
    if( internals == NULL || k == NULL || k->keymap == NULL )
        return;
    static xkb_keymap* sent = NULL;
    if( sent == k->keymap )
        return;
    sent = k->keymap;
    char* text = xkb_keymap_get_as_string( k->keymap, XKB_KEYMAP_FORMAT_TEXT_V1 );
    if( text != NULL )
        {
        qt3_internal_keyboard_keymap( text );
        free( text );
        }
    }

void Server::internalModifiers( wlr_keyboard* k )
    {
    if( internals == NULL || k == NULL )
        return;
    qt3_internal_keyboard_modifiers( k->modifiers.depressed, k->modifiers.latched,
        k->modifiers.locked, k->modifiers.group );
    }

void Server::internalMapped( InternalWindow* w )
    {
    updateInternalKeyboard( this, keyboard_internal );
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        if( it.current()->decoration != NULL && (int) it.current()->decoration->widgetId() == w->id )
            it.current()->decoration->attach( w );
    // a grabbing popup takes the pointer at once (Qt's menus)
    processMotion( now());
    }

void Server::internalUnmapped( InternalWindow* w )
    {
    if( keyboard_internal == w )
        {
        qt3_internal_keyboard_leave( w->id );
        keyboard_internal = NULL;
        }
    updateInternalKeyboard( this, keyboard_internal );
    processMotion( now());
    }

void Server::setCursorName( const char* name )
    {
    if( name == NULL )
        wlr_cursor_unset_image( cursor );
    else
        wlr_cursor_set_xcursor( cursor, cursor_mgr, name );
    }

void Server::beginInteractive( View* v, bool move, uint32_t edges )
    {
    if( !v->mapped || v->isSpecial() || v->toplevel->current.maximized || v->toplevel->current.fullscreen )
        return;
    focusView( v );
    if( internals != NULL )
        internals->releasePointer(); // a drag on a decoration
    grab_view = v;
    grab_screen = screenOf( v );
    grab_mode = move ? GrabMove : GrabResize;
    grab_geometry = v->geometry();
    grab_x = cursor->x;
    grab_y = cursor->y;
    grab_edges = edges;
    if( !move )
        wlr_xdg_toplevel_set_resizing( v->toplevel, true );
    }

void Server::pendingMove( View* v )
    {
    if( !v->mapped || v->isSpecial() || v->maximized || v->toplevel->current.fullscreen )
        return;
    pending_move_view = v;
    pending_x = cursor->x;
    pending_y = cursor->y;
    }

void Server::processMotion( uint32_t time )
    {
    if( pending_move_view != NULL && grab_mode == GrabNone )
        {
        double dx = cursor->x - pending_x, dy = cursor->y - pending_y;
        if( QABS( dx ) + QABS( dy ) >= QApplication::startDragDistance())
            {
            View* v = pending_move_view;
            pending_move_view = NULL;
            beginInteractive( v, true, 0 );
            // from where the button went down: the window follows exactly
            grab_x = pending_x;
            grab_y = pending_y;
            }
        }
    if( grab_mode == GrabMove && grab_view != NULL )
        {
        const wlr_box& g = grab_view->toplevel->base->geometry;
        grab_view->setPosition( grab_geometry.x + int( cursor->x - grab_x ) - g.x,
                                grab_geometry.y + int( cursor->y - grab_y ) - g.y );
        return;
        }
    if( grab_mode == GrabResize && grab_view != NULL )
        {
        int dx = int( cursor->x - grab_x ), dy = int( cursor->y - grab_y );
        int left = grab_geometry.x, top = grab_geometry.y;
        int right = grab_geometry.x + grab_geometry.width, bottom = grab_geometry.y + grab_geometry.height;
        if( grab_edges & WLR_EDGE_LEFT )
            left = QMIN( left + dx, right - 1 );
        if( grab_edges & WLR_EDGE_RIGHT )
            right = QMAX( right + dx, left + 1 );
        if( grab_edges & WLR_EDGE_TOP )
            top = QMIN( top + dy, bottom - 1 );
        if( grab_edges & WLR_EDGE_BOTTOM )
            bottom = QMAX( bottom + dy, top + 1 );
        // the opposite edge stays: View::commit() places the window once
        // the client has its new size
        grab_view->pending_edges = grab_edges & ( WLR_EDGE_LEFT | WLR_EDGE_TOP );
        grab_view->pending_move_x = right;
        grab_view->pending_move_y = bottom;
        wlr_xdg_toplevel_set_size( grab_view->toplevel, right - left, bottom - top );
        return;
        }
    double sx = 0, sy = 0;
    wlr_surface* surface = NULL;
    InternalWindow* internal = NULL;
    View* v = viewAt( cursor->x, cursor->y, &surface, &sx, &sy, &internal );
    if( internals != NULL )
        {
        // a menu of ours takes all the pointer input while it is open
        InternalWindow* popup = internals->grabbingPopup();
        if( popup != NULL )
            internal = popup;
        InternalWindow* before = internals->pointerWindow();
        internals->pointerMotion( internal, cursor->x, cursor->y );
        if( internals->pointerWindow() != NULL )
            {
            if( before != internals->pointerWindow())
                setCursorName( internals->cursorName());
            wlr_seat_pointer_clear_focus( seat );
            return;
            }
        }
    if( v == NULL )
        wlr_cursor_set_xcursor( cursor, cursor_mgr, "default" );
    if( surface != NULL )
        {
        wlr_seat_pointer_notify_enter( seat, surface, sx, sy );
        wlr_seat_pointer_notify_motion( seat, time, sx, sy );
        }
    else
        wlr_seat_pointer_clear_focus( seat );
    }

void Server::cursorMotion( void* data )
    {
    const wlr_pointer_motion_event* event = static_cast< const wlr_pointer_motion_event* >( data );
    wlr_cursor_move( cursor, &event->pointer->base, event->delta_x, event->delta_y );
    processMotion( event->time_msec );
    }

void Server::cursorMotionAbsolute( void* data )
    {
    const wlr_pointer_motion_absolute_event* event = static_cast< const wlr_pointer_motion_absolute_event* >( data );
    wlr_cursor_warp_absolute( cursor, &event->pointer->base, event->x, event->y );
    processMotion( event->time_msec );
    }

void Server::endInteractive( bool cancel )
    {
    if( grab_mode == GrabNone )
        return;
    View* v = grab_view;
    int from = grab_screen;
    bool resize = grab_mode == GrabResize;
    grab_mode = GrabNone;
    grab_view = NULL;
    grab_by_click = false;
    if( v != NULL )
        {
        v->pending_edges = 0;
        if( cancel )
            v->setGeometry( grab_geometry ); // Escape: where it was
        if( resize )
            wlr_xdg_toplevel_set_resizing( v->toplevel, false );
        wlr_box g = cancel ? grab_geometry : v->geometry();
        log( "GEOM %d %d,%d %dx%d", v->id, g.x, g.y, g.width, g.height );
        if( !cancel && !v->home_id.isEmpty())
            v->home_user_moved = true; // it stays where the user put it
        viewScreenChanged( v, from );
        }
    processMotion( now());
    }

void Server::pointerButton( uint32_t time, uint32_t button, bool pressed )
    {
    if( !pressed )
        pending_move_view = NULL;
    // a move or resize from the window menu ends with a click
    static uint32_t swallow_release = 0;
    if( grab_by_click && grab_mode != GrabNone )
        {
        if( pressed )
            {
            endInteractive( false );
            swallow_release = button;
            }
        return;
        }
    if( !pressed && swallow_release == button )
        {
        swallow_release = 0;
        return;
        }
    if( internals != NULL && internals->pointerWindow() != NULL && grab_mode == GrabNone )
        {
        int b = button == BTN_LEFT ? 1 : button == BTN_RIGHT ? 2 : button == BTN_MIDDLE ? 3 : 0;
        // a press on a decoration activates and raises its window
        Decoration* d = internals->pointerWindow()->decoration;
        if( pressed && d != NULL )
            focusView( d->view );
        if( b != 0 && internals->pointerWindow() != NULL )
            internals->pointerButton( b, pressed );
        if( !pressed )
            processMotion( time ); // the window under the pointer may be another one now
        return;
        }
    if( !pressed )
        {
        if( grab_mode != GrabNone )
            {
            endInteractive( false );
            // the client never saw the press (Alt+drag) or gave the grab to us
            wlr_seat_pointer_notify_button( seat, time, button, WL_POINTER_BUTTON_STATE_RELEASED );
            return;
            }
        wlr_seat_pointer_notify_button( seat, time, button, WL_POINTER_BUTTON_STATE_RELEASED );
        return;
        }
    double sx = 0, sy = 0;
    wlr_surface* surface = NULL;
    View* v = viewAt( cursor->x, cursor->y, &surface, &sx, &sy );
    if( v != NULL )
        {
        // KWin: docks never take the focus on a click (their menus grab
        // the keyboard: popupMapped())
        if( !v->isDock())
            focusView( v );
        // KWin's defaults: Alt + left button moves, Alt + right button resizes
        wlr_keyboard* kb = wlr_seat_get_keyboard( seat );
        bool alt = kb != NULL && ( wlr_keyboard_get_modifiers( kb ) & WLR_MODIFIER_ALT );
        if( alt && ( button == BTN_LEFT || button == BTN_RIGHT ))
            {
            uint32_t edges = 0;
            if( button == BTN_RIGHT )
                {
                // the edges nearest to the pointer, as KWin does
                wlr_box g = v->geometry();
                edges |= cursor->x < g.x + g.width / 2 ? WLR_EDGE_LEFT : WLR_EDGE_RIGHT;
                edges |= cursor->y < g.y + g.height / 2 ? WLR_EDGE_TOP : WLR_EDGE_BOTTOM;
                }
            beginInteractive( v, button == BTN_LEFT, edges );
            return;
            }
        }
    wlr_seat_pointer_notify_button( seat, time, button, WL_POINTER_BUTTON_STATE_PRESSED );
    }

void Server::cursorButton( void* data )
    {
    const wlr_pointer_button_event* event = static_cast< const wlr_pointer_button_event* >( data );
    pointerButton( event->time_msec, event->button, event->state == WL_POINTER_BUTTON_STATE_PRESSED );
    }

void Server::cursorAxis( void* data )
    {
    const wlr_pointer_axis_event* event = static_cast< const wlr_pointer_axis_event* >( data );
    if( internals != NULL && internals->pointerWindow() != NULL )
        {
        // Qt: 120 per notch, positive away from the user
        int delta = event->delta_discrete != 0 ? -event->delta_discrete : int( -event->delta * 8 );
        internals->pointerWheel( delta, event->orientation == WL_POINTER_AXIS_HORIZONTAL_SCROLL );
        return;
        }
    wlr_seat_pointer_notify_axis( seat, event->time_msec, event->orientation, event->delta,
        event->delta_discrete, event->source, event->relative_direction );
    }

void Server::cursorFrame( void* )
    {
    if( internals != NULL && internals->pointerWindow() != NULL )
        return;
    wlr_seat_pointer_notify_frame( seat );
    }

void Server::requestCursor( void* data )
    {
    const wlr_seat_pointer_request_set_cursor_event* event =
        static_cast< const wlr_seat_pointer_request_set_cursor_event* >( data );
    if( seat->pointer_state.focused_client == event->seat_client )
        wlr_cursor_set_surface( cursor, event->surface, event->hotspot_x, event->hotspot_y );
    }

void Server::requestSelection( void* data )
    {
    const wlr_seat_request_set_selection_event* event = static_cast< const wlr_seat_request_set_selection_event* >( data );
    wlr_seat_set_selection( seat, event->source, event->serial );
    }

void Server::requestPrimarySelection( void* data )
    {
    const wlr_seat_request_set_primary_selection_event* event =
        static_cast< const wlr_seat_request_set_primary_selection_event* >( data );
    wlr_seat_set_primary_selection( seat, event->source, event->serial );
    }

void Server::maximize( View* v, bool on )
    {
    if( on == v->maximized && on == v->toplevel->scheduled.maximized )
        {
        wlr_xdg_surface_schedule_configure( v->toplevel->base );
        return;
        }
    if( on && !v->has_restore )
        {
        v->restore = v->geometry();
        v->has_restore = true;
        }
    v->maximized = on;
    wlr_xdg_toplevel_set_maximized( v->toplevel, on );
    // the decoration first: its borders depend on the state (KWin's
    // "borderless maximized windows")
    int bl = 0, br = 0, bt = 0, bb = 0;
    if( v->decoration != NULL )
        {
        v->decoration->deco->maximizeChange();
        v->decoration->borders( bl, br, bt, bb );
        }
    if( on )
        {
        wlr_box area = workAreaFor( v );
        wlr_box client = { area.x + bl, area.y + bt, area.width - bl - br, area.height - bt - bb };
        v->setGeometry( client );
        }
    else if( v->has_restore )
        {
        v->setGeometry( v->restore );
        v->has_restore = false;
        }
    else
        wlr_xdg_toplevel_set_size( v->toplevel, 0, 0 );
    log( "MAXIMIZE %d %d", v->id, on ? 1 : 0 );
    }

void Server::fullscreen( View* v, bool on )
    {
    if( on )
        {
        if( !v->has_restore )
            {
            v->restore = v->geometry();
            v->has_restore = true;
            }
        wlr_box area = outputArea( v );
        wlr_xdg_toplevel_set_fullscreen( v->toplevel, true );
        delete v->decoration;
        v->decoration = NULL;
        wlr_xdg_toplevel_set_size( v->toplevel, area.width, area.height );
        const wlr_box& g = v->toplevel->base->geometry;
        v->setPosition( area.x - g.x, area.y - g.y );
        wlr_scene_node_raise_to_top( &v->frame->node );
        }
    else
        {
        wlr_xdg_toplevel_set_fullscreen( v->toplevel, false );
        v->updateDecoration();
        if( v->has_restore )
            {
            v->setGeometry( v->restore );
            v->has_restore = false;
            }
        }
    log( "FULLSCREEN %d %d", v->id, on ? 1 : 0 );
    }

void Server::minimize( View* v )
    {
    if( !v->mapped || v->minimized )
        return;
    v->minimized = true;
    wlr_scene_node_set_enabled( &v->frame->node, false );
    // to the bottom of the stack and the end of the focus chain (KWin:
    // FocusChainMakeLast): Alt+Tab brings it back
    views.removeRef( v );
    views.append( v );
    focus_chain.removeRef( v );
    focus_chain.append( v );
    log( "MINIMIZE %d", v->id );
    View* next = nextShown( screenOf( v ), v );
    if( next != NULL )
        focusView( next );
    else
        {
        wlr_xdg_toplevel_set_activated( v->toplevel, false );
        wlr_seat_keyboard_notify_clear_focus( seat );
        }
    }

// ---------------------------------------------------------------- tests

/*
 The test driver: with KWIN_WAYLAND_CONTROL=<fifo> the compositor reads
 commands from that fifo, one per line, and writes what happens to stderr
 ("KWL: MAP <id> x,y wxh app_id=.. title=..", FOCUS, UNMAP, GEOM, TITLE,
 MAXIMIZE, FULLSCREEN, MINIMIZE, SHOT, OUTPUT, STARTED, PARENT, POPUP MAP):
   shot FILE.png          the first output with its next frame
   move X Y               the pointer, in layout coordinates
   press|release BUTTON   left, right, middle
   click X Y [BUTTON]     move + press + release
   wheel X Y STEPS        vertical wheel notches (negative: up)
   key COMBO              e.g. alt+tab, ctrl+s, Return, ctrl+alt+BackSpace
   type TEXT              UTF-8 text, through the current keymap
   keydown|keyup KEY      hold or let go a key (alt, ctrl, shift, super, a keysym)
   exec COMMAND           run COMMAND through /bin/sh (WAYLAND_DISPLAY set)
   quit
 The input goes through the same paths as a real keyboard and pointer
 (the keyboard is a wlr_keyboard of its own, shortcuts included).
*/
void Server::control()
    {
    char buf[ 4096 ];
    for(;;)
        {
        ssize_t n = read( control_fd, buf, sizeof( buf ));
        if( n <= 0 )
            break;
        control_buffer += QCString( buf, n + 1 );
        }
    int nl;
    while(( nl = control_buffer.find( '\n' )) >= 0 )
        {
        QCString line = control_buffer.left( nl );
        control_buffer = control_buffer.mid( nl + 1 );
        if( !line.stripWhiteSpace().isEmpty())
            runCommand( line );
        }
    }

static uint32_t buttonCode( const QCString& name )
    {
    if( name == "right" )
        return BTN_RIGHT;
    if( name == "middle" )
        return BTN_MIDDLE;
    return BTN_LEFT;
    }

static void findHeadless( wlr_backend* b, void* data )
    {
    if( wlr_backend_is_headless( b ))
        *static_cast< wlr_backend** >( data ) = b;
    }

void Server::runCommand( const QCString& line )
    {
    QCString cmd = line, args;
    int sp = line.find( ' ' );
    if( sp >= 0 )
        {
        cmd = line.left( sp );
        args = line.mid( sp + 1 );
        }
    QStringList a = QStringList::split( ' ', QString::fromUtf8( args ));
    if( cmd == "shot" && !outputs.isEmpty())
        {
        // shot FILE [OUTPUT]: the first output's, or that one's
        Output* o = outputs.getFirst();
        if( a.count() >= 2 )
            {
            o = NULL;
            for( QPtrListIterator< Output > it( outputs ); it.current(); ++it )
                if( a[ 1 ] == it.current()->output->name )
                    o = it.current();
            if( o == NULL )
                {
                log( "ERROR shot: no output %s", a[ 1 ].latin1());
                return;
                }
            }
        o->shot = a.count() >= 2 ? QCString( a[ 0 ].local8Bit()) : args.stripWhiteSpace();
        wlr_damage_ring_add_whole( &o->scene_output->damage_ring );
        wlr_output_schedule_frame( o->output );
        }
    else if(( cmd == "move" || cmd == "click" ) && a.count() >= 2 )
        {
        wlr_cursor_warp( cursor, NULL, a[ 0 ].toDouble(), a[ 1 ].toDouble());
        processMotion( now());
        if( cmd == "click" )
            {
            uint32_t b = buttonCode( a.count() > 2 ? QCString( a[ 2 ].latin1()) : QCString( "left" ));
            pointerButton( now(), b, true );
            wlr_seat_pointer_notify_frame( seat );
            pointerButton( now(), b, false );
            }
        wlr_seat_pointer_notify_frame( seat );
        }
    else if(( cmd == "press" || cmd == "release" ) && a.count() >= 1 )
        {
        pointerButton( now(), buttonCode( QCString( a[ 0 ].latin1())), cmd == "press" );
        wlr_seat_pointer_notify_frame( seat );
        }
    else if( cmd == "wheel" && a.count() >= 3 )
        {
        wlr_cursor_warp( cursor, NULL, a[ 0 ].toDouble(), a[ 1 ].toDouble());
        processMotion( now());
        int steps = a[ 2 ].toInt();
        for( int i = 0; i < QABS( steps ); ++i )
            {
            int dir = steps < 0 ? -1 : 1;
            wlr_seat_pointer_notify_axis( seat, now(), WL_POINTER_AXIS_VERTICAL_SCROLL, 15.0 * dir,
                120 * dir, WL_POINTER_AXIS_SOURCE_WHEEL, WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL );
            wlr_seat_pointer_notify_frame( seat );
            }
        }
    else if( cmd == "key" && !args.isEmpty())
        testKey( args.stripWhiteSpace());
    else if( cmd == "type" )
        testType( QString::fromUtf8( args ));
    else if(( cmd == "keydown" || cmd == "keyup" ) && !args.isEmpty())
        {
        QCString k = args.stripWhiteSpace().lower();
        uint32_t kc = 0;
        bool shift, level3;
        if( k == "alt" )
            kc = KEY_LEFTALT;
        else if( k == "ctrl" )
            kc = KEY_LEFTCTRL;
        else if( k == "shift" )
            kc = KEY_LEFTSHIFT;
        else if( k == "super" || k == "meta" )
            kc = KEY_LEFTMETA;
        else if( !keysymToKey( xkb_keysym_from_name( args.stripWhiteSpace(), XKB_KEYSYM_CASE_INSENSITIVE ),
                               &kc, &shift, &level3 ))
            {
            log( "ERROR no key for %s", args.data());
            return;
            }
        testKeycode( kc, cmd == "keydown" );
        }
    else if( cmd == "exec" && !args.isEmpty())
        runProgram( args );
    else if( cmd == "output" && a.count() >= 2 && a[ 0 ] == "add" )
        {
        // hotplug for the tests: a headless output (WIDTHxHEIGHT)
        int w = a[ 1 ].section( 'x', 0, 0 ).toInt(), h = a[ 1 ].section( 'x', 1, 1 ).toInt();
        wlr_backend* headless = NULL;
        if( wlr_backend_is_headless( backend ))
            headless = backend;
        else if( wlr_backend_is_multi( backend ))
            wlr_multi_for_each_backend( backend, findHeadless, &headless );
        // a monitor plugged in again has its identity again (EDID): ID
        test_serial = a.count() >= 3 ? QCString( a[ 2 ].latin1()) : QCString();
        if( headless == NULL || w <= 0 || h <= 0 || wlr_headless_add_output( headless, w, h ) == NULL )
            log( "ERROR output add: %s", line.data());
        test_serial = QCString();
        }
    else if( cmd == "output" && a.count() >= 2 && a[ 0 ] == "remove" )
        {
        Output* gone = NULL;
        for( QPtrListIterator< Output > it( outputs ); it.current(); ++it )
            if( a[ 1 ] == it.current()->output->name )
                gone = it.current();
        if( gone != NULL )
            wlr_output_destroy( gone->output );
        else
            log( "ERROR output remove: no %s", a[ 1 ].latin1());
        }
    else if( cmd == "quit" )
        qApp->quit();
    else
        log( "ERROR unknown control command: %s", line.data());
    }

// a keysym of the current layout: its keycode and the level it needs
bool Server::keysymToKey( xkb_keysym_t sym, uint32_t* keycode, bool* shift, bool* level3 )
    {
    xkb_keymap* keymap = virtual_keyboard->keyboard->keymap;
    xkb_keycode_t min = xkb_keymap_min_keycode( keymap ), max = xkb_keymap_max_keycode( keymap );
    for( int level = 0; level < 4; ++level )
        for( xkb_keycode_t kc = min; kc <= max; ++kc )
            {
            const xkb_keysym_t* syms;
            int n = xkb_keymap_key_get_syms_by_level( keymap, kc, 0, level, &syms );
            for( int i = 0; i < n; ++i )
                if( syms[ i ] == sym )
                    {
                    *keycode = kc - 8;
                    *shift = level & 1;
                    *level3 = level & 2;
                    return true;
                    }
            }
    return false;
    }

void Server::testKeycode( uint32_t keycode, bool pressed )
    {
    wlr_keyboard_key_event event;
    event.time_msec = now();
    event.keycode = keycode;
    event.update_state = true;
    event.state = pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED;
    wlr_keyboard_notify_key( virtual_keyboard->keyboard, &event );
    }

void Server::testKey( const QCString& combo )
    {
    QStringList parts = QStringList::split( '+', QString::fromLatin1( combo ));
    QValueList< uint32_t > held;
    for( unsigned int i = 0; i < parts.count(); ++i )
        {
        QString p = parts[ i ];
        uint32_t kc = 0;
        bool shift = false, level3 = false;
        if( p.lower() == "ctrl" )
            kc = KEY_LEFTCTRL;
        else if( p.lower() == "alt" )
            kc = KEY_LEFTALT;
        else if( p.lower() == "shift" )
            kc = KEY_LEFTSHIFT;
        else if( p.lower() == "super" || p.lower() == "meta" )
            kc = KEY_LEFTMETA;
        else
            {
            xkb_keysym_t sym = xkb_keysym_from_name( p.latin1(), XKB_KEYSYM_NO_FLAGS );
            if( sym == XKB_KEY_NoSymbol )
                sym = xkb_keysym_from_name( p.latin1(), XKB_KEYSYM_CASE_INSENSITIVE );
            if( sym == XKB_KEY_NoSymbol || !keysymToKey( sym, &kc, &shift, &level3 ))
                {
                log( "ERROR no key for %s", p.latin1());
                break;
                }
            if( shift )
                {
                testKeycode( KEY_LEFTSHIFT, true );
                held.prepend( KEY_LEFTSHIFT );
                }
            if( level3 )
                {
                testKeycode( KEY_RIGHTALT, true );
                held.prepend( KEY_RIGHTALT );
                }
            testKeycode( kc, true );
            testKeycode( kc, false );
            continue;
            }
        testKeycode( kc, true );
        held.prepend( kc );
        }
    for( QValueList< uint32_t >::ConstIterator it = held.begin(); it != held.end(); ++it )
        testKeycode( *it, false );
    }

void Server::testType( const QString& text )
    {
    for( unsigned int i = 0; i < text.length(); ++i )
        {
        xkb_keysym_t sym = xkb_utf32_to_keysym( text[ i ].unicode());
        uint32_t kc;
        bool shift, level3;
        if( !keysymToKey( sym, &kc, &shift, &level3 ))
            {
            log( "ERROR no key for U+%04X in this layout", text[ i ].unicode());
            continue;
            }
        if( shift )
            testKeycode( KEY_LEFTSHIFT, true );
        if( level3 )
            testKeycode( KEY_RIGHTALT, true );
        testKeycode( kc, true );
        testKeycode( kc, false );
        if( level3 )
            testKeycode( KEY_RIGHTALT, false );
        if( shift )
            testKeycode( KEY_LEFTSHIFT, false );
        }
    }

// renders the frame and keeps a copy of it (the test driver's "shot")
void Server::takeShot( Output* o )
    {
    QCString file = o->shot;
    o->shot = QCString();
    wlr_output_state state;
    wlr_output_state_init( &state );
    if( !wlr_scene_output_build_state( o->scene_output, &state, NULL ) || state.buffer == NULL )
        {
        log( "ERROR shot %s: no frame", file.data());
        wlr_output_state_finish( &state );
        return;
        }
    wlr_texture* texture = wlr_texture_from_buffer( renderer, state.buffer );
    bool ok = false;
    if( texture != NULL )
        {
        QImage img( texture->width, texture->height, 32 );
        wlr_texture_read_pixels_options opts = {};
        opts.data = img.bits();
        opts.format = DRM_FORMAT_XRGB8888;
        opts.stride = img.bytesPerLine();
        ok = wlr_texture_read_pixels( texture, &opts ) && img.save( QString::fromLocal8Bit( file ), "PNG" );
        wlr_texture_destroy( texture );
        }
    wlr_output_commit_state( o->output, &state );
    wlr_output_state_finish( &state );
    log( ok ? "SHOT %s" : "ERROR shot %s: cannot read or save the frame", file.data());
    }

} // namespace

#include "server.moc"
