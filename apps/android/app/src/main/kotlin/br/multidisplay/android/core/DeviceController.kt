package br.multidisplay.android.core

import android.content.Context
import android.os.Build
import android.os.PowerManager
import android.util.AtomicFile
import android.util.Log
import android.view.Surface
import br.multidisplay.android.BuildConfig
import br.multidisplay.android.device.CameraOwner
import br.multidisplay.android.device.CameraPlan
import br.multidisplay.android.device.CodeScanner
import br.multidisplay.android.device.HostDiscovery
import br.multidisplay.android.device.LocalNetwork
import br.multidisplay.android.device.MediaAbilities
import br.multidisplay.android.device.SensorPermission
import br.multidisplay.android.device.SoundPolicy
import br.multidisplay.android.device.UsbCable
import br.multidisplay.android.device.WebcamEncoder
import br.multidisplay.android.device.uprightRatio
import br.multidisplay.android.device.uprightRotation
import java.io.File
import java.io.IOException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject

/**
 * Une o motor nativo aos recursos do Android. Existe uma vez por processo e só é usado pela thread
 * principal; o que vem do motor é repassado a ela.
 */
class DeviceController(private val context: Context) {
    private val scope = MainScope()
    private val settings = Settings(context)
    private val trustedFile = AtomicFile(File(context.noBackupFilesDir, "vinculos.json"))

    /** Referência do motor. Zero até a identidade ser aberta. */
    private var engine = 0L
    private val waiting = ArrayDeque<(Long) -> Unit>()
    private var abilities: MediaAbilities? = null

    private val mutableState = MutableStateFlow(DeviceState())
    private val mutablePicture = MutableStateFlow(Picture.Hidden)
    private val mutableTrusted = MutableStateFlow<List<TrustedHost>>(emptyList())
    private val mutableVolume = MutableStateFlow(settings.volume)
    private val mutableRotationLocked = MutableStateFlow(settings.rotationLocked)
    private val mutableName = MutableStateFlow(settings.displayName)
    private val mutableLenses = MutableStateFlow(0)

    val state: StateFlow<DeviceState> = mutableState.asStateFlow()
    val picture: StateFlow<Picture> = mutablePicture.asStateFlow()
    val trusted: StateFlow<List<TrustedHost>> = mutableTrusted.asStateFlow()
    val volume: StateFlow<Float> = mutableVolume.asStateFlow()
    val rotationLocked: StateFlow<Boolean> = mutableRotationLocked.asStateFlow()
    val displayName: StateFlow<String> = mutableName.asStateFlow()

    /** Quantas lentes o aparelho tem: com duas, a pessoa pode alternar entre elas. */
    val lenses: StateFlow<Int> = mutableLenses.asStateFlow()

    private val discovery = HostDiscovery(context)
    private val cable = UsbCable(context)
    private val network = LocalNetwork(context)
    private val camera = CameraOwner(context)

    private val sound = SoundPolicy(
        context,
        paused = { paused -> act { NativeEngine.setPlaybackPaused(it, paused) } },
        playbackLost = { interrupted(Feature.Playback, Reason.SensorBusy) },
        microphoneTaken = { interrupted(Feature.Microphone, Reason.SensorBusy) },
    )
    val nearby = discovery.hosts
    val cableConnected = cable.connected

    private var webcam: WebcamEncoder? = null
    private var plan: CameraPlan? = null
    private var displayRotation = 0
    private var panel = PixelSize(0, 0)
    private var densityDpi = 0
    private var refreshRate = 60f

