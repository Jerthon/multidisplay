package br.multidisplay.android.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp

private val Pill = RoundedCornerShape(50)
private val PillPadding = PaddingValues(horizontal = 24.dp, vertical = 14.dp)

/** Rolagem com corte próprio: no Android 5.1, a do Compose deixa a lista por cima do que vem depois dela. */
fun Modifier.scrolling(state: ScrollState): Modifier = clipToBounds().verticalScroll(state)

/** Ação principal da tela. Deve haver no máximo uma por vez. */
@Composable
fun PrimaryButton(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, enabled: Boolean = true) {
    Button(onClick, modifier.heightIn(min = 52.dp), enabled = enabled, shape = Pill, contentPadding = PillPadding) {
        Text(text, style = MaterialTheme.typography.labelLarge, textAlign = TextAlign.Center)
    }
}

/** Ação alternativa. `danger` marca o que interrompe algo em uso. */
@Composable
fun SecondaryButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    danger: Boolean = false,
) {
    val palette = LocalPalette.current
    val color = if (danger) palette.danger else palette.accent
    OutlinedButton(
        onClick,
        modifier.heightIn(min = 52.dp),
        enabled = enabled,
        shape = Pill,
        border = BorderStroke(1.5.dp, if (enabled) color else palette.line),
        contentPadding = PillPadding,
        colors = ButtonDefaults.outlinedButtonColors(contentColor = color, disabledContentColor = palette.muted),
    ) {
        Text(text, style = MaterialTheme.typography.labelLarge, textAlign = TextAlign.Center)
    }
}

/** Ação discreta, no meio de um texto ou lista. */
@Composable
fun QuietButton(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, danger: Boolean = false) {
    val palette = LocalPalette.current
    TextButton(
        onClick,
        modifier.heightIn(min = 48.dp),
        shape = Pill,
        colors = ButtonDefaults.textButtonColors(contentColor = if (danger) palette.danger else palette.accent),
    ) {
        Text(text, style = MaterialTheme.typography.labelLarge)
    }
}

/** Botão só com ícone. A descrição é lida por leitores de tela. */
@Composable
fun GlyphButton(icon: Int, description: String, onClick: () -> Unit, modifier: Modifier = Modifier) {
    IconButton(onClick, modifier.size(48.dp)) {
        Icon(painterResource(icon), description, tint = LocalPalette.current.text)
    }
}

/**
 * Linha de uma função: nome, situação por extenso e chave. A linha inteira responde ao toque. `paused` tira a cor da
 * chave sem mudar a posição: marcada, mas parada por enquanto. `alternatives` são os textos que tomam sozinhos o lugar
 * de `status`.
 */
@Composable
fun FeatureRow(
    title: String,
    status: String,
    checked: Boolean,
    enabled: Boolean,
    onChange: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
    paused: Boolean = false,
    alternatives: List<String> = emptyList(),
) {
    val palette = LocalPalette.current
    Row(
        modifier
            .fillMaxWidth()
            .toggleable(checked, enabled = enabled, role = Role.Switch, onValueChange = onChange)
            .padding(vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleMedium, color = palette.text)
            // A altura já é a do maior deles: com a lista andando sozinha, o toque em uma chave cairia na vizinha.
            Box {
                alternatives.forEach {
                    Text(it, Modifier.alpha(0f).clearAndSetSemantics {}, style = MaterialTheme.typography.bodyMedium)
                }
                Text(status, style = MaterialTheme.typography.bodyMedium, color = palette.muted)
            }
        }
        Switch(
            checked,
            onCheckedChange = null, // a linha já responde; dois alvos confundiriam o leitor de tela
            enabled = enabled,
            colors = SwitchDefaults.colors(
                checkedTrackColor = if (paused) Color.Transparent else palette.accent,
                checkedThumbColor = if (paused) palette.accent else palette.accentInk,
                checkedBorderColor = palette.accent,
                uncheckedTrackColor = Color.Transparent,
                uncheckedThumbColor = palette.muted,
                uncheckedBorderColor = palette.muted,
            ),
        )
    }
}

/** Escolha única entre poucas opções, todas à vista. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun <T> Choice(title: String, options: List<Pair<T, String>>, selected: T, onSelect: (T) -> Unit, modifier: Modifier = Modifier) {
    val palette = LocalPalette.current
    Column(modifier, verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(title, style = MaterialTheme.typography.bodyMedium, color = palette.muted)
        FlowRow(
            Modifier.selectableGroup(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            options.forEach { (value, label) ->
                val chosen = value == selected
                Surface(
                    Modifier.selectable(chosen, role = Role.RadioButton) { onSelect(value) },
                    shape = Pill,
                    color = if (chosen) palette.accent else Color.Transparent,
                    contentColor = if (chosen) palette.accentInk else palette.text,
                    border = BorderStroke(1.dp, if (chosen) palette.accent else palette.line),
                ) {
                    Text(
                        label,
                        Modifier.heightIn(min = 48.dp).widthIn(min = 64.dp).padding(horizontal = 18.dp, vertical = 14.dp),
                        style = MaterialTheme.typography.labelLarge,
                        textAlign = TextAlign.Center,
                    )
                }
            }
        }
    }
}

/** Aviso ou pedido que precisa ser visto agora, com as respostas logo abaixo. */
@Composable
fun Notice(text: String, modifier: Modifier = Modifier, actions: (@Composable () -> Unit)? = null) {
    val palette = LocalPalette.current
    Surface(modifier.fillMaxWidth(), shape = RoundedCornerShape(20.dp), color = palette.surface, contentColor = palette.text) {
        Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
            Text(text, style = MaterialTheme.typography.bodyLarge)
            if (actions != null) {
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) { actions() }
            }
        }
    }
}
