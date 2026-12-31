package br.multidisplay.android.core

import android.content.Context
import android.os.Build
import android.security.KeyPairGeneratorSpec
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.AtomicFile
import android.util.Log
import androidx.annotation.RequiresApi
import java.io.File
import java.io.IOException
import java.math.BigInteger
import java.security.GeneralSecurityException
import java.security.KeyPair
import java.security.KeyPairGenerator
import java.security.KeyStore
import java.security.KeyStoreException
import java.security.PrivateKey
import java.security.ProviderException
import java.security.SecureRandom
import java.util.Date
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec
import javax.security.auth.x500.X500Principal

/**
 * Guarda a chave privada do aparelho. O arquivo só abre com uma chave que vive no Android Keystore
 * e nunca sai dele, nem para este aplicativo.
 */
internal class IdentityVault(private val context: Context) {
    private val file = AtomicFile(File(context.noBackupFilesDir, "identidade.bin"))
    private val wrappedFile = AtomicFile(File(context.noBackupFilesDir, "chave.bin"))

    /** Nulo quando não há identidade ou ela não pode mais ser aberta. Apagar o resultado após o uso. */
    fun load(): ByteArray? = try {
        val stored = file.readFully()
        if (stored.size <= IV_SIZE) null else cipher(Cipher.DECRYPT_MODE, stored.copyOf(IV_SIZE))
            .doFinal(stored, IV_SIZE, stored.size - IV_SIZE)
    } catch (_: IOException) {
        null
    } catch (error: GeneralSecurityException) {
        Log.w(TAG, "a identidade guardada não abriu: ${error.javaClass.simpleName}")
        null
    } catch (error: ProviderException) {
        // Não verificada, mas é assim que o Keystore de alguns aparelhos avisa que falhou.
        Log.w(TAG, "o cofre do sistema falhou ao abrir a identidade: ${error.javaClass.simpleName}")
        null
    }

    /** Falso quando o cofre do sistema falha: a identidade vale só até o aplicativo fechar. */
    fun store(secret: ByteArray): Boolean = try {
        val cipher = cipher(Cipher.ENCRYPT_MODE, null)
        file.write(cipher.iv + cipher.doFinal(secret))
        true
    } catch (error: IOException) {
        Log.w(TAG, "a identidade não foi gravada: ${error.javaClass.simpleName}")
        false
    } catch (error: GeneralSecurityException) {
        Log.w(TAG, "o cofre do sistema recusou a identidade: ${error.javaClass.simpleName}")
        false
    } catch (error: ProviderException) {
        Log.w(TAG, "o cofre do sistema falhou ao guardar a identidade: ${error.javaClass.simpleName}")
        false
    }

    private fun cipher(mode: Int, iv: ByteArray?): Cipher {
        val inKeystore = Build.VERSION.SDK_INT >= Build.VERSION_CODES.M
        val key = if (inKeystore) keystoreKey() else wrappedKey(mode)
        // O Keystore sorteia o vetor inicial e recusa um que venha de fora. Sem ele, o sorteio é nosso.
        val vector = iv ?: if (inKeystore) null else ByteArray(IV_SIZE).also(SecureRandom()::nextBytes)
        return Cipher.getInstance("AES/GCM/NoPadding").apply {
            if (vector == null) init(mode, key) else init(mode, key, GCMParameterSpec(TAG_BITS, vector))
        }
    }

    /** Chave AES do Android Keystore, criada no primeiro uso. Nunca sai do aparelho. */
    @RequiresApi(Build.VERSION_CODES.M)
    private fun keystoreKey(): SecretKey {
        val store = KeyStore.getInstance(PROVIDER).apply { load(null) }
        (store.getKey(ALIAS, null) as? SecretKey)?.let { return it }
        val purposes = KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT
        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, PROVIDER).apply {
            init(
                KeyGenParameterSpec.Builder(ALIAS, purposes)
                    .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                    .setKeySize(256)
                    .build(),
            )
        }.generateKey()
    }

    /** Antes do Android 6, o Keystore só guarda chaves RSA: uma delas embrulha a AES, que fica em arquivo. */
    private fun wrappedKey(mode: Int): SecretKey {
        val owner = keystorePair()
        // O Keystore daquela época não oferece OAEP. Quem decifra é só este aplicativo, com o arquivo dele.
        val cipher = Cipher.getInstance("RSA/ECB/PKCS1Padding")
        if (mode == Cipher.DECRYPT_MODE) {
            cipher.init(Cipher.UNWRAP_MODE, owner.private)
            return cipher.unwrap(wrappedFile.readFully(), "AES", Cipher.SECRET_KEY) as SecretKey
        }
        val key = KeyGenerator.getInstance("AES").apply { init(256) }.generateKey()
        cipher.init(Cipher.WRAP_MODE, owner.public)
        wrappedFile.write(cipher.wrap(key))
        return key
    }

    @Suppress("DEPRECATION") // o substituto só existe a partir do Android 6
    private fun keystorePair(): KeyPair {
        val store = KeyStore.getInstance(PROVIDER).apply { load(null) }
        (store.getKey(ALIAS, null) as? PrivateKey)?.let {
            return KeyPair(store.getCertificate(ALIAS).publicKey, it)
        }
        val spec = KeyPairGeneratorSpec.Builder(context)
            .setAlias(ALIAS)
            .setKeySize(2048)
            // Exigidos pelo formato; ninguém consulta este certificado.
            .setSubject(X500Principal("CN=MultiDisplay"))
            .setSerialNumber(BigInteger.ONE)
            .setStartDate(Date(0))
            .setEndDate(Date(Int.MAX_VALUE * 1000L))
            .build()
        return try {
            KeyPairGenerator.getInstance("RSA", PROVIDER).apply { initialize(spec) }.generateKeyPair()
        } catch (error: IllegalStateException) {
            throw KeyStoreException(error) // é assim que o Keystore antigo avisa que falhou
        }
    }

    private companion object {
        const val TAG = "MultiDisplay"
        const val PROVIDER = "AndroidKeyStore"
        const val ALIAS = "multidisplay-identidade"
        const val IV_SIZE = 12
        const val TAG_BITS = 128
    }
}

/** Troca o conteúdo de uma vez: uma queda de energia deixa o arquivo antigo ou o novo. */
internal fun AtomicFile.write(content: ByteArray) {
    val stream = startWrite()
    try {
        stream.write(content)
        finishWrite(stream)
    } catch (error: IOException) {
        failWrite(stream)
        throw error
    }
}
