package id.sch.sman1bandung.trash_monitor

import android.Manifest.permission
import android.annotation.SuppressLint
import android.app.Activity
import android.bluetooth.*
import android.bluetooth.le.*
import android.content.pm.PackageManager
import android.os.*
import io.flutter.plugin.common.BinaryMessenger
import io.flutter.plugin.common.MethodChannel
import java.util.UUID

/** Foreground, one operation at a time. All mutable state lives on the main thread. */
@SuppressLint("MissingPermission")
@Suppress("DEPRECATION")
class WifiSetup(private val activity: Activity, messenger: BinaryMessenger) {
    companion object {
        const val PERMISSION = 4317
        private val SERVICE = UUID.fromString("d2886001-44ba-4938-b1d7-189a0373cd61")
        private val NETWORKS = UUID.fromString("d2886002-44ba-4938-b1d7-189a0373cd61")
        private val WRITE = UUID.fromString("d2886003-44ba-4938-b1d7-189a0373cd61")
        private val STATUS = UUID.fromString("d2886004-44ba-4938-b1d7-189a0373cd61")
    }

    private val channel = MethodChannel(messenger, "pilahpintar/wifi_setup")
    private val handler = Handler(Looper.getMainLooper())
    private val adapter get() = activity.getSystemService(BluetoothManager::class.java)?.adapter
    private val devices = linkedMapOf<String, String>()
    private var scan: ScanCallback? = null
    private var gatt: BluetoothGatt? = null
    private var pending: MethodChannel.Result? = null
    private var operation = ""
    private var ready = false
    private var restoring = false
    private val permissions = if (Build.VERSION.SDK_INT >= 31) {
        arrayOf(permission.BLUETOOTH_SCAN, permission.BLUETOOTH_CONNECT)
    } else arrayOf(permission.ACCESS_FINE_LOCATION)

    init {
        channel.setMethodCallHandler { call, reply ->
            if (call.method == "close") {
                close()
                reply.success(null)
            } else if (pending != null) {
                reply.error("busy", "Tunggu proses sebelumnya.", null)
            } else {
                pending = reply
                operation = call.method
                guarded {
                    when (call.method) {
                        "scan" -> {
                            disconnect()
                            if (allowed()) scanDevices()
                            else activity.requestPermissions(permissions, PERMISSION)
                        }
                        "connect" -> connect(call.arguments as String)
                        "submit" -> submit(call.arguments as ByteArray)
                        else -> fail("Operasi tidak dikenal.")
                    }
                }
            }
        }
    }

    private fun allowed() = permissions.all {
        activity.checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED
    }

    fun permissionResult() {
        if (operation != "scan") return
        guarded {
            if (allowed()) scanDevices()
            else fail("Izinkan Perangkat di sekitar atau Lokasi di pengaturan izin aplikasi.")
        }
    }

    private fun guarded(block: () -> Unit) {
        try { block() }
        catch (_: SecurityException) { fail("Periksa izin Bluetooth PilahPintar.") }
        catch (_: RuntimeException) { fail("Bluetooth tidak tersedia. Aktifkan kembali lalu coba lagi.") }
    }

    private fun stopScan() {
        val old = scan ?: return
        scan = null
        runCatching { adapter?.bluetoothLeScanner?.stopScan(old) }
    }

    private fun disconnect() {
        ready = false
        val old = gatt
        gatt = null
        runCatching { old?.disconnect() }
        runCatching { old?.close() }
    }

    private fun finish(value: Any? = null, error: String? = null) {
        handler.removeCallbacksAndMessages(null)
        stopScan()
        val result = pending
        pending = null
        operation = ""
        if (error == null) result?.success(value) else result?.error("ble", error, null)
    }

    private fun fail(message: String) {
        disconnect()
        finish(error = message)
    }

    private fun close() {
        disconnect()
        finish(error = "Pengaturan ditutup.")
        devices.clear()
    }

    fun dispose() {
        channel.setMethodCallHandler(null)
        close()
    }

