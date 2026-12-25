/*****************************************************************
 kwin_wayland test client of tests/csd.sh: a window that draws its own
 shadow, as Chrome and GTK do.  The surface is larger than the window;
 xdg_surface.set_window_geometry tells which part of it is the window.
 The shadow goes when the window is maximized or full screen (the window
 geometry then starts at 0,0 of the surface) and comes back when it is
 restored.  It asks for no server side decoration (xdg-decoration is not
 bound: the compositor does not decorate it).

 Commands on stdin, one per line: max, unmax, full, unfull, quit.
 Its output: "CSD CONFIGURE WxH max=M full=F", "CSD COMMIT geometry
 X,Y WxH surface WxH" after each commit.

 The window is a plain colour (0x2080c0), the shadow a darker
 translucent one.

 This file is part of the KDE project.  License: GPL v2 or later.
******************************************************************/

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"

// the shadow around a restored window (Chrome's are 16 at the sides,
// 10 above, more below)
static const int SL = 16, ST = 10, SR = 16, SB = 22;

static wl_display* display;
static wl_compositor* compositor;
static wl_shm* shm;
static xdg_wm_base* wm_base;
static wl_surface* surface;
static xdg_surface* xsurface;
static xdg_toplevel* toplevel;
static int cfg_w, cfg_h;
static bool cfg_max, cfg_full, configured, running = true;
static int win_w = 600, win_h = 400;

static void out( const char* fmt, ... ) __attribute__(( format( printf, 1, 2 )));
#include <stdarg.h>
static void out( const char* fmt, ... )
{
    va_list ap;
    va_start( ap, fmt );
    printf( "CSD " );
    vprintf( fmt, ap );
    printf( "\n" );
    fflush( stdout );
    va_end( ap );
}

static void buffer_release( void*, wl_buffer* b )
{
    wl_buffer_destroy( b );
}
static const wl_buffer_listener buffer_listener = { buffer_release };

static void draw()
{
    bool shadow = !cfg_max && !cfg_full;
    if( cfg_w > 0 && cfg_h > 0 )
    {
        win_w = cfg_w;
        win_h = cfg_h;
    }
    int l = shadow ? SL : 0, t = shadow ? ST : 0, r = shadow ? SR : 0, b = shadow ? SB : 0;
    int w = win_w + l + r, h = win_h + t + b, stride = w * 4, size = stride * h;
    int fd = memfd_create( "kwl-csdclient", MFD_CLOEXEC );
    if( fd < 0 || ftruncate( fd, size ) < 0 )
    {
        perror( "memfd" );
        exit( 1 );
    }
    uint32_t* px = (uint32_t*) mmap( NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0 );
    for( int y = 0; y < h; ++y )
        for( int x = 0; x < w; ++x )
        {
            bool inside = x >= l && x < l + win_w && y >= t && y < t + win_h;
            px[ y * w + x ] = inside ? 0xff2080c0 : 0x40000000;
        }
    munmap( px, size );
    wl_shm_pool* pool = wl_shm_create_pool( shm, fd, size );
    wl_buffer* buf = wl_shm_pool_create_buffer( pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888 );
    wl_buffer_add_listener( buf, &buffer_listener, NULL );
    wl_shm_pool_destroy( pool );
    close( fd );
    xdg_surface_set_window_geometry( xsurface, l, t, win_w, win_h );
    wl_surface_attach( surface, buf, 0, 0 );
    wl_surface_damage_buffer( surface, 0, 0, w, h );
    wl_surface_commit( surface );
    out( "COMMIT geometry %d,%d %dx%d surface %dx%d", l, t, win_w, win_h, w, h );
}

static void wm_base_ping( void*, xdg_wm_base* b, uint32_t serial )
{
    xdg_wm_base_pong( b, serial );
}
static const xdg_wm_base_listener wm_base_listener = { wm_base_ping };

static void xsurface_configure( void*, xdg_surface* s, uint32_t serial )
{
    xdg_surface_ack_configure( s, serial );
    configured = true;
    draw();
}
static const xdg_surface_listener xsurface_listener = { xsurface_configure };

