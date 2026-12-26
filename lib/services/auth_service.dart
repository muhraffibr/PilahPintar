import 'package:firebase_auth/firebase_auth.dart';
import 'package:firebase_database/firebase_database.dart';

/// Login operator lewat Firebase Authentication (Email/Password).
///
/// Hanya dipakai pada mode Firebase. Mode simulasi tidak memakai login.
/// Sesi tersimpan otomatis oleh Firebase Auth, jadi operator tidak perlu
/// login ulang setiap membuka aplikasi.
class AuthService {
  AuthService(this._auth, this._db);

  final FirebaseAuth _auth;
  final FirebaseDatabase _db;

  /// `null` = belum login.
  Stream<User?> authStateChanges() => _auth.authStateChanges();

  User? get currentUser => _auth.currentUser;

  String? get email => _auth.currentUser?.email;

  Future<void> signIn(String email, String password) async {
    await _auth.signInWithEmailAndPassword(
      email: email.trim(),
      password: password,
    );
  }

  Future<void> signOut() => _auth.signOut();

  // The server checks the operator role independently for every protected path.
  Stream<bool> operatorAccess(String uid) => _db
      .ref('operators/$uid')
      .onValue
      .map((event) => event.snapshot.value == true);

  /// Pesan error login dalam bahasa Indonesia.
  static String describeError(Object error) {
    if (error is FirebaseAuthException) {
      switch (error.code) {
        case 'invalid-email':
          return 'Format email tidak valid.';
        case 'user-disabled':
          return 'Email atau password salah.';
        case 'user-not-found':
        case 'wrong-password':
        case 'invalid-credential':
          return 'Email atau password salah.';
        case 'too-many-requests':
          return 'Terlalu banyak percobaan. Coba lagi beberapa saat lagi.';
        case 'network-request-failed':
          return 'Tidak ada koneksi internet.';
      }
      return 'Login gagal (${error.code}).';
    }
    return 'Login gagal. Coba lagi.';
  }
}
