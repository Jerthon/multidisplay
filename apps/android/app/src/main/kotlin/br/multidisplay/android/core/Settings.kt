package br.multidisplay.android.core

import android.content.Context
import android.os.Build
import androidx.core.content.edit
import org.json.JSONObject

/** Preferências do aparelho. O que ficou marcado com cada computador fica no motor, junto com o vínculo dele. */
internal class Settings(context: Context) {
    private val store = context.getSharedPreferences("ajustes", Context.MODE_PRIVATE)

    /** Nome mostrado no computador. O padrão é o modelo, que não identifica a pessoa. */
    var displayName: String
        get() = store.getString(NAME, null) ?: Build.MODEL
        set(value) = store.edit { putString(NAME, value) }

    var volume: Float
        get() = store.getFloat(VOLUME, 1f)
        set(value) = store.edit { putFloat(VOLUME, value) }

    var frontCamera: Boolean
        get() = store.getBoolean(FRONT, true)
        set(value) = store.edit { putBoolean(FRONT, value) }

    var cameraHeight: Int
        get() = store.getInt(HEIGHT, 720)
        set(value) = store.edit { putInt(HEIGHT, value) }

    var rotationLocked: Boolean
        get() = store.getBoolean(LOCK, false)
        set(value) = store.edit { putBoolean(LOCK, value) }

    /** Último endereço de cada computador pareado, para reconectar sem novo código. */
    fun address(hostId: String): String? = addresses().optString(hostId).ifEmpty { null }

    /** Verdadeiro quando o endereço é novo. */
    fun rememberAddress(hostId: String, address: String): Boolean {
        if (address(hostId) == address) return false
        store.edit { putString(ADDRESSES, addresses().put(hostId, address).toString()) }
        return true
    }

    /** Descarta os endereços de computadores que deixaram de ser pareados. */
    fun keepAddresses(hostIds: Set<String>) {
        val known = addresses()
        val stale = known.keys().asSequence().filterNot(hostIds::contains).toList()
        if (stale.isEmpty()) return
        stale.forEach(known::remove)
        store.edit { putString(ADDRESSES, known.toString()) }
    }

    private fun addresses() = JSONObject(store.getString(ADDRESSES, null) ?: "{}")

    private companion object {
        const val NAME = "nome"
        const val VOLUME = "volume"
        const val FRONT = "camera_frontal"
        const val HEIGHT = "camera_altura"
        const val LOCK = "rotacao_travada"
        const val ADDRESSES = "enderecos"
    }
}
