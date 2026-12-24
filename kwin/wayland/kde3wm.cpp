/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#include "kde3wm.h"

#include "server.h"
#include "kde3-shell-v1-protocol.h"

#include <string.h>

namespace KWinWayland
{

static const uint32_t requestable_states = KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE
    | KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW | KDE3_TOPLEVEL_V1_STATE_SKIP_TASKBAR
    | KDE3_TOPLEVEL_V1_STATE_SKIP_PAGER | KDE3_TOPLEVEL_V1_STATE_STICKY
    | KDE3_TOPLEVEL_V1_STATE_DEMANDS_ATTENTION | KDE3_TOPLEVEL_V1_STATE_MINIMIZED
    | KDE3_TOPLEVEL_V1_STATE_MAXIMIZED_VERT | KDE3_TOPLEVEL_V1_STATE_MAXIMIZED_HORZ
    | KDE3_TOPLEVEL_V1_STATE_FULLSCREEN | KDE3_TOPLEVEL_V1_STATE_SHADED;

// the application's own states that kde3_wm_v1 passes on as they are
static const uint32_t application_states = KDE3_TOPLEVEL_V1_STATE_SKIP_TASKBAR
    | KDE3_TOPLEVEL_V1_STATE_SKIP_PAGER | KDE3_TOPLEVEL_V1_STATE_DEMANDS_ATTENTION
    | KDE3_TOPLEVEL_V1_STATE_MODAL;

WmWindowState::WmWindowState()
    : pid( 0 ), type( 0 ), states( 0 ), desktop( 0 ), transient_for( 0 )
    {
    memset( geometry, 0, sizeof( geometry ));
    memset( strut, 0, sizeof( strut ));
    }

bool WmWindowState::operator==( const WmWindowState& o ) const
    {
    return title == o.title && app_id == o.app_id && pid == o.pid && type == o.type
        && states == o.states && desktop == o.desktop && transient_for == o.transient_for
        && memcmp( geometry, o.geometry, sizeof( geometry )) == 0
        && memcmp( strut, o.strut, sizeof( strut )) == 0;
    }

WmRootState::WmRootState()
    : count( 0 ), current( 0 ), per_output( false ), active( 0 )
    {
    }

// ---------------------------------------------------------------- kde3_window_v1

static WmWindow* wmWindow( wl_resource* resource )
    {
    return static_cast< WmWindow* >( wl_resource_get_user_data( resource ));
    }

// the view of a request, NULL when the window is gone
static View* requestView( wl_resource* resource )
    {
    WmWindow* w = wmWindow( resource );
    return w != NULL ? w->view : NULL;
    }

static Server* requestServer( wl_resource* resource )
    {
    View* v = requestView( resource );
    return v != NULL ? v->server : NULL;
    }

static void windowDestroy( wl_client*, wl_resource* resource )
    {
    wl_resource_destroy( resource );
    }

static void windowActivate( wl_client*, wl_resource* resource )
    {
    View* v = requestView( resource );
    if( v == NULL )
        return;
    v->server->log( "WM ACTIVATE %d", v->id );
    v->server->activate( v );
    }

static void windowClose( wl_client*, wl_resource* resource )
    {
    View* v = requestView( resource );
    if( v == NULL )
        return;
    v->server->log( "WM CLOSE %d", v->id );
    wlr_xdg_toplevel_send_close( v->toplevel );
    }

static void windowSetStates( wl_client*, wl_resource* resource, uint32_t states, uint32_t mask )
    {
    View* v = requestView( resource );
    Server* s = requestServer( resource );
    if( v == NULL || !v->mapped )
        return;
    mask &= requestable_states;
    s->log( "WM STATES %d %u %u", v->id, states & mask, mask );
    if( mask & KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE )
        s->setKeepAbove( v, states & KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE );
    if( mask & KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW )
        s->setKeepBelow( v, states & KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW );
    // the application's own flags (a pager may change them, as on X11)
    const uint32_t own = mask & ( KDE3_TOPLEVEL_V1_STATE_SKIP_TASKBAR | KDE3_TOPLEVEL_V1_STATE_SKIP_PAGER
        | KDE3_TOPLEVEL_V1_STATE_DEMANDS_ATTENTION );
    v->k3_states = ( v->k3_states & ~own ) | ( states & own );
    if( mask & KDE3_TOPLEVEL_V1_STATE_STICKY )
        s->setViewDesktop( v, ( states & KDE3_TOPLEVEL_V1_STATE_STICKY )
            ? -1 : s->currentDesktop( s->screenOf( v )));
    if( mask & KDE3_TOPLEVEL_V1_STATE_FULLSCREEN )
        s->fullscreen( v, states & KDE3_TOPLEVEL_V1_STATE_FULLSCREEN );
    // one maximized state (both directions): either bit asks for it
    const uint32_t max = KDE3_TOPLEVEL_V1_STATE_MAXIMIZED_VERT | KDE3_TOPLEVEL_V1_STATE_MAXIMIZED_HORZ;
    if( mask & max )
        s->maximize( v, ( states & mask & max ) != 0 );
    if( mask & KDE3_TOPLEVEL_V1_STATE_MINIMIZED )
        {
        if( states & KDE3_TOPLEVEL_V1_STATE_MINIMIZED )
            s->minimize( v );
        else
            s->unminimize( v );
        }
    }

static void windowSetDesktop( wl_client*, wl_resource* resource, int32_t desktop )
    {
    View* v = requestView( resource );
    if( v == NULL )
        return;
    v->server->log( "WM DESKTOP %d %d", v->id, desktop );
    v->server->setViewDesktop( v, desktop < 0 ? -1 : desktop );
    }

static void windowRaise( wl_client*, wl_resource* resource )
    {
    View* v = requestView( resource );
    if( v == NULL )
        return;
    v->server->log( "WM RAISE %d", v->id );
    v->server->raise( v );
    }

static void windowLower( wl_client*, wl_resource* resource )
    {
    View* v = requestView( resource );
    if( v == NULL )
        return;
    v->server->log( "WM LOWER %d", v->id );
    v->server->lower( v );
    }

static const struct kde3_window_v1_interface window_impl =
    { windowDestroy, windowActivate, windowClose, windowSetStates, windowSetDesktop,
      windowRaise, windowLower };

static void windowResourceDestroyed( wl_resource* resource )
    {
    WmWindow* w = wmWindow( resource );
    if( w == NULL )
        return;
    if( w->client != NULL )
        w->client->windows.removeRef( w );
    delete w;
    }

// ---------------------------------------------------------------- kde3_wm_v1

static WmClient* wmClient( wl_resource* resource )
    {
    return static_cast< WmClient* >( wl_resource_get_user_data( resource ));
    }

static Kde3Wm* wmOf( wl_resource* resource )
    {
    WmClient* c = wmClient( resource );
    return c != NULL ? c->wm : NULL;
    }

static void wmDestroy( wl_client*, wl_resource* resource )
    {
    wl_resource_destroy( resource );
    }

static void wmSetCurrentDesktop( wl_client*, wl_resource* resource, uint32_t desktop )
    {
    Kde3Wm* wm = wmOf( resource );
    if( wm == NULL )
        return;
    wm->server->log( "WM CURRENT %u", desktop );
    wm->server->setCurrentDesktop( wm->server->pointerScreen(), desktop );
    }

static void wmSetOutputDesktop( wl_client*, wl_resource* resource, uint32_t desktop, int32_t x, int32_t y )
    {
    Kde3Wm* wm = wmOf( resource );
    if( wm == NULL )
        return;
    Server* s = wm->server;
    wlr_output* o = wlr_output_layout_output_at( s->output_layout, x, y );
    int screen = o != NULL ? s->outputIndex( o ) : -1;
    if( screen < 0 )
        screen = s->pointerScreen();
    s->log( "WM OUTPUTDESKTOP %d %u", screen, desktop );
    s->setCurrentDesktop( screen, desktop );
    }

static void wmSetDesktopName( wl_client*, wl_resource* resource, uint32_t desktop, const char* name )
    {
    Kde3Wm* wm = wmOf( resource );
    if( wm == NULL )
        return;
    wm->server->setDesktopName( desktop, QString::fromUtf8( name ));
    }

static void wmSetNumberOfDesktops( wl_client*, wl_resource* resource, uint32_t count )
    {
    Kde3Wm* wm = wmOf( resource );
    if( wm == NULL )
        return;
    wm->server->setNumberOfDesktops( count );
    }

static const struct kde3_wm_v1_interface wm_impl =
    { wmDestroy, wmSetCurrentDesktop, wmSetOutputDesktop, wmSetDesktopName, wmSetNumberOfDesktops };

static void wmResourceDestroyed( wl_resource* resource )
    {
    WmClient* c = wmClient( resource );
    if( c != NULL )
        c->wm->clientGone( c );
    }

static void wmBind( wl_client* client, void* data, uint32_t version, uint32_t id )
    {
    static_cast< Kde3Wm* >( data )->bind( client, version, id );
    }

// ---------------------------------------------------------------- Kde3Wm

Kde3Wm::Kde3Wm( Server* s )
    : server( s )
    {
    global = wl_global_create( s->display, &kde3_wm_v1_interface, 3, this, wmBind );
    }

Kde3Wm::~Kde3Wm()
    {
    // (before the clients go: their resources stay inert until then)
    for( QPtrListIterator< WmClient > it( clients ); it.current(); ++it )
        {
        WmClient* c = it.current();
        for( QPtrListIterator< WmWindow > wit( c->windows ); wit.current(); ++wit )
            {
            wl_resource_set_user_data( wit.current()->resource, NULL );
            delete wit.current();
            }
        wl_resource_set_user_data( c->resource, NULL );
        delete c;
        }
    clients.clear();
    if( global != NULL )
        wl_global_destroy( global );
    }

void Kde3Wm::bind( wl_client* client, uint32_t version, uint32_t id )
    {
    wl_resource* resource = wl_resource_create( client, &kde3_wm_v1_interface, version, id );
    if( resource == NULL )
        {
        wl_client_post_no_memory( client );
        return;
        }
    WmClient* c = new WmClient;
    c->wm = this;
    c->resource = resource;
    c->fresh = true;
    clients.append( c );
    wl_resource_set_implementation( resource, &wm_impl, c, wmResourceDestroyed );
    flushClient( c ); // everything at once
    }

void Kde3Wm::clientGone( WmClient* c )
    {
    for( QPtrListIterator< WmWindow > it( c->windows ); it.current(); ++it )
        it.current()->client = NULL; // they stay until their client destroys them
    clients.removeRef( c );
    delete c;
    }

void Kde3Wm::viewGone( View* v )
    {
    for( QPtrListIterator< WmClient > it( clients ); it.current(); ++it )
        for( QPtrListIterator< WmWindow > wit( it.current()->windows ); wit.current(); ++wit )
            if( wit.current()->view == v )
                {
                kde3_window_v1_send_closed( wit.current()->resource );
                wit.current()->view = NULL;
                kde3_wm_v1_send_done( it.current()->resource );
                }
    }

QPtrList< View > Kde3Wm::listed() const
    {
    QPtrList< View > ret;
    // KWin's layers, bottom first: desktop (with the outputs' backgrounds),
    // below, normal, dock, above
    wlr_scene_tree* layers[ 5 ] = { server->background_tree, server->below_tree, server->windows_tree,
        server->dock_tree, server->above_tree };
    for( int i = 0; i < 5; ++i )
        {
        wlr_scene_node* node;
        wl_list_for_each( node, &layers[ i ]->children, link )
            {
            View* v = static_cast< View* >( node->data );
            if( v != NULL && v->mapped )
                ret.append( v );
            }
        }
    return ret;
    }

WmWindowState Kde3Wm::stateOf( View* v ) const
    {
    WmWindowState s;
    s.title = v->title();
    s.app_id = v->appId();
    pid_t pid = 0;
    wl_client_get_credentials( wl_resource_get_client( v->toplevel->resource ), &pid, NULL, NULL );
    s.pid = pid;
    s.type = v->k3_type;
    uint32_t st = v->k3_states & application_states;
    if( v->isOnAllDesktops())
        st |= KDE3_TOPLEVEL_V1_STATE_STICKY;
    if( v->keepAbove())
        st |= KDE3_TOPLEVEL_V1_STATE_KEEP_ABOVE;
    if( v->keepBelow())
        st |= KDE3_TOPLEVEL_V1_STATE_KEEP_BELOW;
    if( v->minimized )
        st |= KDE3_TOPLEVEL_V1_STATE_MINIMIZED;
    if( v->maximized )
        st |= KDE3_TOPLEVEL_V1_STATE_MAXIMIZED_VERT | KDE3_TOPLEVEL_V1_STATE_MAXIMIZED_HORZ;
    if( v->toplevel->current.fullscreen )
        st |= KDE3_TOPLEVEL_V1_STATE_FULLSCREEN;
    if( v->mapped && v->frame->node.enabled )
        st |= KDE3_TOPLEVEL_V1_STATE_SHOWN;
    s.states = st;
    s.desktop = v->desktop;
    wlr_box g = v->geometry();
    s.geometry[ 0 ] = g.x;
    s.geometry[ 1 ] = g.y;
    s.geometry[ 2 ] = g.width;
    s.geometry[ 3 ] = g.height;
    v->frameExtents( s.geometry[ 4 ], s.geometry[ 5 ], s.geometry[ 6 ], s.geometry[ 7 ] );
    memcpy( s.strut, v->k3_strut, sizeof( s.strut ));
    if( v->toplevel->parent != NULL && v->toplevel->parent->base->data != NULL )
        {
        wlr_scene_tree* t = static_cast< wlr_scene_tree* >( v->toplevel->parent->base->data );
        View* p = static_cast< View* >( t->node.data );
        if( p != NULL )
            s.transient_for = p->id;
        }
    return s;
    }

WmRootState Kde3Wm::rootState() const
    {
    WmRootState r;
    r.count = server->numberOfDesktops();
    for( int d = 1; d <= r.count; ++d )
        r.names.append( server->desktopName( d ));
    r.current = server->desktops.activeDesktop();
    r.per_output = server->desktops.independent();
    int i = 0;
    for( QPtrListIterator< Output > it( server->outputs ); it.current(); ++it, ++i )
        {
        wlr_box b;
        wlr_output_layout_get_box( server->output_layout, it.current()->output, &b );
        r.screens << b.x << b.y << b.width << b.height << server->currentDesktop( i );
        }
    View* a = server->activeView();
    r.active = a != NULL ? a->id : 0;
    QPtrList< View > l = listed();
    for( QPtrListIterator< View > it( l ); it.current(); ++it )
        r.stacking.append( it.current()->id );
    for( int d = 1; d <= r.count; ++d )
        {
        wlr_box a = server->workArea( d );
        r.areas << a.x << a.y << a.width << a.height;
        }
    return r;
    }

void Kde3Wm::sendWindow( WmWindow* w, const WmWindowState& s, bool all )
    {
    const WmWindowState& o = w->sent;
    wl_resource* r = w->resource;
    if( all || s.title != o.title )
        kde3_window_v1_send_title( r, s.title.utf8().data());
    if( all || s.app_id != o.app_id )
        kde3_window_v1_send_app_id( r, s.app_id.utf8().data());
    if( all || s.pid != o.pid )
        kde3_window_v1_send_pid( r, s.pid );
    if( all || s.type != o.type )
        kde3_window_v1_send_window_type( r, s.type );
    if( all || s.states != o.states )
        kde3_window_v1_send_states( r, s.states );
    if( all || s.desktop != o.desktop )
        kde3_window_v1_send_desktop( r, s.desktop );
    if( all || memcmp( s.geometry, o.geometry, sizeof( s.geometry )) != 0 )
        kde3_window_v1_send_geometry( r, s.geometry[ 0 ], s.geometry[ 1 ], s.geometry[ 2 ], s.geometry[ 3 ],
            s.geometry[ 4 ], s.geometry[ 5 ], s.geometry[ 6 ], s.geometry[ 7 ] );
    if( all || s.transient_for != o.transient_for )
        kde3_window_v1_send_transient_for( r, s.transient_for );
    if( wl_resource_get_version( r ) >= KDE3_WINDOW_V1_STRUT_SINCE_VERSION
        && ( all || memcmp( s.strut, o.strut, sizeof( s.strut )) != 0 ))
        kde3_window_v1_send_strut( r, s.strut[ 0 ], s.strut[ 1 ], s.strut[ 2 ], s.strut[ 3 ], s.strut[ 4 ],
            s.strut[ 5 ], s.strut[ 6 ], s.strut[ 7 ], s.strut[ 8 ], s.strut[ 9 ], s.strut[ 10 ], s.strut[ 11 ] );
    kde3_window_v1_send_done( r );
    w->sent = s;
    }

static void sendArray( wl_resource* r, const QValueList< int >& values,
    void (*send)( wl_resource*, wl_array* ))
    {
    wl_array a;
    wl_array_init( &a );
    for( QValueList< int >::ConstIterator it = values.begin(); it != values.end(); ++it )
        *static_cast< int32_t* >( wl_array_add( &a, sizeof( int32_t ))) = *it;
    send( r, &a );
    wl_array_release( &a );
    }

void Kde3Wm::flushClient( WmClient* c )
    {
    bool changed = c->fresh;
    QPtrList< View > views = listed();
    // gone from the list (unmapped): closed
    for( QPtrListIterator< WmWindow > it( c->windows ); it.current(); ++it )
        if( it.current()->view != NULL && views.findRef( it.current()->view ) < 0 )
            {
            kde3_window_v1_send_closed( it.current()->resource );
            it.current()->view = NULL;
            changed = true;
            }
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        {
        View* v = it.current();
        WmWindow* w = NULL;
        for( QPtrListIterator< WmWindow > wit( c->windows ); wit.current(); ++wit )
            if( wit.current()->view == v )
                {
                w = wit.current();
                break;
                }
        WmWindowState s = stateOf( v );
        if( w == NULL )
            {
            wl_resource* r = wl_resource_create( wl_resource_get_client( c->resource ),
                &kde3_window_v1_interface, wl_resource_get_version( c->resource ), 0 );
            if( r == NULL )
                {
                wl_client_post_no_memory( wl_resource_get_client( c->resource ));
                return;
                }
            w = new WmWindow;
            w->client = c;
            w->resource = r;
            w->view = v;
            c->windows.append( w );
            wl_resource_set_implementation( r, &window_impl, w, windowResourceDestroyed );
            kde3_wm_v1_send_window( c->resource, r );
            kde3_window_v1_send_id( r, v->id );
            sendWindow( w, s, true );
            changed = true;
            }
        else if( !( s == w->sent ))
            {
            sendWindow( w, s, false );
            changed = true;
            }
        }
    WmRootState r = rootState();
    const WmRootState& o = c->sent;
    const bool all = c->fresh;
    if( all || r.count != o.count )
        kde3_wm_v1_send_number_of_desktops( c->resource, r.count );
    for( int d = 1; d <= r.count; ++d )
        if( all || d > int( o.names.count()) || r.names[ d - 1 ] != o.names[ d - 1 ] )
            kde3_wm_v1_send_desktop_name( c->resource, d, r.names[ d - 1 ].utf8().data());
    if( all || r.current != o.current )
        kde3_wm_v1_send_current_desktop( c->resource, r.current );
    const bool v3 = wl_resource_get_version( c->resource ) >= KDE3_WM_V1_DESKTOPS_PER_OUTPUT_SINCE_VERSION;
    if( v3 && ( all || r.per_output != o.per_output ))
        kde3_wm_v1_send_desktops_per_output( c->resource, r.per_output ? 1 : 0 );
    if( all || r.screens != o.screens )
        sendArray( c->resource, r.screens, kde3_wm_v1_send_screen_desktops );
    if( all || r.active != o.active )
        kde3_wm_v1_send_active_window( c->resource, r.active );
    if( all || r.stacking != o.stacking )
        {
        QValueList< int > ids;
        for( QValueList< uint32_t >::ConstIterator it = r.stacking.begin(); it != r.stacking.end(); ++it )
            ids.append( int( *it ));
        sendArray( c->resource, ids, kde3_wm_v1_send_stacking_order );
        }
    if( wl_resource_get_version( c->resource ) >= KDE3_WM_V1_WORK_AREA_SINCE_VERSION )
        for( int d = 1; d <= r.count; ++d )
            {
            int i = ( d - 1 ) * 4;
            bool same = !all && i + 3 < int( o.areas.count());
            for( int k = 0; same && k < 4; ++k )
                same = r.areas[ i + k ] == o.areas[ i + k ];
            if( same )
                continue;
            kde3_wm_v1_send_work_area( c->resource, d, r.areas[ i ], r.areas[ i + 1 ], r.areas[ i + 2 ],
                r.areas[ i + 3 ] );
            changed = true;
            }
    if( all || r.count != o.count || r.names != o.names || r.current != o.current || r.screens != o.screens
        || ( v3 && r.per_output != o.per_output ) || r.active != o.active || r.stacking != o.stacking )
        changed = true;
    c->sent = r;
    c->fresh = false;
    if( changed )
        kde3_wm_v1_send_done( c->resource );
    }

void Kde3Wm::flush()
    {
    for( QPtrListIterator< WmClient > it( clients ); it.current(); ++it )
        flushClient( it.current());
    }

} // namespace
