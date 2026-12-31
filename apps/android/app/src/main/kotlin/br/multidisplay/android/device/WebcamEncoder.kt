package br.multidisplay.android.device

import android.hardware.camera2.CameraCharacteristics
import android.media.MediaCodec
import android.media.MediaCodecInfo.CodecCapabilities
import android.media.MediaCodecInfo.CodecProfileLevel
import android.media.MediaCodecInfo.EncoderCapabilities
import android.media.MediaFormat
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import android.view.Surface
import br.multidisplay.android.core.PixelSize
import br.multidisplay.android.core.Reason
import java.nio.ByteBuffer

/** Como a câmera deve funcionar, decidido pelo motor conforme a rede e a temperatura. */
internal data class CameraPlan(val epoch: Int, val size: PixelSize, val fps: Int, val bitrate: Int, val front: Boolean)

/** Codifica a câmera em H.264 a partir de uma superfície, sem que a imagem passe pela JVM. */
internal class WebcamEncoder(
    private val plan: CameraPlan,
    private val codecName: String?,
    private val deliver: (data: ByteBuffer, offset: Int, size: Int, capturedUs: Long, keyframe: Boolean, parameters: Boolean) -> Unit,
) : CameraUse {
    override val front get() = plan.front
    override val fps get() = plan.fps

    private val thread = HandlerThread("webcam")
    private var codec: MediaCodec? = null
    private var surface: Surface? = null

    @Synchronized
    override fun outputs(camera: CameraCharacteristics, broken: (Reason) -> Unit): List<Surface> {
        val size = camera.closestSize(plan.size) { getOutputSizes(MediaCodec::class.java) }
        thread.start()
        val encoder = codecName?.let(MediaCodec::createByCodecName)
            ?: MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
        codec = encoder
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            encoder.setCallback(Output(broken), Handler(thread.looper))
        } else {
            encoder.setCallback(Output(broken)) // avisa na thread da câmera, que é quem chama aqui
        }
        encoder.configure(format(encoder, size), null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
        return listOf(encoder.createInputSurface().also { surface = it }).also { encoder.start() }
    }

    fun setBitrate(bitsPerSecond: Int) = configure(MediaCodec.PARAMETER_KEY_VIDEO_BITRATE, bitsPerSecond)

    fun requestKeyframe() = configure(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0)

    @Synchronized
    override fun close() {
        codec?.release()
        codec = null
        surface?.release()
        thread.quit()
    }

    private fun configure(key: String, value: Int) = whileWorking {
        it.setParameters(Bundle().apply { putInt(key, value) })
    }

    /** Um codificador que acabou de falhar recusa tudo até ser fechado, e `onError` já cuida disso. */
    @Synchronized
    private fun whileWorking(action: (MediaCodec) -> Unit) {
        try {
            codec?.let(action)
        } catch (_: IllegalStateException) {
            // Sem este amparo, um ajuste nesse intervalo fecharia o aplicativo.
        }
    }

    /** H.264 de baixa latência, com taxa constante quando o codificador permite. */
    private fun format(encoder: MediaCodec, size: PixelSize): MediaFormat {
        val capabilities = encoder.codecInfo.getCapabilitiesForType(MediaFormat.MIMETYPE_VIDEO_AVC)
        val constant = capabilities.encoderCapabilities!!
            .isBitrateModeSupported(EncoderCapabilities.BITRATE_MODE_CBR)
        return MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, size.width, size.height).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, CodecCapabilities.COLOR_FormatSurface)
            setInteger(MediaFormat.KEY_FRAME_RATE, plan.fps)
            setInteger(MediaFormat.KEY_BIT_RATE, plan.bitrate)
            setInteger(
                MediaFormat.KEY_BITRATE_MODE,
                if (constant) EncoderCapabilities.BITRATE_MODE_CBR else EncoderCapabilities.BITRATE_MODE_VBR,
            )
            // Sem declarar, o padrão mudaria com a resolução e as cores mudariam junto com a qualidade.
            setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709)
            setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED)
            setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
            // Quadros de referência saem a pedido; o intervalo longo evita picos na rede.
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 10)
            // O Android recusa o perfil sem um nível. Antes do 7, recusa em muitos aparelhos até os dois juntos,
            // e o melhor é deixar a escolha com o codificador.
            val level = capabilities.profileLevels
                .filter { it.profile == CodecProfileLevel.AVCProfileBaseline }.maxOfOrNull { it.level }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N && level != null) {
                setInteger(MediaFormat.KEY_PROFILE, CodecProfileLevel.AVCProfileBaseline)
                // O nível 4 basta para 1080p a 30 imagens por segundo.
                setInteger(MediaFormat.KEY_LEVEL, minOf(level, CodecProfileLevel.AVCLevel4))
            }
            setInteger(MediaFormat.KEY_PRIORITY, 0)
            setInteger(MediaFormat.KEY_LATENCY, 1)
        }
    }

    private inner class Output(private val broken: (Reason) -> Unit) : MediaCodec.Callback() {
        // O aviso pode chegar depois do fechamento, quando o buffer já não existe.
        override fun onOutputBufferAvailable(codec: MediaCodec, index: Int, info: MediaCodec.BufferInfo) = whileWorking {
            val data = it.getOutputBuffer(index)
            if (data != null && info.size > 0) {
                deliver(
                    data, info.offset, info.size, monotonic(info.presentationTimeUs),
                    info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0,
                    info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0,
                )
            }
            it.releaseOutputBuffer(index, false)
        }

        override fun onInputBufferAvailable(codec: MediaCodec, index: Int) = Unit
        override fun onOutputFormatChanged(codec: MediaCodec, format: MediaFormat) = Unit

        override fun onError(codec: MediaCodec, error: MediaCodec.CodecException) = broken(Reason.Internal)
    }

    /** Alguns sensores contam o tempo com o aparelho suspenso; o motor usa o relógio que não conta. */
    private fun monotonic(sensorUs: Long): Long {
        val now = System.nanoTime() / 1000
        val suspended = SystemClock.elapsedRealtimeNanos() / 1000 - now
        return if (sensorUs > now) sensorUs - suspended else sensorUs
    }
}
