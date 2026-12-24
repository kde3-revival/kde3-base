/*****************************************************************
ksmserver - the KDE session management server

Copyright (C) 2000 Matthias Ettrich <ettrich@kde.org>
Copyright (C) 2005 Lubos Lunak <l.lunak@kde.org>

relatively small extensions by Oswald Buddenhagen <ob6@inf.tu-dresden.de>

some code taken from the dcopserver (part of the KDE libraries), which is
Copyright (c) 1999 Matthias Ettrich <ettrich@kde.org>
Copyright (c) 1999 Preston Brown <pbrown@kde.org>

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN
AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

******************************************************************/


#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <pwd.h>
#include <sys/types.h>
#include <sys/param.h>
#include <sys/stat.h>
#ifdef HAVE_SYS_TIME_H
#include <sys/time.h>
#endif
#include <sys/socket.h>
#include <sys/un.h>

#include <unistd.h>
#include <stdlib.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <string.h>
#include <assert.h>

#ifdef HAVE_LIMITS_H
#include <limits.h>
#ifdef __linux__
#include <sys/timerfd.h>
#endif
#endif

#include <qfile.h>
#include <qtextstream.h>
#include <qdatastream.h>
#include <qptrstack.h>
#include <qpushbutton.h>
#include <qmessagebox.h>
#include <qguardedptr.h>
#include <qtimer.h>
#include <qregexp.h>
#include <qsocketnotifier.h>

#include <klocale.h>
#include <kglobal.h>
#include <kconfig.h>
#include <kstandarddirs.h>
#include <unistd.h>
#include <kapplication.h>
#include <kstaticdeleter.h>
#include <ktempfile.h>
#include <kprocess.h>
#include <dcopclient.h>
#include <dcopref.h>
#include <dmctl.h>
#include <kdebug.h>
#include <knotifyclient.h>
#include <kmessagebox.h>

#include "server.h"
#include "global.h"
#include "shutdowndlg.h"
#include "client.h"
#include "logind.h"

// Whether the session runs under KDM, which then decides on shutting
// the computer down itself (the same test as kdmlib's DM class)
static bool underKDM()
{
    const char* ctl = getenv( "XDM_MANAGED" );
    return getenv( "DM_CONTROL" ) || ( ctl && ctl[0] == '/' );
}

void KSMServer::logout( int confirm, int sdtype, int sdmode )
{
    shutdown( (KApplication::ShutdownConfirm)confirm,
              (KApplication::ShutdownType)sdtype,
              (KApplication::ShutdownMode)sdmode );
}

