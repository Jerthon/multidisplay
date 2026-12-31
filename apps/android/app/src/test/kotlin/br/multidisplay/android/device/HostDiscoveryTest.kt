package br.multidisplay.android.device

import org.junit.Assert.assertEquals
import org.junit.Test

/** O nome de um computador próximo vem de qualquer equipamento da rede. */
class HostDiscoveryTest {
    @Test
    fun `nome comum passa inteiro`() {
        assertEquals("Mesa da sala é aqui 🖥", readableName("Mesa da sala é aqui 🖥"))
    }

    @Test
    fun `quebras de linha marcas de direcao e invisiveis somem`() {
        assertEquals("PC da sala", readableName("PC\u200B da\n\u202E sala\u2028\uFEFF"))
    }
}
