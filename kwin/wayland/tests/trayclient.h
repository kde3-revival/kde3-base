// Test client of tray.sh: a window and its KSystemTray icon (on Wayland a
// StatusNotifierItem, kdelibs' KSystemTraySNI), which say on stdout what
// reaches them.
#ifndef KWL_TRAYCLIENT_H
#define KWL_TRAYCLIENT_H

#include <ksystemtray.h>

class TrayClient : public KSystemTray
{
    Q_OBJECT
public:
    TrayClient( QWidget* window );

protected:
    void mousePressEvent( QMouseEvent* e );
    void wheelEvent( QWheelEvent* e );

private slots:
    void first();
    void deep();
    void toggled();
    void hideIcon();
    void showIcon();

private:
    void paintIcon( QRgb color );
    int toggleId;
};

#endif
