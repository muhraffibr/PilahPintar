import 'dart:convert';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:trash_monitor/core/theme/app_theme.dart';
import 'package:trash_monitor/features/settings/wifi_setup_screen.dart';

void main() {
  test('SSID UTF-8, spasi, dan batas byte mengikuti bingkai ESP32', () {
    final name = 'é' * 16;
    final packet = wifiFrame(name, ' ${'x' * 62}');
    expect(packet.length, 96);
    expect(packet.first, 32);
    expect(utf8.decode(packet.sublist(1, 33)), name);
    expect(packet[33], 32);
    expect(() => wifiFrame(' ', 'password'), throwsFormatException);
    expect(() => wifiFrame('${name}a', 'password'), throwsFormatException);
    expect(() => wifiFrame(name, 'tooShor'), throwsFormatException);
    expect(() => wifiFrame(name, 'x' * 64), throwsFormatException);
    expect(() => wifiFrame(name, 'demoWifi\x00'), throwsFormatException);
  });

  const channel = MethodChannel('pilahpintar/wifi_setup');
  Future<void> open(
    WidgetTester t,
    Future<Object?> Function(MethodCall) handler,
  ) async {
    final bus =
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
    bus.setMockMethodCallHandler(channel, handler);
    addTearDown(() => bus.setMockMethodCallHandler(channel, null));
    t.view.physicalSize = const Size(1080, 2250);
    t.view.devicePixelRatio = 3;
    addTearDown(t.view.reset);
    await t.pumpWidget(
      MaterialApp(theme: AppTheme.light(), home: const WifiSetupScreen()),
    );
    await t.ensureVisible(find.text('Cari ESP32'));
    await t.tap(find.text('Cari ESP32'));
    await t.pumpAndSettle();
  }

  testWidgets('izin Bluetooth ditolak, pencarian bisa diulang', (t) async {
    await open(t, (call) async {
      if (call.method == 'scan') {
        throw PlatformException(code: 'ble', message: 'Izin ditolak');
      }
      return null;
    });
    expect(find.text('Izin ditolak'), findsOneWidget);
    expect(find.text('Cari ESP32'), findsOneWidget);
  });

  testWidgets('pilih SSID, gagal, coba lagi, berhasil', (t) async {
    var attempts = 0;
    await open(t, (call) async {
      switch (call.method) {
        case 'scan':
          return {'ABC': 'PilahPintar-1234'};
        case 'connect':
          expect(call.arguments, 'ABC');
          return ['Wi-Fi uji'];
        case 'submit':
          expect(call.arguments, wifiFrame('Wi-Fi uji', 'demoWifi'));
          return ++attempts == 1 ? 'FAILED' : 'OK';
      }
      return null;
    });
    await t.ensureVisible(find.text('PilahPintar-1234'));
    await t.tap(find.text('PilahPintar-1234'));
    await t.pumpAndSettle();
    await t.tap(find.text('Wi-Fi uji'));
    await t.pumpAndSettle();
    for (var n = 0; n < 2; n++) {
      await t.enterText(find.byType(TextField).last, 'demoWifi');
      await t.ensureVisible(find.text('Hubungkan Wi-Fi'));
      await t.tap(find.text('Hubungkan Wi-Fi'));
      await t.pumpAndSettle();
      if (n == 0) {
        expect(
          find.textContaining('Pengaturan lama masih tersimpan'),
          findsOneWidget,
        );
        expect(find.text('demoWifi'), findsNothing);
      }
    }
    expect(find.textContaining('ESP32 terhubung ke Wi-Fi uji'), findsOneWidget);
    expect(find.byType(TextField), findsNothing);
  });

  testWidgets('pemulihan memerlukan persetujuan dan tidak mengirim sandi', (
    t,
  ) async {
    var sent = 0;
    await open(t, (call) async {
      if (call.method == 'scan') return {'ABC': 'Alat'};
      if (call.method == 'connect') return <String>[];
      if (call.method == 'submit') {
        expect(call.arguments, [0]);
        sent++;
        return 'RESET';
      }
      return null;
    });
    await t.ensureVisible(find.text('Alat'));
    await t.tap(find.text('Alat'));
    await t.pumpAndSettle();
    for (final label in ['Batal', 'Pulihkan']) {
      await t.ensureVisible(find.text('Pulihkan Wi-Fi bawaan'));
      await t.tap(find.text('Pulihkan Wi-Fi bawaan'));
      await t.pumpAndSettle();
      expect(sent, 0);
      await t.tap(find.text(label));
      await t.pumpAndSettle();
    }
    expect(sent, 1);
    expect(find.text('Pengaturan Wi-Fi bawaan dipulihkan.'), findsOneWidget);
  });
}
