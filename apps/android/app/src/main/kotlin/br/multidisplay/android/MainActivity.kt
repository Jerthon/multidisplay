package br.multidisplay.android

import android.app.Activity
import android.content.Intent
import android.content.pm.ActivityInfo
import android.hardware.display.DisplayManager
import android.hardware.usb.UsbManager
import android.os.Build
import android.os.Bundle
import android.view.Surface
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.LocalActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalConfiguration
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.compose.LifecycleStartEffect
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import br.multidisplay.android.core.DeviceController
import br.multidisplay.android.core.Phase
import br.multidisplay.android.core.PixelSize
import br.multidisplay.android.core.service
import br.multidisplay.android.ui.HomeActions
import br.multidisplay.android.ui.HomeScreen
import br.multidisplay.android.ui.LocalControls
import br.multidisplay.android.ui.LocalPalette
import br.multidisplay.android.ui.MultiDisplayTheme
import br.multidisplay.android.ui.ScanScreen
import br.multidisplay.android.ui.SessionScreen
import br.multidisplay.android.ui.SettingsScreen

/** Única tela do Android. Tudo o que precisa sobreviver a ela fica em [DeviceController]. */
class MainActivity : ComponentActivity() {
    private val controller get() = (application as MultiDisplayApp).controller

    private val displays = object : DisplayManager.DisplayListener {
        // Girar de um lado deitado para o outro não muda a configuração, só a rotação da tela.
        override fun onDisplayChanged(id: Int) = describeDisplay()
        override fun onDisplayAdded(id: Int) = Unit
        override fun onDisplayRemoved(id: Int) = Unit
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) hideFromRecents(true)
        enableEdgeToEdge()
        setContent { MultiDisplayTheme { App(controller) } }
        if (savedInstanceState == null) handle(intent)
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        handle(intent)
    }

    /** O cabo chegou e a pessoa escolheu abrir o MultiDisplay: a permissão já veio junto. */
    private fun handle(intent: Intent) {
        if (intent.action != UsbManager.ACTION_USB_ACCESSORY_ATTACHED) return
        controller.refreshCable()
        // Com uma sessão pela rede em uso, trocar de caminho é escolha da pessoa.
        if (controller.state.value.phase == Phase.Idle) controller.connectCable()
    }

    override fun onStart() {
        super.onStart()
        service<DisplayManager>().registerDisplayListener(displays, null)
        describeDisplay()
        controller.setForeground(true)
    }

    override fun onStop() {
        // Sem a tela visível, nenhum sensor nem a imagem do computador continuam ativos.
        controller.setForeground(false)
        service<DisplayManager>().unregisterDisplayListener(displays)
        super.onStop()
    }

    /** Conta ao motor o giro e a taxa da tela, que mudam o que o computador envia. */
    private fun describeDisplay() {
        val current = ContextCompat.getDisplayOrDefault(this)
        val degrees = when (current.rotation) {
            Surface.ROTATION_90 -> 90
            Surface.ROTATION_180 -> 180
            Surface.ROTATION_270 -> 270
            else -> 0
        }
        // A maior taxa, e não a do momento: uma tela de taxa variável baixa a dela quando a imagem vem devagar.
        val refresh = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            current.supportedModes.maxOf { it.refreshRate }
        } else {
            @Suppress("DEPRECATION")
            current.supportedRefreshRates.max()
        }
        controller.setDisplay(degrees, refresh)
    }
}

/** Telas fora de uma sessão. */
private enum class Page { Home, Scan, Settings }