void KSMServer::shutdown( KApplication::ShutdownConfirm confirm,
    KApplication::ShutdownType sdtype, KApplication::ShutdownMode sdmode )
{
    pendingShutdown.stop();
    if( dialogActive )
        return;
    if( state >= Shutdown ) // already performing shutdown
        return;
    if( state != Idle ) // performing startup
    {
    // perform shutdown as soon as startup is finished, in order to avoid saving partial session
        if( !pendingShutdown.isActive())
        {
            pendingShutdown.start( 1000 );
            pendingShutdown_confirm = confirm;
            pendingShutdown_sdtype = sdtype;
            pendingShutdown_sdmode = sdmode;
        }
        return;
    }

    KConfig *config = KGlobal::config();
    config->reparseConfiguration(); // config may have changed in the KControl module

    config->setGroup("General" );
    bool logoutConfirmed =
        (confirm == KApplication::ShutdownConfirmYes) ? false :
       (confirm == KApplication::ShutdownConfirmNo) ? true :
                  !config->readBoolEntry( "confirmLogout", true );
    bool offerShutdown = config->readBoolEntry( "offerShutdown", true );
    // KDM turns the computer off itself once the session has ended (and
    // knows the boot loader's options).  Under other display managers,
    // which KDE cannot talk to, systemd-logind can do it, but only for
    // the user at the computer: a remote session must not turn it off.
    bool dmShutdown = offerShutdown && DM().canShutdown();
    bool mayHalt = dmShutdown;
    bool mayReboot = dmShutdown;
    if ( offerShutdown && !dmShutdown && !underKDM() && Logind::sessionIsLocal() ) {
        mayHalt = Logind::canPowerOff();
        mayReboot = Logind::canReboot();
    }
    bool maysd = mayHalt || mayReboot;
    bool explicitType = sdtype != KApplication::ShutdownTypeNone &&
                        sdtype != KApplication::ShutdownTypeDefault;
    // Sleeping does not end the session, so it does not depend on
    // offerShutdown or on what the display manager allows
    bool offerSleep = config->readBoolEntry( "offerSleep", true );
    bool maySuspend = false;
    bool mayHibernate = false;
    // The default may be to sleep instead (defaultSleep, which keeps
    // shutdownType at None for KApplication::ShutdownType has no such
    // value), but only where the user is asked or has chosen not to be:
    // a request not to confirm (a fast XSMP shutdown) ends the session
    KSMShutdownDlg::SleepType defaultSleep = KSMShutdownDlg::NoSleep;
    if ( sdtype == KApplication::ShutdownTypeDefault &&
         confirm != KApplication::ShutdownConfirmNo && offerSleep ) {
        QString s = config->readEntry( "defaultSleep" );
        if ( s == "suspend" )
            defaultSleep = KSMShutdownDlg::SleepSuspend;
        else if ( s == "hibernate" )
            defaultSleep = KSMShutdownDlg::SleepHibernate;
    }
    if ( offerSleep && ( !logoutConfirmed || defaultSleep != KSMShutdownDlg::NoSleep ) ) {
        maySuspend = Logind::canSuspend();
        mayHibernate = Logind::canHibernate();
    }
    if ( ( defaultSleep == KSMShutdownDlg::SleepSuspend && !maySuspend ) ||
         ( defaultSleep == KSMShutdownDlg::SleepHibernate && !mayHibernate ) )
        defaultSleep = KSMShutdownDlg::NoSleep; // as for an unavailable halt: log out
    if ( defaultSleep != KSMShutdownDlg::NoSleep )
        sdtype = KApplication::ShutdownTypeNone;
    else if (sdtype == KApplication::ShutdownTypeDefault)
        sdtype = maysd ? (KApplication::ShutdownType)
                         config->readNumEntry( "shutdownType", (int)KApplication::ShutdownTypeNone )
                       : KApplication::ShutdownTypeNone;
    if ( ( sdtype == KApplication::ShutdownTypeHalt && !mayHalt ) ||
         ( sdtype == KApplication::ShutdownTypeReboot && !mayReboot ) ) {
        if ( explicitType && logoutConfirmed )
            return; /* unsupported fast shutdown */
        sdtype = KApplication::ShutdownTypeNone;
    }
    if (sdmode == KApplication::ShutdownModeDefault)
        sdmode = KApplication::ShutdownModeInteractive;

    dialogActive = true;
    QString bopt;
    // the dialog starts on the default, which is done if not confirming
    KSMShutdownDlg::SleepType sleep = defaultSleep;
    if ( !logoutConfirmed ) {
        KSMShutdownFeedback::start(); // make the screen gray
        logoutConfirmed =
            KSMShutdownDlg::confirmShutdown( mayHalt, mayReboot, dmShutdown,
                                             maySuspend, mayHibernate,
                                             sdtype, bopt, sleep );
        // ###### We can't make the screen remain gray while talking to the apps,
        // because this prevents interaction ("do you want to save", etc.)
        // TODO: turn the feedback widget into a list of apps to be closed,
        // with an indicator of the current status for each.
        KSMShutdownFeedback::stop(); // make the screen become normal again
    }

    if ( logoutConfirmed && sleep != KSMShutdownDlg::NoSleep ) {
        // dialogActive stays set, so no logout starts meanwhile
        goToSleep( sleep == KSMShutdownDlg::SleepHibernate,
                   config->readBoolEntry( "lockBeforeSleep", true ) );
        dialogActive = false;
        return;
    }

    logindShutdown = false;
    if ( logoutConfirmed && !dmShutdown &&
         ( sdtype == KApplication::ShutdownTypeHalt ||
           sdtype == KApplication::ShutdownTypeReboot ) ) {
        // Ask again (the dialog may have been open for a while): once the
        // session has ended, nothing could be done about a refusal
        if ( !logindMayShutdown( sdtype ) ) {
            kapp->enableStyles(); // for the message box
            KMessageBox::sorry( 0, sdtype == KApplication::ShutdownTypeReboot
                ? i18n( "The computer cannot be restarted now. The session has not been ended." )
                : i18n( "The computer cannot be turned off now. The session has not been ended." ) );
            kapp->disableStyles();
            dialogActive = false;
            return;
        }
        logindShutdown = true;
    }

    if ( logoutConfirmed ) {

	shutdownType = sdtype;
	shutdownMode = sdmode;
	bootOption = bopt;

        // shall we save the session on logout?
        saveSession = ( config->readEntry( "loginMode", "restorePreviousLogout" ) == "restorePreviousLogout" );

        if ( saveSession )
            sessionGroup = sessionGroupPrefix() + SESSION_PREVIOUS_LOGOUT;

        // Set the real desktop background to black so that exit looks
        // clean regardless of what was on "our" desktop (X11: the root
        // window; Wayland has none).
        if ( !KApplication::isWayland() )
            kapp->desktop()->setBackgroundColor( Qt::black );
        state = Shutdown;
        wmPhase1WaitingCount = 0;
        saveType = saveSession?SmSaveBoth:SmSaveGlobal;
	performLegacySessionSave();
        startProtection();
        for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
            c->resetState();
            // Whoever came with the idea of phase 2 got it backwards
            // unfortunately. Window manager should be the very first
            // one saving session data, not the last one, as possible
            // user interaction during session save may alter
            // window positions etc.
            // Moreover, KWin's focus stealing prevention would lead
            // to undesired effects while session saving (dialogs
            // wouldn't be activated), so it needs be assured that
            // KWin will turn it off temporarily before any other
            // user interaction takes place.
            // Therefore, make sure the WM finishes its phase 1
            // before others a chance to change anything.
            // KWin will check if the session manager is ksmserver,
            // and if yes it will save in phase 1 instead of phase 2.
            if( isWM( c )) {
                ++wmPhase1WaitingCount;
                SmsSaveYourself( c->connection(), saveType,
                             true, SmInteractStyleAny, false );
            }

        }
        if( wmPhase1WaitingCount == 0 ) { // no WM, simply start them all
            for ( KSMClient* c = clients.first(); c; c = clients.next() )
                SmsSaveYourself( c->connection(), saveType,
                             true, SmInteractStyleAny, false );
        }
        if ( clients.isEmpty() )
            completeShutdownOrCheckpoint();
    }
    dialogActive = false;
}

