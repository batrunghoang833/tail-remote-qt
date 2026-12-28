package io.github.tailremoteqt

import android.view.KeyEvent
import io.github.tailremoteqt.diag.DiagnosticLogger
import io.github.tailremoteqt.input.AndroidEvdevKeyMap
import io.github.tailremoteqt.input.TailRemoteProtocol
import io.github.tailremoteqt.input.VideoCoordMapper
import io.github.tailremoteqt.net.HostStore
import io.github.tailremoteqt.rtc.LocalRtcBridgeServer
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream

class InputAndBridgeTest {

    @Test
    fun testEvdevAndKeyCodeMapping() {
        assertEquals("Escape", AndroidEvdevKeyMap.scanCodeToDomCode(1))
        assertEquals("KeyQ", AndroidEvdevKeyMap.scanCodeToDomCode(16))
        assertEquals("ControlLeft", AndroidEvdevKeyMap.scanCodeToDomCode(29))
        assertEquals("Space", AndroidEvdevKeyMap.scanCodeToDomCode(57))
        assertEquals("F12", AndroidEvdevKeyMap.scanCodeToDomCode(88))
        assertEquals("MetaLeft", AndroidEvdevKeyMap.scanCodeToDomCode(125))
        assertEquals("MetaRight", AndroidEvdevKeyMap.scanCodeToDomCode(126))

        assertEquals("KeyA", AndroidEvdevKeyMap.keyCodeToDomCode(KeyEvent.KEYCODE_A))
        assertEquals("ArrowUp", AndroidEvdevKeyMap.keyCodeToDomCode(KeyEvent.KEYCODE_DPAD_UP))
        assertEquals("Backspace", AndroidEvdevKeyMap.keyCodeToDomCode(KeyEvent.KEYCODE_DEL))

        assertEquals("MetaLeft", AndroidEvdevKeyMap.applyCtrlSuperSwap("ControlLeft", true))
        assertEquals("ControlLeft", AndroidEvdevKeyMap.applyCtrlSuperSwap("MetaLeft", true))
        assertEquals(TailRemoteProtocol.MOD_CTRL, AndroidEvdevKeyMap.modifierBitForDomCode("ControlRight"))
    }

    @Test
    fun testVideoCoordMapperFitAndStretch() {
        // 1920x1080 stream fitted inside portrait 1080x2400 -> black bars top/bottom
        val outOutside = VideoCoordMapper.mapViewportPoint(
            540.0, 50.0, 1080, 2400, 1920, 1080, 3.0, "fit", clampOutside = false,
        )
        assertNull(outOutside)

        val center = VideoCoordMapper.mapViewportPoint(
            540.0, 1200.0, 1080, 2400, 1920, 1080, 3.0, "fit", clampOutside = false,
        )
        assertNotNull(center)
        assertEquals(0.5, center!!.x, 0.01)
        assertEquals(0.5, center.y, 0.01)

        val topLeftStretch = VideoCoordMapper.mapViewportPoint(
            0.0, 0.0, 1080, 2400, 1920, 1080, 3.0, "stretch", clampOutside = false,
        )
        assertNotNull(topLeftStretch)
        assertEquals(0.0, topLeftStretch!!.x, 0.001)
        assertEquals(0.0, topLeftStretch.y, 0.001)
    }

    @Test
    fun testHostUrlNormalization() {
        assertEquals("http://100.64.1.2:7442" to "", HostStore.normalizeHostUrl("100.64.1.2"))
        assertEquals("https://desktop.tail123.ts.net:7443" to "", HostStore.normalizeHostUrl("desktop.tail123.ts.net"))
        assertEquals(
            "http://192.168.1.5:8080" to "998877",
            HostStore.normalizeHostUrl("http://192.168.1.5:8080/?token=998877"),
        )
    }

    @Test
    fun testDiagnosticLoggerRedaction() {
        val raw = """https://pc.ts.net:7443/?token=secret123 Cookie: tr_auth=xyz999 {"password":"pw"}"""
        val clean = DiagnosticLogger.redactSensitive(raw)
        assertFalse(clean.contains("secret123"))
        assertFalse(clean.contains("xyz999"))
        assertFalse(clean.contains("\"pw\""))
        assertTrue(clean.contains("<REDACTED>"))
    }

    @Test
    fun testRfc6455WebSocketHandshakeAndFraming() {
        // Standard RFC 6455 section 1.3 handshake vector
        assertEquals("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", LocalRtcBridgeServer.computeWsAccept("dGhlIHNhbXBsZSBub25jZQ=="))

        val payload300 = ByteArray(300) { (it % 251).toByte() }
        val baos = ByteArrayOutputStream()
        LocalRtcBridgeServer.writeUnmaskedWsFrame(baos, 0x2, payload300)
        val frame = LocalRtcBridgeServer.readNextWsFrame(ByteArrayInputStream(baos.toByteArray()))
        assertNotNull(frame)
        assertTrue(frame!!.fin)
        assertEquals(0x2, frame.opcode)
        assertArrayEquals(payload300, frame.payload)
    }
}
