/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

// Qt/KDE headers before X11's (Xlib's Bool macro)
#include <kconfig.h>
#include <kdebug.h>
#include <kglobal.h>
#include <kprocess.h>
#include <kstandarddirs.h>
#include <qapplication.h>
#include <qdesktopwidget.h>
#include <qtimer.h>

#include "remoteoutput.h"
#include "client.h"
#include "workspace.h"

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#ifdef KWIN_HAVE_XRANDR
#include <X11/extensions/Xrandr.h>
#endif
#include <signal.h>
#include <time.h>
#include <string.h>
#include <unistd.h>

// the names kde3-kwinremote's sink uses (x11/kwinremote-x11.h)
#define KWR_ATOM_OUTPUT "_KDE_REMOTE_OUTPUT"
#define KWR_ATOM_STATE "_KDE_REMOTE_OUTPUT_STATE"
#define KWR_ATOM_FOCUS "_KDE_REMOTE_OUTPUT_FOCUS"
#define KWR_ATOM_COMMAND "_KDE_REMOTE_OUTPUT_COMMAND"
#define KWR_ATOM_RESERVED "_KDE_NET_RESERVED_SCREENS"
#define KWR_CMD_RELEASE_BLOCK 1
#define KWR_CMD_UNBLOCK 2
#define KWR_CMD_RELEASE 3
#define KWR_CMD_QUIT 4

extern Time qt_x_time;