// Locks the screen through kdesktop; returns once it is locked.
bool KSMServer::lockScreen()
{
    QByteArray data, replyData;
    QCString replyType;
    // kdesktop answers when kdesktop_lock reports the screen as locked
    if ( !kapp->dcopClient()->call( "kdesktop", "KScreensaverIface", "lock()",
                                    data, replyType, replyData, true, 10000 ) ) {
        kdWarning( 1218 ) << "Could not lock the screen through kdesktop" << endl;
        return false;
    }
    return true;
}

// Suspends or hibernates the computer through systemd-logind, keeping
// the session.  Returns before the computer actually sleeps.
void KSMServer::goToSleep( bool hibernate, bool lock )
{
    kapp->enableStyles(); // for the message boxes
    if ( lock && !lockScreen() ) {
        QString msg = hibernate
            ? i18n( "The screen could not be locked. Hibernate the computer anyway?" )
            : i18n( "The screen could not be locked. Put the computer to sleep anyway?" );
        KGuiItem cont = hibernate ? KGuiItem( i18n( "&Hibernate" ), "hdd_unmount" )
                                  : KGuiItem( i18n( "&Sleep" ), "player_pause" );
        // Dangerous: Cancel is the default, sleeping unlocked is the risk
        if ( KMessageBox::warningContinueCancel( 0, msg, QString::null, cont, QString::null,
                                                 KMessageBox::Notify | KMessageBox::Dangerous )
             != KMessageBox::Continue ) {
            kapp->disableStyles();
            return;
        }
    }

    QString error;
    bool ok = hibernate ? Logind::hibernate( &error ) : Logind::suspend( &error );
    if ( !ok ) {
        kdWarning( 1218 ) << ( hibernate ? "Hibernate" : "Suspend" ) << " failed: "
                          << error << endl;
        KMessageBox::error( 0, hibernate
            ? i18n( "The computer could not be hibernated:\n%1" ).arg( error )
            : i18n( "The computer could not be put to sleep:\n%1" ).arg( error ) );
    }
    kapp->disableStyles();
}

// Whether systemd-logind will turn off or restart the computer for the
// user at it, without asking for a password
bool KSMServer::logindMayShutdown( KApplication::ShutdownType sdtype )
{
    if ( !Logind::sessionIsLocal() )
        return false;
    return sdtype == KApplication::ShutdownTypeReboot ? Logind::canReboot()
                                                      : Logind::canPowerOff();
}

// The session has ended: have systemd-logind turn off or restart the
// computer, where KDM would do it once ksmserver has exited
void KSMServer::logindShutdownNow()
{
    bool reboot = shutdownType == KApplication::ShutdownTypeReboot;
    kdDebug( 1218 ) << "Asking logind to " << ( reboot ? "reboot" : "power off" ) << endl;
    QString error;
    bool ok = reboot ? Logind::reboot( &error ) : Logind::powerOff( &error );
    // Nothing more can be done here: all the applications are gone, the
    // display manager takes over as after a plain logout
    if ( !ok )
        kdWarning( 1218 ) << ( reboot ? "Reboot" : "PowerOff" ) << " failed: "
                          << error << endl;
    // Only once, and nothing left for the DM in cleanUp()
    logindShutdown = false;
    shutdownType = KApplication::ShutdownTypeNone;
}

