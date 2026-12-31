package br.multidisplay.android.ui

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.min

/** Quão perto o aparelho está de virar uma tela do computador. */
enum class DeskStage { Apart, Approaching, Joined }

/**
 * A mesa vista do aparelho: as duas telas do logotipo, afastadas enquanto não há conexão. Ao
 * conectar, a deste aparelho ganha cor e encosta na do computador.
 */
@Composable
fun Desk(stage: DeskStage, computer: String, device: String, modifier: Modifier = Modifier) {
    val palette = LocalPalette.current
    val approach by animateFloatAsState(
        when (stage) {
            DeskStage.Apart -> 0f
            DeskStage.Approaching -> 0.6f
            DeskStage.Joined -> 1f
        },
        tween(durationMillis = 420),
        label = "aproximação",
    )
    // O desenho repete o que o texto da tela já diz; o leitor de tela não precisa dele.
    BoxWithConstraints(modifier.clearAndSetSemantics {}, contentAlignment = Alignment.Center) {
        val unit = min(maxWidth / 30, maxHeight / 12)
        val gap = unit * (3.2f - 2.4f * approach)
        val monitor = Frame(unit * 14, unit * 9)
        val tablet = Frame(unit * 9.5f, unit * 6.5f)
        val left = -(gap + tablet.width) / 2
        Screen(
            Modifier.offset(x = left).size(monitor.width, monitor.height),
            SolidColor(palette.frame), unit, computer,
        )
        val lit = if (stage == DeskStage.Apart) SolidColor(palette.line) else palette.gradient
        Screen(
            Modifier.offset(x = left + (monitor.width + tablet.width) / 2 + gap).size(tablet.width, tablet.height),
            lit, unit, device,
        )
    }
}

private class Frame(val width: Dp, val height: Dp)

/** Uma das telas do desenho, com o nome no centro. */
@Composable
private fun Screen(modifier: Modifier, frame: Brush, unit: Dp, label: String) {
    val palette = LocalPalette.current
    Box(modifier, contentAlignment = Alignment.Center) {
        // Mesma proporção entre traço e canto usada no logotipo.
        val stroke = unit * 0.62f
        Canvas(Modifier.matchParentSize()) {
            val width = stroke.toPx()
            drawRoundRect(
                frame,
                topLeft = Offset(width / 2, width / 2),
                size = Size(size.width - width, size.height - width),
                cornerRadius = CornerRadius(unit.toPx() * 1.1f),
                style = Stroke(width),
            )
        }
        Text(
            label,
            Modifier.padding(stroke + 6.dp),
            color = palette.text,
            style = MaterialTheme.typography.bodyMedium,
            textAlign = TextAlign.Center,
            maxLines = 2,
        )
    }
}
