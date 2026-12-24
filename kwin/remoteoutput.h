/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_REMOTEOUTPUT_H
#define KWIN_REMOTEOUTPUT_H

#include <qobject.h>
#include <qrect.h>
#include <qmap.h>
#include <qvaluelist.h>

#include <X11/X.h>

union _XEvent;

class KProcess;
class QTimer;

namespace KWinInternal
{

class Workspace;
class Client;

/*
 A monitor lent to another computer: kwin_remote_sink (kde3-kwinremote)
 shows that computer's desktop on it, in an override-redirect window
 marked with _KDE_REMOTE_OUTPUT.  KWin keeps the policy: the monitor is
 taken out of the local desktop (_KDE_NET_RESERVED_SCREENS on the root
 window, which kde3-qt's QDesktopWidget honours, so placement,
 maximization, panels and the overview leave it alone), local windows
 are kept off it, the local active window steps back while the sink
 holds the keyboard, and the sink lets go of the keyboard when the
 screen is locked or the overview opens.  The sink is restarted if it
 dies; the monitor stays reserved while the link is down (the sink
 shows the last image dimmed).
*/
class RemoteOutput : public QObject
    {
    Q_OBJECT
    public:
        RemoteOutput( Workspace* ws );
        ~RemoteOutput();
        // host[:port] of the other computer's kwin_remote_source, the
        // RandR monitor to lend (empty: the first one that is not primary)
        bool start( const QString& host, const QString& monitor );
        void stop();
        QString status() const;
        // the start of the session: what kwinrc [RemoteOutput] says
        void loadSettings();
        // screen locking: the sink lets go of the keyboard and does not take it
        void setLocked( bool locked );
        bool isReserved() const { return reserved; }
        QRect area() const { return rect; }
        bool hasKeyboard() const { return focus; }
        // the sink lets go of the keyboard now; waits until it did (overview)
        void releaseKeyboard();
        bool x11Event( union _XEvent* e );
        // managed windows are kept off the lent monitor
        void checkClient( Client* c );
        void clientRemoved( Client* c );
    public slots:
        // RandR changed the monitors
        void screensChanged();
    private slots:
        void processExited( KProcess* );
        void launch();
        void checkReserved();
    private:
        void reserve();
        void unreserve();
        void moveClientsOff();
        void restoreClients();
        void giveBack();
        void restorePending();
        QRect localArea() const;
        void sendCommand( long cmd );
        long readCardinal( Atom atom ) const;
        void setFocus( bool f );
        bool findMonitor( const QString& name, QRect& r, QString& found ) const;
        Workspace* ws;
        KProcess* proc;
        QTimer* restart_timer;
        QTimer* screens_timer;
        int randr_event;
        long root_mask; // KWin's root event mask before we added StructureNotify
        QString host;
        QString monitor;
        QRect rect;
        Window win;
        bool focus;
        long state;
        bool reserved;
        bool locked;
        bool stopping;
        bool restore_pending; // moved new windows go back once Qt has the monitor again
        bool qt_leaves_out; // Qt left the lent monitor out of QDesktopWidget (else: no change comes back)
        QValueList< long > crashes; // times (s) the sink exited
        QMap< Client*, QRect > moved; // client -> the geometry it had there
        QMap< Client*, QRect > moved_to;
        Atom atom_output, atom_state, atom_focus, atom_command, atom_reserved, atom_pid;
    };

} // namespace

#endif
