#include "platform/NativeInputGrabber.h"
#include "diag/DiagnosticLogger.h"

#include <QGuiApplication>
#include <QMetaObject>
#include <cstring>

#if defined(Q_OS_LINUX) && defined(TAILREMOTE_HAVE_WAYLAND)
#  include <QtGui/qguiapplication_platform.h>
#  include <qpa/qplatformnativeinterface.h>
#  include <wayland-client.h>
extern "C" {
#  include "keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h"
#  include "pointer-constraints-unstable-v1-client-protocol.h"
}
#endif

#if defined(Q_OS_LINUX) && defined(TAILREMOTE_HAVE_WAYLAND)
namespace {

void registryGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
    static_cast<NativeInputGrabber *>(data)->handleRegistryGlobal(registry, name, interface, version);
}

void registryGlobalRemove(void *, wl_registry *, uint32_t) {}

const wl_registry_listener kRegistryListener = {
    registryGlobal,
    registryGlobalRemove,
};

void inhibitorActive(void *data, zwp_keyboard_shortcuts_inhibitor_v1 *) {
    static_cast<NativeInputGrabber *>(data)->handleInhibitorActive(true);
}

void inhibitorInactive(void *data, zwp_keyboard_shortcuts_inhibitor_v1 *) {
    static_cast<NativeInputGrabber *>(data)->handleInhibitorActive(false);
}

const zwp_keyboard_shortcuts_inhibitor_v1_listener kInhibitorListener = {
    inhibitorActive,
    inhibitorInactive,
};

void confinedCallback(void *data, zwp_confined_pointer_v1 *) {
    static_cast<NativeInputGrabber *>(data)->handleConfinementActive(true);
}

void unconfinedCallback(void *data, zwp_confined_pointer_v1 *) {
    static_cast<NativeInputGrabber *>(data)->handleConfinementActive(false);
}

const zwp_confined_pointer_v1_listener kConfinedListener = {
    confinedCallback,
    unconfinedCallback,
};

} // namespace
#endif

#if defined(Q_OS_WIN)
NativeInputGrabber *NativeInputGrabber::s_winHookOwner = nullptr;

