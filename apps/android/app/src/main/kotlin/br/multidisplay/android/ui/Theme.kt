package br.multidisplay.android.ui

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import br.multidisplay.android.R

/** Cores da marca MultiDisplay, tiradas do logotipo. As mesmas da janela do computador. */
@Immutable
data class Palette(
    val window: Color,
    val surface: Color,
    val line: Color,
    val text: Color,
    val muted: Color,
    val accent: Color,
    val accentInk: Color,
    val danger: Color,
    val frame: Color,
    val gradientStart: Color,
    val gradientEnd: Color,
) {
    val gradient get() = Brush.horizontalGradient(listOf(gradientStart, gradientEnd))
}

private val Navy = Color(0xFF071938)

private val LightPalette = Palette(
    window = Color.White,
    surface = Color(0xFFF1F6FC),
    line = Color(0xFFCBD7E6),
    text = Navy,
    muted = Color(0xFF4A5C78),
    accent = Color(0xFF0A56E8),
    accentInk = Color.White,
    danger = Color(0xFFB3261E),
    frame = Navy,
    gradientStart = Color(0xFF075BFF),
    gradientEnd = Color(0xFF00C7EA),
)

private val DarkPalette = Palette(
    window = Navy,
    surface = Color(0xFF0D2347),
    line = Color(0xFF2A4675),
    text = Color(0xFFF4F8FF),
    muted = Color(0xFFAFC0DB),
    accent = Color(0xFF5CC0FF),
    accentInk = Navy,
    danger = Color(0xFFFF9A8F),
    frame = Color.White,
    gradientStart = Color(0xFF0085FF),
    gradientEnd = Color(0xFF00E6FB),
)

val LocalPalette = staticCompositionLocalOf { LightPalette }

/** Montserrat acompanha o desenho das letras do logotipo; o texto corrido usa a fonte do sistema. */
private val Heading = FontFamily(Font(R.font.montserrat_bold, FontWeight.Bold))

private val Letters = Typography(
    headlineMedium = TextStyle(fontFamily = Heading, fontWeight = FontWeight.Bold, fontSize = 26.sp, lineHeight = 32.sp),
    titleLarge = TextStyle(fontFamily = Heading, fontWeight = FontWeight.Bold, fontSize = 20.sp, lineHeight = 26.sp),
    titleMedium = TextStyle(fontWeight = FontWeight.SemiBold, fontSize = 16.sp, lineHeight = 22.sp),
    bodyLarge = TextStyle(fontSize = 16.sp, lineHeight = 24.sp),
    bodyMedium = TextStyle(fontSize = 14.sp, lineHeight = 20.sp),
    labelLarge = TextStyle(fontWeight = FontWeight.SemiBold, fontSize = 15.sp, lineHeight = 20.sp),
)

/** `dark` fica fixo na sessão: sobre a imagem do computador, um painel claro ofuscaria. */
@Composable
fun MultiDisplayTheme(dark: Boolean = isSystemInDarkTheme(), content: @Composable () -> Unit) {
    val palette = if (dark) DarkPalette else LightPalette
    val base = if (dark) darkColorScheme() else lightColorScheme()
    val colors = base.copy(
        primary = palette.accent,
        onPrimary = palette.accentInk,
        background = palette.window,
        onBackground = palette.text,
        surface = palette.window,
        onSurface = palette.text,
        surfaceVariant = palette.surface,
        onSurfaceVariant = palette.muted,
        surfaceContainerHigh = palette.window,
        surfaceContainerHighest = palette.surface,
        outline = palette.line,
        error = palette.danger,
    )
    CompositionLocalProvider(LocalPalette provides palette) {
        MaterialTheme(colorScheme = colors, typography = Letters, content = content)
    }
}
