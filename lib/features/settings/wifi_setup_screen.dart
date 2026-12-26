import 'dart:convert';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../../widgets/common.dart';

/// Same length-prefixed UTF-8 frame as wifi_profile.h. Passwords stay out
/// of route parameters, preferences and Firebase.
Uint8List wifiFrame(String ssid, String password) {
  final name = utf8.encode(ssid);
  final secret = utf8.encode(password);
  if (ssid.trim().isEmpty || name.length > 32 || name.contains(0)) {
    throw const FormatException('Isi nama Wi-Fi sepanjang 1–32 byte.');
  }
  if (secret.length < 8 || secret.length > 63 || secret.contains(0)) {
    throw const FormatException('Kata sandi Wi-Fi harus 8–63 byte.');
  }
  return Uint8List.fromList([name.length, ...name, ...secret]);
}

class WifiSetupScreen extends StatefulWidget {
  const WifiSetupScreen({super.key});

  @override
  State<WifiSetupScreen> createState() => _WifiSetupScreenState();
}

class _WifiSetupScreenState extends State<WifiSetupScreen> {
  static const _channel = MethodChannel('pilahpintar/wifi_setup');
  final _ssid = TextEditingController();
  final _password = TextEditingController();
  Map<String, String> _devices = {};
  List<String> _networks = [];
  String? _selected, _progress, _error, _success;
  bool _hidden = true;

  @override
  void initState() {
    super.initState();
    _channel.setMethodCallHandler((call) async {
      if (mounted && call.method == 'disconnected') {
        _reset('Bluetooth terputus. Cari lagi atau ulangi mode BOOT.');
      }
    });
  }

  @override
  void dispose() {
    _channel.setMethodCallHandler(null);
    _channel.invokeMethod<void>('close').catchError((Object _) {});
    _password.dispose();
    _ssid.dispose();
    super.dispose();
  }

  void _reset(String? error) {
    _password.clear();
    _ssid.clear();
    setState(() {
      _devices = {};
      _selected = null;
      _networks = [];
      _error = error;
      _hidden = true;
    });
  }

  Future<void> _run(String message, Future<void> Function() action) async {
    if (_progress != null) return;
    setState(() {
      _progress = message;
      _error = null;
    });
    try {
      await action();
    } on PlatformException catch (e) {
      if (mounted) _reset(e.message ?? 'Sambungan gagal. Coba lagi.');
    } on MissingPluginException {
      if (mounted) _reset('Pengaturan Bluetooth tersedia di aplikasi Android.');
    } finally {
      if (mounted) setState(() => _progress = null);
    }
  }

  void _scan() {
    _reset(null);
    _run('Mencari ESP32 di sekitar…', () async {
      final devices = await _channel.invokeMapMethod<String, String>('scan');
      if (!mounted) return;
      _devices = devices ?? {};
      if (_devices.isEmpty) {
        _error =
            'ESP32 belum ditemukan. Pastikan mode BOOT aktif, dekatkan HP, lalu cari lagi. Pada Android 11 atau lebih lama, aktifkan Lokasi.';
      }
    });
  }

  void _connect(String id) {
    _run(
      'Masukkan PIN 6 digit di dialog pemasangan Android jika diminta.',
      () async {
        final list = await _channel.invokeListMethod<String>('connect', id);
        if (!mounted) return;
        _networks = list ?? [];
        _selected = _devices[id];
      },
    );
  }

