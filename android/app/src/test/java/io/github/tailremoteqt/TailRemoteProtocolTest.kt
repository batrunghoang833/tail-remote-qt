package io.github.tailremoteqt

import io.github.tailremoteqt.input.TailRemoteProtocol
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class TailRemoteProtocolTest {

    @Test
    fun testMouseMovePacketLayout() {
        val pkt = TailRemoteProtocol.encodeMouseMove(0.5, 1.0, TailRemoteProtocol.MOD_CTRL, 0x01020304L)
        assertEquals(10, pkt.size)
        val buf = ByteBuffer.wrap(pkt).order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(1, buf.get().toInt() and 0xFF)
        assertEquals(TailRemoteProtocol.MOD_CTRL, buf.get().toInt() and 0xFF)
        assertEquals(32768, buf.short.toInt() and 0xFFFF)
        assertEquals(65535, buf.short.toInt() and 0xFFFF)
        assertEquals(0x01020304, buf.int)
    }

    @Test
    fun testMouseButtonDownUpAndWheel() {
        val down = TailRemoteProtocol.encodeMouseButton(true, TailRemoteProtocol.BTN_BACK, 0.25, 0.75, 0, 99L)
        assertEquals(11, down.size)
        assertEquals(2, down[0].toInt() and 0xFF)
        assertEquals(3, down[2].toInt() and 0xFF)

        val up = TailRemoteProtocol.encodeMouseButton(false, TailRemoteProtocol.BTN_RIGHT, 0.0, 1.0, 0, 100L)
        assertEquals(11, up.size)
        assertEquals(3, up[0].toInt() and 0xFF)
        assertEquals(2, up[2].toInt() and 0xFF)

        val wheel = TailRemoteProtocol.encodeWheel(0.5, 0.5, -12.5f, 120.25f, TailRemoteProtocol.MOD_SHIFT, true)
        assertEquals(15, wheel.size)
        val wbuf = ByteBuffer.wrap(wheel).order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(4, wbuf.get().toInt() and 0xFF)
        assertEquals(TailRemoteProtocol.MOD_SHIFT, wbuf.get().toInt() and 0xFF)
        assertEquals(3, wbuf.get().toInt() and 0xFF) // bit0 pixelUnits | bit1
        wbuf.short
        wbuf.short
        assertEquals(-12.5f, wbuf.float, 0.0001f)
        assertEquals(120.25f, wbuf.float, 0.0001f)
    }

    @Test
    fun testKeyAndUtf8TextEncoding() {
        val keyDown = TailRemoteProtocol.encodeKey(true, "ControlLeft", TailRemoteProtocol.MOD_CTRL, true)
        assertEquals(4 + "ControlLeft".length, keyDown.size)
        assertEquals(5, keyDown[0].toInt() and 0xFF)
        assertEquals(TailRemoteProtocol.MOD_CTRL, keyDown[1].toInt() and 0xFF)
        assertEquals(1, keyDown[2].toInt() and 0xFF)
        assertEquals("ControlLeft".length, keyDown[3].toInt() and 0xFF)

        val vnText = "Xin chào TailRemote!"
        val textPkt = TailRemoteProtocol.encodeText(vnText)
        val utf8 = vnText.toByteArray(Charsets.UTF_8)
        assertEquals(3 + utf8.size, textPkt.size)
        val tbuf = ByteBuffer.wrap(textPkt).order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(7, tbuf.get().toInt() and 0xFF)
        assertEquals(utf8.size, tbuf.short.toInt() and 0xFFFF)
        val decoded = ByteArray(utf8.size)
        tbuf.get(decoded)
        assertArrayEquals(utf8, decoded)
    }

    @Test
    fun testHostBinaryMessageDecoders() {
        // Opcode 16: CursorEmbedded
        val m16 = TailRemoteProtocol.decodeHostBinaryMessage(byteArrayOf(16, 1))
        assertTrue(m16 is TailRemoteProtocol.HostMessage.CursorEmbedded && m16.embedded)

        // Opcode 17: CursorShape none -> hidden
        val shapeBytes = "none".toByteArray(Charsets.UTF_8)
        val p17 = byteArrayOf(17, shapeBytes.size.toByte()) + shapeBytes
        val m17 = TailRemoteProtocol.decodeHostBinaryMessage(p17)
        assertTrue(m17 is TailRemoteProtocol.HostMessage.CursorShape && m17.hidden && m17.name == "none")

        // Opcode 18: Inline ClipboardText
        val txt = "hello world".toByteArray(Charsets.UTF_8)
        val b18 = ByteBuffer.allocate(6 + txt.size).order(ByteOrder.LITTLE_ENDIAN)
            .put(18).put(0).putInt(txt.size).put(txt).array()
        val m18 = TailRemoteProtocol.decodeHostBinaryMessage(b18)
        assertTrue(m18 is TailRemoteProtocol.HostMessage.ClipboardText && !m18.fetchViaHttp && m18.text == "hello world")

        // Opcode 19: ClipboardFiles
        val tok = "tok_abc".toByteArray(Charsets.UTF_8)
        val name = "test.zip".toByteArray(Charsets.UTF_8)
        val b19 = ByteBuffer.allocate(3 + 8 + 2 + tok.size + 2 + name.size).order(ByteOrder.LITTLE_ENDIAN)
            .put(19).putShort(1)
            .putLong(4096L)
            .putShort(tok.size.toShort()).put(tok)
            .putShort(name.size.toShort()).put(name)
            .array()
        val m19 = TailRemoteProtocol.decodeHostBinaryMessage(b19) as TailRemoteProtocol.HostMessage.ClipboardFiles
        assertEquals(1, m19.files.size)
        assertEquals(4096L, m19.files[0].size)
        assertEquals("tok_abc", m19.files[0].token)
        assertEquals("test.zip", m19.files[0].name)

        // Opcode 20: SasResult
        val m20 = TailRemoteProtocol.decodeHostBinaryMessage(byteArrayOf(20, 0))
        assertTrue(m20 is TailRemoteProtocol.HostMessage.SasResult)
        assertFalse((m20 as TailRemoteProtocol.HostMessage.SasResult).ok)
    }
}