namespace KWinInternal
{

RemoteOutput::RemoteOutput( Workspace* w )
    : ws( w )
    , proc( NULL )
    , win( None )
    , focus( false )
    , state( 0 )
    , reserved( false )
    , locked( false )
    , stopping( false )
    , restore_pending( false )
    , qt_leaves_out( true )
    {
    Display* dpy = qt_xdisplay();
    atom_output = XInternAtom( dpy, KWR_ATOM_OUTPUT, False );
    atom_state = XInternAtom( dpy, KWR_ATOM_STATE, False );
    atom_focus = XInternAtom( dpy, KWR_ATOM_FOCUS, False );
    atom_command = XInternAtom( dpy, KWR_ATOM_COMMAND, False );
    atom_reserved = XInternAtom( dpy, KWR_ATOM_RESERVED, False );
    atom_pid = XInternAtom( dpy, "_NET_WM_PID", False );
    restart_timer = new QTimer( this );
    connect( restart_timer, SIGNAL( timeout()), SLOT( launch()));
    screens_timer = new QTimer( this );
    connect( screens_timer, SIGNAL( timeout()), SLOT( screensChanged()));
    randr_event = -1;
#ifdef KWIN_HAVE_XRANDR
    int err;
    if( !XRRQueryExtension( dpy, &randr_event, &err ))
        randr_event = -1;
#endif
    root_mask = -1;
    // a KWin that crashed may have left the monitor reserved
    XDeleteProperty( dpy, qt_xrootwin(), atom_reserved );
    }

RemoteOutput::~RemoteOutput()
    {
    stop();
    if( restore_pending ) // KWin exits: no monitor change comes any more
        {
        restore_pending = false;
        restoreClients();
        }
    }

void RemoteOutput::loadSettings()
    {
    KConfigGroupSaver saver( KGlobal::config(), "RemoteOutput" );
    KConfig* cfg = KGlobal::config();
    if( cfg->readBoolEntry( "Enabled", false ) && !cfg->readEntry( "Host" ).isEmpty())
        start( cfg->readEntry( "Host" ), cfg->readEntry( "Monitor" ));
    }

bool RemoteOutput::findMonitor( const QString& name, QRect& r, QString& found ) const
    {
    bool ok = false;
#ifdef KWIN_HAVE_XRANDR // RandR's monitors (1.5), else none to lend
    Display* dpy = qt_xdisplay();
    int count = 0;
    XRRMonitorInfo* info = XRRGetMonitors( dpy, qt_xrootwin(), True, &count );
    for( int i = 0;
         info != NULL && i < count && !ok;
         ++i )
        {
        char* n = XGetAtomName( dpy, info[ i ].name );
        QString mname = n != NULL ? QString::fromLatin1( n ) : QString::null;
        if( n != NULL )
            XFree( n );
        // no name given: the first monitor that is not the primary one
        if( name.isEmpty() ? !info[ i ].primary && count > 1 : mname == name )
            {
            r = QRect( info[ i ].x, info[ i ].y, info[ i ].width, info[ i ].height );
            found = mname;
            ok = true;
            }
        }
    if( info != NULL )
        XRRFreeMonitors( info );
#else
    Q_UNUSED( name ); Q_UNUSED( r ); Q_UNUSED( found );
#endif
    return ok;
    }

bool RemoteOutput::start( const QString& h, const QString& m )
    {
    if( proc != NULL || reserved )
        stop();
    QRect r;
    QString found;
    if( h.isEmpty() || !findMonitor( m, r, found ))
        {
        kdWarning( 1212 ) << "remote output: no monitor " << ( m.isEmpty() ? QString( "(not primary)" ) : m ) << endl;
        return false;
        }
    host = h;
    monitor = found;
    rect = r;
    stopping = false;
    crashes.clear();
    reserve();
    // per monitor desktops: Qt leaves the monitor out (reserved screens), and
    // KWin moves its windows as for a monitor unplugged (keeping their
    // desktops, back home when it returns); classic mode moves none
    if( !ws->desktopsPerScreen())
        moveClientsOff();
    else // a Qt that doesn't: RemoteOutput moves them
        QTimer::singleShot( 2000, this, SLOT( checkReserved()));
    launch();
    return true;
    }

void RemoteOutput::launch()
    {
    if( stopping || !reserved )
        return;
    delete proc;
    proc = new KProcess;
    QString exe = KStandardDirs::findExe( "kwin_remote_sink" );
    if( exe.isEmpty())
        exe = "kwin_remote_sink";
    *proc << exe << "--connect" << host
          << "--geometry" << QString( "%1x%2+%3+%4" ).arg( rect.width()).arg( rect.height()).arg( rect.x()).arg( rect.y());
    connect( proc, SIGNAL( processExited( KProcess* )), SLOT( processExited( KProcess* )));
    if( !proc->start( KProcess::NotifyOnExit ))
        {
        kdWarning( 1212 ) << "remote output: cannot start " << exe << endl;
        delete proc;
        proc = NULL;
        giveBack();
        }
    }

void RemoteOutput::processExited( KProcess* )
    {
    win = None;
    setFocus( false );
    if( stopping )
        return;
    // restarted, unless it keeps dying
    time_t now = time( NULL );
    crashes.append( now );
    while( !crashes.isEmpty() && now - crashes.first() > 60 )
        crashes.remove( crashes.begin());
    if( crashes.count() > 5 )
        {
        kdWarning( 1212 ) << "remote output: kwin_remote_sink keeps exiting, giving the monitor back" << endl;
        stopping = true;
        giveBack();
        return;
        }
    restart_timer->start( 1000, true );
    }

void RemoteOutput::stop()
    {
    stopping = true;
    restart_timer->stop();
    setFocus( false );
    if( win != None )
        sendCommand( KWR_CMD_QUIT );
    if( proc != NULL )
        {
        if( proc->isRunning())
            {
            // the sink lets go of the keyboard and closes its window on SIGTERM
            proc->kill( SIGTERM );
            for( int i = 0;
                 i < 50 && proc->isRunning();
                 ++i )
                {
                usleep( 10000 );
                proc->wait( 0 );
                }
            }
        delete proc;
        proc = NULL;
        }
    win = None;
    if( reserved )
        {
        giveBack();
        }
    }

QString RemoteOutput::status() const
    {
    if( !reserved )
        return "off";
    static const char* const states[] = { "connecting", "active", "interrupted" };
    return QString( "%1 on %2 (%3x%4+%5+%6): %7%8" ).arg( host ).arg( monitor ).arg( rect.width()).arg( rect.height())
        .arg( rect.x()).arg( rect.y())
        .arg( win == None ? "starting" : states[ state >= 0 && state <= 2 ? state : 0 ] )
        .arg( focus ? ", has the keyboard" : "" );
    }

void RemoteOutput::reserve()
    {
    // "xrandr --setmonitor/--delmonitor" only send a ConfigureNotify of the
    // root window, which KWin does not select otherwise
    XWindowAttributes wa;
    if( root_mask == -1 && XGetWindowAttributes( qt_xdisplay(), qt_xrootwin(), &wa ))
        {
        root_mask = wa.your_event_mask;
        XSelectInput( qt_xdisplay(), qt_xrootwin(), root_mask | StructureNotifyMask );
        }
    long data[ 4 ] = { rect.x(), rect.y(), rect.width(), rect.height() };
    XChangeProperty( qt_xdisplay(), qt_xrootwin(), atom_reserved, XA_CARDINAL, 32, PropModeReplace,
        (unsigned char*) data, 4 );
    reserved = true;
    qt_leaves_out = true; // (checkReserved() finds out)
    }

// the monitor back to the desktop, the windows RemoteOutput moved back to it
void RemoteOutput::giveBack()
    {
    unreserve();
    if( ws->desktopsPerScreen() && qt_leaves_out && !moved.isEmpty())
        restore_pending = true; // once the monitor is a QDesktopWidget screen again: screensChanged()
    else
        restoreClients();
    }

// per monitor desktops: Qt should have left the monitor out by now (a Qt
// without reserved screens, a monitor it doesn't see as one screen)
void RemoteOutput::checkReserved()
    {
    if( !reserved || stopping || !ws->desktopsPerScreen())
        return;
    QDesktopWidget* dw = QApplication::desktop();
    for( int i = 0;
         i < dw->numScreens();
         ++i )
        if( rect.contains( dw->screenGeometry( i ).center()))
            {
            kdWarning( 1212 ) << "remote output: Qt still has the lent monitor, moving its windows off" << endl;
            qt_leaves_out = false;
            moveClientsOff();
            return;
            }
    }

// the windows moved off a monitor lent before, back once it is a
// QDesktopWidget screen again (not those of the monitor lent now)
void RemoteOutput::restorePending()
    {
    QDesktopWidget* dw = QApplication::desktop();
    QValueList< Client* > done;
    bool waiting = false;
    for( QMap< Client*, QRect >::ConstIterator it = moved.begin();
         it != moved.end();
         ++it )
        {
        const QPoint home = it.data().center();
        if( reserved && rect.contains( home ))
            continue; // lent again: restored when given back
        if( dw->screenNumber( home ) < 0 )
            {
            waiting = true; // its monitor isn't back yet
            continue;
            }
        Client* c = it.key();
        if( moved_to.contains( c ) && c->geometry() == moved_to[ c ] )
            c->setGeometry( it.data());
        done.append( c );
        }
    for( QValueList< Client* >::ConstIterator it = done.begin();
         it != done.end();
         ++it )
        {
        moved.remove( *it );
        moved_to.remove( *it );
        }
    restore_pending = waiting;
    }

void RemoteOutput::unreserve()
    {
    XDeleteProperty( qt_xdisplay(), qt_xrootwin(), atom_reserved );
    reserved = false;
    if( root_mask != -1 )
        {
        XSelectInput( qt_xdisplay(), qt_xrootwin(), root_mask );
        root_mask = -1;
        }
    }

// the local monitor windows go to: the primary one, else any other
QRect RemoteOutput::localArea() const
    {
    QRect best;
#ifdef KWIN_HAVE_XRANDR
    Display* dpy = qt_xdisplay();
    int count = 0;
    XRRMonitorInfo* info = XRRGetMonitors( dpy, qt_xrootwin(), True, &count );
    for( int i = 0;
         info != NULL && i < count;
         ++i )
        {
        QRect m( info[ i ].x, info[ i ].y, info[ i ].width, info[ i ].height );
        if( m.intersects( rect ))
            continue;
        if( best.isNull() || info[ i ].primary )
            best = m;
        }
    if( info != NULL )
        XRRFreeMonitors( info );
#endif
    if( best.isNull())
        best = QApplication::desktop()->screenGeometry( QApplication::desktop()->primaryScreen());
    return best;
    }

void RemoteOutput::checkClient( Client* c )
    {
    if( !reserved || c == NULL || c->isDesktop() || c->isDock() || c->isTopMenu())
        return;
    QRect g = c->geometry();
    QRect in = g.intersect( rect );
    // mostly on the lent monitor (a window overlapping it a little stays)
    if( !rect.contains( g.center()) && in.width() * in.height() * 2 < g.width() * g.height())
        return;
    QRect target = localArea();
    if( !moved.contains( c ))
        moved[ c ] = g;
    if( c->isFullScreen())
        c->setGeometry( target );
    else
        {
        QPoint off = g.topLeft() - rect.topLeft();
        c->move( target.topLeft() + off );
        c->keepInArea( target );
        }
    moved_to[ c ] = c->geometry();
    }

void RemoteOutput::moveClientsOff()
    {
    const ClientList& clients = ws->stackingOrder();
    for( ClientList::ConstIterator it = clients.begin();
         it != clients.end();
         ++it )
        checkClient( *it );
    }

void RemoteOutput::restoreClients()
    {
    // back where they were, unless the user moved them meanwhile
    for( QMap< Client*, QRect >::ConstIterator it = moved.begin();
         it != moved.end();
         ++it )
        {
        Client* c = it.key();
        if( moved_to.contains( c ) && c->geometry() == moved_to[ c ] )
            c->setGeometry( it.data());
        }
    moved.clear();
    moved_to.clear();
    }

void RemoteOutput::clientRemoved( Client* c )
    {
    moved.remove( c );
    moved_to.remove( c );
    }

long RemoteOutput::readCardinal( Atom atom ) const
    {
    if( win == None )
        return 0;
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char* data = NULL;
    long v = 0;
    if( XGetWindowProperty( qt_xdisplay(), win, atom, 0, 1, False, XA_CARDINAL, &type, &format, &n, &after,
            &data ) == Success && type == XA_CARDINAL && format == 32 && n == 1 )
        v = *(long*) data;
    if( data != NULL )
        XFree( data );
    return v;
    }

void RemoteOutput::setFocus( bool f )
    {
    // The local active window stays what it is (making it inactive would
    // restack full screen windows below panels, hide its utility windows
    // and raise it again on return); while the sink holds the keyboard,
    // Workspace::allowClientActivation() keeps new windows from taking
    // the focus by themselves.
    focus = f;
    }

void RemoteOutput::sendCommand( long cmd )
    {
    if( win == None )
        return;
    XEvent ev;
    memset( &ev, 0, sizeof( ev ));
    ev.xclient.type = ClientMessage;
    ev.xclient.window = win;
    ev.xclient.message_type = atom_command;
    ev.xclient.format = 32;
    ev.xclient.data.l[ 0 ] = cmd;
    XSendEvent( qt_xdisplay(), win, False, NoEventMask, &ev );
    XFlush( qt_xdisplay());
    }

void RemoteOutput::setLocked( bool l )
    {
    locked = l;
    sendCommand( l ? KWR_CMD_RELEASE_BLOCK : KWR_CMD_UNBLOCK );
    if( l && focus )
        releaseKeyboard();
    }

void RemoteOutput::releaseKeyboard()
    {
    if( !focus || win == None )
        return;
    sendCommand( KWR_CMD_RELEASE );
    // the caller grabs the keyboard next: wait until the sink let go
    for( int i = 0;
         i < 40;
         ++i )
        {
        XSync( qt_xdisplay(), False );
        if( readCardinal( atom_focus ) == 0 )
            break;
        usleep( 5000 );
        }
    setFocus( false );
    }

void RemoteOutput::screensChanged()
    {
    if( restore_pending )
        restorePending();
    if( !reserved || stopping )
        return;
    // the lent monitor unplugged or moved: follow it by name, or give up
    QRect r;
    QString found;
    if( !findMonitor( monitor, r, found ))
        {
        kdWarning( 1212 ) << "remote output: monitor " << monitor << " gone, stopping" << endl;
        stop();
        return;
        }
    if( r != rect )
        {
        QString h = host, m = monitor;
        stop();
        start( h, m );
        }
    }

bool RemoteOutput::x11Event( XEvent* e )
    {
    if( !reserved )
        return false;
    // the monitors changed (RandR, or a root resize/--setmonitor): check
    // the lent one once the burst is over; the events stay Qt's too
    if(( e->type == ConfigureNotify && e->xconfigure.window == qt_xrootwin())
#ifdef KWIN_HAVE_XRANDR
        || ( randr_event >= 0 && ( e->type == randr_event + RRScreenChangeNotify || e->type == randr_event + RRNotify ))
#endif
        )
        screens_timer->start( 300, true );
    switch( e->type )
        {
        case MapNotify:
            {
            if( e->xmap.event != qt_xrootwin() || !e->xmap.override_redirect || proc == NULL )
                break;
            // the sink's window: marked, and the process is ours
            Window w = e->xmap.window;
            Atom type;
            int format;
            unsigned long n, after;
            unsigned char* data = NULL;
            bool ours = false;
            if( XGetWindowProperty( qt_xdisplay(), w, atom_output, 0, 4, False, XA_CARDINAL, &type, &format, &n,
                    &after, &data ) == Success && type == XA_CARDINAL && n == 4 )
                {
                XFree( data );
                data = NULL;
                if( XGetWindowProperty( qt_xdisplay(), w, atom_pid, 0, 1, False, XA_CARDINAL, &type, &format, &n,
                        &after, &data ) == Success && type == XA_CARDINAL && n == 1 )
                    ours = *(long*) data == proc->pid();
                }
            if( data != NULL )
                XFree( data );
            if( ours )
                {
                win = w;
                XSelectInput( qt_xdisplay(), win, PropertyChangeMask | StructureNotifyMask );
                state = readCardinal( atom_state );
                setFocus( readCardinal( atom_focus ) != 0 );
                if( locked )
                    sendCommand( KWR_CMD_RELEASE_BLOCK );
                }
            break;
            }
        case PropertyNotify:
            if( win == None || e->xproperty.window != win )
                break;
            if( e->xproperty.atom == atom_focus )
                setFocus( readCardinal( atom_focus ) != 0 );
            else if( e->xproperty.atom == atom_state )
                state = readCardinal( atom_state );
            return true;
        case DestroyNotify:
            if( win != None && e->xdestroywindow.window == win )
                {
                win = None;
                setFocus( false );
                }
            break;
        default:
            break;
        }
    return false;
    }

} // namespace

#include "remoteoutput.moc"
