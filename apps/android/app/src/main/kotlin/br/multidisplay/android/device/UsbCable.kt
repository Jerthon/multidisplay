package br.multidisplay.android.device

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbAccessory
import android.hardware.usb.UsbManager
import androidx.core.content.ContextCompat
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** Cabo com o MultiDisplay Host do outro lado. O computador é quem oferece a conexão. */
internal class UsbCable(private val context: Context) {
    /** Nulo em aparelhos sem USB. */
    private val usb = ContextCompat.getSystemService(context, UsbManager::class.java)
    private val present = MutableStateFlow(false)
    private var permitted: (() -> Unit)? = null

    /** Há um computador no cabo, pronto para conectar. */
    val connected: StateFlow<Boolean> = present.asStateFlow()

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            refresh()
            if (intent.action != PERMISSION) return
            val action = permitted
            permitted = null
            if (intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)) action?.invoke()
        }
    }

    fun start() {
        val filter = IntentFilter(UsbManager.ACTION_USB_ACCESSORY_DETACHED).apply { addAction(PERMISSION) }
        ContextCompat.registerReceiver(context, receiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED)
        refresh()
    }

    /** O Android só avisa a chegada do cabo à tela aberta; ao voltar para o aplicativo, confere. */
    fun refresh() {
        present.value = accessory() != null
    }

    /** Entrega o descritor do cabo, pedindo antes a permissão do Android se ela faltar. */
    fun open(opened: (descriptor: Int) -> Unit) {
        val usb = usb ?: return
        val accessory = accessory() ?: return
        if (usb.hasPermission(accessory)) {
            val file = try {
                usb.openAccessory(accessory) // nulo quando a conexão anterior ainda está fechando
            } catch (_: IllegalArgumentException) {
                null // o cabo saiu neste instante
            }
            file?.let { opened(it.detachFd()) }
            return
        }
        permitted = { open(opened) }
        val answer = Intent(PERMISSION).setPackage(context.packageName)
        usb.requestPermission(
            accessory,
            // O sistema acrescenta a resposta ao aviso, e por isso ele não pode ser imutável.
            PendingIntent.getBroadcast(context, 0, answer, PendingIntent.FLAG_MUTABLE),
        )
    }

    /** Outros acessórios USB ligados ao aparelho são ignorados. */
    private fun accessory(): UsbAccessory? = usb?.accessoryList?.find {
        it.manufacturer == "MultiDisplay" && it.model == "MultiDisplay Host"
    }

    private companion object {
        const val PERMISSION = "br.multidisplay.android.PERMISSAO_USB"
    }
}
