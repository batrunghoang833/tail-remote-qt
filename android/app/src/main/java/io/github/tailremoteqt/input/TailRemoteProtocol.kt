package io.github.tailremoteqt.input

import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.roundToInt

/**
 * Exact binary client/host control encoders and decoders matching TailRemote v2.5.0
 * and C++ TailRemoteProtocol.
 */
object TailRemoteProtocol {
    const val MOD_NONE = 0
    const val MOD_SHIFT = 0x01
    const val MOD_CTRL = 0x02
    const val MOD_ALT = 0x04
    const val MOD_META = 0x08
    const val MOD_CAPS_LOCK = 0x10

    const val BTN_LEFT = 0
    const val BTN_MIDDLE = 1
    const val BTN_RIGHT = 2
    const val BTN_BACK = 3
    const val BTN_FORWARD = 4

    data class ClipboardFileItem(
        val size: Long,
        val token: String,
        val name: String,
    )

    sealed class HostMessage {
        data object Invalid : HostMessage()
        data class CursorEmbedded(val embedded: Boolean) : HostMessage()
        data class CursorShape(val name: String, val hidden: Boolean) : HostMessage()
        data class ClipboardText(val fetchViaHttp: Boolean, val text: String) : HostMessage()
        data class ClipboardFiles(val files: List<ClipboardFileItem>) : HostMessage()
        data class SasResult(val ok: Boolean) : HostMessage()
        data object ClipboardRich : HostMessage()
        data object HostUpdateState : HostMessage()
    }

    fun normalizeCoord(norm: Double): Int {
        val clamped = norm.coerceIn(0.0, 1.0)
        return (65535.0 * clamped).roundToInt().coerceIn(0, 65535)
    }

    fun encodeMouseMove(normX: Double, normY: Double, modifiers: Int, seq: Long): ByteArray {
        val buf = ByteBuffer.allocate(10).order(ByteOrder.LITTLE_ENDIAN)
        buf.put(1.toByte())
        buf.put((modifiers and 0xFF).toByte())
        buf.putShort(normalizeCoord(normX).toShort())
        buf.putShort(normalizeCoord(normY).toShort())
        val safeSeq = if (seq == 0L) 1L else seq
        buf.putInt((safeSeq and 0xFFFFFFFFL).toInt())
        return buf.array()
    }

    fun encodeMouseButton(down: Boolean, domButton: Int, normX: Double, normY: Double, modifiers: Int, seq: Long): ByteArray {
        val buf = ByteBuffer.allocate(11).order(ByteOrder.LITTLE_ENDIAN)
        buf.put((if (down) 2 else 3).toByte())
        buf.put((modifiers and 0xFF).toByte())
        buf.put((domButton and 0xFF).toByte())
        buf.putShort(normalizeCoord(normX).toShort())
        buf.putShort(normalizeCoord(normY).toShort())
        val safeSeq = if (seq == 0L) 1L else seq
        buf.putInt((safeSeq and 0xFFFFFFFFL).toInt())
        return buf.array()
    }

    fun encodeWheel(normX: Double, normY: Double, dx: Float, dy: Float, modifiers: Int, pixelUnits: Boolean = true): ByteArray {
        val buf = ByteBuffer.allocate(15).order(ByteOrder.LITTLE_ENDIAN)
        buf.put(4.toByte())
        buf.put((modifiers and 0xFF).toByte())
        buf.put((((if (pixelUnits) 1 else 0) or 2) and 0xFF).toByte())
        buf.putShort(normalizeCoord(normX).toShort())
        buf.putShort(normalizeCoord(normY).toShort())
        buf.putFloat(dx)
        buf.putFloat(dy)
        return buf.array()
    }

