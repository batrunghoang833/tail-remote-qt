#pragma once

#include <QObject>
#include <QPointer>
#include <QWindow>
#include <cstdint>

#if defined(Q_OS_WIN)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

struct wl_display;
struct wl_registry;
struct wl_surface;
struct zwp_keyboard_shortcuts_inhibit_manager_v1;
struct zwp_keyboard_shortcuts_inhibitor_v1;
struct zwp_pointer_constraints_v1;
struct zwp_confined_pointer_v1;

class NativeInputGrabber : public QObject {
    Q_OBJECT

public:
    explicit NativeInputGrabber(QObject *parent = nullptr);
    ~NativeInputGrabber() override;

    bool setKeyboardGrab(QWindow *window, bool enabled);
    bool setCursorConfinement(QWindow *window, bool enabled);
    void releaseAll();

    bool isKeyboardGrabRequested() const { return m_keyboardGrabRequested; }
    bool isKeyboardGrabActive() const { return m_keyboardGrabActive; }
    bool isCursorConfined() const { return m_cursorConfined; }
    QString backendSummary() const;

    // Internal Wayland callbacks
    void handleRegistryGlobal(wl_registry *registry, uint32_t name, const char *interface, uint32_t version);
    void handleInhibitorActive(bool active);
    void handleConfinementActive(bool active);

signals:
    void grabStateChanged(bool keyboardActive, bool cursorConfined);
    void interceptedShellKey(quint32 scanCode, bool extended, quint32 vkCode, bool isPress);

private:
    void ensureWaylandGlobals();
    wl_surface *resolveWlSurface(QWindow *window) const;
    void destroyInhibitor();
    void destroyConfinement();

#if defined(Q_OS_WIN)
    static LRESULT CALLBACK lowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
    static NativeInputGrabber *s_winHookOwner;
    HHOOK m_winKeyboardHook = nullptr;
    HWND m_winTargetHwnd = nullptr;
#endif

    bool m_isWayland = false;
    bool m_isX11 = false;
    bool m_globalsInitialized = false;

    bool m_keyboardGrabRequested = false;
    bool m_keyboardGrabActive = false;
    bool m_cursorConfinementRequested = false;
    bool m_cursorConfined = false;

    QPointer<QWindow> m_targetWindow;

    wl_display *m_wlDisplay = nullptr;
    wl_registry *m_wlRegistry = nullptr;
    wl_surface *m_inhibitedSurface = nullptr;
    wl_surface *m_confinedSurface = nullptr;

    zwp_keyboard_shortcuts_inhibit_manager_v1 *m_inhibitManager = nullptr;
    zwp_keyboard_shortcuts_inhibitor_v1 *m_inhibitor = nullptr;
    zwp_pointer_constraints_v1 *m_pointerConstraints = nullptr;
    zwp_confined_pointer_v1 *m_confinedPointer = nullptr;
};
