package com.astivale.citybuilder

import android.content.Context
import android.os.Bundle
import android.graphics.Color
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.util.Log
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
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
    private external fun nativeSetLanguage(code: Int)
    private external fun nativeGetStats(): String
    private external fun nativePlayerTool(tool: Int, district: Int, amount: Long, cellX: Int, cellZ: Int): Boolean
    private external fun nativeSetSpeed(speed: Int)
    private external fun nativeNewCity(): Boolean
    private external fun nativeSetDebugDraw(mode: Int)
    private external fun nativeSetThermalSevere(severe: Boolean)
    private external fun nativeCameraGesture(kind: Int, a: Float, b: Float): Boolean
    private external fun nativePickDistrict(ndcX: Float, ndcY: Float, aspect: Float): Int
    private external fun nativePickCell(ndcX: Float, ndcY: Float, aspect: Float): Long
    private external fun nativeCanPlace(tool: Int, district: Int, cellX: Int, cellZ: Int): Boolean
    private external fun nativeSetPreview(tool: Int, district: Int, cellX: Int, cellZ: Int)
    private external fun nativeSetRoadPreview(district: Int, x0: Int, z0: Int, x1: Int, z1: Int)
    private external fun nativeRoadTool(tool: Int, district: Int, x0: Int, z0: Int, x1: Int, z1: Int): Boolean
    private external fun nativeDistrictInfo(district: Int): String
    private external fun nativeDistrictCount(): Int
    private external fun nativeObjectiveLine(): String
    private external fun nativeExpansionLine(): String
    private external fun nativeObjectiveToast(): Long
    // ADR 0020 slice 3: objective names by native id (1..7).
    private val objectiveNames = listOf(
        "First thousand residents" to "Một nghìn cư dân đầu tiên",
        "Solvent town" to "Thị trấn vững ngân sách",
        "Content city" to "Thành phố hài lòng",
        "Vertical-slice city" to "Thành phố 50 nghìn dân",
        "Large city" to "Thành phố lớn",
        "Metropolis" to "Đô thị lớn",
        "Megacity" to "Siêu đô thị"
    )

    private fun safeSetInstanceCount(count: Int) {
        if (loadError != null) return
        try { nativeSetInstanceCount(count) } catch (t: Throwable) {
            loadError = "nativeSetInstanceCount: $t"
            Log.e(TAG, "native call failed", t)
        }
    }

    private fun safeGetStats(): String {
        // Slice 8am: startup failure stays visible and
        // bilingual (defensive final polish); the exact
        // native error follows for diagnosis.
        val vi = Locale.getDefault().language == "vi"
        loadError?.let {
            return (if (vi) "Astivale: lỗi tải thư viện:\n"
                else "Astivale: library load error:\n") + it
        }
        return try { nativeGetStats() } catch (t: Throwable) {
            (if (vi) "Astivale: lỗi:\n" else "Astivale: error:\n") +
                t.toString()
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
        PaletteEntry(20, "Maintain services", "Bảo trì dịch vụ", 700),
        PaletteEntry(21, "Road (drag)", "Đường (kéo)", 0),
        PaletteEntry(22, "Demolish road", "Phá đường", 0),
        // ADR 0026 slice 3b: amount 0; native substitutes
        // the expected new district id (see android_main).
        PaletteEntry(23, "New district", "Quận mới", 0),
        // ADR 0026 slice 6b: amount 0; native expands only
        // the missing seed pieces for the selected district.
        PaletteEntry(24, "Seed district", "Gieo quận", 0)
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
    private val propertyTaxSteps = longArrayOf(0, 500, 1000, 2000, 5000, 10000, 25000)
    private var incomeTaxStep = 2
    private var propertyTaxStep = 2
    private var paletteFeedback = ""
    // Slice 8av: in-game help overlay (bilingual), toggled
    // by the ? button in the policy row; hidden by default
    // so it never covers the city or smoke screenshots.
    private var helpView: TextView? = null
    private fun helpText(): String = if (isVi()) """Cách chơi Astivale
• Kéo 1 ngón: di chuyển bản đồ. Chụm 2 ngón: phóng to/thu nhỏ, xoay và nghiêng góc nhìn. Chạm đúp: phóng to một bước.
• Chạm vào quận để chọn quận đó. Hàng dưới cùng: chọn công cụ, quận, số lượng rồi bấm Áp dụng.
• Xây nhà ở + việc làm trước, rồi dịch vụ (thực phẩm, y tế, giáo dục, điện, nước...) để dân hài lòng và chuyển đến.
• Công cụ Đường: kéo trên bản đồ. Quận mới: mở khi đủ dân, sau đó dùng Gieo quận.
• Nút tốc độ: 1x/2x/4x/tạm dừng. Thuế thu nhập và thuế nhà ở hàng trên.
• Dòng mục tiêu ở trên cho biết đích tiếp theo; số (+x/tháng) cạnh ngân khố là lãi/lỗ tháng gần nhất; khi lỗ, dòng dự trữ cho biết ngân khố còn đủ mấy tháng, thuế cao quá sẽ đuổi dân; nhà-ở/việc-làm gần 100% là lúc xây thêm nhà/việc.
• Thành phố tự lưu mỗi tháng trong game. Chạm ? lần nữa để đóng.""" else """How to play Astivale
• Drag with one finger to pan. Pinch with two fingers to zoom, rotate and tilt. Double-tap zooms in one step.
• Tap a district to select it. Bottom row: pick a tool, district and amount, then tap Apply.
• Build homes + jobs first, then services (food, health, education, power, water...) so residents stay content and move in.
• Road tool: drag on the map. New district unlocks as population grows; then use Seed district.
• Speed button: 1x/2x/4x/pause. Income and property tax are in the top row.
• The objective line up top shows the next goal; the (+x/mo) beside the treasury is last month's net; when bleeding, the runway shows how many months the treasury covers, taxes set too high drive residents away; occ/jobs near 100% means build more homes/jobs.
• The city auto-saves every in-game month. Tap ? again to close."""
    // ADR 0024 slice 2: two-tap new-city confirm; first tap
    // arms for 5 s, second tap inside the window resets.
    private var newCityArmedAtMs = 0L
    // Smoke-only scripted camera check, deferred to the first
    // stats tick: in onCreate the sim thread has not published
    // district info yet (len=0 in run 53191031768).
    private var camSmokePending = false
    private var hudInfoLogged = ""
    private fun paletteAmount(): Long =
        maxOf(1L, palette[paletteIndex].defaultAmount *
            amountSteps[paletteStep] / 100)
    private fun paletteLabel(): String {
        val e = palette[paletteIndex]
        val name = if (Locale.getDefault().language == "vi") e.vi else e.en
        // Expansion has no amount step / target district;
        // the HUD expansion line shows pop needed + cost.
        if (e.tool == 23) return name
        if (e.tool == 24) return "$name @D$paletteDistrict"
        return "$name x${paletteAmount()} @D$paletteDistrict"
    }
    // Slice 8al: palette feedback follows device locale
    // like the palette/HUD labels (8ah); English keys in
    // logcat stay unchanged for smoke evidence.
    private fun isVi() = Locale.getDefault().language == "vi"
    private fun okPrefix() = if (isVi()) "Đã áp dụng" else "OK"
    private fun rejectedPrefix() =
        if (isVi()) "Bị từ chối" else "REJECTED"
    private fun blockedPrefix() =
        if (isVi()) "Bị chặn" else "BLOCKED"
    // Slice 8at: tactile apply/reject feedback so the
    // result is felt, not only read in the HUD line.
    // View haptics need no VIBRATE permission and honour
    // the system touch-feedback setting; old constants
    // (KEYBOARD_TAP/LONG_PRESS) stay valid at minSdk 29.
    private fun feedbackHaptic(accepted: Boolean) {
        try {
            statsView?.performHapticFeedback(
                if (accepted)
                    HapticFeedbackConstants.KEYBOARD_TAP
                else HapticFeedbackConstants.LONG_PRESS)
        } catch (t: Throwable) {
            Log.e(TAG, "haptic failed", t)
        }
    }
    private val statsTick = object : Runnable {
        override fun run() {
            // On-screen stats: the device gate evidence is Nam's
            // screenshot, so numbers must be visible, not logcat-only.
            // Slice 8bw: thermal is a player warning only
            // when severe; the raw status stays in logcat.
            val severe = if (thermalStatus >= 3)
                if (isVi()) " (máy nóng, giảm tốc độ)"
                else " (thermal severe, slowing)" else ""
            if (camSmokePending && loadError == null) {
                camSmokePending = false
                try {
                    val ok = nativeCameraGesture(0, 0.1f, 0f)
                    val picked = nativePickDistrict(0f, 0f, 16f / 9f)
                    val info = nativeDistrictInfo(
                        if (picked >= 0) picked else 0)
                    Log.i(TAG, "astivale cam intent ok=$ok " +
                        "picked=$picked info=$info")
                    if (picked >= 0) paletteDistrict = picked
                } catch (t: Throwable) {
                    Log.e(TAG, "cam intent failed", t)
                }
            }
            val objective = if (loadError == null) try {
                nativeObjectiveLine()
            } catch (t: Throwable) { "" } else ""
            val expansion = if (loadError == null) try {
                nativeExpansionLine()
            } catch (t: Throwable) { "" } else ""
            // Selected-district info in HUD: the palette
            // district (tap pick / D cycle) drives it, so a
            // newly founded D2 is inspectable in game, not
            // only in logcat. Stale selection wraps to 0.
            val districtInfo = if (loadError == null) try {
                val count = nativeDistrictCount().coerceIn(1, 64)
                if (paletteDistrict >= count) paletteDistrict = 0
                val info = nativeDistrictInfo(paletteDistrict)
                // Log on info change, not once per
                // district: first tick can precede the
                // scripted tool applying (CI 53275192478
                // logged D2 queued=0, hint never updated
                // in logcat, smoke grep missed).
                if (info.isNotEmpty() &&
                    hudInfoLogged != info) {
                    hudInfoLogged = info
                    Log.i(TAG, "astivale hud district " +
                        "d=$paletteDistrict info=$info")
                }
                info
            } catch (t: Throwable) { "" } else ""
            // Completion toast: native announces each objective
            // once; baseline on load is silent.
            if (loadError == null) try {
                val packed = nativeObjectiveToast()
                val doneId = (packed and 0xFF).toInt()
                val grant = packed shr 8
                if (doneId in 1..objectiveNames.size) {
                    val pair = objectiveNames[doneId - 1]
                    val name = if (Locale.getDefault().language == "vi")
                        pair.second else pair.first
                    val prefix = if (Locale.getDefault().language == "vi")
                        "Mục tiêu hoàn thành: " else "Objective complete: "
                    val suffix = if (grant > 0) " +$grant" else ""
                    Toast.makeText(this@MainActivity,
                        prefix + name + suffix,
                        Toast.LENGTH_LONG).show()
                    feedbackHaptic(true)  // 8at
                    Log.i(TAG, "astivale objective toast " +
                        "id=$doneId grant=$grant")
                }
            } catch (t: Throwable) {
                Log.e(TAG, "objective toast failed", t)
            }
            statsView?.text = safeGetStats() +
                (if (objective.isEmpty()) "" else "\n" + objective) +
                (if (expansion.isEmpty()) "" else "\n" + expansion) +
                (if (districtInfo.isEmpty()) "" else "\n" + districtInfo) +
                severe +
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
        // Slice 8ah: native HUD labels follow device locale.
        if (loadError == null) try {
            nativeSetLanguage(
                if (Locale.getDefault().language == "vi") 1 else 0)
        } catch (t: Throwable) {
            Log.e(TAG, "nativeSetLanguage failed", t)
        }
        Log.i(TAG, "P3 requested instances=$requested (0=default 12000)")
        // ADR 0018 shell wiring: scripted tool/speed via intent
        // extras (emulator smoke proof; touch palette is slice 3).
        // Native validates fail-closed; Kotlin never builds commands.
        if (loadError == null) try {
            val speed = savedInstanceState?.getInt("speed", -1)
                ?.takeIf { it in intArrayOf(0, 1, 2, 4) }
                ?: (intent?.getIntExtra("speed", 1) ?: 1)
            speedChoice = if (speed in intArrayOf(0, 1, 2, 4))
                speed else 1
            nativeSetSpeed(speedChoice)
            nativeSetDebugDraw(
                intent?.getIntExtra("debug_draw", 0) ?: 0)
            // Fresh launch only: recreate() must not re-apply
            // the scripted tool from the original intent.
            val tool = if (savedInstanceState == null)
                intent?.getIntExtra("tool", 0) ?: 0 else 0
            // ADR 0019 slice 3 smoke proof: scripted camera
            // pan + centre tap pick via intent extras, run on
            // the first stats tick (district info published).
            if (savedInstanceState == null &&
                (intent?.getIntExtra("cam", 0) ?: 0) != 0)
                camSmokePending = true
            if (tool != 0) {
                val district = intent?.getIntExtra("district", 0) ?: 0
                val amount = (intent?.getIntExtra("amount", 0) ?: 0).toLong()
                val cellX = intent?.getIntExtra("cell_x", -1) ?: -1
                val cellZ = intent?.getIntExtra("cell_z", -1) ?: -1
                val accepted = nativePlayerTool(tool, district, amount, cellX, cellZ)
                Log.i(TAG, "astivale tool intent tool=$tool district=$district amount=$amount cell=$cellX,$cellZ accepted=$accepted")
            }
            // ADR 0023 slice 3b smoke proof: scripted road
            // drag via intent extras (same nativeRoadTool
            // path as the touch drag; native validates).
            val roadTool = if (savedInstanceState == null)
                intent?.getIntExtra("road_tool", 0) ?: 0 else 0
            // ADR 0024 slice 2 smoke proof: new_city=1 stages
            // a reset the native live loop applies (no race
            // with load-or-found; fresh launch only).
            if (savedInstanceState == null &&
                (intent?.getIntExtra("new_city", 0) ?: 0) != 0) {
                val accepted = nativeNewCity()
                Log.i(TAG, "astivale new city intent accepted=$accepted")
            }
            if (roadTool != 0) {
                val district = intent?.getIntExtra("district", 0) ?: 0
                val x0 = intent?.getIntExtra("road_x0", -1) ?: -1
                val z0 = intent?.getIntExtra("road_z0", -1) ?: -1
                val x1 = intent?.getIntExtra("road_x1", -1) ?: -1
                val z1 = intent?.getIntExtra("road_z1", -1) ?: -1
                val accepted = nativeRoadTool(roadTool, district, x0, z0, x1, z1)
                Log.i(TAG, "astivale road intent tool=$roadTool district=$district $x0,$z0-$x1,$z1 accepted=$accepted")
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
            // Compact HUD: stats stay readable in smoke
            // screenshots without covering the town plot.
            // Slice 8bx: lighter HUD backdrop so more
            // city shows through the stats block.
            setBackgroundColor(0x52000000.toInt())
            textSize = 11f
            // Top inset clears the status bar: the pop
            // line was hidden behind it in the seed
            // screenshot (CI 53281102368).
            val density = resources.displayMetrics.density
            setPadding(16, (30 * density).toInt() + 6, 16, 8)
            text = if (Locale.getDefault().language == "vi")
                "Astivale: đang khởi động..." else "Astivale: starting..."
            // Slice 8aq: the stats HUD is clickable (instance
            // count cycle); give TalkBack a stable bilingual
            // description instead of the changing stats text.
            contentDescription =
                if (Locale.getDefault().language == "vi")
                    "Thống kê thành phố. Chạm để đổi số tòa nhà hiển thị."
                else "City statistics. Tap to change the displayed building count."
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
        val help = TextView(this).apply {
            setTextColor(Color.WHITE)
            setBackgroundColor(0xD9000000.toInt())
            textSize = 14f
            val density = resources.displayMetrics.density
            setPadding((16 * density).toInt(), (12 * density).toInt(),
                (16 * density).toInt(), (12 * density).toInt())
            text = helpText()
            // Slice 8az: first launch opens help once so a
            // new player is not dropped into the HUD cold;
            // marked seen immediately, later launches and
            // smoke seed shots stay clean. ? reopens it.
            val prefs = getSharedPreferences(
                "astivale_shell", Context.MODE_PRIVATE)
            if (!prefs.getBoolean("help_seen", false)) {
                visibility = android.view.View.VISIBLE
                prefs.edit().putBoolean("help_seen", true).apply()
                Log.i(TAG, "astivale help first-launch shown")
            } else {
                visibility = android.view.View.GONE
            }
            setOnClickListener { visibility = android.view.View.GONE }
        }
        helpView = help
        addContentView(help, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.WRAP_CONTENT,
            Gravity.CENTER))
        paletteIndex = savedInstanceState?.getInt("palette", 0)
            ?.coerceIn(0, palette.size - 1) ?: 0
        // palette_district intent (smoke): preselect the
        // district the HUD/palette target, e.g. founded D2.
        paletteDistrict = savedInstanceState?.getInt("district", 0)
            ?.coerceIn(0, 63)
            ?: (intent?.getIntExtra("palette_district", 0) ?: 0)
                .coerceIn(0, 63)
        paletteStep = savedInstanceState?.getInt("step", 2)
            ?.coerceIn(0, amountSteps.size - 1) ?: 2
        incomeTaxStep = savedInstanceState?.getInt("inctax", 2)
            ?.coerceIn(0, incomeTaxSteps.size - 1) ?: 2
        propertyTaxStep = savedInstanceState?.getInt("proptax", 2)
            ?.coerceIn(0, propertyTaxSteps.size - 1) ?: 2
        buildPaletteBar()
        handler.post(statsTick)
    }

    // Preview ghost clear, safe when the native lib failed
    // to load (palette buttons are not in a try/catch).
    private fun clearPreview() {
        if (loadError == null) try {
            nativeSetPreview(0, 0, 0, 0)
        } catch (t: Throwable) {
            Log.e(TAG, "native preview clear failed", t)
        }
    }

    private fun buildPaletteBar() {
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setBackgroundColor(0xB0000000.toInt())
        }
        fun btn(label: () -> String,
                description: (() -> String)? = null,
                action: () -> Unit): Button {
            val b = Button(this).apply {
                textSize = 13f
                // Slice 8ap: 48dp minimum touch target height
                // for every palette/policy button (phone use).
                minHeight = (48 * resources.displayMetrics.density).toInt()
                setOnClickListener { action(); (parent as? LinearLayout)?.let { refreshPalette(it) } }
            }
            // Slice 8ao: icon-like buttons carry a meaningful
            // bilingual TalkBack description (see refresh).
            // Pair tag: setTag(int) keys must be resource ids.
            b.tag = label to description
            return b
        }
        bar.addView(btn({ "<" }, {
            if (isVi()) "Công cụ trước" else "Previous tool"
        }) {
            paletteIndex = (paletteIndex + palette.size - 1) % palette.size
            clearPreview()
        })
        bar.addView(btn({ paletteLabel() }, {
            if (isVi()) "Công cụ đang chọn: ${paletteLabel()}. Chạm để đổi công cụ."
            else "Selected tool: ${paletteLabel()}. Tap to change tool."
        }) {
            paletteIndex = (paletteIndex + 1) % palette.size
            clearPreview()
        })
        bar.addView(btn({ "D$paletteDistrict" }, {
            if (isVi()) "Quận $paletteDistrict. Chạm để đổi quận."
            else "District $paletteDistrict. Tap to change district."
        }) {
            // Cycle only over districts that exist live
            // (native count, fail-safe 1..64); a stale
            // selection past the count wraps to 0.
            val count = if (loadError == null) try {
                nativeDistrictCount().coerceIn(1, 64)
            } catch (t: Throwable) {
                Log.e(TAG, "native district count failed", t); 1
            } else 1
            paletteDistrict = if (paletteDistrict >= count) 0
                else (paletteDistrict + 1) % count
        })
        bar.addView(btn({ "x${amountSteps[paletteStep]}" }, {
            if (isVi()) "Số lượng ${amountSteps[paletteStep]}. Chạm để đổi số lượng."
            else "Amount ${amountSteps[paletteStep]}. Tap to change amount."
        }) {
            paletteStep = (paletteStep + 1) % amountSteps.size
        })
        bar.addView(btn({
            if (Locale.getDefault().language == "vi") "Áp dụng" else "Apply"
        }) { applyPalette() })
        bar.addView(btn({ if (speedChoice == 0) "||" else "${speedChoice}x" }, {
            if (isVi()) {
                if (speedChoice == 0) "Tạm dừng. Chạm để chạy tiếp."
                else "Tốc độ ${speedChoice}x. Chạm để đổi tốc độ."
            } else {
                if (speedChoice == 0) "Paused. Tap to resume."
                else "Speed ${speedChoice}x. Tap to change speed."
            }
        }) {
            speedChoice = when (speedChoice) { 1 -> 2; 2 -> 4; 4 -> 0; else -> 1 }
            if (loadError == null) try {
                nativeSetSpeed(speedChoice)
            } catch (t: Throwable) { Log.e(TAG, "native speed failed", t) }
        })
        val policy = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            // Slice 8b: same backdrop as the palette bar
            // below; the policy row floated transparent
            // over the city in smoke screenshots.
            setBackgroundColor(0xB0000000.toInt())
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
        policy.addView(btn({
            val vi = Locale.getDefault().language == "vi"
            val armed = System.currentTimeMillis() -
                newCityArmedAtMs in 1..5000
            when {
                armed && vi -> "Chạm nữa để xóa thành phố!"
                armed -> "Tap again to erase city!"
                vi -> "Thành phố mới"
                else -> "New city"
            }
        }) {
            val nowMs = System.currentTimeMillis()
            if (nowMs - newCityArmedAtMs in 1..5000) {
                newCityArmedAtMs = 0L
                var accepted = false
                if (loadError == null) try {
                    accepted = nativeNewCity()
                } catch (t: Throwable) {
                    Log.e(TAG, "native new city failed", t)
                }
                paletteFeedback = if (accepted)
                    "${okPrefix()} ${if (isVi()) "thành phố mới" else "new city"}" else "${rejectedPrefix()} ${if (isVi()) "thành phố mới" else "new city"}"
                Log.i(TAG, "astivale palette new city " +
                    "accepted=$accepted")
            } else {
                newCityArmedAtMs = nowMs
                paletteFeedback =
                    if (Locale.getDefault().language == "vi")
                        "Chạm Thành phố mới lần nữa trong 5 giây để xóa"
                    else "Tap New city again within 5 s to erase"
            }
        })
        policy.addView(btn({ "?" }, {
            if (isVi()) "Trợ giúp cách chơi" else "How to play help"
        }) {
            helpView?.let {
                it.text = helpText()
                it.visibility = if (it.visibility ==
                    android.view.View.VISIBLE)
                    android.view.View.GONE
                else android.view.View.VISIBLE
                Log.i(TAG, "astivale help visible=" +
                    (it.visibility == android.view.View.VISIBLE))
            }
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
            val pair = b.tag as? Pair<() -> String, (() -> String)?>
            b.text = pair?.first?.invoke() ?: b.text
            // Slice 8an/8ao: TalkBack reads the meaningful
            // bilingual description for icon-like buttons,
            // else the live label itself.
            b.contentDescription = pair?.second?.invoke() ?: b.text
        }
    }

    private fun applyPalette() {
        val e = palette[paletteIndex]
        if (e.tool == 21 || e.tool == 22) {
            paletteFeedback = if (Locale.getDefault().language == "vi")
                "Kéo/chạm trên bản đồ để dùng ${paletteLabel()}"
            else "Drag/tap on the map to use ${paletteLabel()}"
            return
        }
        // Tool 23: amount must be 0, district substituted
        // natively with the expected new id.
        val amount = if (e.tool == 23 || e.tool == 24) 0L
            else paletteAmount()
        val target = if (e.tool == 23) 0 else paletteDistrict
        var accepted = false
        if (loadError == null) try {
            accepted = nativePlayerTool(e.tool, target, amount, -1, -1)
        } catch (t: Throwable) {
            Log.e(TAG, "native palette tool failed", t)
        }
        paletteFeedback = if (accepted) "${okPrefix()} ${paletteLabel()}"
            else "${rejectedPrefix()} ${paletteLabel()}"
        feedbackHaptic(accepted)
        Log.i(TAG, "astivale palette apply tool=${e.tool} " +
            "district=$target amount=$amount accepted=$accepted")
    }

    private fun applyPolicy(tool: Int, amount: Long) {
        var accepted = false
        if (loadError == null) try {
            accepted = nativePlayerTool(tool, 0, amount, -1, -1)
        } catch (t: Throwable) {
            Log.e(TAG, "native policy tool failed", t)
        }
        paletteFeedback = if (accepted) "${okPrefix()} ${if (isVi()) "chính sách" else "policy"} tool=$tool amount=$amount"
            else "${rejectedPrefix()} ${if (isVi()) "chính sách" else "policy"} tool=$tool amount=$amount"
        feedbackHaptic(accepted)
        Log.i(TAG, "astivale palette policy tool=$tool " +
            "amount=$amount accepted=$accepted")
    }

    // ADR 0019 slice 3: touch camera. One finger pans, two
    // fingers pinch-zoom + twist-rotate + vertical tilt, a
    // short low-movement tap picks the district under it for
    // the palette. Bottom palette strip and top-left stats
    // overlay keep their buttons/tap-cycle (pass through).
    private var touchLastX = 0f
    private var touchLastY = 0f
    private var touchDownX = 0f
    private var touchDownY = 0f
    private var touchDownMs = 0L
    private var pinchLastDist = 0f
    private var pinchLastAngle = 0f
    private var pinchLastMidY = 0f
    private var velX = 0f
    private var velY = 0f
    private var velLastMs = 0L
    private var roadDragDistrict = -1
    private var roadDragX0 = 0
    private var roadDragZ0 = 0
    private var roadDragX1 = 0
    private var roadDragZ1 = 0
    private var lastTapMs = 0L
    private var lastTapX = 0f
    private var lastTapY = 0f

    // Packed pick -> (district, cellX, cellZ) or null.
    private fun pickCellAt(x: Float, y: Float, w: Float, h: Float): IntArray? {
        val packed = nativePickCell(x / w * 2f - 1f, y / h * 2f - 1f, w / h)
        if (packed < 0) return null
        return intArrayOf((packed shr 12).toInt(),
            ((packed shr 6) and 63).toInt(), (packed and 63).toInt())
    }

    override fun dispatchTouchEvent(event: MotionEvent): Boolean {
        val h = window.decorView.height.toFloat()
        val w = window.decorView.width.toFloat()
        if (loadError != null || w <= 0f || h <= 0f ||
            event.y > h - 200f || (event.x < w * 0.45f && event.y < 260f) ||
            // 8av: help overlay open -> taps reach it (dismiss)
            // instead of panning/placing under it.
            helpView?.visibility == android.view.View.VISIBLE)
            return super.dispatchTouchEvent(event)
        try {
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    touchLastX = event.x; touchLastY = event.y
                    touchDownX = event.x; touchDownY = event.y
                    touchDownMs = event.eventTime
                    pinchLastDist = 0f
                    velX = 0f; velY = 0f; velLastMs = event.eventTime
                    roadDragDistrict = -1
                    if (palette[paletteIndex].tool == 21) {
                        pickCellAt(event.x, event.y, w, h)?.let {
                            roadDragDistrict = it[0]
                            roadDragX0 = it[1]; roadDragZ0 = it[2]
                            roadDragX1 = it[1]; roadDragZ1 = it[2]
                            nativeSetRoadPreview(it[0], it[1], it[2], it[1], it[2])
                        }
                    }
                }
                MotionEvent.ACTION_POINTER_DOWN -> {
                    if (event.pointerCount == 2) {
                        pinchLastDist = pointerDist(event)
                        pinchLastAngle = pointerAngle(event)
                        pinchLastMidY = (event.getY(0) + event.getY(1)) / 2f
                    }
                }
                MotionEvent.ACTION_MOVE -> {
                    if (event.pointerCount == 1 &&
                        roadDragDistrict >= 0) {
                        pickCellAt(event.x, event.y, w, h)?.let {
                            if (it[0] == roadDragDistrict) {
                                roadDragX1 = it[1]; roadDragZ1 = it[2]
                                nativeSetRoadPreview(
                                    roadDragDistrict, roadDragX0,
                                    roadDragZ0, roadDragX1, roadDragZ1)
                            }
                        }
                        touchLastX = event.x; touchLastY = event.y
                    } else if (event.pointerCount == 1) {
                        val dx = (event.x - touchLastX) / w
                        val dy = (event.y - touchLastY) / h
                        if (dx != 0f || dy != 0f)
                            nativeCameraGesture(0, dx, dy)
                        val dtMs = event.eventTime - velLastMs
                        if (dtMs > 0) {
                            // Exponentially smoothed fling velocity.
                            velX = velX * 0.7f + dx * 1000f / dtMs * 0.3f
                            velY = velY * 0.7f + dy * 1000f / dtMs * 0.3f
                            velLastMs = event.eventTime
                        }
                        touchLastX = event.x; touchLastY = event.y
                    } else if (event.pointerCount == 2) {
                        val dist = pointerDist(event)
                        val angle = pointerAngle(event)
                        val midY = (event.getY(0) + event.getY(1)) / 2f
                        if (pinchLastDist > 0f && dist > 0f)
                            nativeCameraGesture(1, dist / pinchLastDist, 0f)
                        nativeCameraGesture(2, angle - pinchLastAngle, 0f)
                        nativeCameraGesture(3, (pinchLastMidY - midY) / h * 1.5f, 0f)
                        pinchLastDist = dist; pinchLastAngle = angle
                        pinchLastMidY = midY
                    }
                }
                MotionEvent.ACTION_UP -> {
                    if (roadDragDistrict >= 0) {
                        val ok = nativeRoadTool(21, roadDragDistrict,
                            roadDragX0, roadDragZ0, roadDragX1, roadDragZ1)
                        paletteFeedback = if (ok)
                            "${okPrefix()} ${paletteLabel()} @$roadDragX0,$roadDragZ0-$roadDragX1,$roadDragZ1"
                        else "${rejectedPrefix()} ${paletteLabel()}"
                        Log.i(TAG, "astivale road drag district=$roadDragDistrict $roadDragX0,$roadDragZ0-$roadDragX1,$roadDragZ1 accepted=$ok")
                        roadDragDistrict = -1
                        clearPreview()
                        return true
                    }
                    val moved = kotlin.math.hypot(
                        event.x - touchDownX, event.y - touchDownY)
                    if (event.eventTime - touchDownMs < 300 && moved < 24f) {
                        // Double-tap zoom step (ADR 0019 slice 4).
                        if (event.eventTime - lastTapMs < 350 &&
                            kotlin.math.hypot(event.x - lastTapX,
                                event.y - lastTapY) < 80f) {
                            nativeCameraGesture(1, 1.6f, 0f)
                            lastTapMs = 0L
                            return true
                        }
                        lastTapMs = event.eventTime
                        lastTapX = event.x; lastTapY = event.y
                        val ndcX = event.x / w * 2f - 1f
                        val ndcY = event.y / h * 2f - 1f
                        val entry = palette[paletteIndex]
                        if (entry.tool == 22) {
                            pickCellAt(event.x, event.y, w, h)?.let {
                                val ok = nativeRoadTool(22, it[0],
                                    it[1], it[2], it[1], it[2])
                                paletteFeedback = if (ok)
                                    "${okPrefix()} ${paletteLabel()} @${it[1]},${it[2]}"
                                else "${rejectedPrefix()} ${paletteLabel()}"
                                Log.i(TAG, "astivale road demolish district=${it[0]} cell=${it[1]},${it[2]} accepted=$ok")
                            }
                        } else if (entry.tool in 1..14) {
                            // ADR 0021 slice 3b: tap places the
                            // selected build tool at the tapped
                            // cell; palette Apply stays
                            // district-wide. Native validates
                            // (occupied cell rejects, no spend).
                            val packed = nativePickCell(ndcX, ndcY, w / h)
                            if (packed >= 0) {
                                val d = (packed shr 12).toInt()
                                val cx = ((packed shr 6) and 63).toInt()
                                val cz = (packed and 63).toInt()
                                paletteDistrict = d
                                val amount = paletteAmount()
                                // Tap preview (ADR 0021): a
                                // blocked footprint never
                                // enqueues; Sim remains the
                                // authority if the snapshot
                                // lagged. Demolish tools
                                // 13/14 skip preview.
                                if (entry.tool in 1..12)
                                    nativeSetPreview(
                                        entry.tool, d, cx, cz)
                                if (entry.tool in 1..12 &&
                                    !nativeCanPlace(
                                        entry.tool, d, cx, cz)) {
                                    paletteFeedback =
                                        "${blockedPrefix()} ${paletteLabel()} @$cx,$cz"
                                    Log.i(TAG, "astivale tap blocked tool=${entry.tool} district=$d cell=$cx,$cz")
                                } else {
                                val ok = nativePlayerTool(
                                    entry.tool, d, amount, cx, cz)
                                // Commit accepted: reserved
                                // ghost replaces preview.
                                // Blocked/rejected keeps the
                                // preview ghost visible.
                                if (ok) nativeSetPreview(0, 0, 0, 0)
                                paletteFeedback = if (ok)
                                    "${okPrefix()} ${paletteLabel()} @$cx,$cz"
                                else "${rejectedPrefix()} ${paletteLabel()} @$cx,$cz"
                                Log.i(TAG, "astivale tap place tool=${entry.tool} district=$d cell=$cx,$cz amount=$amount accepted=$ok")
                                }
                            } else {
                                Log.i(TAG, "astivale tap place missed")
                            }
                        } else {
                            val picked = nativePickDistrict(ndcX, ndcY, w / h)
                            if (picked >= 0) {
                                paletteDistrict = picked
                                val info = nativeDistrictInfo(picked)
                                paletteFeedback =
                                    if (info.isEmpty()) "D$picked" else info
                            }
                            Log.i(TAG, "astivale tap pick district=$picked")
                        }
                    } else if (kotlin.math.hypot(velX, velY) > 0.15f) {
                        nativeCameraGesture(4, velX, velY)
                    }
                }
            }
        } catch (t: Throwable) {
            Log.e(TAG, "native camera gesture failed", t)
        }
        return true
    }

    private fun pointerDist(e: MotionEvent): Float = kotlin.math.hypot(
        e.getX(1) - e.getX(0), e.getY(1) - e.getY(0))

    private fun pointerAngle(e: MotionEvent): Float =
        kotlin.math.atan2(e.getY(1) - e.getY(0), e.getX(1) - e.getX(0))

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putInt("instances", instanceChoice)
        outState.putInt("palette", paletteIndex)
        outState.putInt("district", paletteDistrict)
        outState.putInt("step", paletteStep)
        outState.putInt("speed", speedChoice)
        outState.putInt("inctax", incomeTaxStep)
        outState.putInt("proptax", propertyTaxStep)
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
