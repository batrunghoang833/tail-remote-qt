#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <Qt>
#include <cstdint>

namespace TailRemoteProtocol {

enum ModifierBits : uint8_t {
    ModNone     = 0x00,
    ModShift    = 0x01,
    ModCtrl     = 0x02,
    ModAlt      = 0x04,
    ModMeta     = 0x08,
    ModCapsLock = 0x10,
};

struct ClipboardFileItem {
    uint64_t size = 0;
    QString token;
    QString name;
};

struct HostMessage {
    enum class Type {
        Invalid,
        CursorEmbedded,
        CursorShape,
        ClipboardText,
        ClipboardFiles,
        SasResult,
        ClipboardRich,
        HostUpdateState,
    };

    Type type = Type::Invalid;
    bool flag = false;
    QString text;
    QList<ClipboardFileItem> files;
};

uint16_t normalizeCoord(double norm);

// Client -> Host binary encoders (exact byte layout matching TailRemote v2.5.0)
QByteArray encodeMouseMove(double normX, double normY, uint8_t modifiers, uint32_t seq);
QByteArray encodeMouseButton(bool down, uint8_t domButton, double normX, double normY, uint8_t modifiers, uint32_t seq);
QByteArray encodeWheel(double normX, double normY, float dx, float dy, uint8_t modifiers, bool pixelUnits = true);
QByteArray encodeKey(bool down, const QByteArray &domCode, uint8_t modifiers, bool repeat);
QByteArray encodeText(const QString &text);

// Host -> Client binary decoder
HostMessage decodeHostBinaryMessage(const QByteArray &data);

// Convert CSS cursor name from opcode 17 to native Qt::CursorShape
Qt::CursorShape cursorNameToQtShape(const QString &cursorName, bool *hideCursor = nullptr);

// Convert Qt::MouseButton to DOM MouseEvent.button (0..4)
int qtMouseButtonToDom(Qt::MouseButton button);

} // namespace TailRemoteProtocol
