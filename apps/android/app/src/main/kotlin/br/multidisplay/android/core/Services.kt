package br.multidisplay.android.core

import android.content.Context
import androidx.core.content.ContextCompat

/** Serviço que todo Android oferece. Pedir pela classe só é nativo a partir do Android 6. */
internal inline fun <reified T : Any> Context.service(): T =
    checkNotNull(ContextCompat.getSystemService(this, T::class.java)) { "o Android não ofereceu ${T::class.java.simpleName}" }
