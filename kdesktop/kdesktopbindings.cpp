#ifndef NOSLOTS
# define DEF( name, key3, key4, fnSlot ) \
   keys->insert( name, i18n(name), QString::null, key3, key4, this, SLOT(fnSlot) )
# define DEF2( name, key3, key4, receiver, slot ) \
   keys->insert( name, i18n(name), QString::null, key3, key4, receiver, slot );
#else
# define DEF( name, key3, key4, fnSlot ) \
   keys->insert( name, i18n(name), QString::null, key3, key4 )
# define DEF2( name, key3, key4, receiver, slot ) \
   keys->insert( name, i18n(name), QString::null, key3, key4 )
#endif
#define WIN KKey::QtWIN

	keys->insert( "Program:kdesktop", i18n("Desktop") );

#ifndef NOSLOTS
	if (kapp->authorize("run_command"))
	{
#endif
		DEF( I18N_NOOP("Run Command"), ALT+Qt::Key_F2, WIN+Qt::Key_Return, slotExecuteCommand() );
#ifndef NOSLOTS
	}
#endif
	DEF( I18N_NOOP("Show Taskmanager"), CTRL+Qt::Key_Escape, WIN+CTRL+Qt::Key_Pause, slotShowTaskManager() );
	DEF( I18N_NOOP("Show Window List"), ALT+Qt::Key_F5, WIN+Qt::Key_0, slotShowWindowList() );
	DEF( I18N_NOOP("Switch User"), ALT+CTRL+Qt::Key_Insert, WIN+Qt::Key_Insert, slotSwitchUser() );
#ifndef NOSLOTS
	if (kapp->authorize("lock_screen"))
	{
#endif
		// and the keyboards' lock key (a padlock: XF86ScreenSaver; Qt 3 has
		// no code for it, the string names the X keysym)
		DEF2( I18N_NOOP("Lock Session"), "Alt+Ctrl+L;XF86ScreenSaver", "Win+ScrollLock;XF86ScreenSaver", KRootWm::self(), SLOT(slotLock()) );
#ifndef NOSLOTS
	}
	if (kapp->authorize("logout"))
	{
#endif
		DEF( I18N_NOOP("Log Out"), ALT+CTRL+Qt::Key_Delete, WIN+Qt::Key_Escape, slotLogout() );
		DEF( I18N_NOOP("Log Out Without Confirmation"), ALT+CTRL+SHIFT+Qt::Key_Delete, WIN+SHIFT+Qt::Key_Escape, slotLogoutNoCnf() );
		DEF( I18N_NOOP("Halt without Confirmation"), ALT+CTRL+SHIFT+Qt::Key_PageDown, WIN+CTRL+SHIFT+Qt::Key_PageDown, slotHaltNoCnf() );
		DEF( I18N_NOOP("Reboot without Confirmation"), ALT+CTRL+SHIFT+Qt::Key_PageUp, WIN+CTRL+SHIFT+Qt::Key_PageUp, slotRebootNoCnf() );
#ifndef NOSLOTS
	}
#endif

	// through ksmserver (which locks the screen first if so configured);
	// the keyboards' sleep keys by default, as systemd-logind treats them:
	// KEY_SLEEP (XF86Sleep) suspends, KEY_SUSPEND (XF86Suspend) hibernates;
	// the power button (KEY_POWER, XF86PowerOff) asks what to do, where
	// logind would turn the computer off at once
	keys->insert( "Group:Power", i18n("Power") );
	DEF( I18N_NOOP("Suspend"), "XF86Sleep", "XF86Sleep", slotSuspend() );
	DEF( I18N_NOOP("Hibernate"), "XF86Suspend;XF86Hibernate", "XF86Suspend;XF86Hibernate", slotHibernate() );
	DEF( I18N_NOOP("Power Button"), "XF86PowerOff", "XF86PowerOff", slotPowerButton() );

	// the keyboards' launcher keys (X keysyms by name), like GNOME;
	// the media keys belong to the volume applet
	keys->insert( "Group:Launchers", i18n("Launchers") );
	DEF( I18N_NOOP("Launch Calculator"), "XF86Calculator", "XF86Calculator", slotLaunchCalculator() );
	DEF( I18N_NOOP("Launch Web Browser"), "XF86WWW;XF86HomePage", "XF86WWW;XF86HomePage", slotLaunchBrowser() );
	DEF( I18N_NOOP("Launch Email Client"), "XF86Mail", "XF86Mail", slotLaunchMail() );
	DEF( I18N_NOOP("Open Home Folder"), "XF86Explorer", "XF86Explorer", slotOpenHome() );
	DEF( I18N_NOOP("Open System Folder"), "XF86MyComputer", "XF86MyComputer", slotOpenSystem() );
	DEF( I18N_NOOP("Open Documents Folder"), "XF86Documents", "XF86Documents", slotOpenDocuments() );
	DEF( I18N_NOOP("Find Files"), "XF86Search", "XF86Search", slotLaunchSearch() );
	DEF( I18N_NOOP("Launch Control Center"), "XF86Tools", "XF86Tools", slotLaunchControlCenter() );
	DEF( I18N_NOOP("Launch Media Player"), "XF86AudioMedia", "XF86AudioMedia", slotLaunchMediaPlayer() );

#undef DEF
#undef DEF2
#undef WIN
