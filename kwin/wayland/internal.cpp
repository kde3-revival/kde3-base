/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#include "internal.h"
#include "server.h"

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

Qt3InternalApi qt3i;

bool qtInternalResolve()
    {
    struct { const char* name; void** ptr; } const symbols[] =
        {
        { "qt3_internal_platform", (void**) &qt3i.platform },
        { "qt3_internal_pointer_enter", (void**) &qt3i.pointer_enter },
        { "qt3_internal_pointer_motion", (void**) &qt3i.pointer_motion },
        { "qt3_internal_pointer_button", (void**) &qt3i.pointer_button },
        { "qt3_internal_pointer_leave", (void**) &qt3i.pointer_leave },
        { "qt3_internal_pointer_wheel", (void**) &qt3i.pointer_wheel },
        { "qt3_internal_keyboard_keymap", (void**) &qt3i.keyboard_keymap },
        { "qt3_internal_keyboard_enter", (void**) &qt3i.keyboard_enter },
        { "qt3_internal_keyboard_leave", (void**) &qt3i.keyboard_leave },
        { "qt3_internal_keyboard_key", (void**) &qt3i.keyboard_key },
        { "qt3_internal_keyboard_modifiers", (void**) &qt3i.keyboard_modifiers }
        };
    bool all = true;
    for( unsigned int i = 0; i < sizeof( symbols ) / sizeof( symbols[ 0 ] ); ++i )
        {
        *symbols[ i ].ptr = dlsym( RTLD_DEFAULT, symbols[ i ].name );
        all = all && *symbols[ i ].ptr != NULL;
        }
    if( !all )
        memset( &qt3i, 0, sizeof( qt3i ));
    return all;
    }

