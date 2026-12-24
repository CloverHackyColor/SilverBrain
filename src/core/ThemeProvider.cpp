#include "ThemeProvider.h"
#include <QGuiApplication>
#include <QSettings>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#ifdef Q_OS_WIN
static bool readWindowsDarkMode()
{
    QSettings s(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)",
                QSettings::NativeFormat);
    return s.value("AppsUseLightTheme", 1).toInt() == 0;
}
#endif

ThemeProvider::ThemeProvider(QObject *parent)
    : QObject(parent)
{
#ifdef Q_OS_WIN
    m_dark = readWindowsDarkMode();
    QCoreApplication::instance()->installNativeEventFilter(this);
#elif defined(Q_OS_MACOS)
    m_dark = macosReadDarkMode();
    macosInstallObserver(this);
#else
    m_dark = false;
#endif
}

ThemeProvider::~ThemeProvider()
{
#ifdef Q_OS_MACOS
    macosRemoveObserver(this);
#endif
}

bool ThemeProvider::isDark() const { return m_dark; }

void ThemeProvider::refresh()
{
#ifdef Q_OS_WIN
    bool dark = readWindowsDarkMode();
#elif defined(Q_OS_MACOS)
    bool dark = macosReadDarkMode();
#else
    bool dark = false;
#endif
    if (dark != m_dark) {
        m_dark = dark;
        emit themeChanged();
    }
}

#ifdef Q_OS_WIN
bool ThemeProvider::nativeEventFilter(const QByteArray &eventType, void *message,
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                                      qintptr *)
#else
                                      long *)
#endif
{
    if (eventType == "windows_generic_MSG") {
        MSG *msg = static_cast<MSG *>(message);
        if (msg->message == WM_SETTINGCHANGE && msg->lParam) {
            const QString param =
                QString::fromWCharArray(reinterpret_cast<const wchar_t *>(msg->lParam));
            if (param == QLatin1String("ImmersiveColorSet"))
                refresh();
        }
    }
    return false;
}
#endif