// Whether suspend() is offered: the user's choice and logind's answer
bool KSMServer::canSuspend()
{
    KConfig* config = KGlobal::config();
    config->reparseConfiguration(); // config may have changed in the KControl module
    config->setGroup( "General" );
    return config->readBoolEntry( "offerSleep", true ) && Logind::canSuspend();
}

void KSMServer::suspend()
{
    // Not from within the DCOP call: locking the screen waits for kdesktop
    QTimer::singleShot( 0, this, SLOT( suspendInternal() ) );
}

void KSMServer::suspendInternal()
{
    sleepInternal( false );
}

bool KSMServer::canHibernate()
{
    KConfig* config = KGlobal::config();
    config->reparseConfiguration();
    config->setGroup( "General" );
    return config->readBoolEntry( "offerSleep", true ) && Logind::canHibernate();
}

void KSMServer::hibernate()
{
    QTimer::singleShot( 0, this, SLOT( hibernateInternal() ) );
}

void KSMServer::hibernateInternal()
{
    sleepInternal( true );
}

void KSMServer::sleepInternal( bool hibernate )
{
    if ( state != Idle || dialogActive )
        return;
    if ( justWokeUp( hibernate ? "hibernate" : "suspend" ) )
        return;
    KConfig* config = KGlobal::config();
    config->reparseConfiguration();
    config->setGroup( "General" );
    if ( !config->readBoolEntry( "offerSleep", true ) )
        return;
    dialogActive = true; // no logout meanwhile
    goToSleep( hibernate, config->readBoolEntry( "lockBeforeSleep", true ) );
    dialogActive = false;
}

/*
 A key bound in KDE is also seen by systemd-logind, which reads the
 keyboards itself: with its default HandleSuspendKey=suspend the sleep
 key would suspend twice (and without locking the screen first), and
 with HandlePowerKey=poweroff the power key turns the computer off at
 once, without asking and without saving the session.  Like GNOME, KDE
 takes logind's "block" inhibitor for its suspend key (KEY_SLEEP,
 XF86Sleep), its hibernate key (KEY_SUSPEND, XF86Suspend) and/or its
 power key (KEY_POWER, XF86PowerOff) while kdesktop has them bound, and
 gives them back to logind when they are not bound any more, or kdesktop
 is gone.  The lock goes away with ksmserver.

 While the screen saver or the locker runs, it has the keyboard grabbed
 and no global shortcut works: logind gets the sleep keys back meanwhile
 (the screen is locked already, or the saver would have ended on that
 key press anyway), else the sleep key would do nothing then.  Not the
 power key: turning the computer off at once is the very thing to
 avoid, and doing nothing while the screen is locked is the safe side.
*/
void KSMServer::setSleepKeysHandled( bool suspendKey, bool hibernateKey )
{
    setPowerKeysHandled( suspendKey, hibernateKey, boundPowerKey );
}

void KSMServer::setPowerKeysHandled( bool suspendKey, bool hibernateKey, bool powerKey )
{
    static bool connected = false;
    if ( !connected ) {
        connected = true;
        connectDCOPSignal( "kdesktop", "KScreensaverIface", "KDE_start_screensaver()",
                           "screensaverStarted()", false );
        connectDCOPSignal( "kdesktop", "KScreensaverIface", "KDE_stop_screensaver()",
                           "screensaverStopped()", false );
        // kdesktop gone (crashed, quit): nobody handles the keys any more
        kapp->dcopClient()->setNotifications( true );
        connect( kapp->dcopClient(), SIGNAL( applicationRemoved( const QCString& ) ),
                 SLOT( dcopApplicationRemoved( const QCString& ) ) );
    }
    boundSuspendKey = suspendKey;
    boundHibernateKey = hibernateKey;
    boundPowerKey = powerKey;
    updateKeysInhibitor();
}

// a restarted kdesktop tells its keys again
void KSMServer::dcopApplicationRemoved( const QCString& appId )
{
    if ( appId != "kdesktop" )
        return;
    boundSuspendKey = boundHibernateKey = boundPowerKey = false;
    screensaverRunning = false;
    updateKeysInhibitor();
}

void KSMServer::screensaverStarted()
{
    screensaverRunning = true;
    updateKeysInhibitor();
}

