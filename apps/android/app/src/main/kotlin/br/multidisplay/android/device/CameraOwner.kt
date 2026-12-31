package br.multidisplay.android.device

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.ImageFormat
import android.hardware.camera2.CameraAccessException
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.hardware.camera2.params.StreamConfigurationMap
import android.media.MediaCodec
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.util.Range
import android.util.Size
import android.view.Surface
import br.multidisplay.android.core.PixelSize
import br.multidisplay.android.core.Reason
import br.multidisplay.android.core.service
import java.io.IOException
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException
import kotlin.math.abs
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.android.asCoroutineDispatcher
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.launch
import kotlinx.coroutines.suspendCancellableCoroutine

/** A câmera não abriu ou foi tomada. O motivo vai para a interface dos dois lados. */
internal class CameraFailure(val reason: Reason) : Exception()

/** Quem vai receber as imagens: o leitor de código ou o codificador da webcam. */
internal interface CameraUse : AutoCloseable {
    val front: Boolean
    val fps: Int

    /**
     * Prepara as superfícies de destino para uma câmera com estas características. `broken` encerra
     * o uso se o destino parar de funcionar, para a câmera não ficar ligada à toa.
     */
    fun outputs(camera: CameraCharacteristics, broken: (Reason) -> Unit): List<Surface>
}

/**
 * Único dono do sensor. Um uso novo só começa depois que o anterior soltou a câmera, para o leitor
 * de código e a webcam nunca disputarem o mesmo sensor.
 */
internal class CameraOwner(context: Context) {
    private val cameras = context.service<CameraManager>()
    private val handler = Handler(HandlerThread("camera").apply { start() }.looper)
    private val scope = CoroutineScope(SupervisorJob() + handler.asCoroutineDispatcher())
    private var current: Job? = null

    /** Substitui o uso atual. `failed` é chamado na thread da câmera se o sensor falhar. */
    @Synchronized
    fun start(use: CameraUse, failed: (Reason) -> Unit) {
        val previous = current
        current = scope.launch {
            previous?.cancelAndJoin()
            try {
                run(use)
            } catch (failure: CameraFailure) {
                failed(failure.reason)
            }
        }
    }

    /** Solta o sensor. A tarefa continua em `current` para o próximo uso esperar o fim dela. */
    @Synchronized
    fun stop() {
        current?.cancel()
    }

    /** Orientação de montagem do sensor, em graus. */
    fun orientation(front: Boolean): Int? = find(front)?.let { characteristics(it)[CameraCharacteristics.SENSOR_ORIENTATION] }

    /** Tamanho mais próximo do pedido em que a câmera entrega a imagem para ser lida pelo aplicativo. */
    fun readableSize(front: Boolean, wanted: PixelSize): PixelSize =
        find(front)?.let { id -> characteristics(id).closestSize(wanted) { getOutputSizes(ImageFormat.YUV_420_888) } } ?: wanted

