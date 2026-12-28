#include "net/PersistentCookieJar.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkCookie>

PersistentCookieJar::PersistentCookieJar(const QString &storagePath, QObject *parent)
    : QNetworkCookieJar(parent)
    , m_storagePath(storagePath) {
    load();
}

PersistentCookieJar::~PersistentCookieJar() {
    save();
}

bool PersistentCookieJar::setCookiesFromUrl(const QList<QNetworkCookie> &cookieList, const QUrl &url) {
    const bool ok = QNetworkCookieJar::setCookiesFromUrl(cookieList, url);
    if (ok) {
        save();
    }
    return ok;
}

bool PersistentCookieJar::insertCookie(const QNetworkCookie &cookie) {
    const bool ok = QNetworkCookieJar::insertCookie(cookie);
    if (ok) {
        save();
    }
    return ok;
}

bool PersistentCookieJar::updateCookie(const QNetworkCookie &cookie) {
    const bool ok = QNetworkCookieJar::updateCookie(cookie);
    if (ok) {
        save();
    }
    return ok;
}

bool PersistentCookieJar::deleteCookie(const QNetworkCookie &cookie) {
    const bool ok = QNetworkCookieJar::deleteCookie(cookie);
    if (ok) {
        save();
    }
    return ok;
}

void PersistentCookieJar::load() {
    QFile file(m_storagePath);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        return;
    }

    QList<QNetworkCookie> loaded;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty()) {
            continue;
        }
        const QList<QNetworkCookie> parsed = QNetworkCookie::parseCookies(line);
        for (const QNetworkCookie &c : parsed) {
            if (!c.isSessionCookie() && c.expirationDate().isValid() && c.expirationDate() < now) {
                continue;
            }
            loaded.append(c);
        }
    }
    setAllCookies(loaded);
}

void PersistentCookieJar::save() const {
    if (m_storagePath.isEmpty()) {
        return;
    }
    QFileInfo info(m_storagePath);
    QDir().mkpath(info.absolutePath());

    QFile file(m_storagePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const QNetworkCookie &cookie : allCookies()) {
        if (!cookie.isSessionCookie() && cookie.expirationDate().isValid() && cookie.expirationDate() < now) {
            continue;
        }
        file.write(cookie.toRawForm(QNetworkCookie::Full));
        file.write("\n");
    }
}
