package br.multidisplay.android.device

import android.content.Context
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.os.Build
import androidx.annotation.RequiresApi
import androidx.core.content.ContextCompat
import br.multidisplay.android.core.service
import java.net.Inet4Address
import java.net.InetAddress
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

/** Computador que se anunciou na rede. O nome não é prova de identidade: quem decide é o TLS. */
data class NearbyHost(val name: String, val address: String)

private val UNSEEN = Regex("[\\p{Cc}\\p{Cf}\\p{Zl}\\p{Zp}]")

/** Tira do nome anunciado o que a pessoa não vê: serviria para imitar o nome de outro computador. */
internal fun readableName(announced: String): String = announced.replace(UNSEEN, "")

/**
 * Procura computadores com o pareamento aberto. Só funciona enquanto a tela inicial está visível,
 * para não ocupar o rádio nem expor o aparelho sem necessidade.
 */
internal class HostDiscovery(context: Context) {
    private val nsd = context.service<NsdManager>()
    private val executor = ContextCompat.getMainExecutor(context)
    private val found = MutableStateFlow<Map<String, NearbyHost>>(emptyMap())
    private val watchers = mutableMapOf<String, Any>()
    private val waiting = ArrayDeque<NsdServiceInfo>()
    private var resolving = false
    private var browsing: NsdManager.DiscoveryListener? = null

    val hosts: StateFlow<Map<String, NearbyHost>> = found.asStateFlow()

    /** Somente na thread principal, como todos os avisos abaixo. */
    fun start() {
        if (browsing != null) return
        val listener = Browser()
        browsing = listener
        nsd.discoverServices(SERVICE, NsdManager.PROTOCOL_DNS_SD, listener)
    }

    fun stop() {
        val listener = browsing ?: return
        browsing = null
        // O Android recusa a parada quando a busca nem chegou a começar.
        runCatching { nsd.stopServiceDiscovery(listener) }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            watchers.values.forEach { unwatch(it as NsdManager.ServiceInfoCallback) }
        }
        watchers.clear()
        waiting.clear()
        found.value = emptyMap()
    }

    private inner class Browser : NsdManager.DiscoveryListener {
        override fun onServiceFound(service: NsdServiceInfo) = executor.execute {
            if (browsing !== this) return@execute
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                watch(service)
            } else if (waiting.size < MAX_HOSTS) {
                waiting += service
                resolveNext()
            }
        }

        override fun onServiceLost(service: NsdServiceInfo) = executor.execute {
            found.update { it - service.serviceName }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                watchers.remove(service.serviceName)?.let { unwatch(it as NsdManager.ServiceInfoCallback) }
            }
        }

        override fun onDiscoveryStarted(type: String) = Unit
        override fun onDiscoveryStopped(type: String) = Unit
        override fun onStartDiscoveryFailed(type: String, error: Int) = Unit
        override fun onStopDiscoveryFailed(type: String, error: Int) = Unit
    }

    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private fun watch(service: NsdServiceInfo) {
        if (service.serviceName in watchers || watchers.size >= MAX_HOSTS) return
        val watcher = object : NsdManager.ServiceInfoCallback {
            override fun onServiceUpdated(info: NsdServiceInfo) = add(info.serviceName, info.hostAddresses, info.port)
            override fun onServiceLost() = Unit
            override fun onServiceInfoCallbackRegistrationFailed(error: Int) = Unit
            override fun onServiceInfoCallbackUnregistered() = Unit
        }
        watchers[service.serviceName] = watcher
        nsd.registerServiceInfoCallback(service, executor, watcher)
    }

    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private fun unwatch(watcher: NsdManager.ServiceInfoCallback) {
        runCatching { nsd.unregisterServiceInfoCallback(watcher) }
    }

    /** Antes do Android 14, o sistema só resolve um serviço por vez. */
    @Suppress("DEPRECATION")
    private fun resolveNext() {
        if (resolving) return
        val service = waiting.removeFirstOrNull() ?: return
        resolving = true
        nsd.resolveService(service, object : NsdManager.ResolveListener {
            override fun onServiceResolved(info: NsdServiceInfo) = finish { add(info.serviceName, listOfNotNull(info.host), info.port) }
            override fun onResolveFailed(info: NsdServiceInfo, error: Int) = finish {}

            private fun finish(action: () -> Unit) = executor.execute {
                resolving = false
                if (browsing != null) action()
                resolveNext()
            }
        })
    }

    /** Só interessa endereço IPv4 da rede local. */
    private fun add(name: String, addresses: List<InetAddress>, port: Int) {
        val address = addresses.firstOrNull { it is Inet4Address && it.isSiteLocalAddress } ?: return
        val host = NearbyHost(readableName(name), "${address.hostAddress}:$port")
        found.update { if (name in it || it.size < MAX_HOSTS) it + (name to host) else it }
    }

    private companion object {
        const val SERVICE = "_multidisplay._tcp"

        /** Qualquer equipamento da rede pode se anunciar: sem teto, um só encheria a tela e a memória. */
        const val MAX_HOSTS = 12
    }
}
