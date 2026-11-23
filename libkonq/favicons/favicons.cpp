/* This file is part of the KDE project
   Copyright (C) 2001 Malte Starostik <malte@kde.org>

   This library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Library General Public
   License as published by the Free Software Foundation; either
   version 2 of the License, or (at your option) any later version.

   This library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Library General Public License for more details.

   You should have received a copy of the GNU Library General Public License
   along with this library; see the file COPYING.LIB.  If not, write to
   the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
   Boston, MA 02110-1301, USA.
*/

#include <string.h>
#include <time.h>

#include <qbuffer.h>
#include <qfile.h>
#include <qcache.h>
#include <qimage.h>
#include <qtimer.h>

#include <kdatastream.h> // DO NOT REMOVE, otherwise bool marshalling breaks
#include <kicontheme.h>
#include <kimageio.h>
#include <ksimpleconfig.h>
#include <kstandarddirs.h>
#include <kio/job.h>

#include "favicons.moc"

struct FaviconsModulePrivate
{
    virtual ~FaviconsModulePrivate() { delete config; }

    struct DownloadInfo
    {
        QString hostOrURL;
        bool isHost;
        KURL iconURL;   // as asked for (the job's URL changes on redirects)
        QString mimetype;
        QByteArray iconData;
    };
    QMap<KIO::Job *, DownloadInfo> downloads;
    QMap<QString, time_t> failedDownloads;   // icon URL -> when it failed
    KSimpleConfig *config;
    QPtrList<KIO::Job> killJobs;
    KIO::MetaData metaData;
    QString faviconsDir;
    QCache<QString> faviconsCache;
    time_t largeSince;   // icons written before have no 32 pixel copy
};

// A site's icon at size x size pixels, alpha kept: scaled down to fit (an
// exact average of whole pixels when the size divides the icon's, 32 -> 16
// or 256 -> 32, which stays sharp), centred if it is not square.  Never
// scaled up.
static QImage iconOfSize(const QImage &src, int size)
{
    QImage img = src.depth() == 32 ? src : src.convertDepth(32);
    int w = img.width(), h = img.height();
    if (w > size || h > size)
    {
        if (w == h && w % size == 0)
        {
            const int factor = w / size;
            const unsigned long n = factor * factor;
            const bool alpha = img.hasAlphaBuffer();
            QImage dst(size, size, 32);
            dst.setAlphaBuffer(alpha);
            for (int y = 0; y < size; ++y)
            {
                QRgb *d = reinterpret_cast<QRgb *>(dst.scanLine(y));
                for (int x = 0; x < size; ++x)
                {
                    // colours weighted by their alpha
                    unsigned long r = 0, g = 0, b = 0, a = 0;
                    for (int sy = y * factor; sy < (y + 1) * factor; ++sy)
                    {
                        const QRgb *s = reinterpret_cast<const QRgb *>(img.scanLine(sy)) + x * factor;
                        for (int sx = 0; sx < factor; ++sx)
                        {
                            unsigned long pa = alpha ? qAlpha(s[sx]) : 255;
                            r += qRed(s[sx]) * pa;
                            g += qGreen(s[sx]) * pa;
                            b += qBlue(s[sx]) * pa;
                            a += pa;
                        }
                    }
                    d[x] = a ? qRgba((r + a / 2) / a, (g + a / 2) / a, (b + a / 2) / a, (a + n / 2) / n) : 0;
                }
            }
            return dst;
        }
        if (w >= h)
        {
            h = QMAX(1, h * size / w);
            w = size;
        }
        else
        {
            w = QMAX(1, w * size / h);
            h = size;
        }
        img = img.smoothScale(w, h);
    }
    if (w == size && h == size)
        return img;

    QImage dst(size, size, 32);
    dst.fill(0);   // before the alpha buffer: fill() keeps its alpha
    dst.setAlphaBuffer(true);
    const int x0 = (size - w) / 2, y0 = (size - h) / 2;
    const bool alpha = img.hasAlphaBuffer();
    for (int y = 0; y < h; ++y)
    {
        const QRgb *s = reinterpret_cast<const QRgb *>(img.scanLine(y));
        QRgb *d = reinterpret_cast<QRgb *>(dst.scanLine(y + y0)) + x0;
        for (int x = 0; x < w; ++x)
            d[x] = alpha ? s[x] : (s[x] | 0xff000000);
    }
    return dst;
}

// The 32 pixel copy of an icon file: favicons/32/<name>.png.
static QString largeIconFile(const QString &iconFile)
{
    int slash = iconFile.findRev('/');
    return iconFile.left(slash + 1) + "32/" + iconFile.mid(slash + 1);
}