void KSMServer::screensaverStopped()
{
    screensaverRunning = false;
    updateKeysInhibitor();
}

void KSMServer::updateKeysInhibitor()
{
    // Only a session on a seat gets the keys: logind counts the locks of
    // a remote one too, whose X server never sees them (the console's
    // power key would do nothing).  It doesn't change: asked once.
    static int local = -1;
    if ( local < 0 && ( boundSuspendKey || boundHibernateKey || boundPowerKey ) )
        local = Logind::sessionIsLocal() ? 1 : 0;
    const bool suspendKey = local == 1 && boundSuspendKey && !screensaverRunning;
    const bool hibernateKey = local == 1 && boundHibernateKey && !screensaverRunning;
    const bool powerKey = local == 1 && boundPowerKey;
    if ( suspendKey == inhibitedSuspendKey && hibernateKey == inhibitedHibernateKey &&
         powerKey == inhibitedPowerKey )
        return;
    int fd = -1;
    if ( suspendKey || hibernateKey || powerKey ) {
        QStringList what;
        if ( suspendKey )
            what << "handle-suspend-key";
        if ( hibernateKey )
            what << "handle-hibernate-key";
        if ( powerKey )
            what << "handle-power-key";
        const QCString whatStr = what.join( ":" ).latin1();
        QString error;
        // (the new lock first: no moment without one)
        fd = Logind::inhibit( whatStr, QString::fromLatin1( "KDE handles these keys" ), &error );
        if ( fd < 0 ) {
            kdWarning( 1218 ) << "logind Inhibit(" << whatStr << "): " << error << endl;
            return; // the old lock stays, it is asked again next time
        }
    }
    if ( sleepKeysInhibitor >= 0 )
        ::close( sleepKeysInhibitor );
    sleepKeysInhibitor = fd;
    inhibitedSuspendKey = suspendKey;
    inhibitedHibernateKey = hibernateKey;
    inhibitedPowerKey = powerKey;
}

void KSMServer::powerButton()
{
    // Not from within the DCOP call: the dialog is modal
    QTimer::singleShot( 0, this, SLOT( powerButtonInternal() ) );
}

void KSMServer::powerButtonInternal()
{
    if ( state != Idle || dialogActive )
        return;
    if ( justWokeUp( "the power key" ) )
        return;
    // Always the dialog (even with confirmLogout=false): one press of a
    // button must not end the session
    shutdown( KApplication::ShutdownConfirmYes, KApplication::ShutdownTypeDefault,
              KApplication::ShutdownModeDefault );
}

/*
 Waking up.  A request to sleep can come in right after the computer
 woke up although nobody asked for it then: the sleep key's auto-repeat
 when the key was still held down as the session was frozen (the X
 server repeats it on waking up, before it learns that the key went up
 meanwhile), or a request that was on its way as the session was frozen.
 The computer would go straight back to sleep.  So for a few seconds
 after waking up ksmserver ignores requests to sleep, and the power key.

 Waking up is noticed through a timerfd that is cancelled whenever the
 wall clock jumps, which the kernel also does on resume; whether the
 computer has slept since tells CLOCK_BOOTTIME, which counts the time
 asleep, from CLOCK_MONOTONIC, which does not.  The request may come
 before the timerfd is looked at: the clocks are checked then too.
*/
static const int wakeUpQuietTime = 3000; // ms

static Q_INT64 clockMs( clockid_t clock )
{
    struct timespec ts;
    if ( clock_gettime( clock, &ts ) != 0 )
        return 0;
    return Q_INT64( ts.tv_sec ) * 1000 + ts.tv_nsec / 1000000;
}

// time spent asleep since boot
static Q_INT64 sleptMs()
{
#ifdef CLOCK_BOOTTIME
    return clockMs( CLOCK_BOOTTIME ) - clockMs( CLOCK_MONOTONIC );
#else
    return 0;
#endif
}

void KSMServer::setupResumeWatch()
{
    resumeWatch = 0;
    wakeUpPoll = 0;
    resumeWatchFd = -1;
    knownSleptMs = sleptMs();
    wokeUpAt = -1;
#if defined( __linux__ ) && defined( TFD_TIMER_CANCEL_ON_SET )
    resumeWatchFd = timerfd_create( CLOCK_REALTIME, TFD_NONBLOCK | TFD_CLOEXEC );
    if ( resumeWatchFd < 0 || !armResumeWatch() ) {
        kdWarning( 1218 ) << "Cannot watch for waking up: " << strerror( errno ) << endl;
        if ( resumeWatchFd >= 0 )
            ::close( resumeWatchFd );
        resumeWatchFd = -1;
        startWakeUpPoll();
        return;
    }
    resumeWatch = new QSocketNotifier( resumeWatchFd, QSocketNotifier::Read, this );
    connect( resumeWatch, SIGNAL( activated( int ) ), SLOT( resumeWatchActivated() ) );
#else
    startWakeUpPoll();
#endif
}

