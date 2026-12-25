/*****************************************************************
 kwin_wayland test client: see wmclient.h

 This file is part of the KDE project.  License: GPL v2 or later.
******************************************************************/

#include "wmclient.h"

#include <stdio.h>
#include <unistd.h>

#include <qlabel.h>
#include <qpixmap.h>
#include <qtextedit.h>
#include <qsocketnotifier.h>
#include <qstringlist.h>

#include <kapplication.h>
#include <kinstance.h>
#include <qapplication.h>
#include <qdesktopwidget.h>
#include <kballoon.h>
#include <kwin.h>
#include <kwinmodule.h>

static void out( const QString& s )
{
    printf( "WM: %s\n", s.utf8().data());
    fflush( stdout );
}

WmClient::WmClient()
    : own( NULL ), prepared( NULL ), dock( NULL ), desk( NULL ), text( NULL )
{
    module = new KWinModule( this );
    connect( module, SIGNAL( windowAdded( WId )), SLOT( added( WId )));
    connect( module, SIGNAL( windowRemoved( WId )), SLOT( removed( WId )));
    connect( module, SIGNAL( windowChanged( WId, unsigned int )), SLOT( changed( WId, unsigned int )));
    connect( module, SIGNAL( activeWindowChanged( WId )), SLOT( active( WId )));
    connect( module, SIGNAL( currentDesktopChanged( int )), SLOT( current( int )));
    connect( module, SIGNAL( numberOfDesktopsChanged( int )), SLOT( count( int )));
    connect( module, SIGNAL( desktopNamesChanged()), SLOT( names()));
    connect( module, SIGNAL( stackingOrderChanged()), SLOT( stacking()));
    connect( module, SIGNAL( workAreaChanged()), SLOT( workArea()));
    connect( module, SIGNAL( strutChanged()), SLOT( strut()));
    // Qt's screens: the outputs (hotplug: resized())
    connect( QApplication::desktop(), SIGNAL( resized( int )), SLOT( qtResized( int )));
#ifdef KWL_HAVE_SCREEN_DESKTOPS
    connect( module, SIGNAL( screenDesktopsChanged()), SLOT( screens()));
#endif
    notifier = new QSocketNotifier( 0, QSocketNotifier::Read, this );
    connect( notifier, SIGNAL( activated( int )), SLOT( input()));
    out( QString( "READY %1 windows" ).arg( module->windows().count()));
#ifdef KWL_HAVE_SCREEN_DESKTOPS
    out( "SCREENAPI 1" );
#else
    out( "SCREENAPI 0" ); // kdelibs before 3.5.11
#endif
}

void WmClient::input()
{
    static QCString pending;
    char buf[ 512 ];
    int n = read( 0, buf, sizeof( buf ) - 1 );
    if( n <= 0 ) {
        notifier->setEnabled( false );
        return;
    }
    buf[ n ] = '\0';
    pending += buf;
    int nl;
    while(( nl = pending.find( '\n' )) >= 0 ) {
        QString line = QString::fromUtf8( pending.left( nl ));
        pending = pending.mid( nl + 1 );
        command( line.stripWhiteSpace());
    }
}

static unsigned long stateOf( const QString& name )
{
    if( name == "above" ) return NET::KeepAbove;
    if( name == "below" ) return NET::KeepBelow;
    if( name == "skiptaskbar" ) return NET::SkipTaskbar;
    if( name == "skippager" ) return NET::SkipPager;
    if( name == "max" ) return NET::Max;
    if( name == "full" ) return NET::FullScreen;
    if( name == "shade" ) return NET::Shaded;
    if( name == "attention" ) return NET::DemandsAttention;
    return 0;
}