static void toplevel_configure( void*, xdg_toplevel*, int32_t w, int32_t h, wl_array* states )
{
    cfg_w = w;
    cfg_h = h;
    cfg_max = cfg_full = false;
    uint32_t* s;
    for( s = (uint32_t*) states->data; (char*) s < (char*) states->data + states->size; ++s )
    {
        if( *s == XDG_TOPLEVEL_STATE_MAXIMIZED )
            cfg_max = true;
        if( *s == XDG_TOPLEVEL_STATE_FULLSCREEN )
            cfg_full = true;
    }
    out( "CONFIGURE %dx%d max=%d full=%d", w, h, cfg_max, cfg_full );
}
static void toplevel_close( void*, xdg_toplevel* )
{
    running = false;
}
static void toplevel_bounds( void*, xdg_toplevel*, int32_t, int32_t ) {}
static void toplevel_caps( void*, xdg_toplevel*, wl_array* ) {}
static const xdg_toplevel_listener toplevel_listener = {
    toplevel_configure, toplevel_close, toplevel_bounds, toplevel_caps
};

static void global( void*, wl_registry* r, uint32_t name, const char* iface, uint32_t )
{
    if( strcmp( iface, wl_compositor_interface.name ) == 0 )
        compositor = (wl_compositor*) wl_registry_bind( r, name, &wl_compositor_interface, 4 );
    else if( strcmp( iface, wl_shm_interface.name ) == 0 )
        shm = (wl_shm*) wl_registry_bind( r, name, &wl_shm_interface, 1 );
    else if( strcmp( iface, xdg_wm_base_interface.name ) == 0 )
    {
        wm_base = (xdg_wm_base*) wl_registry_bind( r, name, &xdg_wm_base_interface, 1 );
        xdg_wm_base_add_listener( wm_base, &wm_base_listener, NULL );
    }
}
static void global_remove( void*, wl_registry*, uint32_t ) {}
static const wl_registry_listener registry_listener = { global, global_remove };

static void command( const char* c )
{
    if( strcmp( c, "max" ) == 0 )
        xdg_toplevel_set_maximized( toplevel );
    else if( strcmp( c, "unmax" ) == 0 )
        xdg_toplevel_unset_maximized( toplevel );
    else if( strcmp( c, "full" ) == 0 )
        xdg_toplevel_set_fullscreen( toplevel, NULL );
    else if( strcmp( c, "unfull" ) == 0 )
        xdg_toplevel_unset_fullscreen( toplevel );
    else if( strcmp( c, "quit" ) == 0 )
        running = false;
    else
        out( "ERROR unknown command %s", c );
}

int main()
{
    display = wl_display_connect( NULL );
    if( display == NULL )
    {
        fprintf( stderr, "kwl_csdclient: no Wayland display\n" );
        return 1;
    }
    wl_registry* reg = wl_display_get_registry( display );
    wl_registry_add_listener( reg, &registry_listener, NULL );
    wl_display_roundtrip( display );
    if( compositor == NULL || shm == NULL || wm_base == NULL )
    {
        fprintf( stderr, "kwl_csdclient: no wl_compositor, wl_shm or xdg_wm_base\n" );
        return 1;
    }
    surface = wl_compositor_create_surface( compositor );
    xsurface = xdg_wm_base_get_xdg_surface( wm_base, surface );
    xdg_surface_add_listener( xsurface, &xsurface_listener, NULL );
    toplevel = xdg_surface_get_toplevel( xsurface );
    xdg_toplevel_add_listener( toplevel, &toplevel_listener, NULL );
    xdg_toplevel_set_app_id( toplevel, "kwl_csdclient" );
    xdg_toplevel_set_title( toplevel, "CSD" );
    wl_surface_commit( surface );

    char line[ 256 ];
    int len = 0;
    while( running )
    {
        while( wl_display_prepare_read( display ) != 0 )
            wl_display_dispatch_pending( display );
        wl_display_flush( display );
        pollfd fds[ 2 ] = { { wl_display_get_fd( display ), POLLIN, 0 }, { 0, POLLIN, 0 } };
        if( poll( fds, 2, -1 ) < 0 && errno != EINTR )
        {
            wl_display_cancel_read( display );
            break;
        }
        if( fds[ 0 ].revents & POLLIN )
            wl_display_read_events( display );
        else
            wl_display_cancel_read( display );
        if( fds[ 0 ].revents & ( POLLERR | POLLHUP ))
            break;
        wl_display_dispatch_pending( display );
        if( fds[ 1 ].revents & ( POLLIN | POLLHUP ))
        {
            int n = read( 0, line + len, sizeof( line ) - 1 - len );
            if( n <= 0 )
            {
                running = false;
                break;
            }
            len += n;
            line[ len ] = '\0';
            char* nl;
            while(( nl = strchr( line, '\n' )) != NULL )
            {
                *nl = '\0';
                command( line );
                memmove( line, nl + 1, strlen( nl + 1 ) + 1 );
                len = strlen( line );
            }
        }
    }
    wl_display_disconnect( display );
    return 0;
}