// Without the timer that tells at once (not Linux, no TFD_TIMER_CANCEL_ON_SET,
// or it failed): the clocks compared every two seconds, so that a wake-up
// is known within them, not first at a sleep request much later (which
// would then be taken for one right after waking up).
void KSMServer::startWakeUpPoll()
{
    if ( !wakeUpPoll ) {
        wakeUpPoll = new QTimer( this );
        connect( wakeUpPoll, SIGNAL( timeout() ), SLOT( checkWokeUp() ) );
    }
    wakeUpPoll->start( 2000 );
}

// A timer that never expires, but is cancelled when the clock jumps
bool KSMServer::armResumeWatch()
{
#if defined( __linux__ ) && defined( TFD_TIMER_CANCEL_ON_SET )
    struct itimerspec spec;
    memset( &spec, 0, sizeof( spec ) );
    spec.it_value.tv_sec = time( 0 ) + 10 * 365 * 24 * 3600;
    return timerfd_settime( resumeWatchFd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET,
                            &spec, 0 ) == 0;
#else
    return false;
#endif
}

void KSMServer::resumeWatchActivated()
{
    // ECANCELED: the clock jumped; read() also clears the readability
    Q_UINT64 expirations;
    if ( ::read( resumeWatchFd, &expirations, sizeof( expirations ) ) < 0 &&
         errno != ECANCELED && errno != EAGAIN )
        kdWarning( 1218 ) << "Watching for waking up: " << strerror( errno ) << endl;
    if ( !armResumeWatch() ) {
        kdWarning( 1218 ) << "Cannot watch for waking up any more: " << strerror( errno ) << endl;
        delete resumeWatch;
        resumeWatch = 0;
        ::close( resumeWatchFd );
        resumeWatchFd = -1;
        startWakeUpPoll();
    }
    checkWokeUp();
}

void KSMServer::checkWokeUp()
{
    const Q_INT64 slept = sleptMs();
    // (more than the clocks' rounding)
    if ( slept - knownSleptMs > 100 ) {
        knownSleptMs = slept;
        wokeUpAt = clockMs( CLOCK_MONOTONIC );
        kdDebug( 1218 ) << "The computer woke up" << endl;
    }
}

bool KSMServer::justWokeUp( const char* what )
{
    checkWokeUp();
    if ( wokeUpAt < 0 )
        return false;
    const Q_INT64 since = clockMs( CLOCK_MONOTONIC ) - wokeUpAt;
    if ( since >= wakeUpQuietTime )
        return false;
    kdWarning( 1218 ) << "Ignoring " << what << ": the computer woke up "
                      << since << " ms ago" << endl;
    return true;
}

void KSMServer::pendingShutdownTimeout()
{
    shutdown( pendingShutdown_confirm, pendingShutdown_sdtype, pendingShutdown_sdmode );
}

void KSMServer::saveCurrentSession()
{
    if ( state != Idle || dialogActive )
        return;

    if ( currentSession().isEmpty() || currentSession() == SESSION_PREVIOUS_LOGOUT )
        sessionGroup = sessionGroupPrefix() + SESSION_BY_USER;

    state = Checkpoint;
    wmPhase1WaitingCount = 0;
    saveType = SmSaveLocal;
    saveSession = true;
    performLegacySessionSave();
    for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
        c->resetState();
        if( isWM( c )) {
            ++wmPhase1WaitingCount;
            SmsSaveYourself( c->connection(), saveType, false, SmInteractStyleNone, false );
        }
    }
    if( wmPhase1WaitingCount == 0 ) {
        for ( KSMClient* c = clients.first(); c; c = clients.next() )
            SmsSaveYourself( c->connection(), saveType, false, SmInteractStyleNone, false );
    }
    if ( clients.isEmpty() )
        completeShutdownOrCheckpoint();
}

void KSMServer::saveCurrentSessionAs( QString session )
{
    if ( state != Idle || dialogActive )
        return;
    sessionGroup = sessionGroupPrefix() + session;
    saveCurrentSession();
}

