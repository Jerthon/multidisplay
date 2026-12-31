package br.multidisplay.android.ui

import androidx.compose.animation.AnimatedContent
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import br.multidisplay.android.R
import br.multidisplay.android.core.DeviceState
import br.multidisplay.android.core.Phase
import br.multidisplay.android.core.TrustedHost
import br.multidisplay.android.device.NearbyHost

/** Caminhos que a pessoa pode tomar a partir da tela inicial. */
data class HomeActions(
    val scan: () -> Unit,
    val settings: () -> Unit,
    val connectCable: () -> Unit,
    val connectNearby: (NearbyHost) -> Unit,
    val connectPaired: (TrustedHost) -> Unit,
    /** Falso quando o endereço não serve. */
    val connectAddress: (String) -> Boolean,
    val answerPairing: (Boolean) -> Unit,
    val cancel: () -> Unit,
)

/** Tela inicial: como conectar, o andamento e a conferência do número. */
@Composable
fun HomeScreen(
    state: DeviceState,
    device: String,
    cable: Boolean,
    nearby: List<NearbyHost>,
    paired: List<TrustedHost>,
    actions: HomeActions,
) {
    val stage = when (state.phase) {
        Phase.Idle -> DeskStage.Apart
        Phase.Connected -> DeskStage.Joined
        else -> DeskStage.Approaching
    }
    // Parado, o nome guardado seria o do último computador, e não o do próximo.
    val known = if (state.phase == Phase.Idle) "" else state.host
    val computer = known.ifEmpty { stringResource(R.string.computer) }
    BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding()) {
        val wide = maxWidth > 600.dp && maxWidth > maxHeight
        val tall = maxHeight > 600.dp
        Column(Modifier.fillMaxSize()) {
            Row(
                Modifier.fillMaxWidth().padding(start = 24.dp, end = 12.dp, top = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                Image(painterResource(R.drawable.logo), stringResource(R.string.app_name))
                GlyphButton(R.drawable.ic_settings, stringResource(R.string.settings), actions.settings)
            }
            if (wide) {
                Row(Modifier.fillMaxSize()) {
                    Desk(stage, computer, device, Modifier.weight(1.1f).fillMaxHeight().padding(32.dp))
                    // Mais baixo só onde sobra altura, para ficar ao lado da mesa. A folga é fixa: se o
                    // texto fosse centralizado, um computador novo na lista moveria o botão sob o dedo.
                    val top = if (tall) 112.dp else 16.dp
                    Conversation(state, cable, nearby, paired, actions, top, Modifier.weight(1f).fillMaxHeight())
                }
            } else {
                Desk(stage, computer, device, Modifier.fillMaxWidth().height(190.dp).padding(horizontal = 24.dp, vertical = 16.dp))
                Conversation(state, cable, nearby, paired, actions, 16.dp, Modifier.fillMaxSize())
            }
        }
    }
}

