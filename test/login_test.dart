import 'dart:async';

import 'package:firebase_auth/firebase_auth.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:trash_monitor/core/theme/app_theme.dart';
import 'package:trash_monitor/features/auth/login_screen.dart';
import 'package:trash_monitor/main.dart';
import 'package:trash_monitor/services/auth_service.dart';

class _FakeUser extends Fake implements User {
  _FakeUser(this.uid);

  @override
  final String uid;
}

/// Pengganti Firebase Auth: tidak ada jaringan dan tidak ada akun sungguhan.
class _FakeAuth extends Fake implements AuthService {
  final _users = StreamController<User?>.broadcast();
  final _access = StreamController<bool>.broadcast();
  final attempts = <(String, String)>[];

  User? _user;

  /// Isi `operators/<uid>`. `null` = server belum menjawab.
  bool? access;

  /// Error untuk login berikutnya. `null` = berhasil.
  Object? failure;

  /// Bila diisi, login menunggu sampai completer ini selesai.
  Completer<void>? pending;

  void loginAs(String uid) => _user = _FakeUser(uid);

  void setAccess(bool value) {
    access = value;
    _access.add(value);
  }

  void failAccess(Object error) => _access.addError(error);

  @override
  User? get currentUser => _user;

  @override
  Stream<User?> authStateChanges() => _users.stream;

  @override
  Stream<bool> operatorAccess(String uid) => Stream.multi((c) {
        if (access case final value?) c.add(value);
        final sub = _access.stream.listen(c.add, onError: c.addError);
        c.onCancel = sub.cancel;
      });

  @override
  Future<void> signIn(String email, String password) async {
    attempts.add((email, password));
    await pending?.future;
    if (failure case final error?) throw error;
    loginAs('uid-uji');
    _users.add(_user);
  }

  @override
  Future<void> signOut() async {
    _user = null;
    _users.add(null);
  }
}

FirebaseAuthException _authError(String code) =>
    FirebaseAuthException(code: code);

