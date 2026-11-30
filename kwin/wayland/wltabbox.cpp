/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 1999, 2000 Matthias Ettrich <ettrich@kde.org>
Copyright (C) 2003 Lubos Lunak <l.lunak@kde.org>
Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#include "wltabbox.h"
#include "server.h"

#include <qpainter.h>
#include <qpixmap.h>

#include <kglobal.h>
#include <kglobalsettings.h>
#include <kiconeffect.h>
#include <kiconloader.h>
#include <klocale.h>
#include <kstringhandler.h>

namespace KWinWayland
{

WlTabBox::WlTabBox( Server* s )
    : QFrame( NULL, "kwin tabbox", WStyle_Customize | WStyle_NoBorder | WX11BypassWM | WNoAutoErase ),
      server( s ), current_view( NULL ), line_height( 36 ), mini_icons( false )
    {
    // as KWin's TabBox
    setFrameStyle( QFrame::StyledPanel | QFrame::Plain );
    setLineWidth( 2 );
    setMargin( 2 );
    no_tasks = i18n( "*** No Windows ***" );
    }

static QString viewCaption( View* v )
    {
    QString s = v->title();
    if( s.isEmpty())
        s = v->appId();
    return s;
    }

void WlTabBox::showList( const QPtrList< View >& list, View* current, const QRect& area )
    {
    views = list;
    current_view = current;
    layout( area );
    if( isVisible())
        repaint( false );
    else
        show();
    raise();
    }

// TabBox::reset(), the windows mode
void WlTabBox::layout( const QRect& r )
    {
    line_height = QMAX( fontMetrics().height() + 2, 32 + 4 );
    int wmax = 0, h;
    for( QPtrListIterator< View > it( views ); it.current(); ++it )
        wmax = QMAX( wmax, fontMetrics().width( viewCaption( it.current())));
    mini_icons = false;
    if( views.isEmpty())
        {
        QFont f = font();
        f.setBold( true );
        f.setPointSize( 14 );
        h = QFontMetrics( f ).height() * 4;
        wmax = QMAX( wmax, fontMetrics().width( no_tasks ) + 20 );
        }
    else
        {
        h = views.count() * line_height;
        if( h > r.height() - 2 * frameWidth())
            {
            mini_icons = true;
            line_height = QMAX( fontMetrics().height() + 2, 16 + 2 );
            h = views.count() * line_height;
            while( h > r.height() - 2 * frameWidth() && views.count() > 1 )
                {
                views.removeLast();
                h = views.count() * line_height;
                }
            }
        }
    h += 2 * frameWidth();
    int w = 2 * frameWidth() + 5 * 2 + ( mini_icons ? 16 : 32 ) + 8 + wmax;
    w = kClamp( w, r.width() / 3, r.width() * 4 / 5 );
    setGeometry(( r.width() - w ) / 2 + r.x(), ( r.height() - h ) / 2 + r.y(), w, h );
    }

void WlTabBox::setCurrent( View* v )
    {
    current_view = v;
    repaint( false );
    }

void WlTabBox::forget( View* v )
    {
    views.removeRef( v );
    if( current_view == v )
        current_view = views.getFirst();
    if( isVisible())
        repaint( false );
    }

// TabBox::drawContents(), the windows mode
void WlTabBox::drawContents( QPainter* )
    {
    QRect r( contentsRect());
    QPixmap pix( r.size()); // double buffered, as KWin
    pix.fill( this, 0, 0 );
    QPainter p;
    p.begin( &pix, this );
    int icon_width = mini_icons ? 16 : 32;
    int y = 0;
    if( views.isEmpty())
        {
        QFont f = font();
        f.setBold( true );
        f.setPointSize( 14 );
        p.setFont( f );
        p.drawText( r, AlignCenter, no_tasks );
        }
    for( QPtrListIterator< View > it( views ); it.current() && y < r.height(); ++it )
        {
        View* v = it.current();
        bool current = v == current_view;
        if( current )
            p.fillRect( 0, y, r.width(), line_height, colorGroup().highlight());
        QString name = v->appId().isEmpty() ? QString( "unknown" ) : v->appId();
        QPixmap icon = KGlobal::iconLoader()->loadIcon( name, mini_icons ? KIcon::Small : KIcon::Desktop,
            icon_width, KIcon::DefaultState, 0, true );
        if( icon.isNull())
            icon = KGlobal::iconLoader()->loadIcon( "kwin", KIcon::Desktop, icon_width );
        if( !icon.isNull())
            {
            if( v->minimized )
                KIconEffect::semiTransparent( icon );
            p.drawPixmap( 5, y + ( line_height - icon_width ) / 2, icon );
            }
        QString s = v->minimized ? "(" + viewCaption( v ) + ")" : viewCaption( v );
        s = KStringHandler::cPixelSqueeze( s, fontMetrics(), r.width() - 5 - icon_width - 8 );
        if( current )
            p.setPen( colorGroup().highlightedText());
        else if( v->minimized )
            {
            // from kicker's TaskContainer::blendColors(), as KWin
            QColor c1 = colorGroup().text(), c2 = colorGroup().background();
            p.setPen( QColor( c1.red() + ( c2.red() - c1.red()) / 2, c1.green() + ( c2.green() - c1.green()) / 2,
                c1.blue() + ( c2.blue() - c1.blue()) / 2 ));
            }
        else
            p.setPen( colorGroup().text());
        p.drawText( 5 + icon_width + 8, y, r.width() - 5 - icon_width - 8, line_height,
            AlignLeft | AlignVCenter | SingleLine, s );
        y += line_height;
        }
    p.end();
    bitBlt( this, r.x(), r.y(), &pix );
    }

// KWin: a click on an entry activates that window
void WlTabBox::mouseReleaseEvent( QMouseEvent* e )
    {
    QRect r( contentsRect());
    int i = ( e->y() - r.y()) / line_height;
    if( e->button() != LeftButton || i < 0 || i >= int( views.count()))
        return;
    server->tabBoxChoose( views.at( i ));
    }

} // namespace

#include "wltabbox.moc"
