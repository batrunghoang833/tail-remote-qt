#pragma once

#include <QByteArray>
#include <QKeyEvent>
#include <cstdint>

namespace EvdevKeyMap {

// Maps a platform native QKeyEvent (Linux XKB evdev+8 or Windows PS/2 Set 1 scancode + VK)
// to a W3C DOM KeyboardEvent.code string, falling back to Qt::Key if unavailable.
QByteArray mapKeyEventToDomCode(const QKeyEvent *event);
QByteArray xkbScanCodeToDomCode(uint32_t xkbScanCode);
QByteArray winScanCodeToDomCode(uint32_t scanCode, bool extended, uint32_t vkCode = 0);
QByteArray qtKeyToDomCode(int qtKey, Qt::KeyboardModifiers mods);

// Swaps ControlLeft<->MetaLeft and ControlRight<->MetaRight when Swap Ctrl/Super is active.
QByteArray applyCtrlSuperSwap(const QByteArray &domCode, bool swapEnabled);

// Returns modifier bit for a modifier DOM code (Shift=1, Ctrl=2, Alt=4, Meta=8, else 0)
uint8_t modifierBitForDomCode(const QByteArray &domCode);

} // namespace EvdevKeyMap
