package br.multidisplay.android.device

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.wifi.WifiManager
import android.os.Build
import androidx.core.content.ContextCompat
import br.multidisplay.android.core.service

/**
 * Prende as conexões do aplicativo ao Wi-Fi ou à rede cabeada. Sem isso, o Android desviaria tudo
 * para os dados móveis quando a rede local não tem internet, e o computador ficaria inalcançável.
 */
internal class LocalNetwork(context: Context) : ConnectivityManager.NetworkCallback() {
    private val connectivity = context.service<ConnectivityManager>()
    private val available = LinkedHashSet<Network>()

    /** Nulo em aparelhos sem Wi-Fi. */
    private val radio = ContextCompat.getSystemService(context, WifiManager::class.java)
        ?.createWifiLock(awakeMode(), "MultiDisplay")
        ?.apply { setReferenceCounted(false) }

    fun start() {
        val local = NetworkRequest.Builder()
            .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
            .addTransportType(NetworkCapabilities.TRANSPORT_ETHERNET)
            .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
            .build()
        connectivity.registerNetworkCallback(local, this)
    }

    /**
     * Para poupar bateria, o rádio cochila entre um pacote e outro, e a imagem atrasaria dezenas de
     * milissegundos. Só vale a pena impedir isso durante uma sessão pela rede.
     */
    fun keepAwake(needed: Boolean) {
        if (needed) radio?.acquire() else radio?.release()
    }

    override fun onAvailable(network: Network) {
        available += network
        bind(network)
    }

    override fun onLost(network: Network) {
        available -= network
        bind(available.lastOrNull())
    }

    /** Vale para todo o processo, inclusive para as conexões da biblioteca nativa. */
    @Suppress("DEPRECATION") // o único meio antes do Android 6
    private fun bind(network: Network?) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            connectivity.bindProcessToNetwork(network)
        } else {
            ConnectivityManager.setProcessDefaultNetwork(network)
        }
    }

    @Suppress("DEPRECATION") // substituído pelo modo de baixa latência no Android 10
    private fun awakeMode() =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) WifiManager.WIFI_MODE_FULL_LOW_LATENCY
        else WifiManager.WIFI_MODE_FULL_HIGH_PERF
}
