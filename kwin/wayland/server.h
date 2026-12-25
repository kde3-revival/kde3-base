/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_WAYLAND_SERVER_H
#define KWIN_WAYLAND_SERVER_H

/*
 kwin_wayland, stage F0 (docs/kwin3-wayland-design.md in kde3-packaging):
 the skeleton of KWin as a Wayland compositor on wlroots.

 One process, one thread, Qt 3's event loop on top: the fd of the
 wl_event_loop is a QSocketNotifier, the clients are flushed when Qt is
 about to block (QEventLoop::aboutToBlock).  wlroots' own timers and idle
 sources go through the same fd.

 What F0 does: outputs (DRM/KMS, nested in a Wayland or X11 session, or
 headless, as WLR_BACKENDS chooses), xdg-shell toplevels and popups in a
 wlr_scene, a stacking order with click to focus and raise, the keyboard
 (xkb, $XKB_DEFAULT_*), cursors (the client's or the xcursor theme),
 interactive move and resize (the client's request, or Alt + left /
 right button anywhere in the window as KWin's defaults), maximize,
 fullscreen and minimize requests, Alt+Tab, Alt+F4, the clipboard and the
 primary selection.  No decorations yet: the clients draw their own frame
 (stage F1 brings KWin's decorations).  None of KWin's window management
 (placement, rules, activation, desktops) yet: stage F2.

 Testing without real input (KWIN_WAYLAND_CONTROL=<fifo>): see control().
*/

#include <qobject.h>
#include <qptrlist.h>
#include <qstring.h>
#include <qcstring.h>
#include <qmap.h>

#include "wlr.h"
#include "screendesktops.h"

class QSocketNotifier;

