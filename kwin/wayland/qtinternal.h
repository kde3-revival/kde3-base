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
 match Qt's declarations.  The functions are looked up at run time
 (qtInternalResolve(), dlsym): with a Qt that lacks them (an X11-only
 build) kwin_wayland runs without its own windows.  Weak symbols do not
 do: GNU ld resolves an undefined weak symbol of a PIE to 0 at link time
 when the Qt it links against lacks it (Fedora), whatever Qt runs later.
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

struct Qt3InternalApi {
    int (*platform)( const Qt3InternalPlatform *platform );
    void (*pointer_enter)( int id, double x, double y );
    void (*pointer_motion)( double x, double y );
    void (*pointer_button)( int button, int pressed );
    void (*pointer_leave)( int id );
    void (*pointer_wheel)( int delta, int horizontal );
    void (*keyboard_keymap)( const char *keymap );
    void (*keyboard_enter)( int id );
    void (*keyboard_leave)( int id );
    void (*keyboard_key)( unsigned int key, int pressed );
    void (*keyboard_modifiers)( unsigned int depressed, unsigned int latched,
                                unsigned int locked, unsigned int group );
};

// the functions of the Qt that runs (all NULL: none); true if all are there
extern Qt3InternalApi qt3i;
bool qtInternalResolve();

#define qt3_internal_platform qt3i.platform
#define qt3_internal_pointer_enter qt3i.pointer_enter
#define qt3_internal_pointer_motion qt3i.pointer_motion
#define qt3_internal_pointer_button qt3i.pointer_button
#define qt3_internal_pointer_leave qt3i.pointer_leave
#define qt3_internal_pointer_wheel qt3i.pointer_wheel
#define qt3_internal_keyboard_keymap qt3i.keyboard_keymap
#define qt3_internal_keyboard_enter qt3i.keyboard_enter
#define qt3_internal_keyboard_leave qt3i.keyboard_leave
#define qt3_internal_keyboard_key qt3i.keyboard_key
#define qt3_internal_keyboard_modifiers qt3i.keyboard_modifiers

#endif