    /** Só termina por cancelamento ou falha. */
    private suspend fun run(use: CameraUse): Nothing = use.use {
        val id = find(use.front) ?: throw CameraFailure(Reason.Unsupported)
        val characteristics = characteristics(id)
        // Preenchido quando algo toma a câmera em uso ou o destino das imagens falha.
        val lost = CompletableDeferred<Reason>()
        try {
            val device = open(id, lost)
            try {
                val outputs = use.outputs(characteristics) { lost.complete(it) }
                val session = configure(device, outputs)
                val request = device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD).apply {
                    outputs.forEach(::addTarget)
                    set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, frameRate(characteristics, use.fps))
                    set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO)
                }
                session.setRepeatingRequest(request.build(), null, handler)
                throw CameraFailure(lost.await())
            } finally {
                device.close()
            }
        } catch (canceled: CancellationException) {
            throw canceled // é também uma IllegalStateException e não pode cair abaixo
        } catch (error: CameraAccessException) {
            throw CameraFailure(reasonOf(error.reason))
        } catch (_: SecurityException) {
            throw CameraFailure(Reason.PermissionDenied)
        } catch (_: MediaCodec.CodecException) {
            throw CameraFailure(Reason.Unsupported)
        } catch (_: IllegalArgumentException) {
            throw CameraFailure(Reason.Unsupported) // o codificador recusou o formato
        } catch (_: IOException) {
            throw CameraFailure(Reason.Unsupported)
        } catch (_: IllegalStateException) {
            throw CameraFailure(Reason.SensorBusy) // a câmera fechou durante a configuração
        }
    }

    // A permissão é conferida pela interface; se for revogada, o sistema lança SecurityException.
    @SuppressLint("MissingPermission")
    private suspend fun open(id: String, lost: CompletableDeferred<Reason>): CameraDevice =
        suspendCancellableCoroutine { waiting ->
            val watcher = object : CameraDevice.StateCallback() {
                override fun onOpened(device: CameraDevice) {
                    if (waiting.isActive) waiting.resume(device) else device.close()
                }

                override fun onDisconnected(device: CameraDevice) = fail(device, Reason.SensorBusy)

                override fun onError(device: CameraDevice, error: Int) = fail(
                    device,
                    if (error == ERROR_CAMERA_DISABLED) Reason.PermissionDenied else Reason.SensorBusy,
                )

                private fun fail(device: CameraDevice, reason: Reason) {
                    device.close()
                    if (waiting.isActive) waiting.resumeWithException(CameraFailure(reason)) else lost.complete(reason)
                }
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                cameras.openCamera(id, { handler.post(it) }, watcher)
            } else {
                cameras.openCamera(id, watcher, handler)
            }
        }

    @Suppress("DEPRECATION") // a forma nova de abrir a sessão surgiu no Android 9
    private suspend fun configure(device: CameraDevice, outputs: List<Surface>): CameraCaptureSession =
        suspendCancellableCoroutine { waiting ->
            val watcher = object : CameraCaptureSession.StateCallback() {
                override fun onConfigured(session: CameraCaptureSession) = waiting.resume(session)
                override fun onConfigureFailed(session: CameraCaptureSession) =
                    waiting.resumeWithException(CameraFailure(Reason.Unsupported))
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                val targets = outputs.map { OutputConfiguration(it) }
                device.createCaptureSession(
                    SessionConfiguration(SessionConfiguration.SESSION_REGULAR, targets, { handler.post(it) }, watcher),
                )
            } else {
                device.createCaptureSession(outputs, watcher, handler)
            }
        }

    /** Primeira câmera voltada para o lado pedido. */
    private fun find(front: Boolean): String? {
        val facing = if (front) CameraCharacteristics.LENS_FACING_FRONT else CameraCharacteristics.LENS_FACING_BACK
        return try {
            cameras.cameraIdList.find { characteristics(it)[CameraCharacteristics.LENS_FACING] == facing }
        } catch (_: CameraAccessException) {
            null
        }
    }

    private fun characteristics(id: String) = cameras.getCameraCharacteristics(id)

    private fun reasonOf(cause: Int) = when (cause) {
        CameraAccessException.CAMERA_DISABLED -> Reason.PermissionDenied
        else -> Reason.SensorBusy
    }

    /** Ritmo constante quando existe: a exposição não pode alongar o intervalo entre quadros. */
    private fun frameRate(characteristics: CameraCharacteristics, fps: Int): Range<Int> =
        characteristics[CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES].orEmpty()
            .minWithOrNull(compareBy({ abs(it.upper - fps) }, { -it.lower })) ?: Range(fps, fps)
}

/** Tamanho oferecido pela câmera mais próximo do pedido, sem aumentar e sem mudar a proporção. */
internal fun closestSize(offered: List<PixelSize>, wanted: PixelSize): PixelSize? {
    val ratio = wanted.width.toDouble() / wanted.height
    val fitting = offered.filter { it.valid && it.width <= wanted.width && it.height <= wanted.height }
    return fitting.minWithOrNull(
        compareBy<PixelSize> { abs(it.width.toDouble() / it.height - ratio) > 0.02 }
            .thenByDescending { it.width * it.height },
    ) ?: offered.filter { it.valid }.minByOrNull { it.width * it.height }
}

/** O mesmo, entre os tamanhos desta câmera para um tipo de destino. */
internal fun CameraCharacteristics.closestSize(wanted: PixelSize, sizes: StreamConfigurationMap.() -> Array<Size>?): PixelSize {
    val offered = this[CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP]?.sizes().orEmpty()
    return closestSize(offered.map { PixelSize(it.width, it.height) }, wanted) ?: wanted
}

/**
 * Giro horário que deixa a imagem em pé. `display` é a rotação da tela em graus, no sentido usado
 * por `Display.getRotation()`.
 */
internal fun uprightRotation(sensor: Int, display: Int, front: Boolean): Int =
    if (front) (sensor + display) % 360 else (sensor - display + 360) % 360

/** Largura sobre altura da imagem depois de girada para ficar em pé. */
internal fun uprightRatio(size: PixelSize, rotation: Int): Float =
    if (rotation % 180 == 0) size.width.toFloat() / size.height else size.height.toFloat() / size.width