FaviconsModule::FaviconsModule(const QCString &obj)
    : KDEDModule(obj)
{
    // create our favicons folder so that KIconLoader knows about it
    d = new FaviconsModulePrivate;
    d->faviconsDir = KGlobal::dirs()->saveLocation( "cache", "favicons/" );
    d->faviconsDir.truncate(d->faviconsDir.length()-9); // Strip off "favicons/"
    d->metaData.insert("ssl_no_client_cert", "TRUE");
    d->metaData.insert("ssl_militant", "TRUE");
    d->metaData.insert("UseCache", "false");
    d->metaData.insert("cookies", "none");
    d->metaData.insert("no-auth", "true");
    d->config = new KSimpleConfig(locateLocal("data", "konqueror/faviconrc"));
    d->faviconsCache.setAutoDelete(true);
    // Icons are kept at 32 pixels too since this version of the module;
    // older ones are downloaded again when next asked for.
    KConfigGroupSaver saver(d->config, "Icon Sizes");
    d->largeSince = d->config->readUnsignedNumEntry("LargeIconsSince", 0);
    // (a time in the future: the clock was wrong; icons written since
    // would count as old ones for good)
    if (!d->largeSince || d->largeSince > time(0))
    {
        d->largeSince = time(0);
        d->config->writeEntry("LargeIconsSince", (unsigned int)d->largeSince);
        d->config->sync();
    }
}

FaviconsModule::~FaviconsModule()
{
    delete d;
}

QString removeSlash(QString result) 
{
    for (unsigned int i = result.length() - 1; i > 0; --i)
        if (result[i] != '/')
        {
            result.truncate(i + 1);
            break;
        }

    return result;
}


QString FaviconsModule::iconForURL(const KURL &url)
{
    if (url.host().isEmpty())
        return QString::null;

    QString icon;
    QString simplifiedURL = simplifyURL(url);

    QString *iconURL = d->faviconsCache.find( removeSlash(simplifiedURL) );
    if (iconURL)
        icon = *iconURL;
    else
        icon = d->config->readEntry( removeSlash(simplifiedURL) );

    if (!icon.isEmpty())
        icon = iconNameFromURL(KURL( icon ));
    else 
        icon = url.host();
        
    icon = "favicons/" + icon;

    if (QFile::exists(d->faviconsDir+icon+".png"))
        return icon;

    return QString::null;
}

QString FaviconsModule::simplifyURL(const KURL &url)
{
    // splat any = in the URL so it can be safely used as a config key
    QString result = url.host() + url.path();
    for (unsigned int i = 0; i < result.length(); ++i)
        if (result[i] == '=')
            result[i] = '_';
    return result;
}

QString FaviconsModule::iconNameFromURL(const KURL &iconURL)
{
    if (iconURL.path() == "/favicon.ico")
       return iconURL.host();

    QString result = simplifyURL(iconURL);
    // splat / so it can be safely used as a file name
    for (unsigned int i = 0; i < result.length(); ++i)
        if (result[i] == '/')
            result[i] = '_';

    QString ext = result.right(4);
    if (ext == ".ico" || ext == ".png" || ext == ".xpm")
        result.remove(result.length() - 4, 4);

    return result;
}

bool FaviconsModule::isIconOld(const QString &icon)
{
    struct stat st;
    if (stat(QFile::encodeName(icon), &st) != 0)
        return true; // Trigger a new download on error

    if (st.st_mtime < d->largeSince && !QFile::exists(largeIconFile(icon)))
        return true; // written before icons had a 32 pixel copy

    return (time(0) - st.st_mtime) > 604800; // arbitrary value (one week)
}

void FaviconsModule::setIconForURL(const KURL &url, const KURL &iconURL)
{
    QString simplifiedURL = simplifyURL(url);

    d->faviconsCache.insert(removeSlash(simplifiedURL), new QString(iconURL.url()) );

    QString iconName = "favicons/" + iconNameFromURL(iconURL);
    QString iconFile = d->faviconsDir + iconName + ".png";

    if (!isIconOld(iconFile)) {
        emit iconChanged(false, simplifiedURL, iconName);
        return;
    }

    startDownload(simplifiedURL, false, iconURL);
}

void FaviconsModule::downloadHostIcon(const KURL &url)
{
    QString iconFile = d->faviconsDir + "favicons/" + url.host() + ".png";
    if (!isIconOld(iconFile))
        return;

    startDownload(url.host(), true, KURL(url, "/favicon.ico"));
}

