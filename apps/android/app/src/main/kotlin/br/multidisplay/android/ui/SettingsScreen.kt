package br.multidisplay.android.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import br.multidisplay.android.BuildConfig
import br.multidisplay.android.R
import br.multidisplay.android.core.Feature
import br.multidisplay.android.core.TrustedHost

/** Ajustes do aparelho: nome, computadores pareados e licenças. */
@Composable
fun SettingsScreen(
    name: String,
    paired: List<TrustedHost>,
    rename: (String) -> Unit,
    askAgain: (TrustedHost) -> Unit,
    forget: (TrustedHost) -> Unit,
    close: () -> Unit,
) {
    val palette = LocalPalette.current
    var licenses by rememberFlag()
    BackHandler(onBack = close)
    Box(Modifier.fillMaxSize().safeDrawingPadding(), contentAlignment = Alignment.TopCenter) {
        Column(
            Modifier.widthIn(max = 600.dp).fillMaxWidth().scrolling(rememberScrollState())
                .padding(horizontal = 24.dp, vertical = 12.dp),
            verticalArrangement = Arrangement.spacedBy(28.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                GlyphButton(R.drawable.ic_back, stringResource(R.string.back), close)
                Text(
                    stringResource(R.string.settings), Modifier.semantics { heading() },
                    style = MaterialTheme.typography.headlineMedium, color = palette.text,
                )
            }
            Section(stringResource(R.string.name_title), stringResource(R.string.name_text)) { NameField(name, rename) }
            Section(
                stringResource(R.string.paired_computers),
                if (paired.isEmpty()) stringResource(R.string.paired_none) else null,
            ) {
                paired.forEach { host -> Paired(host, { askAgain(host) }) { forget(host) } }
            }
            Section(stringResource(R.string.about), stringResource(R.string.about_privacy)) {
                Text(
                    stringResource(R.string.about_version, BuildConfig.VERSION_NAME),
                    style = MaterialTheme.typography.bodyMedium, color = palette.muted,
                )
                QuietButton(stringResource(R.string.licenses), { licenses = true })
            }
        }
    }
    if (licenses) LicensesDialog { licenses = false }
}

/** Título, explicação e conteúdo de um ajuste. */
@Composable
private fun Section(title: String, text: String?, content: @Composable () -> Unit) {
    val palette = LocalPalette.current
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(title, Modifier.semantics { heading() }, style = MaterialTheme.typography.titleLarge, color = palette.text)
        text?.let { Text(it, style = MaterialTheme.typography.bodyLarge, color = palette.muted) }
        content()
    }
}

/** Nome mostrado no computador. Só vale depois de salvar. */
@Composable
private fun NameField(name: String, rename: (String) -> Unit) {
    var typed by rememberSaveable(name) { mutableStateOf(name) }
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        OutlinedTextField(
            typed, { typed = it.take(MAX_NAME) }, Modifier.weight(1f).testTag("nome"),
            singleLine = true, label = { Text(stringResource(R.string.name_title)) },
        )
        PrimaryButton(
            stringResource(R.string.save), { rename(typed.trim()) },
            enabled = typed.isNotBlank() && typed.trim() != name,
        )
    }
}

/**
 * Um computador e o que ele pode ligar sem perguntar. Esquecer pede confirmação no próprio lugar, porque encerra a
 * sessão e não tem volta.
 */
@Composable
private fun Paired(host: TrustedHost, askAgain: () -> Unit, forget: () -> Unit) {
    val palette = LocalPalette.current
    // Atada ao computador: na linha, a confirmação passaria para o próximo quando este saísse da lista.
    var confirming by remember(host.id) { mutableStateOf(false) }
    Column {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(
                host.name, Modifier.weight(1f), style = MaterialTheme.typography.titleMedium, color = palette.text,
                maxLines = 1, overflow = TextOverflow.Ellipsis,
            )
            if (!confirming) QuietButton(stringResource(R.string.forget), { confirming = true }, danger = true)
        }
        if (!confirming && host.allowed.isNotEmpty()) {
            val allowed = when {
                host.allowed.size > 1 -> R.string.paired_allows_both
                Feature.Camera in host.allowed -> R.string.paired_allows_camera
                else -> R.string.paired_allows_microphone
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    stringResource(allowed), Modifier.weight(1f),
                    style = MaterialTheme.typography.bodyMedium, color = palette.muted,
                )
                QuietButton(stringResource(R.string.ask_again), askAgain)
            }
        }
        if (confirming) {
            Notice(stringResource(R.string.forget_confirm, host.name)) {
                SecondaryButton(stringResource(R.string.forget), forget, danger = true)
                SecondaryButton(stringResource(R.string.keep), { confirming = false })
            }
        }
    }
}

/** Textos das licenças que acompanham o aplicativo. */
@Composable
private fun LicensesDialog(dismiss: () -> Unit) {
    val resources = LocalView.current.resources
    val text = remember { resources.openRawResource(R.raw.licencas).bufferedReader().use { it.readText() } }
    AlertDialog(
        onDismissRequest = dismiss,
        title = { Text(stringResource(R.string.licenses), style = MaterialTheme.typography.titleLarge) },
        text = {
            SelectionContainer(Modifier.scrolling(rememberScrollState())) {
                Text(text, style = MaterialTheme.typography.bodyMedium)
            }
        },
        confirmButton = { QuietButton(stringResource(R.string.close), dismiss) },
    )
}

/** Limite do protocolo para nomes; o motor remove caracteres de controle. */
private const val MAX_NAME = 40