// callbacks
void KSMServer::saveYourselfDone( KSMClient* client, bool success )
{
    if ( state == Idle ) {
        // State saving when it's not shutdown or checkpoint. Probably
        // a shutdown was cancelled and the client is finished saving
        // only now. Discard the saved state in order to avoid
        // the saved data building up.
        QStringList discard = client->discardCommand();
        if( !discard.isEmpty())
            executeCommand( discard );
        return;
    }
    if ( success ) {
        client->saveYourselfDone = true;
        completeShutdownOrCheckpoint();
    } else {
        // fake success to make KDE's logout not block with broken
        // apps. A perfect ksmserver would display a warning box at
        // the very end.
        client->saveYourselfDone = true;
        completeShutdownOrCheckpoint();
    }
    startProtection();
    if( isWM( client ) && !client->wasPhase2 && wmPhase1WaitingCount > 0 ) {
        --wmPhase1WaitingCount;
        // WM finished its phase1, save the rest
        if( wmPhase1WaitingCount == 0 ) {
            for ( KSMClient* c = clients.first(); c; c = clients.next() )
                if( !isWM( c ))
                    SmsSaveYourself( c->connection(), saveType, saveType != SmSaveLocal,
                        saveType != SmSaveLocal ? SmInteractStyleAny : SmInteractStyleNone,
                        false );
        }
    }
}

void KSMServer::interactRequest( KSMClient* client, int /*dialogType*/ )
{
    if ( state == Shutdown )
        client->pendingInteraction = true;
    else
        SmsInteract( client->connection() );

    handlePendingInteractions();
}

void KSMServer::interactDone( KSMClient* client, bool cancelShutdown_ )
{
    if ( client != clientInteracting )
        return; // should not happen
    clientInteracting = 0;
    if ( cancelShutdown_ )
        cancelShutdown( client );
    else
        handlePendingInteractions();
}


void KSMServer::phase2Request( KSMClient* client )
{
    client->waitForPhase2 = true;
    client->wasPhase2 = true;
    completeShutdownOrCheckpoint();
    if( isWM( client ) && wmPhase1WaitingCount > 0 ) {
        --wmPhase1WaitingCount;
        // WM finished its phase1 and requests phase2, save the rest
        if( wmPhase1WaitingCount == 0 ) {
            for ( KSMClient* c = clients.first(); c; c = clients.next() )
                if( !isWM( c ))
                    SmsSaveYourself( c->connection(), saveType, saveType != SmSaveLocal,
                        saveType != SmSaveLocal ? SmInteractStyleAny : SmInteractStyleNone,
                        false );
        }
    }
}

void KSMServer::handlePendingInteractions()
{
    if ( clientInteracting )
        return;

    for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
        if ( c->pendingInteraction ) {
            clientInteracting = c;
            c->pendingInteraction = false;
            break;
        }
    }
    if ( clientInteracting ) {
        endProtection();
        SmsInteract( clientInteracting->connection() );
    } else {
        startProtection();
    }
}


void KSMServer::cancelShutdown( KSMClient* c )
{
    kdDebug( 1218 ) << "Client " << c->program() << " (" << c->clientId() << ") canceled shutdown." << endl;
    KNotifyClient::event( 0, "cancellogout", i18n( "Logout canceled by '%1'" ).arg( c->program()));
    clientInteracting = 0;
    logindShutdown = false;
    for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
        SmsShutdownCancelled( c->connection() );
        if( c->saveYourselfDone ) {
            // Discard also saved state.
            QStringList discard = c->discardCommand();
            if( !discard.isEmpty())
                executeCommand( discard );
        }
    }
    state = Idle;
}

void KSMServer::startProtection()
{
    protectionTimer.start( 10000, true );
}

void KSMServer::endProtection()
{
    protectionTimer.stop();
}

/*
   Internal protection slot, invoked when clients do not react during
  shutdown.
 */
void KSMServer::protectionTimeout()
{
    if ( ( state != Shutdown && state != Checkpoint ) || clientInteracting )
        return;

    for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
        if ( !c->saveYourselfDone && !c->waitForPhase2 ) {
            kdDebug( 1218 ) << "protectionTimeout: client " << c->program() << "(" << c->clientId() << ")" << endl;
            c->saveYourselfDone = true;
        }
    }
    completeShutdownOrCheckpoint();
    startProtection();
}

