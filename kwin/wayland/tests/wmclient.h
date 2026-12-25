/*****************************************************************
 kwin_wayland test client (stage F2): what kdelibs' KWinModule and
 KWin::WindowInfo see on kwin_wayland (kde3_wm_v1), and the requests of
 KWin's static functions.  Commands come on stdin, one per line; every
 answer and every signal is a line "WM: ..." on stdout.

   list                 WM: WIN <id> d=<desktop> s=<NET states> t=<type> min=<0|1>
                            vis=<0|1> pid=<pid> app=<class> geom=<x,y wxh> "<title>"
                        then WM: ACTIVE <id>, WM: STACK <ids>, WM: DESKTOPS
                        <count> <current> <names>, WM: END
   activate|raise|lower|minimize|unminimize <id>
   desktop <id> <n>     (0: all desktops)
   states <id> <set|clear> <above|below|skiptaskbar|skippager|max|full|shade|attention>
   current <n> / name <n> <text>
   own                  shows a window of its own (title "wmclient own")
   ownhide              hides it
   owninfo              WM: OWN <WindowInfo of its own WId>
   owndesktop <n>       KWin::setOnDesktop( own winId, n )
   prepared <n>         another window: KWin::setType( Utility ), KWin::setState(
                        SkipTaskbar | KeepAbove ) before show(), KWin::setOnDesktop(
                        n ) right after it (KMail's tray), title "wmclient prepared"
   dock <x> <y> <w> <h>  a panel (KWin::setType( Dock )) at x, y reserving its height
                        at the bottom (KWin::setExtendedStrut()), title "wmclient dock"
   dockstrut <height>   its bottom strut changes; dockhide hides it
   desk                 a desktop window (KWin::setType( Desktop )), 1280x720
   balloon X Y          a KBalloon anchored at X,Y
   workarea <n>         WM: WORKAREA <n> <KWinModule::workArea( n )>, WM: WORKAREAX
                        <KWinModule::workArea( QValueList<WId>(), n )>
   quit

 This file is part of the KDE project.  License: GPL v2 or later.
******************************************************************/

#ifndef KWL_WMCLIENT_H
#define KWL_WMCLIENT_H

#include <qobject.h>
#include <qwindowdefs.h>

class KWinModule;
class QSocketNotifier;
class QWidget;

class WmClient : public QObject
{
    Q_OBJECT
public:
    WmClient();
private slots:
    void input();
    void added( WId w );
    void removed( WId w );
    void changed( WId w, unsigned int properties );
    void active( WId w );
    void current( int d );
    void count( int n );
    void names();
    void stacking();
    void workArea();
    void strut();
    void screens();
    void qtResized( int screen );
private:
    void command( const QString& line );
    void list();
    QString describe( WId w );
    KWinModule* module;
    QSocketNotifier* notifier;
    QWidget* own;
    QWidget* prepared;
    QWidget* dock;
    QWidget* desk;
    class QTextEdit* text;
};

#endif
