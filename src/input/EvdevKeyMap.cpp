#include "input/EvdevKeyMap.h"
#include "input/TailRemoteProtocol.h"

#if defined(Q_OS_LINUX)
#  include <linux/input-event-codes.h>
#endif

#if defined(Q_OS_WIN)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace EvdevKeyMap {

QByteArray xkbScanCodeToDomCode(uint32_t xkbScanCode) {
#if defined(Q_OS_LINUX)
    if (xkbScanCode < 8) {
        return QByteArray();
    }
    const uint32_t evdev = xkbScanCode - 8;
    switch (evdev) {
        case KEY_ESC:        return QByteArrayLiteral("Escape");
        case KEY_1:          return QByteArrayLiteral("Digit1");
        case KEY_2:          return QByteArrayLiteral("Digit2");
        case KEY_3:          return QByteArrayLiteral("Digit3");
        case KEY_4:          return QByteArrayLiteral("Digit4");
        case KEY_5:          return QByteArrayLiteral("Digit5");
        case KEY_6:          return QByteArrayLiteral("Digit6");
        case KEY_7:          return QByteArrayLiteral("Digit7");
        case KEY_8:          return QByteArrayLiteral("Digit8");
        case KEY_9:          return QByteArrayLiteral("Digit9");
        case KEY_0:          return QByteArrayLiteral("Digit0");
        case KEY_MINUS:      return QByteArrayLiteral("Minus");
        case KEY_EQUAL:      return QByteArrayLiteral("Equal");
        case KEY_BACKSPACE:  return QByteArrayLiteral("Backspace");
        case KEY_TAB:        return QByteArrayLiteral("Tab");

        case KEY_Q:          return QByteArrayLiteral("KeyQ");
        case KEY_W:          return QByteArrayLiteral("KeyW");
        case KEY_E:          return QByteArrayLiteral("KeyE");
        case KEY_R:          return QByteArrayLiteral("KeyR");
        case KEY_T:          return QByteArrayLiteral("KeyT");
        case KEY_Y:          return QByteArrayLiteral("KeyY");
        case KEY_U:          return QByteArrayLiteral("KeyU");
        case KEY_I:          return QByteArrayLiteral("KeyI");
        case KEY_O:          return QByteArrayLiteral("KeyO");
        case KEY_P:          return QByteArrayLiteral("KeyP");
        case KEY_LEFTBRACE:  return QByteArrayLiteral("BracketLeft");
        case KEY_RIGHTBRACE: return QByteArrayLiteral("BracketRight");
        case KEY_ENTER:      return QByteArrayLiteral("Enter");
        case KEY_LEFTCTRL:   return QByteArrayLiteral("ControlLeft");

        case KEY_A:          return QByteArrayLiteral("KeyA");
        case KEY_S:          return QByteArrayLiteral("KeyS");
        case KEY_D:          return QByteArrayLiteral("KeyD");
        case KEY_F:          return QByteArrayLiteral("KeyF");
        case KEY_G:          return QByteArrayLiteral("KeyG");
        case KEY_H:          return QByteArrayLiteral("KeyH");
        case KEY_J:          return QByteArrayLiteral("KeyJ");
        case KEY_K:          return QByteArrayLiteral("KeyK");
        case KEY_L:          return QByteArrayLiteral("KeyL");
        case KEY_SEMICOLON:  return QByteArrayLiteral("Semicolon");
        case KEY_APOSTROPHE: return QByteArrayLiteral("Quote");
        case KEY_GRAVE:      return QByteArrayLiteral("Backquote");
        case KEY_LEFTSHIFT:  return QByteArrayLiteral("ShiftLeft");
        case KEY_BACKSLASH:  return QByteArrayLiteral("Backslash");

        case KEY_Z:          return QByteArrayLiteral("KeyZ");
        case KEY_X:          return QByteArrayLiteral("KeyX");
        case KEY_C:          return QByteArrayLiteral("KeyC");
        case KEY_V:          return QByteArrayLiteral("KeyV");
        case KEY_B:          return QByteArrayLiteral("KeyB");
        case KEY_N:          return QByteArrayLiteral("KeyN");
        case KEY_M:          return QByteArrayLiteral("KeyM");
        case KEY_COMMA:      return QByteArrayLiteral("Comma");
        case KEY_DOT:        return QByteArrayLiteral("Period");
        case KEY_SLASH:      return QByteArrayLiteral("Slash");
        case KEY_RIGHTSHIFT: return QByteArrayLiteral("ShiftRight");
        case KEY_KPASTERISK: return QByteArrayLiteral("NumpadMultiply");
        case KEY_LEFTALT:    return QByteArrayLiteral("AltLeft");
        case KEY_SPACE:      return QByteArrayLiteral("Space");
        case KEY_CAPSLOCK:   return QByteArrayLiteral("CapsLock");

        case KEY_F1:         return QByteArrayLiteral("F1");
        case KEY_F2:         return QByteArrayLiteral("F2");
        case KEY_F3:         return QByteArrayLiteral("F3");
        case KEY_F4:         return QByteArrayLiteral("F4");
        case KEY_F5:         return QByteArrayLiteral("F5");
        case KEY_F6:         return QByteArrayLiteral("F6");
        case KEY_F7:         return QByteArrayLiteral("F7");
        case KEY_F8:         return QByteArrayLiteral("F8");
        case KEY_F9:         return QByteArrayLiteral("F9");
        case KEY_F10:        return QByteArrayLiteral("F10");
        case KEY_F11:        return QByteArrayLiteral("F11");
        case KEY_F12:        return QByteArrayLiteral("F12");
        case KEY_F13:        return QByteArrayLiteral("F13");
        case KEY_F14:        return QByteArrayLiteral("F14");
        case KEY_F15:        return QByteArrayLiteral("F15");
        case KEY_F16:        return QByteArrayLiteral("F16");
        case KEY_F17:        return QByteArrayLiteral("F17");
        case KEY_F18:        return QByteArrayLiteral("F18");
        case KEY_F19:        return QByteArrayLiteral("F19");
        case KEY_F20:        return QByteArrayLiteral("F20");
        case KEY_F21:        return QByteArrayLiteral("F21");
        case KEY_F22:        return QByteArrayLiteral("F22");
        case KEY_F23:        return QByteArrayLiteral("F23");
        case KEY_F24:        return QByteArrayLiteral("F24");

        case KEY_NUMLOCK:    return QByteArrayLiteral("NumLock");
        case KEY_SCROLLLOCK: return QByteArrayLiteral("ScrollLock");
        case KEY_KP7:        return QByteArrayLiteral("Numpad7");
        case KEY_KP8:        return QByteArrayLiteral("Numpad8");
        case KEY_KP9:        return QByteArrayLiteral("Numpad9");
        case KEY_KPMINUS:    return QByteArrayLiteral("NumpadSubtract");
        case KEY_KP4:        return QByteArrayLiteral("Numpad4");
        case KEY_KP5:        return QByteArrayLiteral("Numpad5");
        case KEY_KP6:        return QByteArrayLiteral("Numpad6");
        case KEY_KPPLUS:     return QByteArrayLiteral("NumpadAdd");
        case KEY_KP1:        return QByteArrayLiteral("Numpad1");
        case KEY_KP2:        return QByteArrayLiteral("Numpad2");
        case KEY_KP3:        return QByteArrayLiteral("Numpad3");
        case KEY_KP0:        return QByteArrayLiteral("Numpad0");
        case KEY_KPDOT:      return QByteArrayLiteral("NumpadDecimal");
        case KEY_KPENTER:    return QByteArrayLiteral("NumpadEnter");
        case KEY_KPSLASH:    return QByteArrayLiteral("NumpadDivide");
        case KEY_KPEQUAL:    return QByteArrayLiteral("NumpadEqual");
        case KEY_KPCOMMA:    return QByteArrayLiteral("NumpadComma");

        case KEY_102ND:      return QByteArrayLiteral("IntlBackslash");
        case KEY_RO:         return QByteArrayLiteral("IntlRo");
        case KEY_YEN:        return QByteArrayLiteral("IntlYen");
        case KEY_RIGHTCTRL:  return QByteArrayLiteral("ControlRight");
        case KEY_SYSRQ:      return QByteArrayLiteral("PrintScreen");
        case KEY_RIGHTALT:   return QByteArrayLiteral("AltRight");
        case KEY_HOME:       return QByteArrayLiteral("Home");
        case KEY_UP:         return QByteArrayLiteral("ArrowUp");
        case KEY_PAGEUP:     return QByteArrayLiteral("PageUp");
        case KEY_LEFT:       return QByteArrayLiteral("ArrowLeft");
        case KEY_RIGHT:      return QByteArrayLiteral("ArrowRight");
        case KEY_END:        return QByteArrayLiteral("End");
        case KEY_DOWN:       return QByteArrayLiteral("ArrowDown");
        case KEY_PAGEDOWN:   return QByteArrayLiteral("PageDown");
        case KEY_INSERT:     return QByteArrayLiteral("Insert");
        case KEY_DELETE:     return QByteArrayLiteral("Delete");
        case KEY_PAUSE:      return QByteArrayLiteral("Pause");

        case KEY_LEFTMETA:   return QByteArrayLiteral("MetaLeft");
        case KEY_RIGHTMETA:  return QByteArrayLiteral("MetaRight");
        case KEY_COMPOSE:    return QByteArrayLiteral("ContextMenu");

        case KEY_KATAKANAHIRAGANA: return QByteArrayLiteral("KanaMode");
        case KEY_HENKAN:     return QByteArrayLiteral("Convert");
        case KEY_MUHENKAN:   return QByteArrayLiteral("NonConvert");
        case KEY_HANGEUL:    return QByteArrayLiteral("Lang1");
        case KEY_HANJA:      return QByteArrayLiteral("Lang2");

        case KEY_MUTE:       return QByteArrayLiteral("AudioVolumeMute");
        case KEY_VOLUMEDOWN: return QByteArrayLiteral("AudioVolumeDown");
        case KEY_VOLUMEUP:   return QByteArrayLiteral("AudioVolumeUp");
        default:             return QByteArray();
    }
#else
    Q_UNUSED(xkbScanCode);
    return QByteArray();
#endif
}

