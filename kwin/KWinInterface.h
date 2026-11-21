#ifndef KWIN_INTERFACE_H
#define KWIN_INTERFACE_H

#include <dcopobject.h>

class KWinInterface : virtual public DCOPObject
    {
    K_DCOP

    k_dcop:

    virtual ASYNC cascadeDesktop() = 0;
    virtual ASYNC unclutterDesktop() = 0;
    virtual ASYNC reconfigure() = 0;
    virtual ASYNC killWindow() = 0;
    virtual void refresh() = 0;
    virtual void doNotManage(QString)= 0;
    virtual void showWindowMenuAt(unsigned long winId, int x, int y)= 0;
    virtual void setDesktopLayout(int orientation, int x, int y)= 0;
    virtual bool setCurrentDesktop(int)= 0;
    virtual int currentDesktop() const = 0;
    virtual void nextDesktop() = 0;
    virtual void previousDesktop() = 0;
    virtual void circulateDesktopApplications() = 0;
    // kompmgr stuff
    virtual void startKompmgr() = 0;
    virtual void stopKompmgr() = 0;
    virtual bool kompmgrIsRunning() = 0;
    virtual void setOpacity(unsigned long winId, unsigned int opacityPercent) = 0;
    virtual void setShadowSize(unsigned long winId, unsigned int shadowSizePercent) = 0;
    virtual void setUnshadowed(unsigned long winId) = 0;
    // shows the window overview, or hides it when it is shown
    virtual ASYNC showOverview() = 0;
    // compositing: on/off (like Ctrl+Alt+Shift+F12), whether it runs, why not
    virtual void toggleCompositing() = 0;
    virtual bool compositingActive() = 0;
    virtual QString compositingStatus() = 0;
    // hides the window overview at once and releases its grabs (synchronous:
    // e.g. the screen locker calls it before grabbing the keyboard)
    virtual void hideOverview() = 0;
    // remote desktop: lend a monitor (RandR name; empty: the first one
    // that is not primary) to the kwin_remote_source at host[:port]
    virtual bool remoteOutputStart(QString host, QString monitor) = 0;
    virtual void remoteOutputStop() = 0;
    virtual QString remoteOutputStatus() = 0;
    // kdesktop_lock: the remote desktop lets go of the keyboard while locked
    virtual void remoteOutputLock(bool locked) = 0;

    k_dcop_signals:
    
    virtual void kompmgrStarted() = 0;
    virtual void kompmgrStopped() = 0;

    // never emitted  
    virtual void dcopResetAllClients();
    };

#endif
