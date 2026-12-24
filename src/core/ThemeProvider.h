// MacOSThemeProvider.h
#pragma once
#include <QObject>
#include <QVariant>

#ifdef Q_OS_MACOS
#import <AppKit/AppKit.h>
#endif

#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#endif

class ThemeProvider : public QObject
#ifdef Q_OS_WIN
    , public QAbstractNativeEventFilter
#endif
{
    Q_OBJECT
    Q_PROPERTY(bool isDark READ isDark NOTIFY themeChanged)

public:
    explicit ThemeProvider(QObject *parent = nullptr);
    ~ThemeProvider() override;

    bool isDark() const;

signals:
    void themeChanged();

private:
    void refresh();

#ifdef Q_OS_WIN
    bool nativeEventFilter(const QByteArray &eventType, void *message,
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                           qintptr *result) override;
#else
                           long *result) override;
#endif
#endif

#ifdef Q_OS_MACOS
    void *m_observer = nullptr;   // id — храним как void*, чтобы не тянуть objc в заголовок
#endif

    bool m_dark = false;
};