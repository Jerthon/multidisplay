package br.multidisplay.android.ui

import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource
import br.multidisplay.android.R
import br.multidisplay.android.core.DeviceState
import br.multidisplay.android.core.Feature
import br.multidisplay.android.core.FeatureState
import br.multidisplay.android.core.Reason

/** Nome da função como a pessoa a conhece. */
@Composable
fun nameOf(feature: Feature): String = stringResource(
    when (feature) {
        Feature.Screen -> R.string.feature_screen
        Feature.Touch -> R.string.feature_touch
        Feature.Playback -> R.string.feature_playback
        Feature.Microphone -> R.string.feature_microphone
        Feature.Camera -> R.string.feature_camera
    },
)

/** Explicação com o próximo passo, ou nulo quando não há o que explicar. */
@Composable
fun explain(reason: Reason): String? = when (reason) {
    Reason.None, Reason.UserRequest, Reason.Replaced -> null
    Reason.PermissionDenied -> R.string.reason_permission_denied
    Reason.SensorBusy -> R.string.reason_sensor_busy
    Reason.Unsupported -> R.string.reason_unsupported
    Reason.LinkLost -> R.string.reason_link_lost
    Reason.Unreachable -> R.string.reason_unreachable
    Reason.Background -> R.string.reason_background
    Reason.Locked -> R.string.reason_locked
    Reason.Revoked -> R.string.reason_revoked
    Reason.Timeout -> R.string.reason_timeout
    Reason.ProtocolError -> R.string.reason_protocol_error
    Reason.NotPaired -> R.string.reason_not_paired
    Reason.Busy -> R.string.reason_busy
    Reason.Congestion -> R.string.reason_congestion
    Reason.Thermal -> R.string.reason_thermal
    Reason.Performance -> R.string.reason_performance
    Reason.Internal -> R.string.reason_internal
}?.let { stringResource(it) }

/** Por que a conexão terminou. Aqui, sem suporte só pode ser a versão, e permissão negada, o pareamento. */
@Composable
fun explainEnding(reason: Reason): String? = when (reason) {
    Reason.Unsupported -> explain(Reason.ProtocolError)
    Reason.PermissionDenied -> stringResource(R.string.reason_pairing_denied)
    else -> explain(reason)
}

/** Situação de uma função por extenso, para a cor da chave nunca ser a única pista. */
@Composable
fun statusOf(state: DeviceState, feature: Feature): String {
    val status = state.status(feature)
    return when (status.state) {
        FeatureState.On -> turnedOn(state, feature)
        FeatureState.Requested -> stringResource(R.string.feature_awaiting_computer)
        FeatureState.Unavailable -> stringResource(
            R.string.feature_unavailable,
            explain(status.reason) ?: stringResource(R.string.reason_unsupported),
        )
        FeatureState.Off -> if (status.paused) pausedBecause(state, feature) else {
            explain(status.reason)?.let { stringResource(R.string.feature_off_because, it) }
                ?: stringResource(R.string.feature_off)
        }
    }
}

/** Uma função marcada e parada: quando volta sozinha ou, numa falha, por que parou. */
@Composable
private fun pausedBecause(state: DeviceState, feature: Feature): String = when (val reason = state.status(feature).reason) {
    // Sem motivo próprio, ela depende do computador: da tela ou de haver uma janela dele para mostrar que está ligada.
    Reason.None -> stringResource(
        if (feature == Feature.Touch && !state.isOn(Feature.Screen)) R.string.paused_screen else R.string.paused_computer,
    )
    Reason.LinkLost -> stringResource(R.string.paused_link)
    Reason.Locked -> stringResource(R.string.paused_locked)
    Reason.Thermal -> stringResource(R.string.paused_thermal)
    else -> stringResource(R.string.feature_stopped_because, explain(reason).orEmpty())
}

/** O que acrescentar quando a função está ligada: qualidade, lente ou o nome dela no computador. */
@Composable
private fun turnedOn(state: DeviceState, feature: Feature): String = when (feature) {
    Feature.Screen -> picture(state, state.limitedBy)
    Feature.Touch -> stringResource(R.string.touch_on)
    // O nome é o que o computador realmente mostra: é ele que a pessoa procura no programa.
    Feature.Playback -> stringResource(R.string.playback_on, state.speakersName)
    Feature.Microphone -> stringResource(R.string.microphone_on, state.microphoneName)
    Feature.Camera -> stringResource(R.string.camera_on, state.cameraName)
}

/** A imagem da segunda tela: tamanho, ritmo e atraso ou, quando está reduzida, por quê. */
@Composable
private fun picture(state: DeviceState, limitedBy: Reason): String {
    val why = explain(limitedBy)
    if (why != null) return stringResource(R.string.picture_reduced, why)
    val details = stringResource(R.string.picture_details, state.video.width, state.video.height, state.fps)
    return if (state.latencyMs > 0) stringResource(R.string.picture_latency, details, state.latencyMs) else details
}

/** Os textos que se alternam sozinhos em uma função ligada, sem ninguém mexer nela. */
@Composable
fun alternativesOf(state: DeviceState, feature: Feature): List<String> =
    if (feature != Feature.Screen || !state.isOn(feature)) emptyList()
    else listOf(Reason.None, Reason.Congestion, Reason.Thermal, Reason.Performance).map { picture(state, it) }
