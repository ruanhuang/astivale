package com.astivale.citybuilder

import android.content.Context
import android.os.Bundle
import android.graphics.Color
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.util.Log
import android.view.Gravity
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import java.util.Locale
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
    // ADR 0018 slice 3: touch palette mirroring the native
    // tool_palette.hpp entries (tool ids = PlayerTool enum).
    // Kotlin only renders + forwards; native validates.
    private data class PaletteEntry(val tool: Int, val en: String,
        val vi: String, val defaultAmount: Long)
    private val palette = listOf(
        PaletteEntry(1, "Homes", "Nhà ở", 100),
        PaletteEntry(2, "Jobs", "Việc làm", 50),
        PaletteEntry(3, "Food", "Thực phẩm", 100),
        PaletteEntry(4, "Health", "Y tế", 50),
        PaletteEntry(5, "Education", "Giáo dục", 50),
        PaletteEntry(6, "Leisure", "Giải trí", 50),
        PaletteEntry(7, "Safety", "An toàn", 50),
        PaletteEntry(8, "Transport", "Giao thông", 50),
        PaletteEntry(9, "Green", "Cây xanh", 50),
        PaletteEntry(10, "Power", "Điện", 100),
        PaletteEntry(11, "Water", "Nước", 100),
        PaletteEntry(12, "Transit", "Xe buýt", 50),
        PaletteEntry(13, "Demolish homes", "Phá nhà ở", 10),
        PaletteEntry(14, "Demolish jobs", "Phá việc làm", 10),
        PaletteEntry(15, "Zone homes", "Quy hoạch nhà ở", 1000),
        PaletteEntry(16, "Zone jobs", "Quy hoạch việc làm", 500),
        PaletteEntry(17, "Zone civic", "Quy hoạch công ích", 2000),
        PaletteEntry(20, "Maintain services", "Bảo trì dịch vụ", 700)
    )
    private val amountSteps = longArrayOf(10, 50, 100, 500, 1000)
    private var paletteIndex = 0
    private var paletteDistrict = 0
    private var paletteStep = 2
    private var speedChoice = 1
    // Policy panel (ADR 0018 slice 3 follow-up): tax tools
    // 18/19 stay off the build palette; rates cycle fixed
    // steps, native validates ranges fail-closed.
    private val incomeTaxSteps = longArrayOf(0, 50, 100, 150, 200, 300)
    private val propertyTaxSteps = longArrayOf(0, 500, 1000, 2000, 5000)
    private var incomeTaxStep = 2
    private var propertyTaxStep = 2
    private var paletteFeedback = ""
    private fun paletteAmount(): Long =
        maxOf(1L, palette[paletteIndex].defaultAmount *
            amountSteps[paletteStep] / 100)
    private fun paletteLabel(): String {
        val e = palette[paletteIndex]
        val name = if (Locale.getDefault().language == "vi") e.vi else e.en
        return "$name x${paletteAmount()} @D$paletteDistrict"
    }
    private val statsTick = object : Runnable {
        override fun run() {
            // On-screen stats: the device gate evidence is Nam's
            // screenshot, so numbers must be visible, not logcat-only.
            val severe = if (thermalStatus >= 3) " (SEVERE+)" else ""
            statsView?.text = safeGetStats() +
                "\nthermal=" + thermalStatus + severe +
                "\ntap overlay: 12k/16k/20k" +
                if (paletteFeedback.isEmpty()) "" else "\n" + paletteFeedback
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
        paletteIndex = savedInstanceState?.getInt("palette", 0)
            ?.coerceIn(0, palette.size - 1) ?: 0
        paletteDistrict = savedInstanceState?.getInt("district", 0)
            ?.coerceIn(0, 3) ?: 0
        paletteStep = savedInstanceState?.getInt("step", 2)
            ?.coerceIn(0, amountSteps.size - 1) ?: 2
        buildPaletteBar()
        handler.post(statsTick)
    }

    private fun buildPaletteBar() {
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setBackgroundColor(0xB0000000.toInt())
        }
        fun btn(label: () -> String, action: () -> Unit): Button {
            val b = Button(this).apply {
                textSize = 13f
                setOnClickListener { action(); (parent as? LinearLayout)?.let { refreshPalette(it) } }
            }
            b.tag = label
            return b
        }
        bar.addView(btn({ "<" }) {
            paletteIndex = (paletteIndex + palette.size - 1) % palette.size
        })
        bar.addView(btn({ paletteLabel() }) {
            paletteIndex = (paletteIndex + 1) % palette.size
        })
        bar.addView(btn({ "D$paletteDistrict" }) {
            paletteDistrict = (paletteDistrict + 1) % 4
        })
        bar.addView(btn({ "x${amountSteps[paletteStep]}" }) {
            paletteStep = (paletteStep + 1) % amountSteps.size
        })
        bar.addView(btn({
            if (Locale.getDefault().language == "vi") "Áp dụng" else "Apply"
        }) { applyPalette() })
        bar.addView(btn({ if (speedChoice == 0) "||" else "${speedChoice}x" }) {
            speedChoice = when (speedChoice) { 1 -> 2; 2 -> 4; 4 -> 0; else -> 1 }
            if (loadError == null) try {
                nativeSetSpeed(speedChoice)
            } catch (t: Throwable) { Log.e(TAG, "native speed failed", t) }
        })
        val policy = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
        }
        policy.addView(btn({
            val v = incomeTaxSteps[incomeTaxStep]
            if (Locale.getDefault().language == "vi")
                "Thuế TN ${v / 10}%" else "Income tax ${v / 10}%"
        }) {
            incomeTaxStep = (incomeTaxStep + 1) % incomeTaxSteps.size
            applyPolicy(18, incomeTaxSteps[incomeTaxStep])
        })
        policy.addView(btn({
            val v = propertyTaxSteps[propertyTaxStep]
            if (Locale.getDefault().language == "vi")
                "Thuế nhà ${v / 1000.0}" else "Property tax ${v / 1000.0}"
        }) {
            propertyTaxStep = (propertyTaxStep + 1) % propertyTaxSteps.size
            applyPolicy(19, propertyTaxSteps[propertyTaxStep])
        })
        val column = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        column.addView(policy)
        column.addView(bar)
        refreshPalette(bar)
        refreshPalette(policy)
        addContentView(column, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.WRAP_CONTENT,
            Gravity.BOTTOM or Gravity.START))
    }

    private fun refreshPalette(bar: LinearLayout) {
        for (i in 0 until bar.childCount) {
            val b = bar.getChildAt(i) as? Button ?: continue
            @Suppress("UNCHECKED_CAST")
            b.text = (b.tag as? () -> String)?.invoke() ?: b.text
        }
    }

    private fun applyPalette() {
        val e = palette[paletteIndex]
        val amount = paletteAmount()
        var accepted = false
        if (loadError == null) try {
            accepted = nativePlayerTool(e.tool, paletteDistrict, amount)
        } catch (t: Throwable) {
            Log.e(TAG, "native palette tool failed", t)
        }
        paletteFeedback = if (accepted) "OK ${paletteLabel()}"
            else "REJECTED ${paletteLabel()}"
        Log.i(TAG, "astivale palette apply tool=${e.tool} " +
            "district=$paletteDistrict amount=$amount accepted=$accepted")
    }

    private fun applyPolicy(tool: Int, amount: Long) {
        var accepted = false
        if (loadError == null) try {
            accepted = nativePlayerTool(tool, 0, amount)
        } catch (t: Throwable) {
            Log.e(TAG, "native policy tool failed", t)
        }
        paletteFeedback = if (accepted) "OK policy tool=$tool amount=$amount"
            else "REJECTED policy tool=$tool amount=$amount"
        Log.i(TAG, "astivale palette policy tool=$tool " +
            "amount=$amount accepted=$accepted")
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putInt("instances", instanceChoice)
        outState.putInt("palette", paletteIndex)
        outState.putInt("district", paletteDistrict)
        outState.putInt("step", paletteStep)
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