void FaviconsModule::startDownload(const QString &hostOrURL, bool isHost, const KURL &iconURL)
{
    // A failed icon is not asked for again for a while (every page of a
    // site would), but not for good: networks fail, sites get fixed.
    QMap<QString, time_t>::Iterator failed = d->failedDownloads.find(iconURL.url());
    if (failed != d->failedDownloads.end())
    {
        if (time(0) - failed.data() < 3600)
            return;
        d->failedDownloads.remove(failed);
    }

    KIO::Job *job = KIO::get(iconURL, false, false);
    job->addMetaData(d->metaData);
    connect(job, SIGNAL(data(KIO::Job *, const QByteArray &)), SLOT(slotData(KIO::Job *, const QByteArray &)));
    connect(job, SIGNAL(mimetype(KIO::Job *, const QString &)), SLOT(slotMimetype(KIO::Job *, const QString &)));
    connect(job, SIGNAL(result(KIO::Job *)), SLOT(slotResult(KIO::Job *)));
    connect(job, SIGNAL(infoMessage(KIO::Job *, const QString &)), SLOT(slotInfoMessage(KIO::Job *, const QString &)));
    FaviconsModulePrivate::DownloadInfo download;
    download.hostOrURL = hostOrURL;
    download.isHost = isHost;
    download.iconURL = iconURL;
    d->downloads.insert(job, download);
}

void FaviconsModule::slotData(KIO::Job *job, const QByteArray &data)
{
    FaviconsModulePrivate::DownloadInfo &download = d->downloads[job];
    if (d->killJobs.containsRef(job))
        return;
    unsigned int oldSize = download.iconData.size();
    // Icons with large sizes (256 pixel PNG entries, SVG) are bigger than
    // 64 KiB; a megabyte is enough for any of them.  A larger one is
    // killed once (not from inside the job's signal), which reports it as
    // failed.  (It used to be deleted as often as data came after the
    // limit, and with every big icon kded crashed.)
    if (oldSize + data.size() > 0x100000)
    {
        d->killJobs.append(job);
        QTimer::singleShot(0, this, SLOT(slotKill()));
        return;
    }
    download.iconData.resize(oldSize + data.size());
    memcpy(download.iconData.data() + oldSize, data.data(), data.size());
}

void FaviconsModule::slotMimetype(KIO::Job *job, const QString &type)
{
    d->downloads[job].mimetype = type;
}

void FaviconsModule::slotResult(KIO::Job *job)
{
    FaviconsModulePrivate::DownloadInfo download = d->downloads[job];
    d->downloads.remove(job);
    // A new job could get this address before slotKill() runs.
    d->killJobs.removeRef(job);
    KIO::TransferJob *transfer = static_cast<KIO::TransferJob *>(job);
    KURL iconURL = download.iconURL;
    QString iconName;
    // An error page (404 or 403 with HTML) is no icon; neither is any
    // other text: Qt would read it as a TGA image (TGA has no signature).
    if (!job->error() && !transfer->isErrorPage() && !download.mimetype.startsWith("text/"))
    {
        QBuffer buffer(download.iconData);
        buffer.open(IO_ReadOnly);
        QImageIO io;
        io.setIODevice(&buffer);
        io.setParameters("size=16");
        // An icon file: Qt's guess from the first bytes takes one whose
        // first entry is 256 pixels (00 in the directory) for a TGA image.
        const char *data = download.iconData.data();
        if (download.iconData.size() >= 6 && data[0] == 0 && data[1] == 0 &&
            (data[2] == 1 || data[2] == 2) && data[3] == 0 && (data[4] || data[5]))
            io.setFormat("ICO");
        // A small PNG may say it is 30000 x 30000 pixels: gigabytes for
        // kded.  No icon is larger than 1024 pixels.
        static const char pngSignature[] = "\x89PNG\r\n\x1a\n";
        bool tooLarge = false;
        if (download.iconData.size() >= 24 && memcmp(data, pngSignature, 8) == 0)
        {
            const unsigned char *u = reinterpret_cast<const unsigned char *>(data);
            unsigned long w = (u[16] << 24) | (u[17] << 16) | (u[18] << 8) | u[19];
            unsigned long h = (u[20] << 24) | (u[21] << 16) | (u[22] << 8) | u[23];
            tooLarge = w > 1024 || h > 1024;
        }
        // Check here too, the job might have had no error, but the downloaded
        // file contains just a 404 message sent with a 200 status.
        // microsoft.com does that... (malte)
        if (!tooLarge && io.read() && qstrcmp(io.format(), "TGA") != 0 && !io.image().isNull())
        {
            // Kept at 16 pixels (menus, location bar, tabs, toolbars) and,
            // if the site has an icon that large, at 32 (large toolbars;
            // KIconLoader picks the size).  Large icons (180 or 256 pixel
            // PNG files and ICO entries) are scaled down here, once.
            QImage small = io.image();
            QImage large = small;
            if (qstrcmp(io.format(), "ICO") == 0)
            {
                // the entry closest to 32 pixels (the one read is 16); if
                // that is smaller, the largest one (16 and 256 pixel icons)
                static const char * const sizes[] = { "size=32", "size=256" };
                for (unsigned i = 0; i < 2 && (i == 0 || large.width() < KIcon::SizeMedium); ++i)
                {
                    QBuffer bufferLarge(download.iconData);
                    bufferLarge.open(IO_ReadOnly);
                    QImageIO ioLarge;
                    ioLarge.setIODevice(&bufferLarge);
                    ioLarge.setFormat("ICO");
                    ioLarge.setParameters(sizes[i]);
                    if (ioLarge.read() && !ioLarge.image().isNull() &&
                        (ioLarge.image().width() >= KIcon::SizeMedium || ioLarge.image().width() > large.width()))
                        large = ioLarge.image();
                }
            }
            if (download.isHost)
                iconName = download.hostOrURL;
            else
                iconName = iconNameFromURL(iconURL);

            iconName = "favicons/" + iconName;

            if (!storeIcon(small, large, iconName))
                iconName = QString::null;
            else if (!download.isHost)
            {
                // At once: kded is often ended by a signal (logout), and
                // pages whose icon is no /favicon.ico would have none.
                d->config->writeEntry( removeSlash(download.hostOrURL), iconURL.url());
                d->config->sync();
            }
        }
    }
    if (iconName.isEmpty())
        d->failedDownloads.insert(iconURL.url(), time(0));

    emit iconChanged(download.isHost, download.hostOrURL, iconName);
}