LRESULT CALLBACK NativeInputGrabber::lowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && s_winHookOwner && s_winHookOwner->m_keyboardGrabActive && s_winHookOwner->m_winTargetHwnd) {
        const auto *kb = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lParam);
        if (kb && !(kb->flags & LLKHF_INJECTED)) {
            HWND fg = GetForegroundWindow();
            const HWND target = s_winHookOwner->m_winTargetHwnd;
            const bool isOurs = (fg != nullptr) && (fg == target || IsChild(target, fg));
            if (isOurs) {
                const bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
                const bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
                if (isDown || isUp) {
                    const bool altDown = ((kb->flags & LLKHF_ALTDOWN) != 0) || ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0);
                    const bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                    const bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

                    bool shellIntercepted = false;
                    if (kb->vkCode == VK_LWIN || kb->vkCode == VK_RWIN || kb->vkCode == VK_APPS) {
                        shellIntercepted = true;
                    } else if (kb->vkCode == VK_TAB && altDown) {
                        shellIntercepted = true;
                    } else if (kb->vkCode == VK_ESCAPE && (altDown || (ctrlDown && !shiftDown))) {
                        shellIntercepted = true;
                    } else if (kb->vkCode == VK_SPACE && altDown) {
                        shellIntercepted = true;
                    } else if (kb->vkCode == VK_F4 && altDown) {
                        shellIntercepted = true;
                    }

                    if (shellIntercepted) {
                        const quint32 sc = kb->scanCode;
                        const bool ext = (kb->flags & LLKHF_EXTENDED) != 0;
                        const quint32 vk = kb->vkCode;
                        QMetaObject::invokeMethod(
                            s_winHookOwner,
                            [owner = s_winHookOwner, sc, ext, vk, isDown]() {
                                emit owner->interceptedShellKey(sc, ext, vk, isDown);
                            },
                            Qt::QueuedConnection);
                        return 1; // Swallow from Windows Shell / Explorer
                    }
                }
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
#endif

NativeInputGrabber::NativeInputGrabber(QObject *parent)
    : QObject(parent) {
    const QString platform = QGuiApplication::platformName().toLower();
    m_isWayland = platform.startsWith(QLatin1String("wayland"));
    m_isX11 = (platform == QLatin1String("xcb"));
}

NativeInputGrabber::~NativeInputGrabber() {
    releaseAll();
#if defined(Q_OS_LINUX) && defined(TAILREMOTE_HAVE_WAYLAND)
    if (m_inhibitManager) {
        zwp_keyboard_shortcuts_inhibit_manager_v1_destroy(m_inhibitManager);
        m_inhibitManager = nullptr;
    }
    if (m_pointerConstraints) {
        zwp_pointer_constraints_v1_destroy(m_pointerConstraints);
        m_pointerConstraints = nullptr;
    }
    if (m_wlRegistry) {
        wl_registry_destroy(m_wlRegistry);
        m_wlRegistry = nullptr;
    }
    if (m_wlDisplay) {
        wl_display_flush(m_wlDisplay);
    }
#endif
}

void NativeInputGrabber::ensureWaylandGlobals() {
#if defined(Q_OS_LINUX) && defined(TAILREMOTE_HAVE_WAYLAND)
    if (!m_isWayland || m_globalsInitialized) {
        return;
    }
    m_globalsInitialized = true;

#  if QT_CONFIG(wayland)
    auto *waylandApp = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!waylandApp) {
        return;
    }
    m_wlDisplay = waylandApp->display();
    if (!m_wlDisplay) {
        return;
    }
    m_wlRegistry = wl_display_get_registry(m_wlDisplay);
    if (!m_wlRegistry) {
        return;
    }
    wl_registry_add_listener(m_wlRegistry, &kRegistryListener, this);
    wl_display_roundtrip(m_wlDisplay);
    TR_LOG_INFO(QStringLiteral("WAYLAND"),
                QStringLiteral("Wayland globals: shortcuts_inhibit=%1, pointer_constraints=%2")
                    .arg(m_inhibitManager ? QStringLiteral("supported") : QStringLiteral("MISSING"))
                    .arg(m_pointerConstraints ? QStringLiteral("supported") : QStringLiteral("MISSING")));
#  endif
#endif
}

void NativeInputGrabber::handleRegistryGlobal(wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
#if defined(Q_OS_LINUX) && defined(TAILREMOTE_HAVE_WAYLAND)
    Q_UNUSED(version);
    if (std::strcmp(interface, zwp_keyboard_shortcuts_inhibit_manager_v1_interface.name) == 0) {
        m_inhibitManager = static_cast<zwp_keyboard_shortcuts_inhibit_manager_v1 *>(
            wl_registry_bind(registry, name, &zwp_keyboard_shortcuts_inhibit_manager_v1_interface, 1));
    } else if (std::strcmp(interface, zwp_pointer_constraints_v1_interface.name) == 0) {
        m_pointerConstraints = static_cast<zwp_pointer_constraints_v1 *>(
            wl_registry_bind(registry, name, &zwp_pointer_constraints_v1_interface, 1));
    }
#else
    Q_UNUSED(registry);
    Q_UNUSED(name);
    Q_UNUSED(interface);
    Q_UNUSED(version);
#endif
}

wl_surface *NativeInputGrabber::resolveWlSurface(QWindow *window) const {
#if defined(Q_OS_LINUX) && defined(TAILREMOTE_HAVE_WAYLAND)
    if (!window || !m_isWayland) {
        return nullptr;
    }
    QPlatformNativeInterface *pni = QGuiApplication::platformNativeInterface();
    if (!pni) {
        return nullptr;
    }
    return static_cast<wl_surface *>(pni->nativeResourceForWindow(QByteArrayLiteral("surface"), window));
#else
    Q_UNUSED(window);
    return nullptr;
#endif
}

