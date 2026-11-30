/*****************************************************************
 KWin - the KDE window manager
 This file is part of the KDE project.

Copyright (C) 2026 The KDE3 revival project

You can Freely distribute this program under the GNU General Public
License. See the file "COPYING" for the exact licensing terms.
******************************************************************/

#ifndef KWIN_WAYLAND_QTINTERNAL_H
#define KWIN_WAYLAND_QTINTERNAL_H

/*
 Qt 3's "internal" platform (kde3-qt, src/kernel/qplatform_p.h, version 1):
 KWin's own windows (decorations, tab box, menus) are Qt top-levels whose
 contents Qt hands to the compositor, which gives them the input.  Must
 match Qt's declarations.  The functions are weak: with a Qt that lacks
 them (an X11-only build) they are NULL and kwin_wayland runs without
 its own windows.
*/

struct Qt3InternalPlatform {
    int version;
    void *data;
    int screen_width, screen_height;
    void (*map)( void *data, int id, int parent, int popup, int grab, int x, int y, int w, int h );
    void (*unmap)( void *data, int id );
    void (*geometry)( void *data, int id, int x, int y, int w, int h );
    void (*update)( void *data, int id, const unsigned char *pixels, int w, int h, int stride );
    void (*cursor)( void *data, const char *name );
};

extern "C" {
int qt3_internal_platform( const Qt3InternalPlatform *platform ) __attribute__(( weak ));
void qt3_internal_pointer_enter( int id, double x, double y ) __attribute__(( weak ));
void qt3_internal_pointer_motion( double x, double y ) __attribute__(( weak ));
void qt3_internal_pointer_button( int button, int pressed ) __attribute__(( weak ));
void qt3_internal_pointer_leave( int id ) __attribute__(( weak ));
void qt3_internal_pointer_wheel( int delta, int horizontal ) __attribute__(( weak ));
void qt3_internal_keyboard_keymap( const char *keymap ) __attribute__(( weak ));
void qt3_internal_keyboard_enter( int id ) __attribute__(( weak ));
void qt3_internal_keyboard_leave( int id ) __attribute__(( weak ));
void qt3_internal_keyboard_key( unsigned int key, int pressed ) __attribute__(( weak ));
void qt3_internal_keyboard_modifiers( unsigned int depressed, unsigned int latched,
                                      unsigned int locked, unsigned int group ) __attribute__(( weak ));
}

#endif