void KSMServer::completeShutdownOrCheckpoint()
{
    if ( state != Shutdown && state != Checkpoint )
        return;

    for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
        if ( !c->saveYourselfDone && !c->waitForPhase2 )
            return; // not done yet
    }

    // do phase 2
    bool waitForPhase2 = false;
    for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
        if ( !c->saveYourselfDone && c->waitForPhase2 ) {
            c->waitForPhase2 = false;
            SmsSaveYourselfPhase2( c->connection() );
            waitForPhase2 = true;
        }
    }
    if ( waitForPhase2 )
        return;

    if ( saveSession )
        storeSession();
    else
        discardSession();

    if ( state == Shutdown ) {
        bool waitForKNotify = true;
        if( !kapp->dcopClient()->connectDCOPSignal( "knotify", "",
            "notifySignal(QString,QString,QString,QString,QString,int,int,int,int)",
            "ksmserver", "notifySlot(QString,QString,QString,QString,QString,int,int,int,int)", false )) {
            waitForKNotify = false;
        }
        if( !kapp->dcopClient()->connectDCOPSignal( "knotify", "",
            "playingFinished(int,int)",
            "ksmserver", "logoutSoundFinished(int,int)", false )) {
            waitForKNotify = false;
        }
        // event() can return -1 if KNotifyClient short-circuits and avoids KNotify
        logoutSoundEvent = KNotifyClient::event( 0, "exitkde" ); // KDE says good bye
        if( logoutSoundEvent <= 0 )
            waitForKNotify = false;
        if( waitForKNotify ) {
            state = WaitingForKNotify;
            knotifyTimeoutTimer.start( 20000, true );
            return;
        }
        startKilling();
    } else if ( state == Checkpoint ) {
        for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
            SmsSaveComplete( c->connection());
        }
        state = Idle;
    }
}

void KSMServer::startKilling()
{
    knotifyTimeoutTimer.stop();
    // kill all clients
    state = Killing;
    for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
        if( isWM( c )) // kill the WM as the last one in order to reduce flicker
            continue;
        kdDebug( 1218 ) << "completeShutdown: client " << c->program() << "(" << c->clientId() << ")" << endl;
        SmsDie( c->connection() );
    }

    kdDebug( 1218 ) << " We killed all clients. We have now clients.count()=" <<
       clients.count() << endl;
    completeKilling();
    QTimer::singleShot( 10000, this, SLOT( timeoutQuit() ) );
}

void KSMServer::completeKilling()
{
    kdDebug( 1218 ) << "KSMServer::completeKilling clients.count()=" <<
        clients.count() << endl;
    if( state == Killing ) {
        bool wait = false;
        for( KSMClient* c = clients.first(); c; c = clients.next()) {
            if( isWM( c ))
                continue;
            wait = true; // still waiting for clients to go away
        }
        if( wait )
            return;
        killWM();
    }
}

void KSMServer::killWM()
{
    state = KillingWM;
    bool iswm = false;
    for ( KSMClient* c = clients.first(); c; c = clients.next() ) {
        if( isWM( c )) {
            iswm = true;
            kdDebug( 1218 ) << "killWM: client " << c->program() << "(" << c->clientId() << ")" << endl;
            SmsDie( c->connection() );
        }
    }
    if( iswm ) {
        completeKillingWM();
        QTimer::singleShot( 5000, this, SLOT( timeoutWMQuit() ) );
    }
    else
        killingCompleted();
}

void KSMServer::completeKillingWM()
{
    kdDebug( 1218 ) << "KSMServer::completeKillingWM clients.count()=" <<
        clients.count() << endl;
    if( state == KillingWM ) {
        if( clients.isEmpty())
            killingCompleted();
    }
}

// shutdown is fully complete
void KSMServer::killingCompleted()
{
    if ( logindShutdown )
        logindShutdownNow();
    kapp->quit();
}

// called when KNotify performs notification for logout (not when sound is finished though)
void KSMServer::notifySlot(QString event ,QString app,QString,QString,QString,int present,int,int,int)
{
    if( state != WaitingForKNotify )
        return;
    if( event != "exitkde" || app != "ksmserver" )
        return;
    if( present & KNotifyClient::Sound ) // logoutSoundFinished() will be called
        return;
    startKilling();
}

// This is stupid. The normal DCOP signal connected to notifySlot() above should be simply
// emitted in KNotify only after the sound is finished playing.
void KSMServer::logoutSoundFinished( int event, int )
{
    if( state != WaitingForKNotify )
        return;
    if( event != logoutSoundEvent )
        return;
    startKilling();
}

void KSMServer::knotifyTimeout()
{
    if( state != WaitingForKNotify )
        return;
    startKilling();
}

void KSMServer::timeoutQuit()
{
    for (KSMClient *c = clients.first(); c; c = clients.next()) {
        kdWarning( 1218 ) << "SmsDie timeout, client " << c->program() << "(" << c->clientId() << ")" << endl;
    }
    killWM();
}

void KSMServer::timeoutWMQuit()
{
    if( state == KillingWM ) {
        kdWarning( 1218 ) << "SmsDie WM timeout" << endl;
    }
    killingCompleted();
}
