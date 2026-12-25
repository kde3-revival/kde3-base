/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

/*
 kwin_wayland: KWin as a Wayland compositor (stage F0, see server.h).

   kwin_wayland [--exec COMMAND]...

 The backend comes from WLR_BACKENDS (wlroots' autodetection by default:
 DRM/KMS on a TTY, a window inside a Wayland or X11 session); headless
 with WLR_BACKENDS=headless (WLR_HEADLESS_OUTPUTS=n outputs).
 Every COMMAND runs through /bin/sh once the compositor runs, with
 WAYLAND_DISPLAY set.
*/

#include <qapplication.h>
#include <qstringlist.h>

#include <kinstance.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "server.h"
#include "internaltest.h"

// --session: its process, and the pipe that tells the event loop it ended
static pid_t session_pid = -1;
static int session_pipe[ 2 ] = { -1, -1 };

static void reapChildren( int )
    {
    int saved = errno;
    pid_t pid;
    while(( pid = waitpid( -1, NULL, WNOHANG )) > 0 )
        if( pid == session_pid && session_pipe[ 1 ] >= 0 )
            {
            char c = 0;
            ssize_t r = write( session_pipe[ 1 ], &c, 1 ); // a full pipe has told it already
            (void) r;
            }
    errno = saved;
    }

static pid_t runCommand( const char* command )
    {
    pid_t pid = fork();
    if( pid == 0 )
        {
        setsid();
        signal( SIGCHLD, SIG_DFL );
        execl( "/bin/sh", "/bin/sh", "-c", command, (char*) NULL );
        _exit( 127 );
        }
    return pid;
    }

int main( int argc, char* argv[] )
    {
    QStringList commands;
    QCString session;
    for( int i = 1; i < argc; ++i )
        {
        if( strcmp( argv[ i ], "--exec" ) == 0 && i + 1 < argc )
            commands.append( QString::fromLocal8Bit( argv[ ++i ] ));
        else if( strcmp( argv[ i ], "--session" ) == 0 && i + 1 < argc && session.isEmpty())
            session = argv[ ++i ];
        else if( strcmp( argv[ i ], "--help" ) == 0 || strcmp( argv[ i ], "-h" ) == 0 )
            {
            printf( "Usage: kwin_wayland [--session COMMAND] [--exec COMMAND]...\n"
                    "KWin as a Wayland compositor.\n"
                    "--session: the session (startkde-wayland); kwin_wayland quits when it ends.\n"
                    "--exec: a program to run.\n"
                    "Environment: WLR_BACKENDS (drm, wayland, x11, headless), XKB_DEFAULT_LAYOUT...,\n"
                    "XCURSOR_THEME, XCURSOR_SIZE, KWIN_WAYLAND_CONTROL (the test driver's fifo).\n" );
            return 0;
            }
        else
            {
            fprintf( stderr, "kwin_wayland: unknown argument %s (see --help)\n", argv[ i ] );
            return 1;
            }
        }

    wlr_log_init( getenv( "KWIN_WAYLAND_DEBUG" ) ? WLR_DEBUG : WLR_ERROR, NULL );
    signal( SIGPIPE, SIG_IGN );
    signal( SIGCHLD, reapChildren );

    // wlroots first: Qt's internal platform wants the layout's size
    KWinWayland::Server server;
    if( !server.start())
        return 1;
    // KWin's own windows (decorations, menus) need Qt's internal platform;
    // without it Qt runs without a window system
    bool gui = !getenv( "KWIN_WAYLAND_NO_INTERNAL" ) && server.installInternalPlatform();
    QApplication app( argc, argv, gui );
    // KGlobal (kwinrc, the icon loader, the plugins' library loader)
    KInstance instance( "kwin" );
    server.outputsChanged(); // the start's outputs: the layout of the display settings now
    server.attachToQt();
    server.loadDesktopSettings();
    server.loadDecorations();
    if( gui && getenv( "KWIN_WAYLAND_TEST_INTERNAL" ))
        ( new KWinWayland::InternalTest( &server ))->show();
    if( !session.isEmpty())
        {
        if( pipe( session_pipe ) == 0 )
            {
            fcntl( session_pipe[ 0 ], F_SETFD, FD_CLOEXEC );
            fcntl( session_pipe[ 1 ], F_SETFD, FD_CLOEXEC );
            server.quitWhenReadable( session_pipe[ 0 ], "the session ended" );
            }
        session_pid = runCommand( session.data());
        }
    for( QStringList::ConstIterator it = commands.begin(); it != commands.end(); ++it )
        runCommand(( *it ).local8Bit());
    int ret = app.exec();
    server.shutdown();
    return ret;
    }
