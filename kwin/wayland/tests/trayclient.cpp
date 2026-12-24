// Test client of tray.sh: see trayclient.h.
#include "trayclient.h"

#include <stdio.h>

#include <qimage.h>
#include <qpixmap.h>
#include <qtimer.h>
#include <qtooltip.h>

#include <kaboutdata.h>
#include <kapplication.h>
#include <kcmdlineargs.h>
#include <kpopupmenu.h>

static void say( const char* what, int n = -1 )
{
    if( n >= 0 )
        printf( "%s %d\n", what, n );
    else
        printf( "%s\n", what );
    fflush( stdout );
}

TrayClient::TrayClient( QWidget* window )
    : KSystemTray( window, "trayclient" )
{
    paintIcon( qRgb( 255, 0, 0 ) );
    QToolTip::add( this, "Tray tooltip" );
    KPopupMenu* menu = contextMenu();
    menu->insertItem( "&First", this, SLOT( first() ) );
    toggleId = menu->insertItem( "Toggle", this, SLOT( toggled() ) );
    menu->setItemChecked( toggleId, true );
    QPopupMenu* sub = new QPopupMenu( this );
    sub->insertItem( "Deep", this, SLOT( deep() ) );
    menu->insertItem( "Sub", sub );
    menu->insertItem( "Hide icon", this, SLOT( hideIcon() ) );
}

// a red (then blue) square of 16 pixels in a transparent 22
void TrayClient::paintIcon( QRgb color )
{
    QImage image( 22, 22, 32 );
    image.setAlphaBuffer( true );
    image.fill( 0 );
    for( int y = 3; y < 19; ++y )
        for( int x = 3; x < 19; ++x )
            image.setPixel( x, y, qRgba( qRed( color ), qGreen( color ), qBlue( color ), 255 ) );
    QPixmap pixmap;
    pixmap.convertFromImage( image );
    setPixmap( pixmap );
}

void TrayClient::mousePressEvent( QMouseEvent* e )
{
    say( "PRESS", e->button() );
    KSystemTray::mousePressEvent( e );
}

void TrayClient::wheelEvent( QWheelEvent* e )
{
    say( "WHEEL", e->delta() );
}

void TrayClient::first()
{
    say( "ACTION first" );
    paintIcon( qRgb( 0, 0, 255 ) );
    QToolTip::remove( this );
    QToolTip::add( this, "Changed tooltip" );
}

void TrayClient::deep()
{
    say( "ACTION deep" );
}

void TrayClient::toggled()
{
    contextMenu()->setItemChecked( toggleId, !contextMenu()->isItemChecked( toggleId ) );
    say( "ACTION toggle", contextMenu()->isItemChecked( toggleId ) );
}

void TrayClient::hideIcon()
{
    say( "ACTION hide" );
    hide();
    QTimer::singleShot( 3000, this, SLOT( showIcon() ) );
}

void TrayClient::showIcon()
{
    say( "SHOW" );
    show();
}

int main( int argc, char** argv )
{
    KAboutData about( "kwl_trayclient", "kwl_trayclient", "1" );
    KCmdLineArgs::init( argc, argv, &about );
    KApplication app;
    QWidget window;
    window.setCaption( "Tray main" );
    window.resize( 300, 200 );
    app.setMainWidget( &window );
    TrayClient tray( &window );
    window.show();
    tray.show();
    say( "STARTED" );
    return app.exec();
}

#include "trayclient.moc"