void NativeInputGrabber::destroyInhibitor() {
#if defined(Q_OS_WIN)
    if (m_winKeyboardHook) {
        UnhookWindowsHookEx(m_winKeyboardHook);
        m_winKeyboardHook = nullptr;
    }
    if (s_winHookOwner == this) {
        s_winHookOwner = nullptr;
    }
    m_winTargetHwnd = nullptr;
#elif defined(Q_OS_LINUX) && defined(TAILREMOTE_HAVE_WAYLAND)
    if (m_inhibitor) {
        zwp_keyboard_shortcuts_inhibitor_v1_destroy(m_inhibitor);
        m_inhibitor = nullptr;
        m_inhibitedSurface = nullptr;
        if (m_wlDisplay) {
            wl_display_flush(m_wlDisplay);
        }
    }
#endif
    if (m_isX11 && m_targetWindow) {
        m_targetWindow->setKeyboardGrabEnabled(false);
    }
    m_keyboardGrabActive = false;
}

void NativeInputGrabber::destroyConfinement() {
#if defined(Q_OS_WIN)
    ClipCursor(nullptr);
#elif defined(Q_OS_LINUX) && defined(TAILREMOTE_HAVE_WAYLAND)
    if (m_confinedPointer) {
        zwp_confined_pointer_v1_destroy(m_confinedPointer);
        m_confinedPointer = nullptr;
        m_confinedSurface = nullptr;
        if (m_wlDisplay) {
            wl_display_flush(m_wlDisplay);
        }
    }
#endif
    if (m_isX11 && m_targetWindow) {
        m_targetWindow->setMouseGrabEnabled(false);
    }
    m_cursorConfined = false;
}

bool NativeInputGrabber::setKeyboardGrab(QWindow *window, bool enabled) {
    m_targetWindow = window;
    m_keyboardGrabRequested = enabled;

    if (!enabled || !window) {
        const bool changed = m_keyboardGrabActive;
        destroyInhibitor();
        if (changed) {
            emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
        }
        return true;
    }

#if defined(Q_OS_WIN)
    m_winTargetHwnd = reinterpret_cast<HWND>(window->winId());
    if (!m_winKeyboardHook) {
        s_winHookOwner = this;
        m_winKeyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, &NativeInputGrabber::lowLevelKeyboardProc,
                                              GetModuleHandleW(nullptr), 0);
        if (!m_winKeyboardHook) {
            TR_LOG_ERROR(QStringLiteral("WIN32"),
                         QStringLiteral("SetWindowsHookExW(WH_KEYBOARD_LL) failed (GetLastError=%1)").arg(GetLastError()));
            s_winHookOwner = nullptr;
            m_keyboardGrabActive = false;
            emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
            return false;
        }
        TR_LOG_INFO(QStringLiteral("WIN32"), QStringLiteral("Installed WH_KEYBOARD_LL low-level shortcut grab hook"));
    }
    m_keyboardGrabActive = true;
    emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
    return true;
#elif defined(Q_OS_LINUX)
    if (m_isWayland) {
        ensureWaylandGlobals();
#  if defined(TAILREMOTE_HAVE_WAYLAND) && QT_CONFIG(wayland)
        auto *waylandApp = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        wl_surface *surface = resolveWlSurface(window);
        wl_seat *seat = waylandApp ? (waylandApp->lastInputSeat() ? waylandApp->lastInputSeat() : waylandApp->seat()) : nullptr;

        if (!m_inhibitManager || !surface || !seat) {
            TR_LOG_WARN(QStringLiteral("WAYLAND"),
                        QStringLiteral("Cannot inhibit shortcuts (manager=%1, surface=%2, seat=%3)")
                            .arg(m_inhibitManager != nullptr)
                            .arg(surface != nullptr)
                            .arg(seat != nullptr));
            destroyInhibitor();
            emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
            return false;
        }

        if (m_inhibitor && m_inhibitedSurface == surface) {
            return true;
        }

        destroyInhibitor();
        m_inhibitor = zwp_keyboard_shortcuts_inhibit_manager_v1_inhibit_shortcuts(m_inhibitManager, surface, seat);
        if (m_inhibitor) {
            m_inhibitedSurface = surface;
            zwp_keyboard_shortcuts_inhibitor_v1_add_listener(m_inhibitor, &kInhibitorListener, this);
            m_keyboardGrabActive = true;
            wl_display_flush(m_wlDisplay);
            TR_LOG_INFO(QStringLiteral("WAYLAND"), QStringLiteral("Requested zwp_keyboard_shortcuts_inhibitor_v1 on surface"));
            emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
            return true;
        }
#  endif
        return false;
    }

    if (m_isX11) {
        m_keyboardGrabActive = window->setKeyboardGrabEnabled(true);
        emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
        return m_keyboardGrabActive;
    }
