package id.sch.sman1bandung.trash_monitor

import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine

class MainActivity : FlutterActivity() {
    private var setup: WifiSetup? = null

    override fun configureFlutterEngine(flutterEngine: FlutterEngine) {
        super.configureFlutterEngine(flutterEngine)
        setup = WifiSetup(this, flutterEngine.dartExecutor.binaryMessenger)
    }

    override fun onRequestPermissionsResult(code: Int, permissions: Array<out String>, grants: IntArray) {
        if (code == WifiSetup.PERMISSION) setup?.permissionResult()
        else super.onRequestPermissionsResult(code, permissions, grants)
    }

    override fun cleanUpFlutterEngine(flutterEngine: FlutterEngine) {
        setup?.dispose()
        setup = null
        super.cleanUpFlutterEngine(flutterEngine)
    }
}
