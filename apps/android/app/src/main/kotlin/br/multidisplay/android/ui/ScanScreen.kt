package br.multidisplay.android.ui

import android.content.Intent
import android.net.Uri
import android.provider.Settings
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.RoundRect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.geometry.toRect
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.compose.LifecycleResumeEffect
import br.multidisplay.android.R
import br.multidisplay.android.core.DeviceController
import br.multidisplay.android.core.PixelSize
import br.multidisplay.android.core.Reason
import br.multidisplay.android.device.SensorPermission

/** Lê o QR Code do computador. A câmera só abre aqui e fecha ao sair. */
@Composable
fun ScanScreen(controller: DeviceController, close: () -> Unit) {
    val context = LocalContext.current
    var granted by remember { mutableStateOf(SensorPermission.granted(context, SensorPermission.CAMERA)) }
    var problem by remember { mutableStateOf<Reason?>(null) }
    var foreign by remember { mutableStateOf(false) }
    val permission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {
        granted = it
        if (!it) problem = Reason.PermissionDenied
    }
    LaunchedEffect(Unit) { if (!granted) permission.launch(SensorPermission.CAMERA) }
    // Quem liberou a câmera nos ajustes do Android volta direto para o leitor.
    LifecycleResumeEffect(context) {
        if (!granted && SensorPermission.granted(context, SensorPermission.CAMERA)) {
            granted = true
            problem = null
        }
        onPauseOrDispose {}
    }
    BackHandler(onBack = close)

    Box(Modifier.fillMaxSize().safeDrawingPadding()) {
        Column(
            Modifier.fillMaxSize().padding(24.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(16.dp, Alignment.CenterVertically),
        ) {
            Text(
                stringResource(R.string.scan_title), Modifier.semantics { heading() },
                style = MaterialTheme.typography.headlineMedium, color = LocalPalette.current.text,
            )
            val message = when {
                problem == Reason.PermissionDenied -> stringResource(R.string.scan_no_permission)
                problem != null -> explain(problem!!)
                foreign -> stringResource(R.string.scan_foreign)
                else -> null
            }
            Text(
                message ?: stringResource(R.string.scan_text),
                Modifier.widthIn(max = 480.dp).semantics { liveRegion = LiveRegionMode.Polite },
                style = MaterialTheme.typography.bodyLarge, color = LocalPalette.current.muted,
            )
            if (granted && problem == null) {
                // A configuração muda quando o aparelho gira e refaz a conta.
                val rotation = LocalConfiguration.current.let { LocalView.current.display?.rotation ?: 0 } * 90
                Viewfinder(controller.scannerSize, controller.scannerRatio(rotation), Modifier.weight(1f, fill = false)) { surface ->
                    if (surface == null) {
                        controller.stopScanner()
                    } else {
                        controller.startScanner(
                            surface,
                            // Sai na hora: uma recusa rápida volta ao repouso antes que a tela perceba a
                            // mudança de fase, e quem explica o motivo é a tela inicial.
                            found = { text -> if (controller.connectInvite(text)) close() else foreign = true },
                            failed = { problem = it },
                        )
                    }
                }
            } else if (problem == Reason.PermissionDenied) {
                SecondaryButton(stringResource(R.string.open_android_settings), {
                    context.startActivity(
                        Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", context.packageName, null)),
                    )
                })
            }
        }
        GlyphButton(
            R.drawable.ic_close, stringResource(R.string.close), close,
            Modifier.align(Alignment.TopEnd).padding(8.dp),
        )
    }
    DisposableEffect(Unit) { onDispose { controller.stopScanner() } }
}

/** Visor com a moldura da tela do logotipo. `attach` recebe nulo quando a superfície acaba. */
@Composable
private fun Viewfinder(
    picture: PixelSize,
    ratio: Float,
    modifier: Modifier,
    attach: (Surface?) -> Unit,
) = BoxWithConstraints(modifier) {
    val palette = LocalPalette.current
    Box(Modifier.aspectRatio(ratio, matchHeightConstraintsFirst = maxWidth / maxHeight > ratio)) {
        AndroidView(
            factory = { context ->
                SurfaceView(context).apply {
                    holder.setFixedSize(picture.width, picture.height)
                    holder.addCallback(object : SurfaceHolder.Callback {
                        override fun surfaceCreated(holder: SurfaceHolder) = Unit
                        override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) =
                            attach(holder.surface)
                        override fun surfaceDestroyed(holder: SurfaceHolder) = attach(null)
                    })
                }
            },
            // No Android 5.1, a superfície apaga tudo o que alcança ao abrir espaço para si na janela.
            modifier = Modifier.fillMaxSize().clipToBounds(),
        )
        // A superfície da câmera é retangular; os cantos são cobertos com a cor do fundo.
        Canvas(Modifier.fillMaxSize()) {
            val stroke = 8.dp.toPx()
            val radius = CornerRadius(28.dp.toPx())
            val corners = Path().apply {
                fillType = PathFillType.EvenOdd
                addRect(size.toRect())
                addRoundRect(RoundRect(size.toRect(), radius))
            }
            drawPath(corners, palette.window)
            drawRoundRect(
                palette.gradient,
                topLeft = Offset(stroke / 2, stroke / 2),
                size = Size(size.width - stroke, size.height - stroke),
                cornerRadius = CornerRadius(radius.x - stroke / 2),
                style = Stroke(stroke),
            )
        }
    }
}