namespace KWinWayland
{

class Server;
class InternalWindows;
class InternalWindow;
class Decoration;
class Decorations;
class WindowMenu;
class WlTabBox;
class Kde3Wm;

// a wl_listener calling a member function of its owner
template< class T >
class Listener
    {
    public:
        typedef void (T::*Handler)( void* data );
        Listener() : owner( 0 ), handler( 0 ) { wl_list_init( &l.link ); l.notify = 0; }
        ~Listener() { disconnect(); }
        void connect( wl_signal* signal, T* o, Handler h )
            {
            disconnect();
            owner = o;
            handler = h;
            l.notify = notify;
            wl_signal_add( signal, &l );
            }
        void disconnect()
            {
            if( l.notify != 0 )
                wl_list_remove( &l.link );
            wl_list_init( &l.link );
            l.notify = 0;
            }
    private:
        static void notify( wl_listener* listener, void* data )
            {
            Listener* self = reinterpret_cast< Listener* >( listener ); // l is the first member
            ( self->owner->*self->handler )( data );
            }
        wl_listener l; // first
        T* owner;
        Handler handler;
    };

class Output
    {
    public:
        Output( Server* s, wlr_output* o );
        ~Output();
        void frame( void* );
        void requestState( void* );
        void destroy( void* );
        Server* server;
        wlr_output* output;
        wlr_scene_output* scene_output;
        wlr_scene_rect* background; // until kdesktop draws the desktop (stage E)
        void updateBackground();
        QCString shot; // a screenshot is wanted with the next frame
    private:
        Listener< Output > frame_l, request_state_l, destroy_l;
    };

class View
    {
    public:
        View( Server* s, wlr_xdg_toplevel* t );
        ~View();
        void map( void* );
        void unmap( void* );
        void commit( void* );
        void destroy( void* );
        void requestMove( void* );
        void requestResize( void* );
        void requestMaximize( void* );
        void requestFullscreen( void* );
        void requestMinimize( void* );
        void setTitle( void* );
        void setXdgDecoration( wlr_xdg_toplevel_decoration_v1* d );
        void decorationRequestMode( void* );
        void decorationDestroy( void* );
        // xdg-decoration: answer the client (server side when KWin decorates)
        void configureDecorationMode();
        // KWin's decoration (server side) for a mapped client, or none
        void updateDecoration();
        QString title() const;
        QString appId() const;
        // the window geometry (without the client's shadows) in layout coordinates
        wlr_box geometry() const;
        void setPosition( int x, int y );
        void setGeometry( const wlr_box& b ); // position now, size with the client's next commit
        int id;
        Server* server;
        wlr_xdg_toplevel* toplevel;
        wlr_scene_tree* frame; // in the windows layer: the decoration, then tree
        wlr_scene_tree* tree; // the client's surfaces
        wlr_xdg_toplevel_decoration_v1* xdg_decoration;
        bool ssd; // the client agreed to server side decorations
        Decoration* decoration;
        bool maximized;
        int last_w, last_h; // the size of the last commit
        // the window geometry's offset in the surface (xdg_surface
        // set_window_geometry) of the last commit: client side shadows
        int last_gx, last_gy;
        // kde3-shell (kde3_toplevel_v1): what the application told us, X11's
        // USPosition, _NET_WM_WINDOW_TYPE, _NET_WM_STATE
        wl_resource* k3;
        bool k3_has_position;
        int k3_x, k3_y; // the frame's top left corner it asked for
        uint32_t k3_type, k3_states;
        // _NET_WM_STRUT_PARTIAL (kde3_toplevel_v1.set_strut): left, right,
        // top, bottom: width, start, end each
        int k3_strut[ 12 ];
        bool hasStrut() const;
        // KWin's special windows: the desktop (kdesktop), docks (kicker):
        // no decoration, not placed, not moved, never in the tab box
        bool isDesktop() const;
        bool isDock() const;
        bool isSpecial() const { return isDesktop() || isDock(); }
        // the window geometry plus the decoration's borders (no decoration: none)
        void frameExtents( int& left, int& top, int& right, int& bottom ) const;
        // tell the client where it is (kde3_toplevel_v1.geometry)
        void sendGeometry();
        // the application asked for its frame at x, y
        void requestPosition( int x, int y );
        // the virtual desktop, 1..n, -1: all desktops (NET::OnAllDesktops)
        int desktop;
        bool isOnAllDesktops() const { return desktop == -1; }
        bool keepAbove() const { return keep_above; }
        bool keepBelow() const { return keep_below; }
        bool keep_above, keep_below; // the layer (KWin: Above/Below others)
        // tell the client its states (kde3_toplevel_v1.states)
        void sendStates();
        int x, y; // of the surface's origin
        bool mapped;
        bool minimized;
        wlr_box restore; // the geometry before maximize/fullscreen
        bool has_restore;
        // KWin's ScreenHome: where it lived before its output went away
        // (geometries relative to the output's top left corner); empty id:
        // none.  It goes back when the output returns, unless the user moved
        // it meanwhile
        QString home_id;
        wlr_box home_geometry, home_restore;
        bool home_has_restore, home_maximized, home_fullscreen, home_user_moved;
        int pending_move_x, pending_move_y; // a position to apply when the size arrives (resize from left/top)
        uint32_t pending_edges;
    private:
        Listener< View > map_l, unmap_l, commit_l, destroy_l, move_l, resize_l,
            maximize_l, fullscreen_l, minimize_l, title_l, deco_mode_l, deco_destroy_l;
    };

class Popup
    {
    public:
        Popup( Server* s, wlr_xdg_popup* p );
        void commit( void* );
        void map( void* );
        void unmap( void* );
        void destroy( void* );
        Server* server;
        wlr_xdg_popup* popup;
    private:
        Listener< Popup > commit_l, map_l, unmap_l, destroy_l;
    };

class Keyboard
    {
    public:
        Keyboard( Server* s, wlr_keyboard* k, bool configure = true );
        ~Keyboard();
        void modifiers( void* );
        void key( void* );
        void destroy( void* );
        Server* server;
        wlr_keyboard* keyboard;
    private:
        Listener< Keyboard > modifiers_l, key_l, destroy_l;
    };

class Server : public QObject
    {
    Q_OBJECT
    public:
        Server();
        ~Server();
        // creates the display, the backend and the globals, starts the
        // backend (the outputs exist afterwards) and exports
        // WAYLAND_DISPLAY; false on failure.  Before QApplication: Qt's
        // internal platform wants the size of the layout
        bool start();
        // quit (KWL: QUIT why) when fd becomes readable: --session's end
        void quitWhenReadable( int fd, const char* why );
        // KWin's own Qt windows (InternalWindows) when Qt can; before
        // QApplication too
        bool installInternalPlatform();
        // once QApplication exists: Qt's event loop drives wlroots
        void attachToQt();
        // after the event loop, while Qt still runs: the clients go (and
        // with them the decorations, Qt widgets), then KWin's own windows
        void shutdown();
        // KWin's decoration plugin (with Qt's internal platform); then
        // kde3-shell tells Qt 3 clients not to draw frames of their own
        void loadDecorations();
        Decorations* decorations; // NULL: none
        View* activeView() const;
        void internalMapped( InternalWindow* w );
        void internalUnmapped( InternalWindow* w );
        void setCursorName( const char* name );
        const char* socketName() const { return socket; }