#endif

    return false;
}

bool NativeInputGrabber::setCursorConfinement(QWindow *window, bool enabled) {
    m_targetWindow = window;
    m_cursorConfinementRequested = enabled;

    if (!enabled || !window) {
        const bool changed = m_cursorConfined;
        destroyConfinement();
        if (changed) {
            emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
        }
        return true;
    }

#if defined(Q_OS_WIN)
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    RECT rc{};
    if (hwnd && GetClientRect(hwnd, &rc)) {
        MapWindowPoints(hwnd, nullptr, reinterpret_cast<LPPOINT>(&rc), 2);
        m_cursorConfined = ClipCursor(&rc) != FALSE;
        emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
        return m_cursorConfined;
    }
    return false;
#elif defined(Q_OS_LINUX)
    if (m_isWayland) {
        ensureWaylandGlobals();
#  if defined(TAILREMOTE_HAVE_WAYLAND) && QT_CONFIG(wayland)
        auto *waylandApp = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        wl_surface *surface = resolveWlSurface(window);
        wl_pointer *pointer = waylandApp ? waylandApp->pointer() : nullptr;

        if (!m_pointerConstraints || !surface || !pointer) {
            destroyConfinement();
            emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
            return false;
        }

        if (m_confinedPointer && m_confinedSurface == surface) {
            return true;
        }

        destroyConfinement();
        m_confinedPointer = zwp_pointer_constraints_v1_confine_pointer(
            m_pointerConstraints,
            surface,
            pointer,
            nullptr,
            ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
        if (m_confinedPointer) {
            m_confinedSurface = surface;
            zwp_confined_pointer_v1_add_listener(m_confinedPointer, &kConfinedListener, this);
            m_cursorConfined = true;
            wl_display_flush(m_wlDisplay);
            emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
            return true;
        }
#  endif
        return false;
    }

    if (m_isX11) {
        m_cursorConfined = window->setMouseGrabEnabled(true);
        emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
        return m_cursorConfined;
    }
#endif

    return false;
}

void NativeInputGrabber::releaseAll() {
    m_keyboardGrabRequested = false;
    m_cursorConfinementRequested = false;
    const bool hadAny = m_keyboardGrabActive || m_cursorConfined;
    destroyInhibitor();
    destroyConfinement();
    if (hadAny) {
        emit grabStateChanged(false, false);
    }
}

void NativeInputGrabber::handleInhibitorActive(bool active) {
    if (m_keyboardGrabActive != active) {
        m_keyboardGrabActive = active;
        emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
    }
}

void NativeInputGrabber::handleConfinementActive(bool active) {
    if (m_cursorConfined != active) {
        m_cursorConfined = active;
        emit grabStateChanged(m_keyboardGrabActive, m_cursorConfined);
    }
}

QString NativeInputGrabber::backendSummary() const {
#if defined(Q_OS_WIN)
    return QStringLiteral("Windows (WH_KEYBOARD_LL + ClipCursor)");
#else
    if (m_isWayland) {
        return QStringLiteral("Wayland (keyboard-shortcuts-inhibit-v1)");
    }
    if (m_isX11) {
        return QStringLiteral("X11 (XGrabKeyboard)");
    }
    return QGuiApplication::platformName();
#endif
}