QByteArray winScanCodeToDomCode(uint32_t scanCode, bool extended, uint32_t vkCode) {
    // Disambiguate Windows VK_* when PS/2 Set 1 scan codes overlap or lack E0 in some driver stacks
    switch (vkCode) {
        case 0x5B /* VK_LWIN */:     return QByteArrayLiteral("MetaLeft");
        case 0x5C /* VK_RWIN */:     return QByteArrayLiteral("MetaRight");
        case 0x5D /* VK_APPS */:     return QByteArrayLiteral("ContextMenu");
        case 0xA0 /* VK_LSHIFT */:   return QByteArrayLiteral("ShiftLeft");
        case 0xA1 /* VK_RSHIFT */:   return QByteArrayLiteral("ShiftRight");
        case 0xA2 /* VK_LCONTROL */: return QByteArrayLiteral("ControlLeft");
        case 0xA3 /* VK_RCONTROL */: return QByteArrayLiteral("ControlRight");
        case 0xA4 /* VK_LMENU */:    return QByteArrayLiteral("AltLeft");
        case 0xA5 /* VK_RMENU */:    return QByteArrayLiteral("AltRight");
        default: break;
    }

    const uint32_t sc = scanCode & 0xFFu;
    if (extended) {
        switch (sc) {
            case 0x1C: return QByteArrayLiteral("NumpadEnter");
            case 0x1D: return QByteArrayLiteral("ControlRight");
            case 0x35: return QByteArrayLiteral("NumpadDivide");
            case 0x37: return QByteArrayLiteral("PrintScreen");
            case 0x38: return QByteArrayLiteral("AltRight");
            case 0x45: return QByteArrayLiteral("NumLock");
            case 0x46: return QByteArrayLiteral("Pause");
            case 0x47: return QByteArrayLiteral("Home");
            case 0x48: return QByteArrayLiteral("ArrowUp");
            case 0x49: return QByteArrayLiteral("PageUp");
            case 0x4B: return QByteArrayLiteral("ArrowLeft");
            case 0x4D: return QByteArrayLiteral("ArrowRight");
            case 0x4F: return QByteArrayLiteral("End");
            case 0x50: return QByteArrayLiteral("ArrowDown");
            case 0x51: return QByteArrayLiteral("PageDown");
            case 0x52: return QByteArrayLiteral("Insert");
            case 0x53: return QByteArrayLiteral("Delete");
            case 0x5B: return QByteArrayLiteral("MetaLeft");
            case 0x5C: return QByteArrayLiteral("MetaRight");
            case 0x5D: return QByteArrayLiteral("ContextMenu");
            default:   break;
        }
    }

    switch (sc) {
        case 0x01: return QByteArrayLiteral("Escape");
        case 0x02: return QByteArrayLiteral("Digit1");
        case 0x03: return QByteArrayLiteral("Digit2");
        case 0x04: return QByteArrayLiteral("Digit3");
        case 0x05: return QByteArrayLiteral("Digit4");
        case 0x06: return QByteArrayLiteral("Digit5");
        case 0x07: return QByteArrayLiteral("Digit6");
        case 0x08: return QByteArrayLiteral("Digit7");
        case 0x09: return QByteArrayLiteral("Digit8");
        case 0x0A: return QByteArrayLiteral("Digit9");
        case 0x0B: return QByteArrayLiteral("Digit0");
        case 0x0C: return QByteArrayLiteral("Minus");
        case 0x0D: return QByteArrayLiteral("Equal");
        case 0x0E: return QByteArrayLiteral("Backspace");
        case 0x0F: return QByteArrayLiteral("Tab");

        case 0x10: return QByteArrayLiteral("KeyQ");
        case 0x11: return QByteArrayLiteral("KeyW");
        case 0x12: return QByteArrayLiteral("KeyE");
        case 0x13: return QByteArrayLiteral("KeyR");
        case 0x14: return QByteArrayLiteral("KeyT");
        case 0x15: return QByteArrayLiteral("KeyY");
        case 0x16: return QByteArrayLiteral("KeyU");
        case 0x17: return QByteArrayLiteral("KeyI");
        case 0x18: return QByteArrayLiteral("KeyO");
        case 0x19: return QByteArrayLiteral("KeyP");
        case 0x1A: return QByteArrayLiteral("BracketLeft");
        case 0x1B: return QByteArrayLiteral("BracketRight");
        case 0x1C: return QByteArrayLiteral("Enter");
        case 0x1D: return QByteArrayLiteral("ControlLeft");

        case 0x1E: return QByteArrayLiteral("KeyA");
        case 0x1F: return QByteArrayLiteral("KeyS");
        case 0x20: return QByteArrayLiteral("KeyD");
        case 0x21: return QByteArrayLiteral("KeyF");
        case 0x22: return QByteArrayLiteral("KeyG");
        case 0x23: return QByteArrayLiteral("KeyH");
        case 0x24: return QByteArrayLiteral("KeyJ");
        case 0x25: return QByteArrayLiteral("KeyK");
        case 0x26: return QByteArrayLiteral("KeyL");
        case 0x27: return QByteArrayLiteral("Semicolon");
        case 0x28: return QByteArrayLiteral("Quote");
        case 0x29: return QByteArrayLiteral("Backquote");
        case 0x2A: return QByteArrayLiteral("ShiftLeft");
        case 0x2B: return QByteArrayLiteral("Backslash");

        case 0x2C: return QByteArrayLiteral("KeyZ");
        case 0x2D: return QByteArrayLiteral("KeyX");
        case 0x2E: return QByteArrayLiteral("KeyC");
        case 0x2F: return QByteArrayLiteral("KeyV");
        case 0x30: return QByteArrayLiteral("KeyB");
        case 0x31: return QByteArrayLiteral("KeyN");
        case 0x32: return QByteArrayLiteral("KeyM");
        case 0x33: return QByteArrayLiteral("Comma");
        case 0x34: return QByteArrayLiteral("Period");
        case 0x35: return QByteArrayLiteral("Slash");
        case 0x36: return QByteArrayLiteral("ShiftRight");
        case 0x37: return QByteArrayLiteral("NumpadMultiply");
        case 0x38: return QByteArrayLiteral("AltLeft");
        case 0x39: return QByteArrayLiteral("Space");
        case 0x3A: return QByteArrayLiteral("CapsLock");

        case 0x3B: return QByteArrayLiteral("F1");
        case 0x3C: return QByteArrayLiteral("F2");
        case 0x3D: return QByteArrayLiteral("F3");
        case 0x3E: return QByteArrayLiteral("F4");
        case 0x3F: return QByteArrayLiteral("F5");
        case 0x40: return QByteArrayLiteral("F6");
        case 0x41: return QByteArrayLiteral("F7");
        case 0x42: return QByteArrayLiteral("F8");
        case 0x43: return QByteArrayLiteral("F9");
        case 0x44: return QByteArrayLiteral("F10");
        case 0x45: return QByteArrayLiteral("Pause");
        case 0x46: return QByteArrayLiteral("ScrollLock");

        case 0x47: return QByteArrayLiteral("Numpad7");
        case 0x48: return QByteArrayLiteral("Numpad8");
        case 0x49: return QByteArrayLiteral("Numpad9");
        case 0x4A: return QByteArrayLiteral("NumpadSubtract");
        case 0x4B: return QByteArrayLiteral("Numpad4");
        case 0x4C: return QByteArrayLiteral("Numpad5");
        case 0x4D: return QByteArrayLiteral("Numpad6");
        case 0x4E: return QByteArrayLiteral("NumpadAdd");
        case 0x4F: return QByteArrayLiteral("Numpad1");
        case 0x50: return QByteArrayLiteral("Numpad2");
        case 0x51: return QByteArrayLiteral("Numpad3");
        case 0x52: return QByteArrayLiteral("Numpad0");
        case 0x53: return QByteArrayLiteral("NumpadDecimal");
        case 0x56: return QByteArrayLiteral("IntlBackslash");
        case 0x57: return QByteArrayLiteral("F11");
        case 0x58: return QByteArrayLiteral("F12");

        case 0x64: return QByteArrayLiteral("F13");
        case 0x65: return QByteArrayLiteral("F14");
        case 0x66: return QByteArrayLiteral("F15");
        case 0x67: return QByteArrayLiteral("F16");
        case 0x68: return QByteArrayLiteral("F17");
        case 0x69: return QByteArrayLiteral("F18");
        case 0x6A: return QByteArrayLiteral("F19");
        case 0x6B: return QByteArrayLiteral("F20");
        case 0x6C: return QByteArrayLiteral("F21");
        case 0x6D: return QByteArrayLiteral("F22");
        case 0x6E: return QByteArrayLiteral("F23");
        case 0x76: return QByteArrayLiteral("F24");
        default:   return QByteArray();
    }
}

