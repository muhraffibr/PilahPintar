import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:intl/date_symbol_data_local.dart';
import 'package:provider/provider.dart';
import 'package:shared_preferences/shared_preferences.dart';
import 'package:trash_monitor/app.dart';
import 'package:trash_monitor/core/theme/theme_mode_controller.dart';
import 'package:trash_monitor/data/mock/mock_trash_repository.dart';
import 'package:trash_monitor/models/app_notification.dart';
import 'package:trash_monitor/models/waste_category.dart';
import 'package:trash_monitor/services/notification_service.dart';
import 'package:trash_monitor/state/monitoring_controller.dart';

/// Yang dilihat pengguna saat alat bermasalah, dari Dashboard sampai panel
/// notifikasi. Alat ditiru oleh MockTrashRepository.
void main() {
  late DateTime now;
  late MockTrashRepository repo;

  setUpAll(() async {
    await initializeDateFormatting('id_ID');
    // Font bawaan tes jauh lebih lebar dari Roboto, sehingga teks yang muat di
    // HP bisa dianggap terpotong. Pakai Roboto dari Flutter SDK.
    final fonts = '${Platform.environment['FLUTTER_ROOT']}'
        '/bin/cache/artifacts/material_fonts';
    final roboto = FontLoader('Roboto');
    for (final weight in ['regular', 'medium', 'bold', 'black']) {
      final bytes = File('$fonts/roboto-$weight.ttf').readAsBytesSync();
      roboto.addFont(Future.value(ByteData.sublistView(bytes)));
    }
    await roboto.load();
  });
  setUp(() {
    SharedPreferences.setMockInitialValues({});
    ThemeModeController.instance.value = ThemeMode.system;
    now = DateTime.now(); // format jam di layar mengikuti tanggal hari ini
  });

  Future<void> openApp(WidgetTester t, {double width = 360}) async {
    t.view.physicalSize = Size(width * 3, 2340);
    t.view.devicePixelRatio = 3;
    addTearDown(t.view.reset);
    repo = MockTrashRepository(
      simulate: false,
      startupDelay: Duration.zero,
      clock: () => now,
    );
    await t.pumpWidget(
      ChangeNotifierProvider(
        create: (_) => MonitoringController(
          repository: repo,
          notificationService: NotificationService(),
          clock: () => now,
        )..start(),
        child: const TrashMonitorApp(),
      ),
    );
    await t.pump(const Duration(milliseconds: 100));
    await t.pump(const Duration(seconds: 1));
  }

  Future<void> show(WidgetTester t, Finder target) async {
    await t.ensureVisible(target);
    await t.pump(const Duration(milliseconds: 300));
  }

  /// Tandai notifikasi contoh sebagai dibaca, supaya hanya yang baru tampil.
  Future<void> readAll(WidgetTester t) async {
    final context = t.element(find.byTooltip('Notifikasi'));
    await context.read<MonitoringController>().markAllNotificationsRead();
    await t.pump(const Duration(milliseconds: 100));
  }

  Finder button(String label) => find.ancestor(
        of: find.text(label),
        matching: find.bySubtype<FilledButton>(),
      );
  bool enabled(WidgetTester t, String label) =>
      t.widget<FilledButton>(button(label)).onPressed != null;

  Future<void> pressStart(WidgetTester t) async {
    await show(t, find.text('START SYSTEM'));
    await t.tap(find.text('START SYSTEM'));
    await t.pump(const Duration(milliseconds: 500));
    await t.tap(find.text('Ya, jalankan'));
    await t.pump(const Duration(milliseconds: 600)); // tulis perintah
    await t.pump(const Duration(seconds: 1)); // jawaban perangkat
    await t.pump(const Duration(milliseconds: 300));
  }

  const rejections = {
    'STM_OFFLINE': 'Pengendali konveyor (STM32) tidak merespons.',
    'ESTOP': 'Tombol darurat masih ditekan.',
    'LOCAL_RESET': 'Reset tombol di mesin diperlukan.',
  };
  rejections.forEach((reason, message) {
    testWidgets('START ditolak $reason: alasan tampil dan bisa diulang',
        (t) async {
      await openApp(t);
      repo.startRejectReason = reason;
      await pressStart(t);
      expect(find.textContaining(message), findsWidgets);
      expect(find.text('ONLINE'), findsNothing);
      expect(enabled(t, 'START SYSTEM'), isTrue);

      repo.startRejectReason = null; // masalah di alat sudah dibereskan
      ScaffoldMessenger.of(t.element(find.text('START SYSTEM')))
          .removeCurrentSnackBar();
      await t.pump();
      await pressStart(t);
      expect(find.textContaining(message), findsNothing);
      expect(enabled(t, 'STOP SYSTEM'), isTrue);
      await t.pumpWidget(const SizedBox());
    });
  });

  testWidgets('ESP32 berhenti mengirim: banner offline, kontrol nonaktif',
      (t) async {
    await openApp(t);
    await show(t, find.text('START SYSTEM'));
    expect(enabled(t, 'START SYSTEM'), isTrue);

    repo.setDeviceOnline(false);
    now = now.add(const Duration(seconds: 20));
    await t.pump(const Duration(seconds: 2)); // pemeriksaan tiap detik
    expect(enabled(t, 'START SYSTEM'), isFalse);
    expect(enabled(t, 'STOP SYSTEM'), isFalse);
    expect(
      find.textContaining('Offline — Last update', skipOffstage: false),
      findsOneWidget,
    );

    repo.setDeviceOnline(true);
    await t.pump(const Duration(seconds: 2));
    expect(enabled(t, 'START SYSTEM'), isTrue);
    await t.pumpWidget(const SizedBox());
  });

  testWidgets('tong penuh: peringatan muncul dan bisa ditandai dibaca',
      (t) async {
    await openApp(t);
    await readAll(t);
    now = now.add(const Duration(seconds: 1));
    repo.addCapacity(WasteCategory.organik, 30); // 65% -> 95%
    await t.pump(const Duration(milliseconds: 100));
    await t.pump(const Duration(milliseconds: 500));
    const message = 'Tempat sampah Organik penuh — kapasitas 95%.';
    expect(
      find.descendant(of: find.byType(SnackBar), matching: find.text(message)),
      findsOneWidget,
    );

    await t.tap(find.byTooltip('Notifikasi'));
    await t.pump();
    await t.pump(const Duration(seconds: 1));
    expect(find.text(message), findsWidgets);
    await t.tap(find.text('Tandai semua dibaca'));
    await t.pump(const Duration(milliseconds: 500));
    expect(find.text('Semua peringatan sudah dibaca.'), findsOneWidget);
    expect(find.text('Belum dibaca (0)'), findsOneWidget);
    await t.pumpWidget(const SizedBox());
  });

  // Ukuran huruf mengikuti pengaturan HP. Notifikasi dari hari lain memuat
  // tanggal sehingga baris waktunya paling panjang.
  for (final (width, textScale) in [(360.0, 1.0), (360.0, 1.3), (412.0, 1.3)]) {
    testWidgets('notifikasi lama tidak terpotong: $width dp, huruf $textScale×',
        (t) async {
      await openApp(t, width: width);
      await readAll(t);
      await repo.addNotification(AppNotification(
        id: 'uji-lama',
        type: NotificationType.full,
        message: 'Tempat sampah Organik penuh — kapasitas 95%.',
        timestamp: now.subtract(const Duration(days: 2)),
        isRead: false,
      ));
      await t.tap(find.byTooltip('Notifikasi'));
      await t.pump();
      await t.pump(const Duration(seconds: 1));
      t.platformDispatcher.textScaleFactorTestValue = textScale;
      addTearDown(t.platformDispatcher.clearTextScaleFactorTestValue);
      await t.pump();
      expect(find.text('Ketuk untuk tandai dibaca'), findsOneWidget);
      expect(t.takeException(), isNull);
      await t.pumpWidget(const SizedBox());
    });
  }
}
