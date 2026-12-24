#pragma once
#include <QObject>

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
#ifdef Q_OS_MACOS
    void *m_observer = nullptr;
#endif

signals:
    void themeChanged();

private slots:
    void refresh();

private:
#ifdef Q_OS_WIN
    bool nativeEventFilter(const QByteArray &eventType, void *message,
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                           qintptr *result) override;
#else
                           long *result) override;
#endif
#endif

#ifdef Q_OS_MACOS

    friend void macosInstallObserver(ThemeProvider *owner);
#endif

    bool m_dark = false;
};

#ifdef Q_OS_MACOS
// реализованы в ThemeProvider_mac.mm
bool macosReadDarkMode();
void macosInstallObserver(ThemeProvider *owner);
void macosRemoveObserver(ThemeProvider *owner);
#endif
