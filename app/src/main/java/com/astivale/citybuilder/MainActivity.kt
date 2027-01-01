package com.astivale.citybuilder

import android.content.Context
import android.os.Bundle
import android.graphics.Color
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.util.Log
import android.view.Gravity
import android.widget.FrameLayout
import android.widget.TextView
import com.google.androidgamesdk.GameActivity

/**
 * Phase 0 P6+P3 shell: GameActivity hosts the native engine in
 * libastivale.so. Kotlin only forwards the P3 device-gate knobs:
 * instance count via intent extra (`--ei instances 20000`, snapped
 * natively to 12k/16k/20k, default 12k) and thermal status changes
 * to logcat tag "astivale" so a soak run records both together.
 * No simulation logic lives in Kotlin.
 */
class MainActivity : GameActivity() {

    private external fun nativeSetInstanceCount(count: Int)
    private external fun nativeGetStats(): String
    private external fun nativePlayerTool(tool: Int, district: Int, amount: Long): Boolean
    private external fun nativeSetSpeed(speed: Int)
    private external fun nativeSetThermalSevere(severe: Boolean)

    private fun safeSetInstanceCount(count: Int) {
        if (loadError != null) return
        try { nativeSetInstanceCount(count) } catch (t: Throwable) {
            loadError = "nativeSetInstanceCount: $t"
            Log.e(TAG, "native call failed", t)
        }
    }

    private fun safeGetStats(): String {
        loadError?.let { return "Astivale P3 v0.0.3 LOI TAI THU VIEN:\n$it" }
        return try { nativeGetStats() } catch (t: Throwable) {
            "Astivale P3 v0.0.3 LOI:\n$t"
        }
    }

    private var thermalListener: PowerManager.OnThermalStatusChangedListener? = null
    @Volatile private var thermalStatus: Int = -1
    private var instanceChoice: Int = 12000
    private val handler = Handler(Looper.getMainLooper())
    private var statsView: TextView? = null
    private val statsTick = object : Runnable {
        override fun run() {
            // On-screen stats: the device gate evidence is Nam's
            // screenshot, so numbers must be visible, not logcat-only.
            val severe = if (thermalStatus >= 3) " (SEVERE+)" else ""
            statsView?.text = safeGetStats() +
                "\nthermal=" + thermalStatus + severe +
                "\ntap overlay: 12k/16k/20k"
            handler.postDelayed(this, 1000)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        Log.i(TAG, "astivale MainActivity onCreate loadError=$loadError")
        super.onCreate(savedInstanceState)
        Log.i(TAG, "astivale GameActivity onCreate done")
        val requested = intent?.getIntExtra("instances", 0) ?: 0
        // Keep the tap-cycle in sync with the native snap rules.
        // Saved state (tap-cycle recreate) wins over the launch
        // intent, which still carries the original extra.
        instanceChoice = when {
            savedInstanceState != null ->
                savedInstanceState.getInt("instances", 12000)
            requested == 16000 || requested == 20000 -> requested
            else -> 12000
        }
        safeSetInstanceCount(instanceChoice)
        Log.i(TAG, "P3 requested instances=$requested (0=default 12000)")
        // ADR 0018 shell wiring: scripted tool/speed via intent
        // extras (emulator smoke proof; touch palette is slice 3).
        // Native validates fail-closed; Kotlin never builds commands.
        if (loadError == null) try {
            val speed = intent?.getIntExtra("speed", 1) ?: 1
            nativeSetSpeed(speed)
            // Fresh launch only: recreate() must not re-apply
            // the scripted tool from the original intent.
            val tool = if (savedInstanceState == null)
                intent?.getIntExtra("tool", 0) ?: 0 else 0
            if (tool != 0) {
                val district = intent?.getIntExtra("district", 0) ?: 0
                val amount = (intent?.getIntExtra("amount", 0) ?: 0).toLong()
                val accepted = nativePlayerTool(tool, district, amount)
                Log.i(TAG, "astivale tool intent tool=$tool district=$district amount=$amount accepted=$accepted")
            }
        } catch (t: Throwable) {
            Log.e(TAG, "native tool/speed call failed", t)
        }

        val pm = try {
            getSystemService(Context.POWER_SERVICE) as? PowerManager
        } catch (t: Throwable) { null }
        if (pm != null) try {
            thermalStatus = pm.currentThermalStatus
            Log.i(TAG, "P3 thermal status=$thermalStatus")
            if (loadError == null) try {
                nativeSetThermalSevere(thermalStatus >= 3)
            } catch (t: Throwable) { Log.e(TAG, "native thermal call failed", t) }
            val listener = PowerManager.OnThermalStatusChangedListener { status ->
                thermalStatus = status
                Log.i(TAG, "P3 thermal status changed=$status")
                if (loadError == null) try {
                    nativeSetThermalSevere(status >= 3)
                } catch (t: Throwable) { Log.e(TAG, "native thermal call failed", t) }
            }
            thermalListener = listener
            pm.addThermalStatusListener(mainExecutor, listener)
        } catch (t: Throwable) {
            Log.e(TAG, "thermal listener failed", t)
        }

        val tv = TextView(this).apply {
            setTextColor(Color.WHITE)
            setBackgroundColor(0x80000000.toInt())
            textSize = 14f
            setPadding(24, 16, 24, 16)
            text = "Astivale P3: starting..."
            // Tap cycles 12k -> 16k -> 20k so the device gate can
            // reach the stretch count on a phone without adb.
            // recreate() rebuilds the window; the native atomic
            // count survives in-process.
            setOnClickListener {
                instanceChoice = when (instanceChoice) {
                    12000 -> 16000
                    16000 -> 20000
                    else -> 12000
                }
                safeSetInstanceCount(instanceChoice)
                recreate()
            }
        }
        statsView = tv
        addContentView(
            tv,
            FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP or Gravity.START
            )
        )
        handler.post(statsTick)
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putInt("instances", instanceChoice)
    }

    override fun onDestroy() {
        handler.removeCallbacks(statsTick)
        val pm = getSystemService(Context.POWER_SERVICE) as? PowerManager
        thermalListener?.let { pm?.removeThermalStatusListener(it) }
        thermalListener = null
        super.onDestroy()
    }

    companion object {
        private const val TAG = "astivale"

        // A load failure must show on screen, not kill the app
        // before any UI exists (device gate, 2027-01-01 crash).
        @Volatile var loadError: String? = null

        init {
            try {
                System.loadLibrary("astivale")
            } catch (t: Throwable) {
                loadError = t.toString()
                Log.e(TAG, "loadLibrary astivale failed", t)
            }
        }
    }
}
