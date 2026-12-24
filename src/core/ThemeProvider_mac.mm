#include "ThemeProvider.h"
#import <AppKit/AppKit.h>

bool macosReadDarkMode()
{
    NSAppearance *appearance = nil;
    if (NSApp) {
        appearance = [NSApp effectiveAppearance];
    }

    if (appearance) {
        NSAppearanceName match = [appearance bestMatchFromAppearancesWithNames:
            @[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
        return [match isEqualToString:NSAppearanceNameDarkAqua];
    }

    // Запасной вариант для раннего запуска (когда NSApp ещё nil):
    // читаем системную настройку напрямую
    NSString *style = [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleInterfaceStyle"];
    return [style isEqualToString:@"Dark"];
}

void macosInstallObserver(ThemeProvider *owner)
{
    id observer = [[NSDistributedNotificationCenter defaultCenter]
        addObserverForName:@"AppleInterfaceThemeChangedNotification"
                    object:nil
                     queue:nil
                usingBlock:^(NSNotification * _Nonnull) {
            QMetaObject::invokeMethod(owner, "refresh", Qt::QueuedConnection);
        }];

#if __has_feature(objc_arc)
    owner->m_observer = (__bridge_retained void *)observer;
#else
    owner->m_observer = (void *)[observer retain];
#endif
}

void macosRemoveObserver(ThemeProvider *owner)
{
    if (!owner->m_observer)
        return;

#if __has_feature(objc_arc)
    id observer = (__bridge_transfer id)owner->m_observer;
    [[NSDistributedNotificationCenter defaultCenter] removeObserver:observer];
    // Под ARC объект освободится автоматически при выходе из области видимости
#else
    id observer = (id)owner->m_observer;
    [[NSDistributedNotificationCenter defaultCenter] removeObserver:observer];
    [observer release];
#endif

    owner->m_observer = nullptr;
}