void WmClient::command( const QString& line )
{
    QStringList a = QStringList::split( ' ', line );
    if( a.isEmpty())
        return;
    const QString c = a[ 0 ];
    WId w = a.count() > 1 ? a[ 1 ].toULong() : 0;
    if( c == "list" )
        list();
    else if( c == "activate" )
        KWin::forceActiveWindow( w );
    else if( c == "raise" )
        KWin::raiseWindow( w );
    else if( c == "lower" )
        KWin::lowerWindow( w );
    else if( c == "minimize" )
        KWin::iconifyWindow( w );
    else if( c == "unminimize" )
        KWin::deIconifyWindow( w );
    else if( c == "desktop" && a.count() > 2 ) {
        int d = a[ 2 ].toInt();
        if( d == 0 )
            KWin::setOnAllDesktops( w, true );
        else
            KWin::setOnDesktop( w, d );
    } else if( c == "states" && a.count() > 3 ) {
        if( a[ 2 ] == "set" )
            KWin::setState( w, stateOf( a[ 3 ] ));
        else
            KWin::clearState( w, stateOf( a[ 3 ] ));
    } else if( c == "current" && a.count() > 1 )
        KWin::setCurrentDesktop( a[ 1 ].toInt());
#ifdef KWL_HAVE_SCREEN_DESKTOPS
    else if( c == "screen" && a.count() > 3 )
        KWin::setScreenDesktop( a[ 1 ].toInt(), QPoint( a[ 2 ].toInt(), a[ 3 ].toInt()));
    else if( c == "screenat" && a.count() > 2 )
        out( QString( "SCREENAT %1" ).arg( module->screenDesktop( QPoint( a[ 1 ].toInt(), a[ 2 ].toInt()))));
#endif
    else if( c == "qscreens" ) {
        // QDesktopWidget: its size, then each screen
        QDesktopWidget* dw = QApplication::desktop();
        QString s = QString( "QSCREENS %1x%2 %3" ).arg( dw->width()).arg( dw->height()).arg( dw->numScreens());
        for( int i = 0; i < dw->numScreens(); ++i ) {
            QRect r = dw->screenGeometry( i );
            s += QString( " %1,%2 %3x%4" ).arg( r.x()).arg( r.y()).arg( r.width()).arg( r.height());
        }
        out( s );
    } else if( c == "name" && a.count() > 2 )
        module->setDesktopName( a[ 1 ].toInt(), a[ 2 ] );
    else if( c == "own" ) {
        if( own == NULL ) {
            own = new QLabel( "wmclient", NULL );
            own->setCaption( "wmclient own" );
            own->resize( 200, 100 );
        }
        own->show();
    } else if( c == "prepared" && a.count() > 1 ) {
        delete prepared;
        prepared = new QLabel( "prepared", NULL );
        prepared->setCaption( "wmclient prepared" );
        prepared->resize( 150, 80 );
        KWin::setType( prepared->winId(), NET::Utility );
        KWin::setState( prepared->winId(), NET::SkipTaskbar | NET::KeepAbove );
        prepared->show();
        KWin::setOnDesktop( prepared->winId(), a[ 1 ].toInt());
    } else if( c == "dock" && a.count() > 4 ) {
        int x = a[ 1 ].toInt(), y = a[ 2 ].toInt(), dw = a[ 3 ].toInt(), dh = a[ 4 ].toInt();
        delete dock;
        dock = new QLabel( "dock", NULL );
        dock->setCaption( "wmclient dock" );
        KWin::setType( dock->winId(), NET::Dock );
        KWin::setOnAllDesktops( dock->winId(), true );
        dock->setGeometry( x, y, dw, dh );
        KWin::setExtendedStrut( dock->winId(), 0, 0, 0, 0, 0, 0, 0, 0, 0, dh, x, x + dw - 1 );
        dock->show();
    } else if( c == "dockstrut" && a.count() > 1 ) {
        if( dock != NULL )
            KWin::setExtendedStrut( dock->winId(), 0, 0, 0, 0, 0, 0, 0, 0, 0, a[ 1 ].toInt(), dock->x(),
                dock->x() + dock->width() - 1 );
    } else if( c == "dockhide" ) {
        if( dock != NULL )
            dock->hide();
    } else if( c == "balloon" && a.count() > 2 ) {
        // a KBalloon (KMail's new-mail balloon): on Wayland Qt's mask and
        // painting, no X display
        KBalloon* b = new KBalloon();
        b->setText( "balloon" );
        b->setAnchor( QPoint( a[ 1 ].toInt(), a[ 2 ].toInt()));
        b->setTimeout( 0 );
        b->show();
        out( QString( "BALLOON %1 %2x%3" ).arg( b->isVisible()).arg( b->width()).arg( b->height()));
    } else if( c == "text" && a.count() > 2 ) {
        // a long text to scroll (QWidget::scroll() into the backing store)
        if( text == NULL )
            {
            text = new QTextEdit( NULL );
            text->setCaption( "wmclient text" );
            text->setTextFormat( Qt::PlainText );
            QString s;
            for( int i = 1; i <= 300; ++i )
                s += QString( "line %1 ------------------------------------------\n" ).arg( i );
            text->setText( s );
            text->setReadOnly( true );
            text->resize( 500, 400 );
            }
        text->move( a[ 1 ].toInt(), a[ 2 ].toInt());
        text->show();
    } else if( c == "textgrab" && a.count() > 1 && text != NULL ) {
        // the viewport painted afresh, and where it is on the screen
        QWidget* v = text->viewport();
        QPixmap p = QPixmap::grabWidget( v );
        p.save( a[ 1 ], "PNG" );
        QPoint g = v->mapToGlobal( QPoint( 0, 0 ));
        out( QString( "TEXTGRAB %1,%2 %3x%4 %5" ).arg( g.x()).arg( g.y()).arg( v->width()).arg( v->height())
            .arg( text->contentsY()));
    } else if( c == "desk" ) {
        delete desk;
        desk = new QLabel( "desktop", NULL );
        desk->setCaption( "wmclient desktop" );
        KWin::setType( desk->winId(), NET::Desktop );
        desk->resize( 1280, 720 );
        desk->show();
    } else if( c == "workarea" && a.count() > 1 ) {
        int d = a[ 1 ].toInt();
        QRect r = module->workArea( d ), x = module->workArea( QValueList<WId>(), d );
        out( QString( "WORKAREA %1 %2,%3 %4x%5" ).arg( d ).arg( r.x()).arg( r.y()).arg( r.width()).arg( r.height()));
        out( QString( "WORKAREAX %1 %2,%3 %4x%5" ).arg( d ).arg( x.x()).arg( x.y()).arg( x.width()).arg( x.height()));
    } else if( c == "ownhide" ) {
        if( own != NULL )
            own->hide();
    } else if( c == "owninfo" ) {
        if( own != NULL )
            out( "OWN " + describe( own->winId()));
    } else if( c == "owndesktop" && a.count() > 1 ) {
        if( own != NULL )
            KWin::setOnDesktop( own->winId(), a[ 1 ].toInt());
    } else if( c == "quit" )
        qApp->quit();
    else
        out( "UNKNOWN " + line );
}

