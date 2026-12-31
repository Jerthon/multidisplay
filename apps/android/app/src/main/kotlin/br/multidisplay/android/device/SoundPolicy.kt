package br.multidisplay.android.device

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.AudioRecordingConfiguration
import android.media.audiofx.AcousticEchoCanceler
import android.os.Build
import android.os.Handler
import android.os.Looper
import androidx.annotation.RequiresApi
import br.multidisplay.android.core.service

/** De quanto em quanto tempo se confere se uma ligação começou. */
private const val CALL_CHECK_MS = 250L

/** Convivência com o resto do Android: vez de tocar, eco e disputa pelo microfone. Somente na thread principal. */
internal class SoundPolicy(
    context: Context,
    private val paused: (Boolean) -> Unit,
    private val playbackLost: () -> Unit,
    private val microphoneTaken: () -> Unit,
) {
    private val audio = context.service<AudioManager>()
    private val handler = Handler(Looper.getMainLooper())
    private var playing = false
    private var capturing = false
    private var capture: Int? = null
    private var echoCanceler: AcousticEchoCanceler? = null

    private val turnChanged = AudioManager.OnAudioFocusChangeListener { change ->
        when (change) {
            AudioManager.AUDIOFOCUS_GAIN -> paused(false)
            AudioManager.AUDIOFOCUS_LOSS_TRANSIENT -> paused(true)
            AudioManager.AUDIOFOCUS_LOSS -> playbackLost()
        }
    }

    /** O Android 8 ou mais novo recebe a vez de volta pelo mesmo pedido que a conseguiu. */
    private var turn: AudioFocusRequest? = null

    /**
     * Na versão para aparelhos antigos, ninguém diz qual captura é a nossa nem que ela foi calada. Resta perguntar se há
     * uma ligação: a conversa dela não pode seguir para o computador.
     */
    private val watchCalls = object : Runnable {
        override fun run() {
            if (capture != null) return
            if (audio.mode >= AudioManager.MODE_IN_CALL) microphoneTaken() else handler.postDelayed(this, CALL_CHECK_MS)
        }
    }

    init {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val recordings = object : AudioManager.AudioRecordingCallback() {
                override fun onRecordingConfigChanged(configs: List<AudioRecordingConfiguration>) =
                    yieldIfSilenced(configs)
            }
            audio.registerAudioRecordingCallback(recordings, handler)
        }
    }

    fun apply(playback: Boolean, microphone: Boolean) {
        if (playback != playing) {
            playing = playback
            if (playback) {
                requestTurn()
            } else {
                giveTurnBack()
                paused(false)
            }
        }
        if (microphone != capturing) {
            capturing = microphone
            if (microphone) {
                handler.postDelayed(watchCalls, CALL_CHECK_MS)
            } else {
                handler.removeCallbacks(watchCalls)
                echoCanceler?.release()
                echoCanceler = null
                capture = null
            }
        }
    }

    @RequiresApi(Build.VERSION_CODES.O)
    private fun newTurn() = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
        .setAudioAttributes(
            AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
                .build(),
        )
        .setOnAudioFocusChangeListener(turnChanged, handler)
        .setAcceptsDelayedFocusGain(true)
        .build()

    /** Durante uma ligação a vez fica prometida, e o Android avisa quando ela chegar. Até o 7, ele só a nega. */
    private fun requestTurn() {
        @Suppress("DEPRECATION")
        val answer = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            audio.requestAudioFocus(newTurn().also { turn = it })
        } else {
            audio.requestAudioFocus(turnChanged, AudioManager.STREAM_MUSIC, AudioManager.AUDIOFOCUS_GAIN)
        }
        when (answer) {
            AudioManager.AUDIOFOCUS_REQUEST_GRANTED -> paused(false)
            AudioManager.AUDIOFOCUS_REQUEST_DELAYED -> paused(true)
            else -> playbackLost()
        }
    }

    private fun giveTurnBack() {
        @Suppress("DEPRECATION")
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            turn?.let(audio::abandonAudioFocusRequest)
        } else {
            audio.abandonAudioFocus(turnChanged)
        }
    }

    /** Uma ligação ou outro aplicativo assumiu a entrada: o Android passa a entregar silêncio. */
    @RequiresApi(Build.VERSION_CODES.Q)
    private fun yieldIfSilenced(configs: List<AudioRecordingConfiguration>) {
        if (configs.any { it.clientAudioSessionId == capture && it.isClientSilenced }) microphoneTaken()
    }

    /** Liga o cancelador de eco do aparelho, que usa o som do alto-falante como referência. */
    @RequiresApi(Build.VERSION_CODES.Q)
    fun microphoneOpened(session: Int) {
        capture = session
        // Uma captura que já nasce silenciada pode ter sido avisada antes de ser conhecida aqui.
        yieldIfSilenced(audio.activeRecordingConfigurations)
        echoCanceler?.release()
        echoCanceler = if (AcousticEchoCanceler.isAvailable()) AcousticEchoCanceler.create(session) else null
        echoCanceler?.enabled = true
    }
}