    fun encodeKey(down: Boolean, domCode: String, modifiers: Int, repeat: Boolean = false): ByteArray {
        val utf8 = domCode.toByteArray(Charsets.UTF_8)
        if (utf8.isEmpty() || utf8.size > 255) return ByteArray(0)
        val buf = ByteBuffer.allocate(4 + utf8.size).order(ByteOrder.LITTLE_ENDIAN)
        buf.put((if (down) 5 else 6).toByte())
        buf.put((modifiers and 0xFF).toByte())
        buf.put((if (repeat) 1 else 0).toByte())
        buf.put((utf8.size and 0xFF).toByte())
        buf.put(utf8)
        return buf.array()
    }

    fun encodeText(text: String): ByteArray {
        val utf8 = text.toByteArray(Charsets.UTF_8)
        if (utf8.isEmpty() || utf8.size > 65535) return ByteArray(0)
        val buf = ByteBuffer.allocate(3 + utf8.size).order(ByteOrder.LITTLE_ENDIAN)
        buf.put(7.toByte())
        buf.putShort((utf8.size and 0xFFFF).toShort())
        buf.put(utf8)
        return buf.array()
    }

    fun decodeHostBinaryMessage(data: ByteArray): HostMessage {
        if (data.isEmpty()) return HostMessage.Invalid
        val buf = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN)
        val op = buf.get().toInt() and 0xFF

        return when (op) {
            16 -> {
                if (data.size < 2) HostMessage.Invalid
                else HostMessage.CursorEmbedded((buf.get().toInt() and 0xFF) != 0)
            }
            17 -> {
                if (data.size < 2) return HostMessage.Invalid
                val len = buf.get().toInt() and 0xFF
                if (data.size < 2 + len) return HostMessage.Invalid
                val str = String(data, 2, len, Charsets.UTF_8)
                HostMessage.CursorShape(str, str == "none")
            }
            18 -> {
                if (data.size < 6) return HostMessage.Invalid
                val flags = buf.get().toInt() and 0xFF
                val len = buf.int.toLong() and 0xFFFFFFFFL
                if ((flags and 1) != 0) {
                    HostMessage.ClipboardText(fetchViaHttp = true, text = "")
                } else {
                    if (data.size.toLong() < 6L + len || len > Int.MAX_VALUE) return HostMessage.Invalid
                    HostMessage.ClipboardText(fetchViaHttp = false, text = String(data, 6, len.toInt(), Charsets.UTF_8))
                }
            }
            19 -> {
                if (data.size < 3) return HostMessage.Invalid
                val count = minOf(buf.short.toInt() and 0xFFFF, 32)
                val items = ArrayList<ClipboardFileItem>(count)
                var offset = 3
                for (i in 0 until count) {
                    if (offset + 10 > data.size) return HostMessage.Invalid
                    val size = ByteBuffer.wrap(data, offset, 8).order(ByteOrder.LITTLE_ENDIAN).long
                    offset += 8
                    val tokLen = ByteBuffer.wrap(data, offset, 2).order(ByteOrder.LITTLE_ENDIAN).short.toInt() and 0xFFFF
                    offset += 2
                    if (offset + tokLen + 2 > data.size) return HostMessage.Invalid
                    val token = String(data, offset, tokLen, Charsets.UTF_8)
                    offset += tokLen
                    val nameLen = ByteBuffer.wrap(data, offset, 2).order(ByteOrder.LITTLE_ENDIAN).short.toInt() and 0xFFFF
                    offset += 2
                    if (offset + nameLen > data.size) return HostMessage.Invalid
                    val name = String(data, offset, nameLen, Charsets.UTF_8)
                    offset += nameLen
                    if (token.isNotEmpty() && name.isNotEmpty()) {
                        items.add(ClipboardFileItem(size, token, name))
                    }
                }
                if (items.isEmpty()) HostMessage.Invalid else HostMessage.ClipboardFiles(items)
            }
            20 -> {
                if (data.size < 2) HostMessage.Invalid
                else HostMessage.SasResult((buf.get().toInt() and 0xFF) != 0)
            }
            21 -> HostMessage.ClipboardRich
            22 -> HostMessage.HostUpdateState
            else -> HostMessage.Invalid
        }
    }
}