namespace KWinWayland
{

// ---------------------------------------------------------------- buffers

// a copy of what Qt painted, as a wlroots buffer the renderer reads
struct MemBuffer
    {
    wlr_buffer base; // first
    void* data;
    size_t stride;
    };

static void memBufferDestroy( wlr_buffer* b )
    {
    MemBuffer* mb = reinterpret_cast< MemBuffer* >( b );
    free( mb->data );
    delete mb;
    }

static bool memBufferBegin( wlr_buffer* b, uint32_t, void** data, uint32_t* format, size_t* stride )
    {
    MemBuffer* mb = reinterpret_cast< MemBuffer* >( b );
    *data = mb->data;
    *format = DRM_FORMAT_XRGB8888;
    *stride = mb->stride;
    return true;
    }

static void memBufferEnd( wlr_buffer* )
    {
    }

static const wlr_buffer_impl mem_buffer_impl =
    {
    memBufferDestroy, NULL, NULL, memBufferBegin, memBufferEnd
    };

static wlr_buffer* copyBuffer( const unsigned char* pixels, int w, int h, int stride )
    {
    MemBuffer* mb = new MemBuffer();
    mb->stride = w * 4;
    mb->data = malloc( mb->stride * h );
    for( int y = 0; y < h; ++y )
        memcpy( static_cast< char* >( mb->data ) + y * mb->stride, pixels + y * stride, mb->stride );
    wlr_buffer_init( &mb->base, &mem_buffer_impl, w, h );
    return &mb->base;
    }

// ---------------------------------------------------------------- InternalWindow

InternalWindow::InternalWindow( InternalWindows* o, int i )
    : id( i ), parent( 0 ), popup( false ), grab( false ), mapped( false ), node( 0 ),
      tree( 0 ), tree_x( 0 ), tree_y( 0 ), decoration( 0 ), owner( o )
    {
    memset( &geometry, 0, sizeof( geometry ));
    tree = owner->layer;
    node = wlr_scene_buffer_create( tree, NULL );
    wlr_scene_node_set_enabled( &node->node, false );
    }

InternalWindow::~InternalWindow()
    {
    wlr_scene_node_destroy( &node->node );
    }

void InternalWindow::reparent( wlr_scene_tree* t, int tx, int ty )
    {
    tree = t;
    tree_x = tx;
    tree_y = ty;
    wlr_scene_node_reparent( &node->node, t );
    updatePosition();
    }

void InternalWindow::detach()
    {
    decoration = NULL;
    wlr_scene_node_set_enabled( &node->node, false );
    reparent( owner->layer, 0, 0 );
    }

void InternalWindow::updatePosition()
    {
    wlr_scene_node_set_position( &node->node, geometry.x - tree_x, geometry.y - tree_y );
    }

// ---------------------------------------------------------------- InternalWindows

InternalWindows::InternalWindows( Server* s )
    : server( s ), layer( 0 ), ptr( 0 ), cursor_name( "default" ), buttons( 0 )
    {
    windows.setAutoDelete( true );
    memset( &platform, 0, sizeof( platform ));
    layer = wlr_scene_tree_create( &server->scene->tree ); // created last: on top
    }

InternalWindows::~InternalWindows()
    {
    windows.clear();
    wlr_scene_node_destroy( &layer->node );
    }

bool InternalWindows::available()
    {
    static int resolved = -1;
    if( resolved < 0 )
        resolved = qtInternalResolve() ? 1 : 0;
    return resolved == 1;
    }

bool InternalWindows::install( int screen_width, int screen_height )
    {
    if( !available())
        return false;
    platform.version = 1;
    platform.data = this;
    platform.screen_width = screen_width;
    platform.screen_height = screen_height;
    platform.map = map;
    platform.unmap = unmap;
    platform.geometry = geometry;
    platform.update = update;
    platform.cursor = cursor;
    return qt3_internal_platform( &platform );
    }

InternalWindow* InternalWindows::find( int id ) const
    {
    return windows.find( id );
    }

InternalWindow* InternalWindows::fromNode( wlr_scene_node* n ) const
    {
    if( n == NULL || n->type != WLR_SCENE_NODE_BUFFER )
        return NULL;
    for( QIntDictIterator< InternalWindow > it( windows ); it.current(); ++it )
        if( &it.current()->node->node == n )
            return it.current();
    return NULL;
    }

InternalWindow* InternalWindows::grabbingPopup() const
    {
    // the last one mapped: submenus come after their menu
    InternalWindow* top = NULL;
    for( QIntDictIterator< InternalWindow > it( windows ); it.current(); ++it )
        if( it.current()->mapped && it.current()->popup && it.current()->grab
            && ( top == NULL || it.current()->id > top->id ))
            top = it.current();
    return top;
    }

void InternalWindows::pointerMotion( InternalWindow* w, double lx, double ly )
    {
    if( buttons != 0 && ptr != NULL )
        w = ptr; // the window the button went down on keeps the pointer
    if( w != ptr )
        {
        if( ptr != NULL )
            qt3_internal_pointer_leave( ptr->id );
        ptr = w;
        if( ptr != NULL )
            qt3_internal_pointer_enter( ptr->id, lx - ptr->geometry.x, ly - ptr->geometry.y );
        return;
        }
    if( ptr != NULL )
        qt3_internal_pointer_motion( lx - ptr->geometry.x, ly - ptr->geometry.y );
    }

void InternalWindows::pointerButton( int button, bool pressed )
    {
    if( ptr == NULL )
        return;
    if( pressed )
        buttons |= 1 << button;
    else
        buttons &= ~( 1 << button );
    qt3_internal_pointer_button( button, pressed );
    }

void InternalWindows::releasePointer()
    {
    if( ptr == NULL )
        return;
    for( int b = 1; b <= 3; ++b )
        if( buttons & ( 1 << b ))
            qt3_internal_pointer_button( b, false );
    buttons = 0;
    qt3_internal_pointer_leave( ptr->id );
    ptr = NULL;
    }

void InternalWindows::pointerWheel( int delta, bool horizontal )
    {
    if( ptr != NULL )
        qt3_internal_pointer_wheel( delta, horizontal );
    }

// ---- Qt's calls

void InternalWindows::map( void* data, int id, int parent, int popup, int grab, int x, int y, int w, int h )
    {
    InternalWindows* self = static_cast< InternalWindows* >( data );
    InternalWindow* win = self->windows.find( id );
    if( win == NULL )
        {
        win = new InternalWindow( self, id );
        self->windows.insert( id, win );
        }
    win->parent = parent;
    win->popup = popup;
    win->grab = grab;
    win->mapped = true;
    win->geometry.x = x;
    win->geometry.y = y;
    win->geometry.width = w;
    win->geometry.height = h;
    if( win->decoration == NULL )
        win->updatePosition();
    wlr_scene_node_set_enabled( &win->node->node, true );
    if( win->tree == self->layer )
        wlr_scene_node_raise_to_top( &win->node->node );
    self->server->log( "INTERNAL MAP %d%s %d,%d %dx%d", id, popup ? " popup" : "", x, y, w, h );
    self->server->internalMapped( win );
    }

void InternalWindows::unmap( void* data, int id )
    {
    InternalWindows* self = static_cast< InternalWindows* >( data );
    InternalWindow* win = self->windows.find( id );
    if( win == NULL )
        return;
    win->mapped = false;
    wlr_scene_node_set_enabled( &win->node->node, false );
    if( self->ptr == win )
        {
        self->ptr = NULL;
        self->buttons = 0;
        }
    self->server->log( "INTERNAL UNMAP %d", id );
    self->server->internalUnmapped( win );
    }

void InternalWindows::geometry( void* data, int id, int x, int y, int w, int h )
    {
    InternalWindows* self = static_cast< InternalWindows* >( data );
    InternalWindow* win = self->windows.find( id );
    if( win == NULL )
        return;
    win->geometry.x = x;
    win->geometry.y = y;
    win->geometry.width = w;
    win->geometry.height = h;
    if( win->decoration == NULL ) // a decoration follows its client (Decoration::layout())
        win->updatePosition();
    }

void InternalWindows::update( void* data, int id, const unsigned char* pixels, int w, int h, int stride )
    {
    InternalWindows* self = static_cast< InternalWindows* >( data );
    InternalWindow* win = self->windows.find( id );
    if( win == NULL || w <= 0 || h <= 0 )
        return;
    wlr_buffer* b = copyBuffer( pixels, w, h, stride );
    wlr_scene_buffer_set_buffer( win->node, b );
    wlr_buffer_drop( b ); // the scene keeps its own lock
    }

void InternalWindows::cursor( void* data, const char* name )
    {
    InternalWindows* self = static_cast< InternalWindows* >( data );
    self->cursor_name = name;
    if( self->ptr != NULL )
        self->server->setCursorName( name );
    }

} // namespace