/** Troca de assunto conforme a conexão avança, sempre no mesmo lugar da tela. */
@Composable
private fun Conversation(
    state: DeviceState,
    cable: Boolean,
    nearby: List<NearbyHost>,
    paired: List<TrustedHost>,
    actions: HomeActions,
    top: Dp,
    modifier: Modifier,
) = AnimatedContent(state.phase, modifier, label = "etapa") { phase ->
    Box(Modifier.fillMaxSize(), contentAlignment = Alignment.TopCenter) {
        Column(
            Modifier
                .widthIn(max = 520.dp)
                .fillMaxWidth()
                .scrolling(rememberScrollState())
                .padding(start = 24.dp, end = 24.dp, top = top, bottom = 16.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            when (phase) {
                Phase.Idle -> Choices(state, cable, nearby, paired, actions)
                Phase.ComparingCode -> Comparison(state, actions.answerPairing)
                Phase.AwaitingHost -> Progress(
                    stringResource(R.string.awaiting_title), stringResource(R.string.awaiting_text), actions.cancel,
                )
                else -> Progress(
                    stringResource(R.string.connecting_title), stringResource(R.string.connecting_text), actions.cancel,
                )
            }
        }
    }
}

@Composable
private fun Title(text: String) = Text(
    text, Modifier.semantics { heading() },
    style = MaterialTheme.typography.headlineMedium, color = LocalPalette.current.text,
)

@Composable
private fun Body(text: String) =
    Text(text, style = MaterialTheme.typography.bodyLarge, color = LocalPalette.current.muted)

/** Caminhos para conectar, do mais simples ao mais manual. */
@Composable
private fun ColumnScope.Choices(
    state: DeviceState,
    cable: Boolean,
    nearby: List<NearbyHost>,
    paired: List<TrustedHost>,
    actions: HomeActions,
) {
    var typing by rememberSaveable { mutableStateOf(false) }
    Title(stringResource(R.string.home_title))
    Body(stringResource(R.string.home_intro))
    explainEnding(state.reason)?.let { Notice(it, Modifier.semantics { liveRegion = LiveRegionMode.Polite }) }

    // O cabo é o caminho mais estável: quando está pronto, vira a ação principal.
    if (cable) {
        Body(stringResource(R.string.cable_ready))
        PrimaryButton(stringResource(R.string.connect_cable), actions.connectCable, Modifier.fillMaxWidth())
        SecondaryButton(stringResource(R.string.scan_code), actions.scan, Modifier.fillMaxWidth())
    } else {
        PrimaryButton(stringResource(R.string.scan_code), actions.scan, Modifier.fillMaxWidth())
    }
    if (paired.isNotEmpty()) {
        Computers(
            stringResource(R.string.paired_title), paired.map { it.name to { actions.connectPaired(it) } },
            stringResource(R.string.paired_text),
        )
    }
    if (nearby.isNotEmpty()) {
        Computers(stringResource(R.string.nearby_title), nearby.map { it.name to { actions.connectNearby(it) } })
    }
    QuietButton(stringResource(R.string.type_address), { typing = true }, Modifier.align(Alignment.CenterHorizontally))
    if (typing) AddressDialog(actions.connectAddress) { typing = false }
}

/** Lista de computadores, pareados ou achados na rede. */
@Composable
private fun Computers(title: String, items: List<Pair<String, () -> Unit>>, note: String? = null) {
    val palette = LocalPalette.current
    Column(Modifier.fillMaxWidth().padding(top = 8.dp)) {
        Text(
            title, Modifier.semantics { heading() },
            style = MaterialTheme.typography.bodyMedium, color = palette.muted,
        )
        items.forEach { (name, connect) ->
            Row(
                Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Text(
                    name, Modifier.weight(1f),
                    style = MaterialTheme.typography.titleMedium, color = palette.text,
                    maxLines = 1, overflow = TextOverflow.Ellipsis,
                )
                QuietButton(stringResource(R.string.connect), connect)
            }
        }
        note?.let { Text(it, style = MaterialTheme.typography.bodyMedium, color = palette.muted) }
    }
}

/** Espera com explicação e saída. */
@Composable
private fun ColumnScope.Progress(title: String, text: String, cancel: () -> Unit) {
    Title(title)
    Body(text)
    SecondaryButton(stringResource(R.string.cancel), cancel, Modifier.align(Alignment.Start).padding(top = 8.dp))
}

/** Os dois lados mostram o mesmo número; só a pessoa pode dizer se ele confere. */
@Composable
private fun Comparison(state: DeviceState, answer: (Boolean) -> Unit) {
    val palette = LocalPalette.current
    Title(stringResource(R.string.compare_title, state.host))
    Text(
        state.code.chunked(3).joinToString(" "),
        // Lido dígito a dígito, como a pessoa vai conferir na outra tela.
        Modifier.testTag("codigo").semantics { contentDescription = state.code.toList().joinToString(" ") },
        style = MaterialTheme.typography.headlineMedium.copy(fontSize = 52.sp, lineHeight = 60.sp, letterSpacing = 1.sp),
        color = palette.accent,
    )
    Body(stringResource(R.string.compare_text))
    Row(horizontalArrangement = Arrangement.spacedBy(12.dp), modifier = Modifier.padding(top = 8.dp)) {
        PrimaryButton(stringResource(R.string.compare_same), { answer(true) })
        SecondaryButton(stringResource(R.string.refuse), { answer(false) })
    }
}

/** Endereço digitado, para redes em que a busca não funciona. */
@Composable
private fun AddressDialog(connect: (String) -> Boolean, dismiss: () -> Unit) {
    var address by rememberSaveable { mutableStateOf("") }
    var invalid by rememberSaveable { mutableStateOf(false) }
    val submit = {
        if (connect(withDefaultPort(address))) dismiss() else invalid = true
    }
    AlertDialog(
        onDismissRequest = dismiss,
        title = { Text(stringResource(R.string.address_title), style = MaterialTheme.typography.titleLarge) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Body(stringResource(R.string.address_text))
                OutlinedTextField(
                    address,
                    onValueChange = {
                        address = it.take(MAX_ADDRESS)
                        invalid = false
                    },
                    Modifier.fillMaxWidth().testTag("endereco"),
                    singleLine = true,
                    isError = invalid,
                    label = { Text(stringResource(R.string.address_title)) },
                    placeholder = { Text(stringResource(R.string.address_example)) },
                    supportingText = if (invalid) ({ Text(stringResource(R.string.address_invalid)) }) else null,
                    keyboardOptions = KeyboardOptions(
                        autoCorrectEnabled = false, keyboardType = KeyboardType.Uri, imeAction = ImeAction.Go,
                    ),
                    keyboardActions = KeyboardActions(onGo = { submit() }),
                )
            }
        },
        confirmButton = { PrimaryButton(stringResource(R.string.connect), submit, enabled = address.isNotBlank()) },
        dismissButton = { QuietButton(stringResource(R.string.cancel), dismiss) },
    )
}

/** Porta fixa do MultiDisplay Host, para a pessoa digitar só o endereço. */
private const val DEFAULT_PORT = 47800
private const val MAX_ADDRESS = 64

internal fun withDefaultPort(typed: String): String {
    val address = typed.trim()
    return if (':' in address) address else "$address:$DEFAULT_PORT"
}