/** Escolhe a tela conforme a sessão: conectar, ler código, ajustes ou a imagem do computador. */
@Composable
private fun App(controller: DeviceController) {
    val state by controller.state.collectAsStateWithLifecycle()
    val picture by controller.picture.collectAsStateWithLifecycle()
    val trusted by controller.trusted.collectAsStateWithLifecycle()
    val nearby by controller.nearby.collectAsStateWithLifecycle()
    val cable by controller.cableConnected.collectAsStateWithLifecycle()
    val name by controller.displayName.collectAsStateWithLifecycle()
    val volume by controller.volume.collectAsStateWithLifecycle()
    val lenses by controller.lenses.collectAsStateWithLifecycle()
    val rotationLocked by controller.rotationLocked.collectAsStateWithLifecycle()
    var page by rememberSaveable { mutableStateOf(Page.Home) }
    // Uma conexão em andamento leva sempre à tela que mostra o andamento.
    LaunchedEffect(state.phase) { if (state.phase != Phase.Idle) page = Page.Home }

    val density = LocalConfiguration.current.densityDpi
    Box(Modifier.fillMaxSize().background(LocalPalette.current.window)) {
        // Mede a área que a imagem terá, para o computador já criar a tela no tamanho certo.
        Box(
            Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.displayCutout)
                .onSizeChanged { controller.setPanel(PixelSize(it.width, it.height), density) },
        )
        when {
            state.inSession -> {
                SessionWindow(rotationLocked, lit = !state.awaitingUnlock)
                MultiDisplayTheme(dark = true) {
                    SessionScreen(state, picture, LocalControls(volume, lenses, rotationLocked, cable), controller)
                }
            }
            page == Page.Scan -> ScanScreen(controller) { page = Page.Home }
            page == Page.Settings -> SettingsScreen(
                name, trusted, controller::setDisplayName, controller::askAgain, controller::forget,
            ) { page = Page.Home }
            else -> {
                if (state.phase == Phase.Idle) {
                    LifecycleStartEffect(controller) {
                        controller.browse(true)
                        onStopOrDispose { controller.browse(false) }
                    }
                }
                HomeScreen(
                    state, name, cable, nearby.values.toList(), trusted.filter(controller::reachable),
                    HomeActions(
                        scan = { page = Page.Scan },
                        settings = { page = Page.Settings },
                        connectCable = controller::connectCable,
                        connectNearby = { controller.connectAddress(it.address) },
                        connectPaired = { controller.connectTrusted(it) },
                        connectAddress = controller::connectAddress,
                        answerPairing = controller::answerPairing,
                        cancel = controller::disconnect,
                    ),
                )
            }
        }
    }
}

/** Comportamento da janela durante a sessão: tela cheia, acesa e fora da lista de recentes. */
@Composable
private fun SessionWindow(rotationLocked: Boolean, lit: Boolean) {
    val activity = LocalActivity.current ?: return
    DisposableEffect(activity) {
        val window = activity.window
        val bars = WindowCompat.getInsetsController(window, window.decorView)
        bars.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        bars.hide(WindowInsetsCompat.Type.systemBars())
        activity.hideFromRecents(true)
        onDispose {
            activity.hideFromRecents(false)
            bars.show(WindowInsetsCompat.Type.systemBars())
        }
    }
    // Esperar o computador pode levar a noite toda, e aí o aparelho se apaga no tempo dele.
    if (lit) DisposableEffect(activity) {
        activity.window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        onDispose { activity.window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) }
    }
    DisposableEffect(activity, rotationLocked) {
        activity.requestedOrientation =
            if (rotationLocked) ActivityInfo.SCREEN_ORIENTATION_LOCKED else ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
        onDispose { activity.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED }
    }
}

/**
 * A miniatura do sistema guardaria uma cópia da tela do computador. Androids antigos só leem a marca ao criar a
 * janela: neles ela é posta em `onCreate` e nunca sai.
 */
private fun Activity.hideFromRecents(hidden: Boolean) = when {
    Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU -> setRecentsScreenshotEnabled(!hidden)
    hidden -> window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
    Build.VERSION.SDK_INT >= Build.VERSION_CODES.R -> window.clearFlags(WindowManager.LayoutParams.FLAG_SECURE)
    else -> Unit
}