    private fun scanDevices() {
        val scanner = adapter?.bluetoothLeScanner ?: return fail("Aktifkan Bluetooth HP lalu cari lagi.")
        devices.clear()
        val cb = object : ScanCallback() {
            override fun onScanResult(type: Int, result: ScanResult) {
                handler.post {
                    if (scan !== this) return@post
                    guarded {
                        val id = result.device.address
                        val name = result.scanRecord?.deviceName
                        if (name != null || id !in devices) {
                            devices[id] = name ?: "PilahPintar " + id.takeLast(5)
                        }
                    }
                }
            }
            override fun onScanFailed(code: Int) {
                handler.post { if (scan === this) fail("Pencarian gagal. Tunggu 30 detik lalu coba lagi.") }
            }
        }
        scan = cb
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE)).build()
        val options = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        scanner.startScan(listOf(filter), options, cb)
        handler.postDelayed({ finish(devices.toMap()) }, 6500)
    }

    private fun connect(address: String) {
        disconnect()
        if (address !in devices) return fail("Cari ulang ESP32.")
        val device = adapter?.getRemoteDevice(address) ?: return fail("Bluetooth tidak aktif.")
        gatt = device.connectGatt(activity, false, callback, BluetoothDevice.TRANSPORT_LE)
        if (gatt == null) return fail("Tidak dapat menghubungi ESP32.")
        handler.postDelayed({ fail("Pemasangan habis waktu. Cek PIN dan mode BOOT lalu coba lagi.") }, 60000)
    }

    private fun submit(bytes: ByteArray) {
        val g = gatt
        if (g == null || !ready || g.device.bondState != BluetoothDevice.BOND_BONDED)
            return fail("Sambungan berakhir. Cari dan pasangkan ESP32 lagi.")
        val target = g.getService(SERVICE)?.getCharacteristic(WRITE)
            ?: return fail("Firmware tidak mendukung pengaturan Wi-Fi.")
        restoring = bytes.size == 1 && bytes[0].toInt() == 0
        ready = false
        val sent = if (Build.VERSION.SDK_INT >= 33) {
            g.writeCharacteristic(target, bytes, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == 0
        } else {
            target.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            target.value = bytes
            g.writeCharacteristic(target)
        }
        if (!sent) return fail("Data gagal dikirim. Sambungkan ulang ESP32.")
        handler.postDelayed({ fail("Belum ada konfirmasi. Periksa log ESP32 atau Dashboard.") }, 30000)
    }

    private fun read(g: BluetoothGatt, uuid: UUID) {
        val c = g.getService(SERVICE)?.getCharacteristic(uuid)
        if (c == null || !g.readCharacteristic(c)) fail("Tidak dapat membaca ESP32. Coba pasangkan ulang.")
    }

    private fun later(g: BluetoothGatt, ms: Long = 0, work: () -> Unit) {
        handler.postDelayed({ if (g === gatt) guarded(work) }, ms)
    }

    private fun waitBond(g: BluetoothGatt, requested: Boolean = false) {
        when (g.device.bondState) {
            BluetoothDevice.BOND_BONDED -> if (!g.discoverServices()) fail("Layanan Bluetooth tidak ditemukan.")
            BluetoothDevice.BOND_BONDING -> later(g, 350) { waitBond(g, true) }
            else -> {
                if (requested || !g.device.createBond()) return fail("Gagal memasangkan. Periksa PIN ESP32.")
                later(g, 1000) { waitBond(g, true) }
            }
        }
    }

    private val callback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, state: Int) {
            later(g) {
                if (status != 0 || state == BluetoothProfile.STATE_DISCONNECTED) {
                    val idle = pending == null
                    fail("Koneksi terputus. Periksa mode BOOT dan pasangkan ulang jika perlu.")
                    if (idle) channel.invokeMethod("disconnected", null)
                } else if (state == BluetoothProfile.STATE_CONNECTED) {
                    later(g, 800) { waitBond(g) }
                }
            }
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            later(g) {
                if (status != 0 || g.getService(SERVICE) == null || !g.requestMtu(200))
                    fail("Layanan Wi-Fi ESP32 tidak tersedia. Periksa firmware.")
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            later(g) {
                if (operation != "connect" || g.getService(SERVICE) == null) return@later
                if (status != 0 || mtu < 99) fail("Kapasitas transfer Bluetooth terlalu kecil.")
                else read(g, NETWORKS)
            }
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            later(g) {
                if (Build.VERSION.SDK_INT < 33) c.value = byteArrayOf()
                if (status != 0) fail("ESP32 menolak pengiriman. Periksa pemasangan Bluetooth.")
                else later(g, 800) { read(g, STATUS) }
            }
        }

        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            received(g, c.uuid, status, c.value ?: byteArrayOf())
        }

        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray, status: Int) {
            received(g, c.uuid, status, value)
        }
    }

    private fun received(g: BluetoothGatt, id: UUID, status: Int, bytes: ByteArray) {
        later(g) {
            if (status != 0) return@later fail("Bacaan ditolak. Periksa PIN dan pemasangan Bluetooth.")
            val text = bytes.toString(Charsets.UTF_8)
            if (id == NETWORKS && operation == "connect") {
                ready = true
                finish(text.lines().filter { it.isNotBlank() }.distinct())
            } else if (id == STATUS && operation == "submit") {
                when (text) {
                    "READY", "TEST" -> later(g, 850) { read(g, STATUS) }
                    "OK", "RESET" -> {
                        disconnect()
                        if ((text == "RESET") == restoring) finish(text)
                        else fail("Konfirmasi tidak sesuai. Periksa ESP32.")
                    }
                    "FAILED", "INVALID", "STORAGE" -> {
                        ready = true
                        finish(text)
                    }
                    else -> fail("Respons tidak dikenal. Periksa versi firmware.")
                }
            }
        }
    }
}