        // called by the objects above
        void outputAdded( wlr_output* o );
        void viewMapped( View* v );
        void viewUnmapped( View* v );
        void viewDestroyed( View* v );
        void popupDestroyed( Popup* p );
        // a grabbing popup has the keyboard (xdg-shell: "the top most
        // grabbing popup will always have keyboard focus"); gone: back to
        // its grabbing parent popup or to the active window
        void popupMapped( Popup* p );
        void popupGone( Popup* p );
        void keyboardDestroyed( Keyboard* k );
        void outputDestroyed( Output* o );
        // hotplug: the windows follow the outputs (KWin's updateScreens())
        void outputsChanged();
        void leaveOutput( View* v, const QString& id, const wlr_box& from, const wlr_box& to );
        void returnHome( View* v, const wlr_box& output );
        // geometry() g (window geometry) moved inside the output box m, the
        // frame with it; maximized and full screen windows refitted there
        void placeInside( View* v, wlr_box g, const wlr_box& m );
        void refit( View* v );
        QMap< QString, wlr_box > output_boxes; // by identity, the last layout
        bool profile_layout; // the outputs placed by a displayrc profile
        QCString test_serial; // "output add WxH ID": the next output's serial (its identity)
        // false: not a compositor shortcut, the client gets the key
        bool handleShortcut( uint32_t modifiers, xkb_keysym_t sym );
        void runProgram( const QCString& command );
        void focusView( View* v );
        void beginInteractive( View* v, bool move, uint32_t edges );
        // the window menu's Move and Resize (KWin: Alt+F7, Alt+F8): the
        // pointer moves or resizes the window without a button; a click or
        // Return ends it, Escape puts the window back
        void beginKeyboardMove( View* v, bool move );
        void setKeepAbove( View* v, bool on );
        void setKeepBelow( View* v, bool on );
        // KWin's window operations menu for v at x, y
        void showWindowMenu( View* v, int x, int y );
        // virtual desktops, KWin's ScreenDesktops: every output shows one of
        // the desktops 1..n (all the same one unless kwinrc [Desktops]
        // PerMonitor, the default); a window is visible when its desktop is
        // the one of the output that shows most of it
        int numberOfDesktops() const { return desktops.desktopCount(); }
        QString desktopName( int d ) const;
        int outputIndex( wlr_output* o ) const; // in KWin's numbering (the first first), -1
        int screenOf( View* v ) const; // the output showing most of it
        int pointerScreen() const;
        int currentDesktop( int screen ) const { return desktops.current( screen ); }
        bool isOnShownDesktop( View* v ) const;
        void setCurrentDesktop( int screen, int desktop );
        void setViewDesktop( View* v, int desktop ); // -1: all desktops
        void setDesktopName( int desktop, const QString& name );
        void setNumberOfDesktops( int count ); // the windows of desktops gone go to the last one
        // KWin's activation from a pager or the tab box: shown again, its
        // output switched to its desktop, raised and focused
        void activate( View* v );
        void unminimize( View* v );
        // in its layer, the focus stays (KWin's raiseClient/lowerClient)
        void raise( View* v );
        void lower( View* v );
        // v moved from the output with that index: a shown window takes the
        // desktop of its new output (KWin's clientScreenChanged)
        void viewScreenChanged( View* v, int from );
        void updateVisibility( View* v );
        // kwinrc [Desktops]: the number, PerMonitor, the names
        void loadDesktopSettings();
        // KWin's TabBox (Alt+Tab): the windows in the order of the focus
        // chain; true if the key was the TabBox's (all keys while it is up)
        bool tabBoxKey( xkb_keysym_t sym, bool pressed );
        // an entry was chosen (Alt let go, Return, a click)
        void tabBoxChoose( View* v );
        // the keys go to one of KWin's own windows (a menu): NULL if not
        InternalWindow* keyboardTarget() const;
        // a key while the compositor holds the keyboard (a move from the
        // menu); true if it took it
        bool interactiveKey( xkb_keysym_t sym, bool pressed );
        // the keyboard's keymap and modifiers for KWin's own windows
        void internalKeymap( wlr_keyboard* k );
        void internalModifiers( wlr_keyboard* k );
        bool isGrabbed( View* v ) const; // being moved or resized
        void endInteractive( bool cancel );
        // a press on a title bar: the move begins after the drag distance
        void pendingMove( View* v );
        void maximize( View* v, bool on );
        void fullscreen( View* v, bool on );
        void minimize( View* v );
        void takeShot( Output* o );
        // the usable area of the output the view is mostly on
        wlr_box outputArea( View* v ) const;
        // KWin's work areas: an output (index) on a desktop less the struts
        // of the docks on it (MaximizeArea, PlacementArea), the layout's box
        // less all of them (_NET_WORKAREA)
        wlr_box workArea( int screen, int desktop ) const;
        wlr_box workArea( int desktop ) const;
        // the work area of the output of v (or under the pointer: NULL) on
        // the desktop it shows
        wlr_box workAreaFor( View* v ) const;
        // a strut changed (mapped, unmapped, moved to another desktop):
        // maximized windows follow, KWL: WORKAREA lines
        void updateWorkAreas();
        QStringList logged_areas;
        void log( const char* fmt, ... ) __attribute__(( format( printf, 2, 3 )));
        QCString quit_reason; // quitWhenReadable()
        static int quitWhenReadableHandler( int fd, uint32_t mask, void* data );

