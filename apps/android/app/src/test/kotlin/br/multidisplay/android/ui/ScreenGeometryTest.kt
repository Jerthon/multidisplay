package br.multidisplay.android.ui

import br.multidisplay.android.core.PixelSize
import org.junit.Assert.assertEquals
import org.junit.Test

/** Área ocupada pela imagem e endereço digitado. */
class ScreenGeometryTest {
    @Test
    fun `imagem cabe inteira sem distorcer`() {
        assertEquals(PixelSize(1920, 1200), fit(PixelSize(1280, 800), PixelSize(1920, 1200)))
        assertEquals(PixelSize(1920, 1080), fit(PixelSize(1280, 720), PixelSize(1920, 1200)))
        assertEquals(PixelSize(1200, 675), fit(PixelSize(1920, 1080), PixelSize(1200, 1920)))
    }

    @Test
    fun `antes da primeira imagem a area fica inteira`() {
        assertEquals(PixelSize(1920, 1200), fit(PixelSize(0, 0), PixelSize(1920, 1200)))
        assertEquals(PixelSize(0, 0), fit(PixelSize(1280, 720), PixelSize(0, 0)))
    }

    @Test
    fun `endereco digitado sem porta recebe a padrao`() {
        assertEquals("192.168.0.10:47800", withDefaultPort(" 192.168.0.10 "))
        assertEquals("192.168.0.10:5000", withDefaultPort("192.168.0.10:5000"))
    }
}