  Future<void> _submit({bool restore = false}) async {
    final Uint8List bytes;
    if (restore) {
      final confirm = await showDialog<bool>(
        context: context,
        builder: (context) => AlertDialog(
          title: const Text('Kembali ke Wi-Fi bawaan?'),
          content: const Text(
            'ESP32 akan menghapus jaringan dari aplikasi dan memakai konfigurasi firmware setelah mulai ulang.',
          ),
          actions: [
            TextButton(
              onPressed: () => Navigator.pop(context, false),
              child: const Text('Batal'),
            ),
            FilledButton(
              onPressed: () => Navigator.pop(context, true),
              child: const Text('Pulihkan'),
            ),
          ],
        ),
      );
      if (!mounted || confirm != true || _selected == null) return;
      bytes = Uint8List.fromList([0]);
    } else {
      try {
        bytes = wifiFrame(_ssid.text, _password.text);
      } on FormatException catch (e) {
        setState(() => _error = e.message);
        return;
      }
    }
    if (!mounted) return;
    FocusScope.of(context).unfocus();
    await _run(
      restore
          ? 'Memulihkan Wi-Fi bawaan…'
          : 'ESP32 sedang mencoba jaringan. Tunggu hingga 30 detik…',
      () async {
        final response = await _channel.invokeMethod<String>('submit', bytes);
        if (!mounted) return;
        _password.clear();
        _hidden = true;
        switch (response) {
          case 'OK':
            _success =
                'ESP32 terhubung ke ${_ssid.text} dan menyimpan jaringan.';
          case 'RESET':
            _success = 'Pengaturan Wi-Fi bawaan dipulihkan.';
          case 'STORAGE':
            _error =
                'ESP32 gagal menyimpan pengaturan. Periksa penyimpanan papan.';
          case 'INVALID':
            _error = 'Nama atau kata sandi tidak valid. Periksa panjangnya.';
          default:
            _error =
                'ESP32 gagal terhubung. Periksa kata sandi dan sinyal Wi-Fi 2,4 GHz. Pengaturan lama masih tersimpan.';
        }
      },
    );
    bytes.fillRange(0, bytes.length, 0);
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final busy = _progress != null;
    return Scaffold(
      appBar: AppBar(title: const Text('Wi-Fi ESP32')),
      body: SafeArea(
        child: ListView(
          padding: const EdgeInsets.fromLTRB(16, 8, 16, 32),
          children: [
            ResponsiveBody(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  if (_success != null) ...[
                    Icon(
                      Icons.check_circle_outline,
                      color: theme.colorScheme.primary,
                      size: 56,
                    ),
                    const SizedBox(height: 16),
                    Text(_success!, style: theme.textTheme.titleLarge),
                    const SizedBox(height: 12),
                    const Text(
                      'ESP32 akan mulai ulang dan Bluetooth akan mati. Tunggu sekitar 30 detik, lalu cek waktu data terakhir di Pengaturan dan perubahan kapasitas di Dashboard untuk memastikan Firebase tersambung.',
                    ),
                    const SizedBox(height: 24),
                    FilledButton(
                      onPressed: () => Navigator.pop(context),
                      child: const Text('Selesai'),
                    ),
                  ] else ...[
                    if (_selected == null) ...[
                      Text(
                        'Pasangkan alat',
                        style: theme.textTheme.headlineSmall,
                      ),
                      const SizedBox(height: 12),
                      const AppCard(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            Text(
                              '1. Hentikan alat, pastikan antrean terkirim dan lepaskan daya motor serta servo. Aktifkan Bluetooth HP.',
                            ),
                            SizedBox(height: 12),
                            Text(
                              '2. Tekan dan lepas EN pada ESP32. Dalam 3 detik, tahan BOOT selama 1 detik lalu lepas. Mode pengaturan aktif 3 menit.',
                            ),
                            SizedBox(height: 12),
                            Text(
                              '3. Cari dan pilih nama alat. Untuk pemasangan pertama, gunakan PIN dari Serial Monitor 115200 pada baris [SETUP].',
                            ),
                          ],
                        ),
                      ),
                      const SizedBox(height: 12),
                      for (final entry in _devices.entries)
                        ListTile(
                          leading: const Icon(Icons.bluetooth_rounded),
                          title: Text(entry.value),
                          subtitle: Text(entry.key),
                          trailing: const Icon(Icons.chevron_right),
                          onTap: busy ? null : () => _connect(entry.key),
                        ),
                    ] else ...[
                      Text(_selected!, style: theme.textTheme.titleLarge),
                      const SizedBox(height: 8),
                      const Text(
                        'Pilih Wi-Fi pribadi 2,4 GHz atau masukkan namanya. Gunakan WPA2, tanpa halaman login. HP boleh tetap memakai data seluler.',
                      ),
                      const SizedBox(height: 16),
                      if (_networks.isNotEmpty) ...[
                        Wrap(
                          spacing: 8,
                          runSpacing: 4,
                          children: [
                            for (final ssid in _networks)
                              ActionChip(
                                avatar: const Icon(Icons.wifi, size: 18),
                                label: Text(
                                  ssid,
                                  overflow: TextOverflow.ellipsis,
                                ),
                                onPressed: busy
                                    ? null
                                    : () {
                                        _ssid.text = ssid;
                                        _password.clear();
                                        setState(() => _error = null);
                                      },
                              ),
                          ],
                        ),
                        const SizedBox(height: 16),
                      ],
                      TextField(
                        controller: _ssid,
                        enabled: !busy,
                        autocorrect: false,
                        enableSuggestions: false,
                        decoration: const InputDecoration(
                          labelText: 'Nama Wi-Fi (SSID)',
                          border: OutlineInputBorder(),
                        ),
                      ),
                      const SizedBox(height: 14),
                      TextField(
                        controller: _password,
                        enabled: !busy,
                        obscureText: _hidden,
                        autocorrect: false,
                        enableSuggestions: false,
                        keyboardType: TextInputType.visiblePassword,
                        decoration: InputDecoration(
                          labelText: 'Kata sandi Wi-Fi',
                          border: const OutlineInputBorder(),
                          suffixIcon: IconButton(
                            tooltip: _hidden
                                ? 'Tampilkan kata sandi'
                                : 'Sembunyikan kata sandi',
                            icon: Icon(
                              _hidden
                                  ? Icons.visibility_outlined
                                  : Icons.visibility_off_outlined,
                            ),
                            onPressed: busy
                                ? null
                                : () => setState(() => _hidden = !_hidden),
                          ),
                        ),
                      ),
                      const SizedBox(height: 12),
                      const Text(
                        'Sandi disimpan di ESP32 setelah Wi-Fi tersambung. Alat akan mulai ulang.',
                      ),
                    ],
                    if (_error != null)
                      Padding(
                        padding: const EdgeInsets.only(top: 14),
                        child: Text(
                          _error!,
                          style: TextStyle(color: theme.colorScheme.error),
                        ),
                      ),
                    const SizedBox(height: 18),
                    if (busy) ...[
                      const LinearProgressIndicator(),
                      const SizedBox(height: 10),
                      Text(_progress!),
                    ] else if (_selected == null)
                      FilledButton.icon(
                        onPressed: _scan,
                        icon: const Icon(Icons.bluetooth_searching),
                        label: Text(
                          _devices.isEmpty ? 'Cari ESP32' : 'Cari ulang',
                        ),
                      )
                    else ...[
                      FilledButton.icon(
                        onPressed: () => _submit(),
                        icon: const Icon(Icons.wifi),
                        label: const Text('Hubungkan Wi-Fi'),
                      ),
                      TextButton(
                        onPressed: () => _submit(restore: true),
                        child: const Text('Pulihkan Wi-Fi bawaan'),
                      ),
                    ],
                  ],
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}
