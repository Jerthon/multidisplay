package br.multidisplay.android

import android.app.Activity
import android.app.Instrumentation
import android.content.Intent
import android.net.LocalServerSocket
import android.os.Bundle
import android.os.ParcelFileDescriptor
import android.view.Window
import android.view.WindowManager
import br.multidisplay.android.core.DeviceController
import br.multidisplay.android.core.NativeEngine

/**
 * Faz o papel do cabo USB em um aparelho de verdade ligado só pelo adb: cada conexão que o adb encaminha
 * segue para o motor como se fosse o acessório. Vive no pacote de teste e nunca vai no aplicativo.
 */
class CableOverAdb : Instrumentation() {
    private var screenshots = false

    /** Com `-e capturas sim`, o ensaio pode fotografar a sessão, o que o aplicativo impede até o Android 12. */
    override fun onCreate(arguments: Bundle?) {
        super.onCreate(arguments)
        screenshots = arguments?.getString("capturas") == "sim"
        start()
    }

    override fun callActivityOnCreate(activity: Activity, state: Bundle?) {
        super.callActivityOnCreate(activity, state)
        if (!screenshots) return
        val secure = WindowManager.LayoutParams.FLAG_SECURE
        val original = activity.window.callback
        activity.window.callback = object : Window.Callback by original {
            override fun onWindowAttributesChanged(attributes: WindowManager.LayoutParams) {
                attributes.flags = attributes.flags and secure.inv()
                original.onWindowAttributesChanged(attributes)
            }
        }
        activity.window.clearFlags(secure)
    }

    override fun onStart() {
        startActivitySync(
            Intent(targetContext, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
        )
        val controller = (targetContext.applicationContext as MultiDisplayApp).controller
        val engine = DeviceController::class.java.getDeclaredField("engine").apply { isAccessible = true }
        val server = LocalServerSocket("multidisplay-cabo")
        while (true) {
            val socket = server.accept()
            val descriptor = ParcelFileDescriptor.dup(socket.fileDescriptor).detachFd()
            socket.close()
            runOnMainSync { NativeEngine.connectUsb(engine.getLong(controller), descriptor, true) }
        }
    }
}
