#include "input/TailRemoteProtocol.h"

#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace TailRemoteProtocol {

uint16_t normalizeCoord(double norm) {
    const double clamped = std::clamp(norm, 0.0, 1.0);
    return static_cast<uint16_t>(std::lround(65535.0 * clamped));
}

QByteArray encodeMouseMove(double normX, double normY, uint8_t modifiers, uint32_t seq) {
    QByteArray pkt(10, Qt::Uninitialized);
    auto *p = reinterpret_cast<uint8_t *>(pkt.data());
    p[0] = 1;
    p[1] = modifiers;
    qToLittleEndian<uint16_t>(normalizeCoord(normX), p + 2);
    qToLittleEndian<uint16_t>(normalizeCoord(normY), p + 4);
    qToLittleEndian<uint32_t>(seq == 0 ? 1u : seq, p + 6);
    return pkt;
}

QByteArray encodeMouseButton(bool down, uint8_t domButton, double normX, double normY, uint8_t modifiers, uint32_t seq) {
    QByteArray pkt(11, Qt::Uninitialized);
    auto *p = reinterpret_cast<uint8_t *>(pkt.data());
    p[0] = down ? 2 : 3;
    p[1] = modifiers;
    p[2] = domButton;
    qToLittleEndian<uint16_t>(normalizeCoord(normX), p + 3);
    qToLittleEndian<uint16_t>(normalizeCoord(normY), p + 5);
    qToLittleEndian<uint32_t>(seq == 0 ? 1u : seq, p + 7);
    return pkt;
}

QByteArray encodeWheel(double normX, double normY, float dx, float dy, uint8_t modifiers, bool pixelUnits) {
    QByteArray pkt(15, Qt::Uninitialized);
    auto *p = reinterpret_cast<uint8_t *>(pkt.data());
    p[0] = 4;
    p[1] = modifiers;
    p[2] = static_cast<uint8_t>((pixelUnits ? 1 : 0) | 2);
    qToLittleEndian<uint16_t>(normalizeCoord(normX), p + 3);
    qToLittleEndian<uint16_t>(normalizeCoord(normY), p + 5);

    uint32_t dxBits = 0;
    uint32_t dyBits = 0;
    static_assert(sizeof(float) == sizeof(uint32_t));
    std::memcpy(&dxBits, &dx, sizeof(float));
    std::memcpy(&dyBits, &dy, sizeof(float));
    qToLittleEndian<uint32_t>(dxBits, p + 7);
    qToLittleEndian<uint32_t>(dyBits, p + 11);
    return pkt;
}

QByteArray encodeKey(bool down, const QByteArray &domCode, uint8_t modifiers, bool repeat) {
    if (domCode.isEmpty() || domCode.size() > 255) {
        return QByteArray();
    }
    QByteArray pkt(4 + domCode.size(), Qt::Uninitialized);
    auto *p = reinterpret_cast<uint8_t *>(pkt.data());
    p[0] = down ? 5 : 6;
    p[1] = modifiers;
    p[2] = repeat ? 1 : 0;
    p[3] = static_cast<uint8_t>(domCode.size());
    std::memcpy(p + 4, domCode.constData(), static_cast<size_t>(domCode.size()));
    return pkt;
}

QByteArray encodeText(const QString &text) {
    const QByteArray utf8 = text.toUtf8();
    if (utf8.isEmpty() || utf8.size() > 65535) {
        return QByteArray();
    }
    QByteArray pkt(3 + utf8.size(), Qt::Uninitialized);
    auto *p = reinterpret_cast<uint8_t *>(pkt.data());
    p[0] = 7;
    qToLittleEndian<uint16_t>(static_cast<uint16_t>(utf8.size()), p + 1);
    std::memcpy(p + 3, utf8.constData(), static_cast<size_t>(utf8.size()));
    return pkt;
}

