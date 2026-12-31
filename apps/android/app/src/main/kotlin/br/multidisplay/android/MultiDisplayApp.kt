package br.multidisplay.android

import android.app.Application
import br.multidisplay.android.core.DeviceController

/** Mantém a sessão viva enquanto a tela é recriada. */
class MultiDisplayApp : Application() {
    val controller by lazy { DeviceController(this) }
}
