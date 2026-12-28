#pragma once

#include <QNetworkCookieJar>
#include <QString>

class PersistentCookieJar : public QNetworkCookieJar {
    Q_OBJECT

public:
    explicit PersistentCookieJar(const QString &storagePath, QObject *parent = nullptr);
    ~PersistentCookieJar() override;

    bool setCookiesFromUrl(const QList<QNetworkCookie> &cookieList, const QUrl &url) override;
    bool insertCookie(const QNetworkCookie &cookie) override;
    bool updateCookie(const QNetworkCookie &cookie) override;
    bool deleteCookie(const QNetworkCookie &cookie) override;

    void load();
    void save() const;

private:
    QString m_storagePath;
};
