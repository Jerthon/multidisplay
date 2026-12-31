package br.multidisplay.android.device

import br.multidisplay.android.core.PixelSize
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** Tamanho e giro da câmera em aparelhos com sensores em posições diferentes. */
class CameraGeometryTest {
    private val fullHd = PixelSize(1920, 1080)

    @Test
    fun `prefere o tamanho pedido`() {
        assertEquals(fullHd, closestSize(listOf(PixelSize(4000, 3000), PixelSize(1280, 720), fullHd), fullHd))
    }

    @Test
    fun `nunca aumenta e mantem a proporcao quando pode`() {
        val offered = listOf(PixelSize(2560, 1440), PixelSize(1440, 1080), PixelSize(1280, 720))
        assertEquals(PixelSize(1280, 720), closestSize(offered, fullHd))
    }

    @Test
    fun `aceita outra proporcao se for a unica`() {
        assertEquals(PixelSize(1440, 1080), closestSize(listOf(PixelSize(640, 480), PixelSize(1440, 1080)), fullHd))
    }

    @Test
    fun `sem opcao menor usa a menor de todas`() {
        assertEquals(PixelSize(2560, 1440), closestSize(listOf(PixelSize(4000, 3000), PixelSize(2560, 1440)), fullHd))
        assertNull(closestSize(emptyList(), fullHd))
    }

    /** Valores da documentação do Android para um sensor montado a 90 graus atrás e 270 na frente. */
    @Test
    fun `imagem em pe em qualquer posicao do aparelho`() {
        assertEquals(listOf(90, 0, 270, 180), listOf(0, 90, 180, 270).map { uprightRotation(90, it, front = false) })
        assertEquals(listOf(270, 0, 90, 180), listOf(0, 90, 180, 270).map { uprightRotation(270, it, front = true) })
    }

    @Test
    fun `proporcao acompanha o giro da imagem`() {
        val size = PixelSize(1280, 720)
        assertEquals(listOf(16f / 9, 9f / 16, 16f / 9, 9f / 16), listOf(0, 90, 180, 270).map { uprightRatio(size, it) })
    }
}