void main() {
  late _FakeAuth auth;
  setUp(() => auth = _FakeAuth());

  final email = find.widgetWithText(TextFormField, 'Email');
  final password = find.widgetWithText(TextFormField, 'Kata sandi');
  final submit = find.widgetWithText(FilledButton, 'Masuk');

  void phoneSize(WidgetTester t) {
    t.view.physicalSize = const Size(1080, 2340); // 360 × 780 dp
    t.view.devicePixelRatio = 3;
    addTearDown(t.view.reset);
  }

  group('Layar login', () {
    Future<void> open(WidgetTester t) async {
      phoneSize(t);
      await t.pumpWidget(
        MaterialApp(theme: AppTheme.light(), home: LoginScreen(auth: auth)),
      );
    }

    testWidgets('isian kosong atau email salah format tidak dikirim', (t) async {
      await open(t);
      await t.tap(submit);
      await t.pump();
      expect(find.text('Masukkan email yang valid'), findsOneWidget);
      expect(find.text('Masukkan kata sandi'), findsOneWidget);

      await t.enterText(email, 'bukan-email');
      await t.enterText(password, 'sandi-uji');
      await t.tap(submit);
      await t.pump();
      expect(find.text('Masukkan email yang valid'), findsOneWidget);
      expect(auth.attempts, isEmpty);
    });

    testWidgets('selama proses, tombol nonaktif dan login dikirim sekali',
        (t) async {
      auth.pending = Completer<void>();
      await open(t);
      await t.enterText(email, 'operator@example.com');
      await t.enterText(password, 'sandi-uji');
      await t.tap(submit);
      await t.pump();

      expect(find.byType(CircularProgressIndicator), findsOneWidget);
      expect(t.widget<FilledButton>(find.byType(FilledButton)).onPressed, isNull);
      // Tombol "selesai" di keyboard juga tidak boleh mengirim ulang.
      await t.showKeyboard(password);
      await t.testTextInput.receiveAction(TextInputAction.done);
      await t.pump();
      expect(auth.attempts, [('operator@example.com', 'sandi-uji')]);

      auth.pending!.complete();
      await t.pumpAndSettle();
      expect(submit, findsOneWidget);
    });

    testWidgets('sandi salah: pesan muncul, sandi dikosongkan, bisa coba lagi',
        (t) async {
      auth.failure = _authError('invalid-credential');
      await open(t);
      await t.enterText(email, 'operator@example.com');
      await t.enterText(password, 'sandi-salah');
      await t.tap(submit);
      await t.pumpAndSettle();
      expect(find.text('Email atau password salah.'), findsOneWidget);
      expect(find.text('sandi-salah'), findsNothing);
      expect(find.text('operator@example.com'), findsOneWidget);

      auth.failure = null;
      await t.enterText(password, 'sandi-uji');
      await t.tap(submit);
      await t.pumpAndSettle();
      expect(find.text('Email atau password salah.'), findsNothing);
      expect(auth.attempts, hasLength(2));
    });

    testWidgets('kata sandi tersembunyi sampai ikon mata diketuk', (t) async {
      await open(t);
      bool hidden() => t
          .widget<EditableText>(
            find.descendant(of: password, matching: find.byType(EditableText)),
          )
          .obscureText;
      expect(hidden(), isTrue);
      await t.tap(find.byTooltip('Tampilkan'));
      await t.pump();
      expect(hidden(), isFalse);
      await t.tap(find.byTooltip('Sembunyikan'));
      await t.pump();
      expect(hidden(), isTrue);
    });
  });

  group('Pesan error login', () {
    test('kode Firebase diterjemahkan', () {
      const expected = {
        'invalid-email': 'Format email tidak valid.',
        'too-many-requests':
            'Terlalu banyak percobaan. Coba lagi beberapa saat lagi.',
        'network-request-failed': 'Tidak ada koneksi internet.',
        'kode-baru': 'Login gagal (kode-baru).',
      };
      expected.forEach((code, text) {
        expect(AuthService.describeError(_authError(code)), text);
      });
      expect(AuthService.describeError(Exception('x')), 'Login gagal. Coba lagi.');
    });

    test('tidak membocorkan apakah sebuah email terdaftar', () {
      final messages = {
        for (final code in [
          'user-not-found',
          'wrong-password',
          'invalid-credential',
          'user-disabled',
        ])
          AuthService.describeError(_authError(code)),
      };
      expect(messages, {'Email atau password salah.'});
    });
  });

  group('Penjaga akses operator', () {
    final app = find.text('ISI APLIKASI');
    const denied =
        'Akun ini belum terdaftar sebagai operator. Hubungi pengelola alat.';

    Future<void> open(WidgetTester t) async {
      phoneSize(t);
      await t.pumpWidget(
        AuthGate(
          auth: auth,
          appBuilder: () => const MaterialApp(home: Text('ISI APLIKASI')),
        ),
      );
      await t.pump();
    }

    testWidgets('login sebagai operator membuka aplikasi', (t) async {
      auth.access = true;
      await open(t);
      expect(find.byType(LoginScreen), findsOneWidget);
      expect(app, findsNothing);

      await t.enterText(email, 'operator@example.com');
      await t.enterText(password, 'sandi-uji');
      await t.tap(submit);
      await t.pumpAndSettle();
      expect(app, findsOneWidget);
      expect(find.byType(LoginScreen), findsNothing);
    });

    testWidgets('akun yang bukan operator ditolak dan bisa keluar', (t) async {
      auth
        ..loginAs('uid-esp32')
        ..access = false;
      await open(t);
      expect(find.text(denied), findsOneWidget);
      expect(app, findsNothing);

      await t.tap(find.text('Keluar'));
      await t.pumpAndSettle();
      expect(find.byType(LoginScreen), findsOneWidget);
    });

    testWidgets('aplikasi tetap tertutup selama akses diperiksa', (t) async {
      auth.loginAs('uid-uji');
      await open(t);
      expect(find.text('Memeriksa akses operator…'), findsOneWidget);
      expect(app, findsNothing);
    });

    testWidgets('akses dicabut saat aplikasi terbuka: aplikasi menutup',
        (t) async {
      auth
        ..loginAs('uid-uji')
        ..access = true;
      await open(t);
      expect(app, findsOneWidget);

      auth.setAccess(false);
      await t.pumpAndSettle();
      expect(app, findsNothing);
      expect(find.text(denied), findsOneWidget);
    });

    testWidgets('akses gagal diperiksa: aplikasi tidak terbuka', (t) async {
      auth.loginAs('uid-uji');
      await open(t);
      auth.failAccess(Exception('permission-denied'));
      await t.pumpAndSettle();
      expect(
        find.textContaining('Akses tidak dapat diverifikasi'),
        findsOneWidget,
      );
      expect(app, findsNothing);
    });
  });
}
