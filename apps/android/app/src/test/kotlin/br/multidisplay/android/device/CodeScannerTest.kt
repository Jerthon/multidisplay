package br.multidisplay.android.device

import com.google.zxing.BarcodeFormat
import com.google.zxing.qrcode.QRCodeWriter
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** O leitor contra imagens com o formato que a câmera entrega: só brilho, com sobra em cada linha. */
class CodeScannerTest {
    private val invite = "multidisplay://pair?v=1&h=192.168.0.10:47800&t=" + "0f".repeat(16) + "&f=" + "a1".repeat(32)

    private fun frame(code: String?, width: Int, height: Int, stride: Int, inverted: Boolean = false): ByteArray {
        val gray = ByteArray(stride * height) { 200.toByte() }
        val side = height * 3 / 4
        val matrix = code?.let { QRCodeWriter().encode(it, BarcodeFormat.QR_CODE, side, side) } ?: return gray
        for (y in 0 until side) for (x in 0 until side) {
            val dark = matrix[x, y] != inverted
            gray[(y + (height - side) / 2) * stride + x + (width - side) / 2] = (if (dark) 40 else 210).toByte()
        }
        return gray
    }

    @Test
    fun `le o convite com linhas mais longas que a imagem`() {
        assertEquals(invite, decodeQr(frame(invite, 1280, 720, 1344), 1344, 1280, 720))
    }

    @Test
    fun `imagem sem codigo nao vira convite`() {
        assertNull(decodeQr(frame(null, 1280, 720, 1280), 1280, 1280, 720))
    }

    @Test
    fun `codigo cortado e ignorado`() {
        val whole = frame(invite, 1280, 720, 1280)
        assertNull(decodeQr(whole, 1280, 1280, 360))
    }
}
