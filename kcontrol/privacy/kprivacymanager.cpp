/**
 * kprivacymanager.cpp
 *
 * Copyright (c) 2003 Ralf Hoelzer <ralf@well.com>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU Lesser General Public License as published
 *  by the Free Software Foundation; either version 2.1 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU Lesser General Public License for more details.
 *
 *  You should have received a copy of the GNU Lesser General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#include "kprivacymanager.h"
#include <kapplication.h>
#include <dcopclient.h>
#include <kconfig.h>
#include <ksimpleconfig.h>
#include <kprocess.h>
#include <kglobal.h>
#include <kapplication.h>
#include <kdebug.h>
#include <krecentdocument.h>
#include <kstandarddirs.h>

#include <qstringlist.h>
#include <qfile.h>
#include <qdir.h>

KPrivacyManager::KPrivacyManager()
{
  if (!kapp->dcopClient()->isAttached())
    kapp->dcopClient()->attach();

  m_error = false;
}


KPrivacyManager::~KPrivacyManager()
{
}

bool KPrivacyManager::clearThumbnails()
{
  // http://freedesktop.org/Standards/Home
  // http://triq.net/~jens/thumbnail-spec/index.html

  QDir thumbnailDir( QDir::homeDirPath() + "/.thumbnails/normal");
  thumbnailDir.setFilter( QDir::Files );
  QStringList entries = thumbnailDir.entryList();
  for( QStringList::Iterator it = entries.begin() ; it != entries.end() ; ++it)
    if(!thumbnailDir.remove(*it)) m_error = true;
  if(m_error) return m_error;

  thumbnailDir.setPath(QDir::homeDirPath() + "/.thumbnails/large");
  entries = thumbnailDir.entryList();
  for( QStringList::Iterator it = entries.begin() ; it != entries.end() ; ++it)
    if(!thumbnailDir.remove(*it)) m_error = true;
  if(m_error) return m_error;

  thumbnailDir.setPath(QDir::homeDirPath() + "/.thumbnails/fail");
  entries = thumbnailDir.entryList();
  for( QStringList::Iterator it = entries.begin() ; it != entries.end() ; ++it)
    if(!thumbnailDir.remove(*it)) m_error = true;
  
  return m_error;
}

bool KPrivacyManager::clearRunCommandHistory() const
{
  return kapp->dcopClient()->send( "kdesktop", "KDesktopIface", "clearCommandHistory()", "" );
}

bool KPrivacyManager::clearAllCookies() const
{
  return kapp->dcopClient()->send( "kded", "kcookiejar", "deleteAllCookies()", "" );
}

bool KPrivacyManager::clearSavedClipboardContents()
{
  if(!isApplicationRegistered("klipper"))
  {
    KConfig *c = new KConfig("klipperrc", false, false);

    {
      KConfigGroupSaver saver(c, "General");
      c->deleteEntry("ClipboardData");
      c->sync();
    }
    delete c;
    return true;
  }

  return kapp->dcopClient()->send( "klipper", "klipper", "clearClipboardHistory()", "" );
}

bool KPrivacyManager::clearFormCompletion() const
{
  QFile completionFile(locateLocal("data", "khtml/formcompletions"));

  return completionFile.remove();
}

bool KPrivacyManager::clearWebCache() const
{
    KProcess process;
    process << "kio_http_cache_cleaner" << "--clear-all";
    return process.start(KProcess::DontCare);
}

bool KPrivacyManager::clearRecentDocuments() const
{
  KRecentDocument::clear();
  return KRecentDocument::recentDocuments().isEmpty();
}

bool KPrivacyManager::clearQuickStartMenu() const
{
  return kapp->dcopClient()->send( "kicker", "kicker", "clearQuickStartMenu()", "" );
}

bool KPrivacyManager::clearWebHistory()
{
  QStringList args("--preload");

  // preload Konqueror if it is not running
  if(!isApplicationRegistered("konqueror"))
  {
    kdDebug() << "couldn't find Konqueror instance, preloading." << endl;
    kapp->kdeinitExec("konqueror", args, 0,0);
  }

  return kapp->dcopClient()->send( "konqueror*", "KonqHistoryManager",
                                   "notifyClear(QCString)", "" );
}

bool KPrivacyManager::clearFavIcons()
{
  QDir favIconDir(KGlobal::dirs()->saveLocation( "cache", "favicons/" ));
  favIconDir.setFilter( QDir::Files );
  
  QStringList entries = favIconDir.entryList();

  // erase all files in favicon directory
  for( QStringList::Iterator it = entries.begin() ; it != entries.end() ; ++it)
    if(!favIconDir.remove(*it)) m_error = true;

  // and their 32 pixel copies
  if( favIconDir.cd( "32" ) )
  {
    entries = favIconDir.entryList();
    for( QStringList::Iterator it = entries.begin() ; it != entries.end() ; ++it)
      if(!favIconDir.remove(*it)) m_error = true;
  }
  return m_error;
}


// The website data of the WPE WebKit browser part (Konqueror's other
// engine), @p what: "cookies", "cache", "history" or "all".  Every
// process with the part clears its browser session and answers when
// WebKit is done (KWPEPartSettings::deleteWebsiteData: -1 failed, 0 no
// session, 1 cleared a session that keeps nothing on disk, 2 cleared one
// on disk, and so the data directory).  If none cleared the data on disk
// and some is stored, "kwpeview --clear-website-data" deletes it.  True
// if all of it is gone (also without the part).
bool KPrivacyManager::clearWebKitData(const QString &what)
{
  DCOPClient *client = kapp->dcopClient();
  bool failed = false, storedCleared = false;
  QCStringList apps = client->registeredApplications();
  for ( QCStringList::Iterator it = apps.begin(); it != apps.end(); ++it )
  {
    // with timeouts: a process that hangs (or WebKit that never answers)
    // doesn't hang Control Center too
    QByteArray data, replyData;
    QCString replyType;
    QCStringList objects;
    if (!client->call(*it, "DCOPClient", "objects()", data, replyType, replyData, false, 3000))
      continue;
    {
      QDataStream reply(replyData, IO_ReadOnly);
      reply >> objects;
    }
    if (!objects.contains("KWPEPartSettings"))
      continue;
    replyData.resize(0);
    replyType = QCString();
    QDataStream arg(data, IO_WriteOnly);
    arg << what;
    int result = -1;
    if (client->call(*it, "KWPEPartSettings", "deleteWebsiteData(QString)", data, replyType, replyData,
                     false, 30000)
        && replyType == "int")
    {
      QDataStream reply(replyData, IO_ReadOnly);
      reply >> result;
    }
    if (result < 0)
    {
      kdWarning() << "WebKit website data of " << *it << " not cleared" << endl;
      failed = true;
    }
    else if (result == 2)
      storedCleared = true;
  }
  if (storedCleared)
    return !failed;

  // Nothing stored (the part never used, or only sessions that keep
  // nothing): nothing more to do.
  if (!QDir(locateLocal("data", "kwpepart/", false)).exists() &&
      !QDir(locateLocal("cache", "kwpepart/", false)).exists())
    return !failed;
  QString kwpeview = KStandardDirs::findExe("kwpeview");
  if (kwpeview.isEmpty())
    return false;   // stored data, but the part is not installed any more
  KProcess process;
  process << kwpeview << "--clear-website-data" << what;
  bool helped = process.start(KProcess::Block) && process.normalExit() && process.exitStatus() == 0;
  return helped && !failed;
}

bool KPrivacyManager::isApplicationRegistered(const QString &appName)
{

  QCStringList regApps = kapp->dcopClient()->registeredApplications();

  for ( QCStringList::Iterator it = regApps.begin(); it != regApps.end(); ++it )
    if((*it).find(appName.latin1()) != -1) return true;

  return false;
}

#include "kprivacymanager.moc"