QByteArray qtKeyToDomCode(int qtKey, Qt::KeyboardModifiers mods) {
    const bool numpad = mods.testFlag(Qt::KeypadModifier);
    if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z) {
        return QByteArrayLiteral("Key") + QByteArray(1, static_cast<char>('A' + (qtKey - Qt::Key_A)));
    }
    if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9) {
        return (numpad ? QByteArrayLiteral("Numpad") : QByteArrayLiteral("Digit")) +
               QByteArray(1, static_cast<char>('0' + (qtKey - Qt::Key_0)));
    }
    if (qtKey >= Qt::Key_F1 && qtKey <= Qt::Key_F24) {
        return QByteArrayLiteral("F") + QByteArray::number(1 + (qtKey - Qt::Key_F1));
    }
    switch (qtKey) {
        case Qt::Key_Escape:    return QByteArrayLiteral("Escape");
        case Qt::Key_Tab:
        case Qt::Key_Backtab:   return QByteArrayLiteral("Tab");
        case Qt::Key_Backspace: return QByteArrayLiteral("Backspace");
        case Qt::Key_Return:    return QByteArrayLiteral("Enter");
        case Qt::Key_Enter:     return numpad ? QByteArrayLiteral("NumpadEnter") : QByteArrayLiteral("Enter");
        case Qt::Key_Insert:    return QByteArrayLiteral("Insert");
        case Qt::Key_Delete:    return QByteArrayLiteral("Delete");
        case Qt::Key_Pause:     return QByteArrayLiteral("Pause");
        case Qt::Key_Print:     return QByteArrayLiteral("PrintScreen");
        case Qt::Key_Home:      return QByteArrayLiteral("Home");
        case Qt::Key_End:       return QByteArrayLiteral("End");
        case Qt::Key_Left:      return QByteArrayLiteral("ArrowLeft");
        case Qt::Key_Up:        return QByteArrayLiteral("ArrowUp");
        case Qt::Key_Right:     return QByteArrayLiteral("ArrowRight");
        case Qt::Key_Down:      return QByteArrayLiteral("ArrowDown");
        case Qt::Key_PageUp:    return QByteArrayLiteral("PageUp");
        case Qt::Key_PageDown:  return QByteArrayLiteral("PageDown");
        case Qt::Key_Shift:     return QByteArrayLiteral("ShiftLeft");
        case Qt::Key_Control:   return QByteArrayLiteral("ControlLeft");
        case Qt::Key_Meta:
        case Qt::Key_Super_L:   return QByteArrayLiteral("MetaLeft");
        case Qt::Key_Super_R:   return QByteArrayLiteral("MetaRight");
        case Qt::Key_Alt:       return QByteArrayLiteral("AltLeft");
        case Qt::Key_AltGr:     return QByteArrayLiteral("AltRight");
        case Qt::Key_CapsLock:  return QByteArrayLiteral("CapsLock");
        case Qt::Key_NumLock:   return QByteArrayLiteral("NumLock");
        case Qt::Key_ScrollLock:return QByteArrayLiteral("ScrollLock");
        case Qt::Key_Space:     return QByteArrayLiteral("Space");
        case Qt::Key_Minus:     return numpad ? QByteArrayLiteral("NumpadSubtract") : QByteArrayLiteral("Minus");
        case Qt::Key_Equal:     return QByteArrayLiteral("Equal");
        case Qt::Key_Plus:      return numpad ? QByteArrayLiteral("NumpadAdd") : QByteArrayLiteral("Equal");
        case Qt::Key_Asterisk:  return numpad ? QByteArrayLiteral("NumpadMultiply") : QByteArrayLiteral("Digit8");
        case Qt::Key_BracketLeft:  return QByteArrayLiteral("BracketLeft");
        case Qt::Key_BracketRight: return QByteArrayLiteral("BracketRight");
        case Qt::Key_Backslash: return QByteArrayLiteral("Backslash");
        case Qt::Key_Semicolon: return QByteArrayLiteral("Semicolon");
        case Qt::Key_Apostrophe:return QByteArrayLiteral("Quote");
        case Qt::Key_QuoteLeft: return QByteArrayLiteral("Backquote");
        case Qt::Key_Comma:     return QByteArrayLiteral("Comma");
        case Qt::Key_Period:    return numpad ? QByteArrayLiteral("NumpadDecimal") : QByteArrayLiteral("Period");
        case Qt::Key_Slash:     return numpad ? QByteArrayLiteral("NumpadDivide") : QByteArrayLiteral("Slash");
        case Qt::Key_Menu:      return QByteArrayLiteral("ContextMenu");
        default:                return QByteArray();
    }
}