        wl_display* display;
        wlr_backend* backend;
        wlr_session* session;
        wlr_renderer* renderer;
        wlr_allocator* allocator;
        wlr_scene* scene;
        wlr_scene_tree* background_tree; // the layers, bottom first
        wlr_scene_tree* below_tree; // keep below others
        wlr_scene_tree* windows_tree;
        wlr_scene_tree* dock_tree; // docks (KWin's DockLayer)
        wlr_scene_tree* above_tree; // keep above others
        WindowMenu* window_menu;
        QPtrList< View > focus_chain; // the most recently active first (KWin's)
        KWinInternal::ScreenDesktops desktops; // KWin's, free of X11
        QStringList desktop_names;
        void updateOutputIds();
        void applyOutputProfile();
        View* nextShown( int screen, View* except );
        WlTabBox* tabbox; // NULL: without Qt's internal platform, no list shown
        bool tabbox_active;
        QPtrList< View > tabbox_list;
        View* tabbox_current;
        void tabBoxStart( bool forward );
        void tabBoxStep( bool forward );
        void tabBoxEnd();
        wlr_scene_output_layout* scene_layout;
        wlr_output_layout* output_layout;
        wlr_xdg_shell* xdg_shell;
        wlr_cursor* cursor;
        wlr_xcursor_manager* cursor_mgr;
        wlr_seat* seat;
        QPtrList< View > views; // stacking order, top first
        QPtrList< Output > outputs;
        QPtrList< Keyboard > keyboards;
        Keyboard* virtual_keyboard; // the test driver's
        InternalWindows* internals; // NULL: Qt has no internal platform
        Kde3Wm* kde3wm; // kde3_wm_v1: the window list for taskbars and pagers
    private slots:
        void dispatch();
        void aboutToBlock();
        void control();
    private:
        void newOutput( void* );
        void newInput( void* );
        void newVirtualKeyboard( void* );
        void newToplevel( void* );
        void newPopup( void* );
        void newToplevelDecoration( void* );
        void cursorMotion( void* );
        void cursorMotionAbsolute( void* );
        void cursorButton( void* );
        void cursorAxis( void* );
        void cursorFrame( void* );
        void requestCursor( void* );
        void requestSelection( void* );
        void requestPrimarySelection( void* );
        void processMotion( uint32_t time );
        void pointerButton( uint32_t time, uint32_t button, bool pressed );
        // what is under the pointer: a client's surface (and its view), or
        // one of KWin's own windows
        View* viewAt( double lx, double ly, wlr_surface** surface, double* sx, double* sy,
                      InternalWindow** internal = NULL );
        void updateCapabilities();
        void place( View* v );
        // the test driver (KWIN_WAYLAND_CONTROL)
        void runCommand( const QCString& line );
        void testKey( const QCString& combo );
        void testType( const QString& text );
        bool keysymToKey( xkb_keysym_t sym, uint32_t* keycode, bool* shift, bool* level3 );
        void testKeycode( uint32_t keycode, bool pressed );
        uint32_t now() const;

        const char* socket;
        QSocketNotifier* notifier;
        QSocketNotifier* control_notifier;
        int control_fd;
        QCString control_buffer;
        int next_id;
        // the interactive move/resize
        enum { GrabNone, GrabMove, GrabResize } grab_mode;
        View* grab_view;
        View* pending_move_view;
        // KWin's active window; the keyboard may be on one of its popups or
        // on a popup of a dock (KWin: docks never take the focus on a click,
        // their menus grab the keyboard)
        View* active_view;
        bool grab_by_click; // a move/resize from the menu: no button held
        int grab_screen; // the output it was on when the move began
        InternalWindow* keyboard_internal; // has our keyboard focus
        double pending_x, pending_y;
        double grab_x, grab_y;
        wlr_box grab_geometry;
        uint32_t grab_edges;
        Listener< Server > new_output_l, new_input_l, new_virtual_keyboard_l,
            new_toplevel_l, new_popup_l, cursor_motion_l, cursor_motion_absolute_l,
            cursor_button_l, cursor_axis_l, cursor_frame_l, request_cursor_l,
            request_selection_l, request_primary_selection_l, new_toplevel_decoration_l;
        wlr_xdg_decoration_manager_v1* xdg_decoration_mgr;
        wl_global* kde3_shell;
        wlr_virtual_keyboard_manager_v1* virtual_keyboard_mgr;
    };

} // namespace

#endif