HostMessage decodeHostBinaryMessage(const QByteArray &data) {
    HostMessage msg;
    const int n = data.size();
    if (n < 1) {
        return msg;
    }
    const auto *p = reinterpret_cast<const uint8_t *>(data.constData());
    const uint8_t op = p[0];

    if (op == 16) {
        if (n < 2) return msg;
        msg.type = HostMessage::Type::CursorEmbedded;
        msg.flag = (p[1] != 0);
        return msg;
    }

    if (op == 17) {
        if (n < 2) return msg;
        const int len = p[1];
        if (n < 2 + len) return msg;
        msg.type = HostMessage::Type::CursorShape;
        msg.text = QString::fromUtf8(reinterpret_cast<const char *>(p + 2), len);
        return msg;
    }

    if (op == 18) {
        if (n < 6) return msg;
        const uint8_t flags = p[1];
        const uint32_t len = qFromLittleEndian<uint32_t>(p + 2);
        msg.type = HostMessage::Type::ClipboardText;
        if (flags & 1) {
            msg.flag = true; // fetch via GET /api/clipboard
            return msg;
        }
        if (static_cast<uint64_t>(n) < 6ull + len) {
            msg.type = HostMessage::Type::Invalid;
            return msg;
        }
        msg.flag = false;
        msg.text = QString::fromUtf8(reinterpret_cast<const char *>(p + 6), static_cast<int>(len));
        return msg;
    }

    if (op == 19) {
        if (n < 3) return msg;
        const int count = std::min<int>(qFromLittleEndian<uint16_t>(p + 1), 32);
        int offset = 3;
        QList<ClipboardFileItem> items;
        for (int i = 0; i < count; ++i) {
            if (offset + 10 > n) return msg;
            const uint64_t lo = qFromLittleEndian<uint32_t>(p + offset);
            const uint64_t hi = qFromLittleEndian<uint32_t>(p + offset + 4);
            const uint64_t fileSize = (hi << 32) | lo;
            offset += 8;

            const uint16_t tokLen = qFromLittleEndian<uint16_t>(p + offset);
            offset += 2;
            if (offset + tokLen + 2 > n) return msg;
            const QString token = QString::fromUtf8(reinterpret_cast<const char *>(p + offset), tokLen);
            offset += tokLen;

            const uint16_t nameLen = qFromLittleEndian<uint16_t>(p + offset);
            offset += 2;
            if (offset + nameLen > n) return msg;
            const QString name = QString::fromUtf8(reinterpret_cast<const char *>(p + offset), nameLen);
            offset += nameLen;

            if (!token.isEmpty() && !name.isEmpty()) {
                items.append(ClipboardFileItem{fileSize, token, name});
            }
        }
        if (!items.isEmpty()) {
            msg.type = HostMessage::Type::ClipboardFiles;
            msg.files = items;
        }
        return msg;
    }

    if (op == 20) {
        if (n < 2) return msg;
        msg.type = HostMessage::Type::SasResult;
        msg.flag = (p[1] != 0);
        return msg;
    }

    if (op == 21) {
        msg.type = HostMessage::Type::ClipboardRich;
        return msg;
    }

    if (op == 22) {
        msg.type = HostMessage::Type::HostUpdateState;
        return msg;
    }

    return msg;
}

Qt::CursorShape cursorNameToQtShape(const QString &cursorName, bool *hideCursor) {
    if (hideCursor) {
        *hideCursor = false;
    }
    if (cursorName == QLatin1String("none")) {
        if (hideCursor) {
            *hideCursor = true;
        }
        return Qt::BlankCursor;
    }
    if (cursorName == QLatin1String("text")) return Qt::IBeamCursor;
    if (cursorName == QLatin1String("pointer")) return Qt::PointingHandCursor;
    if (cursorName == QLatin1String("ew-resize")) return Qt::SizeHorCursor;
    if (cursorName == QLatin1String("ns-resize")) return Qt::SizeVerCursor;
    if (cursorName == QLatin1String("nwse-resize")) return Qt::SizeFDiagCursor;
    if (cursorName == QLatin1String("nesw-resize")) return Qt::SizeBDiagCursor;
    if (cursorName == QLatin1String("move")) return Qt::SizeAllCursor;
    if (cursorName == QLatin1String("wait")) return Qt::WaitCursor;
    if (cursorName == QLatin1String("progress")) return Qt::BusyCursor;
    if (cursorName == QLatin1String("crosshair")) return Qt::CrossCursor;
    if (cursorName == QLatin1String("not-allowed")) return Qt::ForbiddenCursor;
    if (cursorName == QLatin1String("grab")) return Qt::OpenHandCursor;
    if (cursorName == QLatin1String("grabbing")) return Qt::ClosedHandCursor;
    return Qt::ArrowCursor;
}

int qtMouseButtonToDom(Qt::MouseButton button) {
    switch (button) {
        case Qt::LeftButton:    return 0;
        case Qt::MiddleButton:  return 1;
        case Qt::RightButton:   return 2;
        case Qt::BackButton:    return 3; // XButton1 (Thumb Back)
        case Qt::ForwardButton: return 4; // XButton2 (Thumb Forward)
        default:                return -1;
    }
}

} // namespace TailRemoteProtocol
