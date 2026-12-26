/// Sumber data aplikasi.
///
/// * [mock] — data simulasi di memori (default, tidak butuh backend).
/// * [firebase] — Firebase Realtime Database; jalankan dengan
///   `--dart-define=DATA_SOURCE=firebase` setelah `flutterfire configure`.
enum DataSourceMode { mock, firebase }

abstract final class AppConfig {
  static const appName = 'PilahPintar';
  static const appTagline = 'Monitoring Pemilah Sampah Otomatis';
  static const appVersion = '1.0.0';
  static const buildNumber = '5';
  static const schoolName = 'SMA Negeri 1 Bandung';
  static const projectDescription =
      'Prototype akademik proyek Teknik Komputer: sistem pemilah sampah '
      'otomatis berbasis IoT untuk lingkungan sekolah.';
  static const hardwareSummary =
      'ESP32 (sensor & IoT) · STM32F411CEU6 (konveyor) · sensor ultrasonik';
  static const techSummary = 'Flutter · Firebase Realtime Database';

  static const _dataSource =
      String.fromEnvironment('DATA_SOURCE', defaultValue: 'mock');

  static DataSourceMode get dataSource => _dataSource == 'firebase'
      ? DataSourceMode.firebase
      : DataSourceMode.mock;

  /// ESP32 mengirim heartbeat tiap ±5 detik. Bila tidak ada data baru selama
  /// durasi ini (3 heartbeat terlewat), perangkat dianggap offline.
  static const deviceStaleAfter = Duration(seconds: 15);

  /// Lama perangkat harus tetap offline sebelum notifikasi "Koneksi terputus"
  /// dikirim. Satu kiriman ESP32 yang macet di sinyal lemah bisa membuat jeda
  /// heartbeat 16–26 detik; Dashboard boleh sebentar menulis Offline, tetapi
  /// itu belum layak dinotifikasikan.
  static const connectionAlertDelay = Duration(seconds: 30);

  /// Data tiap tempat sampah dinilai dari `bins/<kategori>/last_updated`-nya
  /// sendiri, terpisah dari heartbeat ESP32 pemilah, karena sensor volume bisa
  /// berada di ESP32 lain. Sensor mengirim tiap ±10 detik; batas ini memberi
  /// ruang satu-dua kiriman gagal sebelum nilainya dianggap lama.
  static const binStaleAfter = Duration(seconds: 30);

  /// Batas waktu menunggu perangkat menjalankan perintah START/STOP.
  static const commandAckTimeout = Duration(seconds: 15);

  /// Batas waktu menulis perintah ke server.
  static const commandWriteTimeout = Duration(seconds: 10);
}
