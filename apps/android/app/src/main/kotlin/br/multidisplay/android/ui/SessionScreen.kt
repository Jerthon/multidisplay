package br.multidisplay.android.ui

import android.content.Intent
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.rememberDraggableState
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalAccessibilityManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import br.multidisplay.android.R
import br.multidisplay.android.core.DeviceController
import br.multidisplay.android.core.DeviceState
import br.multidisplay.android.core.Feature
import br.multidisplay.android.core.FeatureState
import br.multidisplay.android.core.Phase
import br.multidisplay.android.core.Picture
import br.multidisplay.android.core.Profile
import br.multidisplay.android.core.Reason
import kotlin.math.roundToInt
import kotlinx.coroutines.delay

/** Tempo de ler o aviso de que a câmera ou o microfone ligou sozinho. */
private const val NOTICE_MILLIS = 8_000L

/** O que espera uma nova tentativa da pessoa. */
private val FAILURES = setOf(Reason.SensorBusy, Reason.Unsupported, Reason.Internal)

/** Ajustes do próprio aparelho que o painel mostra junto com o estado da sessão. */
data class LocalControls(val volume: Float, val lenses: Int, val rotationLocked: Boolean, val cable: Boolean)

/**
 * A segunda tela. A imagem pertence ao computador; tudo o que é local (alça, painel e pedidos) fica
 * em camadas próprias por cima, e por isso nenhum toque nelas chega ao computador.
 */
@Composable
fun SessionScreen(state: DeviceState, picture: Picture, local: LocalControls, controller: DeviceController) {
    val access = rememberSensorAccess(state, controller)
    var open by rememberFlag()
    var cableDismissed by rememberFlag()
    val description = stringResource(R.string.picture_description)

    BackHandler { open = !open }
    Box(Modifier.fillMaxSize().background(Color.Black)) {
        AndroidView(
            factory = { ScreenArea(it, controller) },
            Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.displayCutout).testTag("imagem")
                .semantics { contentDescription = description },
            update = { it.show(state.display) },
        )
        veilText(state, picture)?.let {
            val screen = state.status(Feature.Screen)
            Veil(it) {
                if (state.awaitingUnlock) {
                    SecondaryButton(stringResource(R.string.disconnect), controller::disconnect)
                } else if (state.phase == Phase.Connected && screen.state == FeatureState.Off && screen.reason != Reason.Locked) {
                    PrimaryButton(stringResource(R.string.open_screen), { controller.setFeature(Feature.Screen, true) })
                }
            }
        }

        Handle(state) { open = true }
        if (open) {
            // Fora do painel, um toque só o fecha: jamais chega ao computador.
            Box(
                Modifier.fillMaxSize().background(Color.Black.copy(alpha = 0.45f))
                    .clickable(remember { MutableInteractionSource() }, indication = null) { open = false },
            )
        }
        AnimatedVisibility(
            open, Modifier.align(Alignment.CenterEnd),
            enter = slideInHorizontally { it }, exit = slideOutHorizontally { it },
        ) {
            Panel(state, local, access, controller) { open = false }
        }
        // Por cima do painel: um pedido que chega com ele aberto precisa ser visto e respondido.
        Requests(state, access, offerCable = local.cable && !state.usb && !cableDismissed, controller) {
            cableDismissed = true
        }
    }
}

/** O que dizer enquanto não há imagem válida. Nulo quando a tela do computador está visível. */
@Composable
private fun veilText(state: DeviceState, picture: Picture): String? = when {
    state.phase == Phase.Suspended -> stringResource(R.string.suspended_text)
    state.awaitingUnlock -> stringResource(R.string.locked_text)
    state.phase == Phase.Reconnecting -> stringResource(R.string.reconnecting_text)
    picture == Picture.Failed -> stringResource(R.string.decoder_failed_text)
    state.status(Feature.Screen).state == FeatureState.Requested -> stringResource(R.string.screen_opening_text)
    state.status(Feature.Screen).run { paused && reason == Reason.Locked } -> stringResource(R.string.locked_text)
    !state.isOn(Feature.Screen) -> explain(state.status(Feature.Screen).reason)
        ?: stringResource(R.string.screen_off_text)
    picture == Picture.Hidden -> stringResource(R.string.waiting_picture)
    else -> null
}

/**
 * Cobre a superfície por completo: a última imagem do computador não pode continuar exposta. `action`
 * é o que dá para fazer ali mesmo, sem abrir o painel.
 */