// KWin::WindowInfo has no pid in KDE 3; KWin::info() (deprecated) does
static int pidOf( WId w )
{
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
    return KWin::info( w ).pid;
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
}

QString WmClient::describe( WId w )
{
    KWin::WindowInfo info = KWin::windowInfo( w, NET::WMState | NET::WMWindowType | NET::WMName
        | NET::WMDesktop | NET::WMPid | NET::XAWMState | NET::WMGeometry | NET::WMStrut,
        NET::WM2WindowClass | NET::WM2ExtendedStrut );
    if( !info.valid( true ))
        return QString( "%1 invalid" ).arg( w );
    QRect g = info.geometry();
    // (Qt 3's arg() knows %1 to %9)
    return QString( "%1 d=%2 s=%3 t=%4 min=%5 vis=%6 pid=%7 app=%8" )
        .arg( w ).arg( info.desktop()).arg( info.state()).arg( info.windowType( 0x7fffffff ))
        .arg( info.isMinimized() ? 1 : 0 ).arg( info.mappingState() == NET::Visible ? 1 : 0 )
        .arg( pidOf( w )).arg( QString( info.windowClassClass()))
        + QString( " geom=%1,%2 %3x%4 \"%5\"" )
        .arg( g.x()).arg( g.y()).arg( g.width()).arg( g.height()).arg( info.name())
        + QString( " strut=%1,%2,%3,%4" ).arg( info.extendedStrut().left_width )
        .arg( info.extendedStrut().right_width ).arg( info.extendedStrut().top_width )
        .arg( info.extendedStrut().bottom_width );
}

void WmClient::list()
{
    QValueList<WId>::ConstIterator it;
    for( it = module->windows().begin(); it != module->windows().end(); ++it )
        out( "WIN " + describe( *it ));
    out( QString( "ACTIVE %1" ).arg( module->activeWindow()));
    QString s;
    for( it = module->stackingOrder().begin(); it != module->stackingOrder().end(); ++it )
        s += QString( " %1" ).arg( *it );
    out( "STACK" + s );
    QString n;
    for( int i = 1; i <= module->numberOfDesktops(); ++i )
        n += " [" + module->desktopName( i ) + "]";
    out( QString( "DESKTOPS %1 %2%3" ).arg( module->numberOfDesktops()).arg( module->currentDesktop()).arg( n ));
    out( QString( "KWIN %1 %2" ).arg( KWin::numberOfDesktops()).arg( KWin::currentDesktop()));
#ifdef KWL_HAVE_SCREEN_DESKTOPS
    // KWinModule::screenDesktops(): x,y wxh=desktop per monitor
    QString sd;
    QValueList< QPair< QRect, int > > sds = module->screenDesktops();
    for( QValueList< QPair< QRect, int > >::ConstIterator it = sds.begin(); it != sds.end(); ++it )
        sd += QString( " %1,%2 %3x%4=%5" ).arg(( *it ).first.x()).arg(( *it ).first.y())
            .arg(( *it ).first.width()).arg(( *it ).first.height()).arg(( *it ).second );
    out( "SCREENS" + sd );
#endif
    out( "END" );
}

void WmClient::added( WId w ) { out( QString( "ADDED %1" ).arg( w )); }
void WmClient::removed( WId w ) { out( QString( "REMOVED %1" ).arg( w )); }
void WmClient::changed( WId w, unsigned int p ) { out( QString( "CHANGED %1 %2" ).arg( w ).arg( p, 0, 16 )); }
void WmClient::active( WId w ) { out( QString( "ACTIVECHANGED %1" ).arg( w )); }
void WmClient::current( int d ) { out( QString( "CURRENTCHANGED %1" ).arg( d )); }
void WmClient::count( int n ) { out( QString( "COUNTCHANGED %1" ).arg( n )); }
void WmClient::names() { out( "NAMESCHANGED" ); }
void WmClient::stacking() { out( "STACKINGCHANGED" ); }
void WmClient::workArea() { out( "WORKAREACHANGED" ); }
void WmClient::strut() { out( "STRUTCHANGED" ); }
void WmClient::screens() { out( "SCREENSCHANGED" ); }
void WmClient::qtResized( int s ) { out( QString( "QRESIZED %1" ).arg( s )); }

int main( int argc, char** argv )
{
    // no KApplication: it would start kdeinit (DCOP) in the test's sandbox
    QApplication app( argc, argv );
    KInstance instance( "kwl_wmclient" );
    WmClient client;
    return app.exec();
}

#include "wmclient.moc"
