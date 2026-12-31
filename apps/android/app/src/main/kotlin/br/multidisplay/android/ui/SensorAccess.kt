package br.multidisplay.android.ui

import android.content.Context
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.mutableStateSetOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.compose.LifecycleStartEffect
import br.multidisplay.android.core.DeviceController
import br.multidisplay.android.core.DeviceState
import br.multidisplay.android.core.Feature
import br.multidisplay.android.core.Reason
import br.multidisplay.android.device.SensorPermission

/**
 * Liga e desliga funções passando pela permissão do Android quando ela é necessária. A permissão só
 * é pedida quando a função vai ser usada.
 */
class SensorAccess internal constructor(private val context: Context, private val controller: DeviceController) {
    internal var ask: (String) -> Unit = {}

    /** O que fazer com a resposta da permissão em aberto. */
    private var pending: ((Boolean) -> Unit)? = null

    /** Função que o Android bloqueou. A interface explica como liberar. */
    var blocked by mutableStateOf<Feature?>(null)
        private set

    /** O que a pessoa já sabe que está ligado, porque foi ela quem ligou ou porque leu o aviso. */
    private val known = mutableStateSetOf<Feature>()

    /** Escolha feita pela pessoa neste aparelho. */
    fun set(feature: Feature, on: Boolean) {
        blocked = null
        if (!on) return controller.setFeature(feature, false)
        withPermission(feature) { granted ->
            if (granted) controller.setFeature(feature, true) else blocked = feature
        }
    }

    /** Resposta a um pedido vindo do computador. */
    fun answer(feature: Feature, approved: Boolean) {
        if (!approved) return controller.answerApproval(feature, false)
        withPermission(feature) { granted ->
            if (!granted) blocked = feature
            controller.answerApproval(feature, granted)
        }
    }

    /** Câmera e microfone que ligaram sem ninguém pedir agora neste aparelho. */
    fun unannounced(state: DeviceState) =
        listOf(Feature.Camera, Feature.Microphone).filter { state.isOn(it) && it !in known }

    fun announced(features: List<Feature>) = known.addAll(features)

    /** Quem saiu e voltou ao aplicativo precisa ser avisado de novo. */
    internal fun left() = known.clear()

    /**
     * Acompanha o que muda sem passar por aqui. O que está marcado e perdeu a permissão do Android, dada só por uma
     * vez, volta a pedi-la; o que foi desmarcado volta a ser novidade quando ligar.
     */
    internal fun follow(state: DeviceState) {
        known.removeAll { !state.status(it).marked }
        if (pending != null) return
        val feature = Feature.entries.find { state.status(it).paused && !SensorPermission.granted(context, it) } ?: return
        withPermission(feature) { granted ->
            if (granted) return@withPermission controller.setFeature(feature, true)
            blocked = feature
            controller.interrupted(feature, Reason.PermissionDenied)
        }
    }

    internal fun answered(granted: Boolean) {
        val action = pending
        pending = null
        action?.invoke(granted)
    }

    private fun withPermission(feature: Feature, action: (Boolean) -> Unit) {
        known += feature
        val permission = SensorPermission.of(feature)
        if (permission == null || SensorPermission.granted(context, permission)) return action(true)
        pending = action
        ask(permission)
    }
}

/** Liga o pedido de permissão do Android à tela atual e à sessão que ela mostra. */
@Composable
fun rememberSensorAccess(state: DeviceState, controller: DeviceController): SensorAccess {
    val context = LocalContext.current
    val access = remember(controller) { SensorAccess(context, controller) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission(), access::answered)
    access.ask = launcher::launch
    LaunchedEffect(access, state.features) { access.follow(state) }
    LifecycleStartEffect(access) { onStopOrDispose { access.left() } }
    return access
}

/** Preferência de tela que sobrevive à rotação, como o painel aberto. */
@Composable
internal fun rememberFlag(initial: Boolean = false) = rememberSaveable { mutableStateOf(initial) }