    init {
        scope.launch {
            val (handle, probed) = withContext(Dispatchers.IO) { createEngine() to MediaAbilities.probe(context) }
            engine = handle
            abilities = probed
            mutableLenses.value = listOf(probed.frontCamera, probed.backCamera).count { it }
            probed.decoder?.let { NativeEngine.setDecoder(handle, it.name) }
            announceAbilities()
            NativeEngine.setVolume(handle, settings.volume)
            NativeEngine.setCameraPreference(handle, settings.frontCamera, settings.cameraHeight)
            waiting.forEach { it(handle) }
            waiting.clear()
            refreshTrusted()
            state.collect(::follow)
        }
        network.start()
        cable.start()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            context.service<PowerManager>().addThermalStatusListener(context.mainExecutor) { status ->
                act { NativeEngine.setThermal(it, status) }
            }
        }
    }

    /** Executa já ou assim que o motor existir, na ordem dos pedidos. */
    private fun act(action: (Long) -> Unit) {
        if (engine != 0L) action(engine) else waiting += action
    }

    /** Cria o motor com a identidade guardada ou, na primeira vez, com uma nova. */
    private fun createEngine(): Long {
        NativeEngine.setVerbose(BuildConfig.DEBUG)
        val vault = IdentityVault(context)
        val name = settings.displayName.toByteArray()
        vault.load()?.let { secret ->
            val handle = NativeEngine.create(listener, secret, name, readTrusted())
            secret.fill(0)
            if (handle != 0L) return handle
        }
        // Sem a identidade antiga, nenhum computador reconheceria este aparelho pelos vínculos dela.
        trustedFile.delete()
        val secret = checkNotNull(NativeEngine.newIdentity()) { "a biblioteca não gerou a identidade" }
        vault.store(secret)
        val handle = NativeEngine.create(listener, secret, name, "[]".toByteArray())
        secret.fill(0)
        return handle
    }

    /** Um arquivo ausente ou ilegível vale como nenhum computador pareado. */
    private fun readTrusted(): ByteArray = try {
        trustedFile.readFully()
    } catch (_: IOException) {
        "[]".toByteArray()
    }

    // ---- Conexão ----

    /** Falso quando o texto não é um convite do MultiDisplay. */
    fun connectInvite(uri: String): Boolean {
        if (!NativeEngine.isInvite(uri.toByteArray())) return false
        act { NativeEngine.connectInvite(it, uri.toByteArray()) }
        return true
    }

    /** Falso quando o texto não é um endereço da rede local. */
    fun connectAddress(address: String): Boolean =
        engine != 0L && NativeEngine.connectAddress(engine, address.toByteArray(), true)

    /** Só dá para reconectar pela rede a quem já foi alcançado por ela. */
    fun reachable(host: TrustedHost) = settings.address(host.id) != null

    fun connectTrusted(host: TrustedHost) {
        val address = settings.address(host.id) ?: return
        act { NativeEngine.connectAddress(it, address.toByteArray(), false) }
    }

    fun connectCable() = cable.open { descriptor -> act { NativeEngine.connectUsb(it, descriptor, true) } }

    fun refreshCable() = cable.refresh()

    fun disconnect() = act(NativeEngine::disconnect)

    fun answerPairing(accepted: Boolean) = act { NativeEngine.answerPairing(it, accepted) }

    fun forget(host: TrustedHost) = act { NativeEngine.forget(it, host.id) }

    /** O computador volta a depender de uma resposta para ligar o microfone e a câmera. */
    fun askAgain(host: TrustedHost) = act { NativeEngine.askAgain(it, host.id) }

    /** A busca na rede só acontece com a tela inicial visível. */
    fun browse(active: Boolean) = if (active) discovery.start() else discovery.stop()

    // ---- Funções ----

    fun setFeature(feature: Feature, on: Boolean) = act { NativeEngine.setFeature(it, feature.wire, on) }

    fun answerApproval(feature: Feature, approved: Boolean) = act { NativeEngine.answerApproval(it, feature.wire, approved) }

    /** A pessoa negou a permissão do Android, ou outro aplicativo ocupou o recurso. */
    fun interrupted(feature: Feature, reason: Reason) = act { NativeEngine.interrupted(it, feature.wire, reason.wire()) }

    /**
     * Uma permissão dada "só desta vez" já não vale quando a função marcada volta. Ela para sem se desmarcar, e a
     * interface pede a permissão de novo.
     */
    private fun ready(sensor: Feature): Boolean {
        val granted = SensorPermission.granted(context, sensor)
        if (!granted) interrupted(sensor, Reason.None)
        return granted
    }

    fun stopSharing() = act(NativeEngine::stopSharing)

    fun setProfile(profile: Profile) = act { NativeEngine.setProfile(it, profile.wire) }

    fun setCamera(front: Boolean, height: Int) {
        settings.frontCamera = front
        settings.cameraHeight = height
        act { NativeEngine.setCameraPreference(it, front, height) }
    }

    fun setVolume(volume: Float) {
        mutableVolume.value = volume
        settings.volume = volume
        act { NativeEngine.setVolume(it, volume) }
    }

    fun setRotationLocked(locked: Boolean) {
        mutableRotationLocked.value = locked
        settings.rotationLocked = locked
    }

    fun setDisplayName(name: String) {
        mutableName.value = name
        settings.displayName = name
        act { NativeEngine.setDisplayName(it, name.toByteArray()) }
    }

    // ---- Leitor de código ----

    /** Tamanho da imagem do leitor, que a superfície da prévia precisa ter também. */
    val scannerSize by lazy { camera.readableSize(front = false, CodeScanner.WANTED) }

    fun startScanner(preview: Surface, found: (String) -> Unit, failed: (Reason) -> Unit) = camera.start(
        CodeScanner(preview, scannerSize) { text -> scope.launch { found(text) } },
        failed = { reason -> scope.launch { failed(reason) } },
    )

    fun stopScanner() = camera.stop()

    /** Proporção da prévia do leitor com a tela nesta rotação. Sem isso a imagem sairia esticada. */
    fun scannerRatio(display: Int): Float {
        val sensor = camera.orientation(front = false) ?: 0
        return uprightRatio(scannerSize, uprightRotation(sensor, display, front = false))
    }

    // ---- Situação do aparelho ----

    /** Fora da frente, o motor solta sensores, som e imagem. */
    fun setForeground(foreground: Boolean) {
        if (foreground) cable.refresh()
        act { NativeEngine.setForeground(it, foreground) }
    }

    /** Área disponível para a imagem, já sem o recorte da câmera. */
    fun setPanel(size: PixelSize, densityDpi: Int) {
        if (!size.valid || (panel == size && this.densityDpi == densityDpi)) return
        panel = size
        this.densityDpi = densityDpi
        act { NativeEngine.setPanel(it, size.width, size.height, densityDpi) }
    }

    /** Rotação da tela em graus e a maior taxa de atualização dela. */
    fun setDisplay(rotation: Int, refreshRate: Float) {
        if (this.refreshRate != refreshRate) {
            this.refreshRate = refreshRate
            announceAbilities()
            act { NativeEngine.setRefreshRate(it, refreshRate) }
        }
        if (displayRotation == rotation) return
        displayRotation = rotation
        updateCameraRotation()
    }

    private fun announceAbilities() {
        val known = abilities ?: return
        // 54 quadros não cabem em 53,5 atualizações. A folga conta 59,94 como 60.
        NativeEngine.setCapabilities(engine, known.toWire(panel, densityDpi, (refreshRate + 0.1f).toInt()))
    }

    // ---- Tela e toque ----

    /** Nulo solta a superfície; só retorna depois que o decodificador parou de usá-la. */
    fun setSurface(surface: Surface?) = act { NativeEngine.setSurface(it, surface) }

    fun touch(phase: Int, ids: IntArray, positions: FloatArray, count: Int) =
        act { NativeEngine.touch(it, phase, ids, positions, count) }

    fun cancelTouch() = act(NativeEngine::cancelTouch)

    // ---- Avisos do motor ----

    private val listener = object : EngineListener {
        override fun onState(json: ByteArray) {
            mutableState.value = DeviceState.parse(String(json, Charsets.UTF_8))
        }

        override fun onPicture(picture: Int) {
            mutablePicture.value = Picture.entries[picture]
        }

        override fun onCameraPlan(epoch: Int, width: Int, height: Int, fps: Int, bitrate: Int, front: Boolean) {
            scope.launch { applyCamera(CameraPlan(epoch, PixelSize(width, height), fps, bitrate, front)) }
        }

        override fun onCameraClosed() {
            scope.launch { applyCamera(null) }
        }

        override fun onCameraKeyframe() {
            scope.launch { webcam?.requestKeyframe() }
        }

        override fun onAudio(playback: Boolean, microphone: Boolean) {
            scope.launch {
                if (microphone && !ready(Feature.Microphone)) return@launch
                sound.apply(playback, microphone)
            }
        }

        override fun onMicrophoneOpened(session: Int) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) scope.launch { sound.microphoneOpened(session) }
        }

        override fun saveTrusted(json: ByteArray): Boolean = try {
            trustedFile.write(json)
            scope.launch { refreshTrusted() }
            true
        } catch (error: IOException) {
            Log.w("MultiDisplay", "os vínculos não foram gravados: ${error.javaClass.simpleName}")
            false
        }
    }

    /** Abre, troca ou fecha a câmera conforme o plano do motor. */
    private fun applyCamera(next: CameraPlan?) {
        val previous = plan
        plan = next
        if (next == null) {
            camera.stop()
            webcam = null
            return
        }
        if (!ready(Feature.Camera)) return
        // Mudar só a taxa não interrompe a imagem.
        if (previous?.copy(bitrate = next.bitrate) == next) {
            webcam?.setBitrate(next.bitrate)
            return
        }
        updateCameraRotation()
        val encoder = WebcamEncoder(next, abilities?.encoder?.name) { data, offset, size, capturedUs, keyframe, parameters ->
            NativeEngine.sendCamera(engine, next.epoch, data, offset, size, capturedUs, keyframe, parameters)
        }
        webcam = encoder
        camera.start(encoder) { reason -> scope.launch { interrupted(Feature.Camera, reason) } }
    }

    /** O computador gira a imagem; daqui só vai o ângulo. */
    private fun updateCameraRotation() {
        val front = plan?.front ?: return
        val sensor = camera.orientation(front) ?: return
        act { NativeEngine.setCameraRotation(it, uprightRotation(sensor, displayRotation, front)) }
    }

    /**
     * Acompanha a sessão: o rádio acordado, o endereço do computador, que só se sabe ao conectar, e a lente e a altura
     * da câmera, que também podem ser trocadas nele.
     */
    private fun follow(current: DeviceState) {
        network.keepAwake(current.inSession && !current.usb)
        if (current.phase != Phase.Connected || current.hostId.isEmpty()) return
        if (current.address.isNotEmpty() && settings.rememberAddress(current.hostId, current.address)) standBy()
        if (settings.frontCamera != current.frontCamera) settings.frontCamera = current.frontCamera
        if (settings.cameraHeight != current.cameraHeight) settings.cameraHeight = current.cameraHeight
    }

    /** Relê os pareados e esquece o endereço dos que saíram. */
    private fun refreshTrusted() {
        val hosts = DeviceState.parseHosts(String(NativeEngine.trustedHosts(engine), Charsets.UTF_8))
        settings.keepAddresses(hosts.map { it.id }.toSet())
        mutableTrusted.value = hosts
        standBy()
    }

    /** Diz ao motor a quem avisar que este aparelho está por perto. Ele só avisa com o aplicativo aberto e sem sessão. */
    private fun standBy() {
        val hosts = JSONArray()
        for (host in mutableTrusted.value) {
            val address = settings.address(host.id) ?: continue
            hosts.put(JSONObject().put("id", host.id).put("address", address))
        }
        NativeEngine.standBy(engine, hosts.toString().toByteArray())
    }
}

/** Nome usado pelo protocolo: `SensorBusy` vira `sensor_busy`. */
internal fun Reason.wire(): String = name.replace(Regex("(?<=[a-z])[A-Z]")) { "_${it.value}" }.lowercase()
