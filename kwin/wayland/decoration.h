/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_WAYLAND_DECORATION_H
#define KWIN_WAYLAND_DECORATION_H

/*
 KWin's decorations around Wayland clients (stage F1).  The plugins
 (kwin3_plastik, kwin3_keramik...) are KWin's, unchanged: a KDecoration
 draws into a Qt widget, here a top-level of Qt's internal platform
 (InternalWindow), which the compositor puts under the client's surface
 in the client's frame tree.  DecoBridge answers the decoration's
 questions and carries out its requests (KWin's Bridge over Client on
 X11).  Only clients that agreed to server side decorations
 (xdg-decoration) get one.
*/

#include <qrect.h>
#include <qdatetime.h>

#include "lib/kdecoration.h"
#include "lib/kdecoration_p.h"
#include "lib/kdecoration_plugins_p.h"

namespace KWinWayland
{

class Server;
class View;
class InternalWindow;

class DecoOptions : public KDecorationOptions
    {
    public:
        DecoOptions();
        virtual ~DecoOptions();
        virtual unsigned long updateSettings();
    };

// the plugin of kwinrc [Style] PluginLib, as KWin's PluginMgr
class Decorations : public KDecorationPlugins
    {
    public:
        Decorations( Server* s );
        bool loaded() const { return ok; }
        virtual bool provides( Requirement );
    protected:
        virtual void error( const QString& error_msg );
    private:
        Server* server;
        bool ok;
    };

class Decoration;

class DecoBridge : public KDecorationBridge
    {
    public:
        DecoBridge( Decoration* d );
        virtual ~DecoBridge() {}
        virtual bool isActive() const;
        virtual bool isCloseable() const;
        virtual bool isMaximizable() const;
        virtual MaximizeMode maximizeMode() const;
        virtual bool isMinimizable() const;
        virtual bool providesContextHelp() const;
        virtual int desktop() const;
        virtual bool isModal() const;
        virtual bool isShadeable() const;
        virtual bool isShade() const;
        virtual bool isSetShade() const;
        virtual bool keepAbove() const;
        virtual bool keepBelow() const;
        virtual bool isMovable() const;
        virtual bool isResizable() const;
        virtual NET::WindowType windowType( unsigned long supported_types ) const;
        virtual QIconSet icon() const;
        virtual QString caption() const;
        virtual void processMousePressEvent( QMouseEvent* );
        virtual void showWindowMenu( const QRect& );
        virtual void showWindowMenu( QPoint );
        virtual void performWindowOperation( WindowOperation );
        virtual void setMask( const QRegion&, int );
        virtual bool isPreview() const;
        virtual QRect geometry() const;
        virtual QRect iconGeometry() const;
        virtual QRegion unobscuredRegion( const QRegion& r ) const;
        virtual QWidget* workspaceWidget() const;
        virtual WId windowId() const;
        virtual void closeWindow();
        virtual void maximize( MaximizeMode mode );
        virtual void minimize();
        virtual void showContextHelp();
        virtual void setDesktop( int desktop );
        virtual void titlebarDblClickOperation();
        virtual void titlebarMouseWheelOperation( int delta );
        virtual void setShade( bool set );
        virtual void setKeepAbove( bool );
        virtual void setKeepBelow( bool );
        virtual int currentDesktop() const;
        virtual QWidget* initialParentWidget() const;
        virtual Qt::WFlags initialWFlags() const;
        virtual void helperShowHide( bool );
        virtual void grabXServer( bool grab );
    private:
        Decoration* d;
    };

class Decoration
    {
    public:
        Decoration( View* v, Decorations* plugins );
        ~Decoration();
        bool valid() const { return deco != NULL; }
        void borders( int& left, int& right, int& top, int& bottom ) const;
        // the frame around the client's window geometry
        QRect frameRect() const;
        // the widget follows the client (position, size, state)
        void layout();
        // its widget became this InternalWindow (Server::internalMapped)
        void attach( InternalWindow* w );
        void show();
        WId widgetId() const;
        View* view;
        KDecoration* deco;
        DecoBridge* bridge;
        InternalWindow* internal;
    };

} // namespace

#endif
