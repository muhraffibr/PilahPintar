import 'dart:async';

import 'package:flutter_test/flutter_test.dart';
import 'package:trash_monitor/data/mock/mock_trash_repository.dart';
import 'package:trash_monitor/models/app_notification.dart';
import 'package:trash_monitor/services/notification_service.dart';
import 'package:trash_monitor/state/monitoring_controller.dart';

/// Mencatat isi panel notifikasi HP tanpa plugin Android.
class _FakePhone extends NotificationService {
  int sent = 0;
  bool showing = false;

  @override
  Future<void> show(AppNotification notification) async {
    if (notification.type != NotificationType.connectionLost) return;
    sent++;
    showing = true;
  }

  @override
  Future<void> clearConnectionLost() async => showing = false;
}

/// Repository simulasi yang koneksi ponsel ke servernya bisa diputus.
class _Repo extends MockTrashRepository {
  _Repo({required super.clock})
      : super(simulate: false, startupDelay: Duration.zero);

  final _backend = StreamController<bool>.broadcast();

  void setBackend(bool connected) => _backend.add(connected);

  @override
  Stream<bool> watchBackendConnection() => _backend.stream;
}

/// Notifikasi "Koneksi terputus". testWidgets dipakai karena waktunya buatan:
/// hasil tes tidak bergantung pada kecepatan komputer.
void main() {
  late DateTime now;
  late _Repo repo;
  late _FakePhone phone;
  late MonitoringController controller;

  Future<void> start(WidgetTester t) async {
    now = DateTime(2026, 12, 26, 12);
    repo = _Repo(clock: () => now);
    phone = _FakePhone();
    controller = MonitoringController(
      repository: repo,
      notificationService: phone,
      clock: () => now,
    )..start();
    await t.pump(const Duration(milliseconds: 100));
    expect(controller.deviceOnline, isTrue);
  }

  Future<void> pass(WidgetTester t, int seconds) async {
    for (var i = 0; i < seconds; i++) {
      now = now.add(const Duration(seconds: 1));
      await t.pump(const Duration(seconds: 1));
    }
  }

  /// ESP32 diam selama [seconds] lalu mengirim lagi.
  Future<void> silence(WidgetTester t, int seconds) async {
    repo.setDeviceOnline(false);
    await pass(t, seconds);
    repo.setDeviceOnline(true);
    await pass(t, 1);
  }

  int saved(NotificationType type, String text) => controller.notifications
      .where((n) =>
          n.type == type &&
          n.message.contains(text) &&
          !n.timestamp.isBefore(DateTime(2026, 12, 26, 12)))
      .length;

  testWidgets('kiriman ESP32 yang macet sebentar tidak dinotifikasikan',
      (t) async {
    await start(t);
    for (final gap in [16, 20, 26]) {
      repo.setDeviceOnline(false);
      await pass(t, gap);
      expect(controller.deviceOnline, isFalse, reason: 'jeda $gap detik');
      repo.setDeviceOnline(true);
      await pass(t, 1);
      expect(controller.deviceOnline, isTrue);
    }
    expect(phone.sent, 0);
    expect(saved(NotificationType.connectionLost, ''), 0);
    expect(saved(NotificationType.info, 'pulih'), 0);
    controller.dispose();
  });

  testWidgets('macet sebentar lalu dicabut: hanya satu notifikasi', (t) async {
    await start(t);
    await silence(t, 20);
    repo.setDeviceOnline(false);
    await pass(t, 40);
    expect(phone.sent, 0);
    await pass(t, 10);
    expect(phone.sent, 1);
    await pass(t, 300);
    expect(phone.sent, 1);
    expect(saved(NotificationType.connectionLost, ''), 1);
    controller.dispose();
  });

  testWidgets('notifikasi hilang saat koneksi pulih, muncul lagi bila putus',
      (t) async {
    await start(t);
    await silence(t, 60);
    expect(phone.sent, 1);
    expect(phone.showing, isFalse);
    expect(saved(NotificationType.info, 'pulih'), 1);

    repo.setDeviceOnline(false);
    await pass(t, 60);
    expect(phone.sent, 2);
    expect(phone.showing, isTrue);
    controller.dispose();
  });

  testWidgets('internet ponsel putus tidak dianggap ESP32 putus', (t) async {
    await start(t);
    repo
      ..setBackend(false)
      ..setDeviceOnline(false); // data tidak sampai ke ponsel
    await pass(t, 120);
    expect(controller.deviceOnline, isFalse);
    expect(phone.sent, 0);

    // Tersambung lagi: data lama masih terlihat sesaat sebelum data baru tiba.
    repo.setBackend(true);
    await pass(t, 3);
    expect(phone.sent, 0);
    for (var i = 0; i < 12; i++) {
      repo.setDeviceOnline(true); // heartbeat tiap 5 detik
      await pass(t, 5);
    }
    expect(controller.deviceOnline, isTrue);
    expect(phone.sent, 0);
    controller.dispose();
  });

  testWidgets('perangkat yang sudah mati saat aplikasi dibuka tidak dinotifikasikan',
      (t) async {
    now = DateTime(2026, 12, 26, 12);
    repo = _Repo(clock: () => now)..setDeviceOnline(false);
    phone = _FakePhone();
    final started = now;
    controller = MonitoringController(
      repository: repo,
      notificationService: phone,
      clock: () => now,
    );
    now = started.add(const Duration(minutes: 5));
    controller.start();
    await t.pump(const Duration(milliseconds: 100));
    await pass(t, 60);
    expect(controller.deviceOnline, isFalse);
    expect(phone.sent, 0);
    controller.dispose();
  });
}