// Writes the 16 pixel copy of small and, if large is that large, the 32
// pixel copy of large, as favicons/<name>.png and favicons/32/<name>.png.
bool FaviconsModule::storeIcon(const QImage &small, const QImage &large, const QString &iconName)
{
    QImage smallIcon = iconOfSize(small, KIcon::SizeSmall);
    QImage largeIcon;
    if (large.width() >= KIcon::SizeMedium || large.height() >= KIcon::SizeMedium)
        largeIcon = iconOfSize(large, KIcon::SizeMedium);

    // The large copy first: the small one's time says it is there.
    QString iconFile = d->faviconsDir + iconName + ".png";
    QString largeFile = largeIconFile(iconFile);
    if (!largeIcon.isNull())
        KGlobal::dirs()->saveLocation("cache", "favicons/32/");
    if (largeIcon.isNull() || !largeIcon.save(largeFile, "PNG"))
        QFile::remove(largeFile);
    return smallIcon.save(iconFile, "PNG");
}

bool FaviconsModule::setIconData(const KURL &url, const KURL &iconURL, const QByteArray &data)
{
    // A PNG the browser part made from the icon it loaded itself; the same
    // limits as for a download.
    QImage image;
    if (data.size() > 0x100000 || data.size() < 24 || memcmp(data.data(), "\x89PNG\r\n\x1a\n", 8) != 0)
        return false;
    const unsigned char *u = reinterpret_cast<const unsigned char *>(data.data());
    unsigned long w = (u[16] << 24) | (u[17] << 16) | (u[18] << 8) | u[19];
    unsigned long h = (u[20] << 24) | (u[21] << 16) | (u[22] << 8) | u[23];
    if (w > 1024 || h > 1024 || !image.loadFromData(data, "PNG") || image.isNull())
        return false;

    QString simplifiedURL = simplifyURL(url);
    QString iconName = "favicons/" + iconNameFromURL(iconURL);
    if (!storeIcon(image, image, iconName))
        return false;
    d->faviconsCache.insert(removeSlash(simplifiedURL), new QString(iconURL.url()));
    d->config->writeEntry(removeSlash(simplifiedURL), iconURL.url());
    d->config->sync();
    d->failedDownloads.remove(iconURL.url());
    emit iconChanged(false, simplifiedURL, iconName);
    return true;
}

void FaviconsModule::slotInfoMessage(KIO::Job *job, const QString &msg)
{
    emit infoMessage(static_cast<KIO::TransferJob *>( job )->url(), msg);
}

void FaviconsModule::slotKill()
{
    QPtrList<KIO::Job> jobs = d->killJobs;
    d->killJobs.clear();
    for (KIO::Job *job = jobs.first(); job; job = jobs.next())
        if (d->downloads.contains(job))
            job->kill(false);   // slotResult(): an error, recorded as failed
}

extern "C" {
    KDE_EXPORT KDEDModule *create_favicons(const QCString &obj)
    {
        KImageIO::registerFormats();
        return new FaviconsModule(obj);
    }
}

// vim: ts=4 sw=4 et
