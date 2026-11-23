/*
 * Copyright (c) 2000 Malte Starostik <malte@kde.org>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#include <ktrader.h>

#include "searchprovider.h"

SearchProvider::SearchProvider(const KService::Ptr service)
               : m_dirty(false)
{
    m_desktopEntryName = service->desktopEntryName();
    m_name = service->name();
    m_query = service->property("Query").toString();
    m_keys = service->property("Keys").toStringList();
    m_charset = service->property("Charset").toString();
}

void SearchProvider::setName(const QString &name)
{
    if (m_name == name)
        return;
    m_name = name;
    m_dirty = true;
}

void SearchProvider::setQuery(const QString &query)
{
    if (m_query == query)
        return;
    m_query = query;
    m_dirty = true;
}

void SearchProvider::setKeys(const QStringList &keys)
{
    if (m_keys == keys)
        return;
    m_keys = keys;
    m_dirty = true;
}

void SearchProvider::setCharset(const QString &charset)
{
    if (m_charset == charset)
        return;
    m_charset = charset;
    m_dirty = true;
}

SearchProvider *SearchProvider::findByDesktopName(const QString &name)
{
    KService::Ptr service =
        KService::serviceByDesktopPath(QString("searchproviders/%1.desktop").arg(name));
    return service ? new SearchProvider(service) : 0;
}

SearchProvider *SearchProvider::findByKey(const QString &key)
{
    KTrader::OfferList providers =
        KTrader::self()->query("SearchProvider", QString("'%1' in Keys").arg(key));
    return providers.count() ? new SearchProvider(providers[0]) : 0;
}


QString SearchProvider::defaultEngine(const QString &configured)
{
    // providers removed in 2026 (dead or parked sites)
    static const char * const removed[] = {
        "acronym", "alexa", "alexa_url", "alltheweb", "altavista", "austronaut", "backports",
        "citeseer", "dmoz", "excite", "feedster", "freedb", "freshmeat", "gracenote", "grec",
        "hotbot", "hyperdictionary", "hyperdictionary_thesaurus", "jeeves", "katatudo", "kde",
        "kde_websvn", "lycos", "mamma", "metacrawler", "nl-telephone", "pgpkeys",
        "ruby_application_archive", "seek", "technorati", "technoratitags", "tvtome", "uspto",
        "vivisimo", "voila", "whatis", 0
    };
    if (configured.isEmpty())
        return configured;
    for (const char * const *r = removed; *r; ++r)
        if (configured == QString::fromLatin1(*r))
        {
            SearchProvider *provider = findByDesktopName(configured);
            if (provider)
            {
                delete provider;   // still there (a local copy): keep it
                return configured;
            }
            return QString::fromLatin1("google");
        }
    return configured;
}