@Composable
private fun Veil(text: String, action: @Composable () -> Unit) {
    val palette = LocalPalette.current
    Column(
        Modifier.fillMaxSize().background(palette.window).padding(32.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(24.dp, Alignment.CenterVertically),
    ) {
        Text(
            text,
            Modifier.widthIn(max = 420.dp).semantics { liveRegion = LiveRegionMode.Polite },
            style = MaterialTheme.typography.titleLarge, color = palette.text, textAlign = TextAlign.Center,
        )
        action()
    }
}

/** Alça na borda: abre o painel e mostra, o tempo todo, o que está sendo compartilhado. */
@Composable
private fun BoxScope.Handle(state: DeviceState, open: () -> Unit) {
    val palette = LocalPalette.current
    val shared = listOf(
        Triple(Feature.Camera, R.drawable.ic_camera, stringResource(R.string.sharing_camera)),
        Triple(Feature.Microphone, R.drawable.ic_microphone, stringResource(R.string.sharing_microphone)),
        Triple(Feature.Touch, R.drawable.ic_touch, stringResource(R.string.sharing_touch)),
    ).filter { state.isOn(it.first) }
    val action = stringResource(R.string.open_panel)
    BoxWithConstraints(Modifier.align(Alignment.CenterEnd).fillMaxHeight().safeDrawingPadding()) {
        val limit = constraints.maxHeight / 2f * 0.7f
        // A alça desliza pela borda para sair de cima do que a pessoa está usando.
        var shift by remember { mutableFloatStateOf(0f) }
        Surface(
            Modifier
                .align(Alignment.CenterEnd)
                .offset { IntOffset(0, shift.roundToInt()) }
                .draggable(
                    rememberDraggableState { shift = (shift + it).coerceIn(-limit, limit) },
                    Orientation.Vertical,
                )
                .testTag("alca")
                .clickable(onClickLabel = action, role = Role.Button, onClick = open)
                .semantics {
                    contentDescription = action
                    stateDescription = shared.joinToString { it.third }
                },
            shape = RoundedCornerShape(topStart = 18.dp, bottomStart = 18.dp),
            color = palette.window.copy(alpha = 0.82f),
            contentColor = palette.text,
        ) {
            Column(
                Modifier
                    .border(1.5.dp, palette.gradient, RoundedCornerShape(topStart = 18.dp, bottomStart = 18.dp))
                    .width(34.dp)
                    .padding(vertical = 18.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                shared.forEach { (_, icon, _) ->
                    Icon(painterResource(icon), null, Modifier.size(20.dp), tint = palette.danger)
                }
                Icon(painterResource(R.drawable.ic_panel), null, Modifier.size(22.dp))
            }
        }
    }
}

/** Pedidos que esperam resposta. Só quem está com o aparelho na mão pode aprovar. */
@Composable
private fun BoxScope.Requests(
    state: DeviceState,
    access: SensorAccess,
    offerCable: Boolean,
    controller: DeviceController,
    dismissCable: () -> Unit,
) = Column(
    Modifier.align(Alignment.TopCenter).safeDrawingPadding().padding(16.dp).widthIn(max = 460.dp),
    verticalArrangement = Arrangement.spacedBy(12.dp),
) {
    val palette = LocalPalette.current
    val outline = Modifier.border(1.5.dp, palette.gradient, RoundedCornerShape(20.dp))
        .semantics { liveRegion = LiveRegionMode.Assertive }
    state.approvals.forEach { feature ->
        val question = if (feature == Feature.Camera) R.string.ask_camera else R.string.ask_microphone
        Notice(stringResource(question, state.host), outline) {
            PrimaryButton(stringResource(R.string.allow), { access.answer(feature, true) })
            SecondaryButton(stringResource(R.string.refuse), { access.answer(feature, false) })
        }
    }
    val news = access.unannounced(state)
    if (news.isNotEmpty()) SensorsOn(news, access, outline)
    if (offerCable) {
        Notice(stringResource(R.string.ask_cable), outline) {
            PrimaryButton(stringResource(R.string.switch_to_cable), controller::connectCable)
            SecondaryButton(stringResource(R.string.not_now), dismissCable)
        }
    }
}

/** Câmera ou microfone que ligou sozinho. Some sem pedir resposta: a alça continua mostrando o que está ligado. */
@Composable
private fun SensorsOn(sensors: List<Feature>, access: SensorAccess, modifier: Modifier) {
    val text = when {
        sensors.size > 1 -> R.string.returned_both
        Feature.Camera in sensors -> R.string.returned_camera
        else -> R.string.returned_microphone
    }
    val limit = LocalAccessibilityManager.current
        ?.calculateRecommendedTimeoutMillis(NOTICE_MILLIS, containsText = true, containsControls = true) ?: NOTICE_MILLIS
    LaunchedEffect(sensors) {
        delay(limit)
        access.announced(sensors)
    }
    Notice(stringResource(text), modifier) {
        SecondaryButton(stringResource(R.string.turn_off), { sensors.forEach { access.set(it, false) } }, danger = true)
        SecondaryButton(stringResource(R.string.understood), { access.announced(sensors) })
    }
}

/** Painel de controles sobre a imagem. */
@Composable
private fun Panel(
    state: DeviceState,
    local: LocalControls,
    access: SensorAccess,
    controller: DeviceController,
    close: () -> Unit,
) {
    val palette = LocalPalette.current
    // Também o que está em pausa: parar é a garantia de que nada disso volta sozinho.
    val sharing = Feature.entries.any { it.sensitive && state.status(it).marked }
    Surface(
        Modifier.fillMaxHeight().widthIn(max = 380.dp).testTag("painel"),
        color = palette.window, contentColor = palette.text,
        shape = RoundedCornerShape(topStart = 28.dp, bottomStart = 28.dp),
    ) {
        Column(Modifier.safeDrawingPadding().padding(start = 24.dp, end = 16.dp, top = 20.dp, bottom = 16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(state.host, Modifier.semantics { heading() }, style = MaterialTheme.typography.titleLarge, maxLines = 1)
                    Text(
                        stringResource(if (state.usb) R.string.connected_cable else R.string.connected_network),
                        style = MaterialTheme.typography.bodyMedium, color = palette.muted,
                    )
                }
                GlyphButton(R.drawable.ic_close, stringResource(R.string.close), close)
            }
            Column(
                Modifier.weight(1f).scrolling(rememberScrollState()).padding(end = 8.dp),
                verticalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                Feature.entries.forEach { FeatureControl(it, state, local, access, controller) }
                PictureControls(state, local, controller)
            }
            // Sempre à vista, mesmo com a lista rolada.
            Column(Modifier.padding(top = 12.dp, end = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                SecondaryButton(
                    stringResource(R.string.stop_sharing), controller::stopSharing, Modifier.fillMaxWidth(),
                    enabled = sharing, danger = true,
                )
                SecondaryButton(stringResource(R.string.disconnect), controller::disconnect, Modifier.fillMaxWidth())
            }
        }
    }
}

/** Uma função: situação, botão e os ajustes que ela tem quando ligada. */
@Composable
private fun FeatureControl(
    feature: Feature,
    state: DeviceState,
    local: LocalControls,
    access: SensorAccess,
    controller: DeviceController,
) {
    val context = LocalContext.current
    val status = state.status(feature)
    val current = status.state
    val blocked = access.blocked == feature
    FeatureRow(
        nameOf(feature),
        if (blocked) stringResource(R.string.reason_android_denied) else statusOf(state, feature),
        checked = status.marked,
        enabled = current != FeatureState.Unavailable,
        onChange = { access.set(feature, it) },
        modifier = Modifier.testTag(feature.wire),
        paused = status.paused,
        alternatives = alternativesOf(state, feature),
    )
    // Uma falha não se resolve sozinha, e desligar para ligar de novo não seria óbvio.
    if (status.paused && status.reason in FAILURES) {
        QuietButton(stringResource(R.string.try_again), { access.set(feature, true) })
    }
    if (blocked) {
        QuietButton(stringResource(R.string.open_android_settings), {
            context.startActivity(
                Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", context.packageName, null)),
            )
        })
    }
    if (feature == Feature.Playback && current == FeatureState.On) Volume(local.volume, controller::setVolume)
    if (feature == Feature.Camera && current == FeatureState.On) CameraControls(state, local.lenses, controller)
}

/** Volume só deste aparelho. O mudo guarda a posição anterior para voltar a ela. */
@Composable
private fun Volume(volume: Float, change: (Float) -> Unit) {
    val label = stringResource(R.string.volume)
    var previous by remember { mutableFloatStateOf(1f) }
    val muted = volume == 0f
    Row(verticalAlignment = Alignment.CenterVertically) {
        GlyphButton(
            if (muted) R.drawable.ic_speaker_off else R.drawable.ic_speaker,
            stringResource(if (muted) R.string.unmute else R.string.mute),
            {
                if (!muted) previous = volume
                change(if (muted) previous else 0f)
            },
        )
        Slider(volume, change, Modifier.weight(1f).semantics { contentDescription = label })
    }
}

/** Lente e altura da imagem. */
@Composable
private fun CameraControls(state: DeviceState, lenses: Int, controller: DeviceController) =
    Column(Modifier.padding(bottom = 12.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
        if (lenses > 1) {
            Choice(
                stringResource(R.string.lens_title),
                listOf(true to stringResource(R.string.lens_front), false to stringResource(R.string.lens_back)),
                state.frontCamera, { controller.setCamera(it, state.cameraHeight) },
            )
        }
        Choice(
            stringResource(R.string.camera_quality_title),
            listOf(720 to stringResource(R.string.camera_720), 1080 to stringResource(R.string.camera_1080)),
            state.cameraHeight, { controller.setCamera(state.frontCamera, it) },
        )
    }

/** Prioridade entre nitidez e fluidez e trava de rotação. */
@Composable
private fun PictureControls(state: DeviceState, local: LocalControls, controller: DeviceController) {
    Choice(
        stringResource(R.string.profile_title),
        listOf(
            Profile.Automatic to stringResource(R.string.profile_automatic),
            Profile.Reading to stringResource(R.string.profile_reading),
            Profile.Fluidity to stringResource(R.string.profile_fluidity),
        ),
        state.profile, controller::setProfile, Modifier.padding(vertical = 10.dp),
    )
    FeatureRow(
        stringResource(R.string.rotation_lock), stringResource(R.string.rotation_lock_text),
        local.rotationLocked, enabled = true, controller::setRotationLocked,
    )
}