QByteArray mapKeyEventToDomCode(const QKeyEvent *event) {
    if (!event) {
        return QByteArray();
    }
#if defined(Q_OS_WIN)
    const bool extended = (event->nativeModifiers() & 0x100u) != 0 ||
                          event->modifiers().testFlag(Qt::KeypadModifier);
    const QByteArray fromWin = winScanCodeToDomCode(event->nativeScanCode(), extended, event->nativeVirtualKey());
    if (!fromWin.isEmpty()) {
        return fromWin;
    }
#elif defined(Q_OS_LINUX)
    const QByteArray fromScan = xkbScanCodeToDomCode(event->nativeScanCode());
    if (!fromScan.isEmpty()) {
        return fromScan;
    }
#endif
    return qtKeyToDomCode(event->key(), event->modifiers());
}

QByteArray applyCtrlSuperSwap(const QByteArray &domCode, bool swapEnabled) {
    if (!swapEnabled) {
        return domCode;
    }
    if (domCode == QByteArrayLiteral("ControlLeft"))  return QByteArrayLiteral("MetaLeft");
    if (domCode == QByteArrayLiteral("ControlRight")) return QByteArrayLiteral("MetaRight");
    if (domCode == QByteArrayLiteral("MetaLeft"))     return QByteArrayLiteral("ControlLeft");
    if (domCode == QByteArrayLiteral("MetaRight"))    return QByteArrayLiteral("ControlRight");
    return domCode;
}

uint8_t modifierBitForDomCode(const QByteArray &domCode) {
    if (domCode == QByteArrayLiteral("ShiftLeft") || domCode == QByteArrayLiteral("ShiftRight")) {
        return TailRemoteProtocol::ModShift;
    }
    if (domCode == QByteArrayLiteral("ControlLeft") || domCode == QByteArrayLiteral("ControlRight")) {
        return TailRemoteProtocol::ModCtrl;
    }
    if (domCode == QByteArrayLiteral("AltLeft") || domCode == QByteArrayLiteral("AltRight")) {
        return TailRemoteProtocol::ModAlt;
    }
    if (domCode == QByteArrayLiteral("MetaLeft") || domCode == QByteArrayLiteral("MetaRight")) {
        return TailRemoteProtocol::ModMeta;
    }
    return TailRemoteProtocol::ModNone;
}

} // namespace EvdevKeyMap
