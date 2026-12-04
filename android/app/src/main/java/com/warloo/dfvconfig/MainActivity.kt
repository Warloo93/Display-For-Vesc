package com.warloo.dfvconfig

import android.Manifest
import android.annotation.SuppressLint
import android.app.Activity
import android.app.AlertDialog
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.view.WindowInsets
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import org.json.JSONObject
import java.net.URLEncoder
import java.util.Locale

/**
 * DFV Config - one activity, two screens built in code:
 *   1. find the display (it advertises only in config mode: triple click)
 *   2. settings, same fields as the old web page
 */
@SuppressLint("MissingPermission", "SetTextI18n")
class MainActivity : Activity(), DfvBle.Listener {

    // ---- colours (same as the old web page) ----
    private val cBg = Color.parseColor("#121212")
    private val cCard = Color.parseColor("#1E1E1E")
    private val cField = Color.parseColor("#2A2A2A")
    private val cLine = Color.parseColor("#333333")
    private val cText = Color.parseColor("#E0E0E0")
    private val cDim = Color.parseColor("#9A9A9A")
    private val cBlue = Color.parseColor("#007AFF")
    private val cGrey = Color.parseColor("#3A3A3A")
    private val cRed = Color.parseColor("#FF453A")
    private val cGreen = Color.parseColor("#30D158")

    private val main = Handler(Looper.getMainLooper())
    private val adapter: BluetoothAdapter? by lazy {
        (getSystemService(BLUETOOTH_SERVICE) as BluetoothManager).adapter
    }
    private var ble: DfvBle? = null

    // ============================================================ lifecycle
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        showFindScreen()
        ensurePermissions()
    }

    override fun onDestroy() {
        stopFind()
        main.removeCallbacksAndMessages(null)
        ble?.close()
        super.onDestroy()
    }

    @Deprecated("Activity API")
    override fun onBackPressed() {
        if (ble != null) { disconnect(); showFindScreen() } else @Suppress("DEPRECATION") super.onBackPressed()
    }

    // ============================================================ permissions
    private fun neededPermissions(): Array<String> =
        if (Build.VERSION.SDK_INT >= 31) arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        else arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)

    private fun hasPermissions() = neededPermissions().all { checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED }

    private fun ensurePermissions(): Boolean {
        if (hasPermissions()) return true
        requestPermissions(neededPermissions(), 1)
        return false
    }

    override fun onRequestPermissionsResult(code: Int, perms: Array<out String>, res: IntArray) {
        if (!hasPermissions()) findMsg?.text = "Bluetooth permission is needed to find the display."
    }

    private fun bluetoothReady(): Boolean {
        if (!ensurePermissions()) return false
        val a = adapter ?: run { findMsg?.text = "This phone has no Bluetooth."; return false }
        if (!a.isEnabled) {
            @Suppress("DEPRECATION")
            startActivityForResult(Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE), 2)
            return false
        }
        return true
    }

    // ============================================================ UI helpers
    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    private fun rounded(color: Int, radius: Int = 8, stroke: Int? = null) = GradientDrawable().apply {
        setColor(color); cornerRadius = dp(radius).toFloat()
        if (stroke != null) setStroke(dp(1), stroke)
    }

    private fun text(s: String, size: Float = 15f, color: Int = cText, bold: Boolean = false) = TextView(this).apply {
        text = s; textSize = size; setTextColor(color)
        if (bold) typeface = Typeface.DEFAULT_BOLD
    }

    private fun button(label: String, primary: Boolean = true, onClick: () -> Unit) = Button(this).apply {
        text = label; isAllCaps = false; textSize = 15f
        setTextColor(Color.WHITE); typeface = Typeface.DEFAULT_BOLD
        background = rounded(if (primary) cBlue else cGrey)
        setPadding(dp(16), dp(10), dp(16), dp(10))
        minHeight = 0; minimumHeight = 0; stateListAnimator = null
        setOnClickListener { onClick() }
    }

    private fun LinearLayout.add(v: View, top: Int = 0, match: Boolean = true): View {
        val lp = LinearLayout.LayoutParams(if (match) ViewGroup.LayoutParams.MATCH_PARENT else ViewGroup.LayoutParams.WRAP_CONTENT,
            ViewGroup.LayoutParams.WRAP_CONTENT)
        lp.topMargin = dp(top)
        addView(v, lp)
        return v
    }

    private fun column() = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }

    private fun card(): LinearLayout = column().apply {
        background = rounded(cCard, 12)
        setPadding(dp(18), dp(16), dp(18), dp(18))
    }

    // Android 15 draws apps edge-to-edge: keep the page clear of the status bar,
    // the navigation bar and the keyboard.
    private fun page(content: LinearLayout): ScrollView = ScrollView(this).apply {
        setBackgroundColor(cBg)
        isFillViewport = true
        content.setPadding(dp(16), dp(16), dp(16), dp(32))
        addView(content)
        setOnApplyWindowInsetsListener { v, insets ->
            if (Build.VERSION.SDK_INT >= 30) {
                val b = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime())
                v.setPadding(b.left, b.top, b.right, b.bottom)
            } else {
                @Suppress("DEPRECATION")
                v.setPadding(insets.systemWindowInsetLeft, insets.systemWindowInsetTop,
                    insets.systemWindowInsetRight, insets.systemWindowInsetBottom)
            }
            insets
        }
        requestApplyInsets()
    }

    // ============================================================ screen 1: find
    private var findMsg: TextView? = null
    private var findList: LinearLayout? = null
    private var findBtn: Button? = null
    private var finding = false
    private val found = LinkedHashMap<String, Pair<BluetoothDevice, Int>>()

    private fun showFindScreen() {
        val root = column()
        root.add(text("DFV Config", 24f, bold = true))
        root.add(text("Triple-click the button on the display. It shows CONFIG MODE and can be found for 2 minutes.",
            14f, cDim), top = 6)

        val c = card()
        findBtn = button("Find display") { startFind() }
        c.add(findBtn!!, match = false)
        findMsg = text("", 13f, cDim)
        c.add(findMsg!!, top = 10)
        findList = column()
        c.add(findList!!, top = 4)
        root.add(c, top = 16)

        found.clear()
        settingsShown = false
        setContentView(page(root))
    }

    private val scanCb = object : ScanCallback() {
        override fun onScanResult(type: Int, r: ScanResult) {
            found[r.device.address] = r.device to r.rssi
            renderFound()
        }
        override fun onScanFailed(errorCode: Int) {
            finding = false
            findMsg?.text = "Bluetooth scan failed ($errorCode)."
            findBtn?.isEnabled = true
        }
    }

    private fun startFind() {
        if (finding || !bluetoothReady()) return
        val sc = adapter?.bluetoothLeScanner ?: return
        found.clear(); renderFound()
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(DfvBle.SVC)).build()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        sc.startScan(listOf(filter), settings, scanCb)
        finding = true
        findBtn?.isEnabled = false
        findMsg?.text = "Searching..."
        main.postDelayed({ stopFind(); renderFound() }, 8000)
    }

    private fun stopFind() {
        if (!finding) return
        finding = false
        try { adapter?.bluetoothLeScanner?.stopScan(scanCb) } catch (_: Exception) {}
        findBtn?.isEnabled = true
    }

    private fun renderFound() {
        val list = findList ?: return
        list.removeAllViews()
        found.values.sortedByDescending { it.second }.forEach { (dev, rssi) ->
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                background = rounded(cField, 8, cLine)
                setPadding(dp(14), dp(12), dp(14), dp(12))
                setOnClickListener { connectTo(dev) }
            }
            val col = column()
            col.add(text(dev.name ?: "DFV Display", 16f, bold = true))
            col.add(text(dev.address, 13f, cDim))
            row.addView(col, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            row.addView(text("$rssi dBm", 13f, cDim))
            list.add(row, top = 8)
        }
        if (!finding) findMsg?.text = when {
            found.isEmpty() && Build.VERSION.SDK_INT < 31 ->
                "Nothing found. Is config mode on? (Android 11 and older also need Location turned on.)"
            found.isEmpty() -> "Nothing found. Is config mode on on the display?"
            else -> "Tap the display to connect."
        }
    }

    private fun connectTo(dev: BluetoothDevice) {
        stopFind()
        findMsg?.text = "Connecting to ${dev.address}..."
        ble?.close()
        ble = DfvBle(this, this).also { it.connect(dev) }
    }

    private fun disconnect() {
        main.removeCallbacks(statusPoll)
        ble?.close()
        ble = null
    }

    // ============================================================ screen 2: settings
    private val fields = HashMap<String, EditText>()
    private var vescStatus: TextView? = null
    private var bmsStatus: TextView? = null
    private var limitState: TextView? = null
    private var saveMsg: TextView? = null
    private var brakeMsg: TextView? = null
    private var odoLabel: TextView? = null
    private var vescScanMsg: TextView? = null
    private var bmsScanMsg: TextView? = null

    private data class Num(val key: String, val label: String, val min: Long, val max: Long)

    private val limitNums = listOf(
        Num("slimit", "LIMIT: max speed (km/h)", 5, 200),
        Num("lwatt", "LIMIT: max power (W)", 100, 100000),
        Num("nlspeed", "NO LIMIT: max speed (km/h)", 5, 200),
        Num("nlwatt", "NO LIMIT: max power (W)", 100, 100000))
    private val scooterNums = listOf(
        Num("wheel", "Wheel diameter (mm, 150-700)", 150, 700),
        Num("pole", "Motor pole pairs (1-50)", 1, 50),
        Num("base_bright", "Brake light base brightness (0-100 %)", 0, 100),
        Num("flash_hz", "Brake flash frequency (Hz, 1-50)", 1, 50))
    private val canNums = listOf(
        Num("can1", "CAN ID of VESC 1 (empty = automatic)", -1, 253),
        Num("can2", "CAN ID of VESC 2 (empty = automatic)", -1, 253))

    private fun field(key: String, numeric: Boolean, signed: Boolean = false, decimal: Boolean = false, hint: String = ""): EditText =
        EditText(this).apply {
            setTextColor(Color.WHITE); setHintTextColor(Color.parseColor("#6A6A6A")); textSize = 15f
            background = rounded(cField, 8, cLine)
            setPadding(dp(12), dp(10), dp(12), dp(10))
            setSingleLine(); this.hint = hint
            inputType = if (numeric) {
                InputType.TYPE_CLASS_NUMBER or
                    (if (signed) InputType.TYPE_NUMBER_FLAG_SIGNED else 0) or
                    (if (decimal) InputType.TYPE_NUMBER_FLAG_DECIMAL else 0)
            } else InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS
            fields[key] = this
        }

    private fun LinearLayout.label(s: String): TextView = add(text(s, 14f), top = 12) as TextView
    private fun LinearLayout.section(s: String) = add(text(s, 17f, bold = true), top = 0)
    private fun LinearLayout.note(s: String): TextView = add(text(s, 13f, cDim), top = 8) as TextView

    private fun showSettingsScreen() {
        fields.clear()
        val root = column()

        // header
        val head = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL }
        val hc = column()
        hc.add(text("DFV Display", 22f, bold = true))
        hc.add(text("Connected", 13f, cGreen))
        head.addView(hc, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        head.addView(button("Disconnect", primary = false) { disconnect(); showFindScreen() })
        root.add(head)

        // VESC Express
        root.add(card().apply {
            section("VESC Express (Bluetooth)")
            note("VESC Tool: Express BLE on, no PIN. The phone then reaches the Express over WiFi.")
            val r = LinearLayout(this@MainActivity).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL }
            r.addView(button("Scan Bluetooth", primary = false) { startDisplayScan("vmac") })
            vescScanMsg = text("", 13f, cDim).apply { setPadding(dp(10), 0, 0, 0) }
            r.addView(vescScanMsg)
            add(r, top = 12)
            label("VESC Express address (empty = none)")
            add(field("vmac", false, hint = "AA:BB:CC:DD:EE:FF"), top = 6)
            canNums.forEach { label(it.label); add(field(it.key, true, signed = true, hint = "auto"), top = 6) }
            vescStatus = note("Status: ...")
        }, top = 16)

        // BMS
        root.add(card().apply {
            section("BMS (JBD / Xiaoxiang Bluetooth)")
            val r = LinearLayout(this@MainActivity).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL }
            r.addView(button("Scan Bluetooth", primary = false) { startDisplayScan("bms") })
            bmsScanMsg = text("", 13f, cDim).apply { setPadding(dp(10), 0, 0, 0) }
            r.addView(bmsScanMsg)
            add(r, top = 12)
            label("BMS address (empty = no BMS)")
            add(field("bms", false, hint = "AA:BB:CC:DD:EE:FF"), top = 6)
            bmsStatus = note("Status: ...")
        }, top = 12)

        // Limit
        root.add(card().apply {
            section("Limit (long press toggles)")
            limitState = note("")
            note("Power = the whole scooter (shared between the VESCs). Both modes can only be stricter than the VESC Tool settings; the highest value means no extra cap.")
            limitNums.forEach { label(it.label); add(field(it.key, true), top = 6) }
        }, top = 12)

        // Scooter
        root.add(card().apply {
            section("Scooter")
            scooterNums.forEach { label(it.label); add(field(it.key, true), top = 6) }
            val r = LinearLayout(this@MainActivity).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL }
            r.addView(button("Brake light test", primary = false) {
                brakeMsg?.text = "..."
                ble?.sendCommand("brake_test")
            })
            brakeMsg = text("", 13f, cDim).apply { setPadding(dp(10), 0, 0, 0) }
            r.addView(brakeMsg)
            add(r, top = 14)
            note("Flashes for 3 s with the saved frequency (Save first after changing it).")
            odoLabel = label("Set odometer (km) - leave empty to keep")
            add(field("odo", true, decimal = true), top = 6)
        }, top = 12)

        // Save / reset
        root.add(button("Save") { save() }, top = 18)
        saveMsg = root.add(text("", 14f), top = 10) as TextView
        root.add(button("Reset odometer", primary = false) {
            AlertDialog.Builder(this).setTitle("Reset odometer?")
                .setMessage("The total km on the display goes to 0.")
                .setPositiveButton("Reset") { _, _ -> ble?.sendCommand("reset_odo") }
                .setNegativeButton("Cancel", null).show()
        }, top = 10, match = false)

        settingsShown = true
        setContentView(page(root))
    }

    // ---- fill from CONFIG ----
    private fun fill(j: JSONObject) {
        (limitNums + scooterNums).forEach { n -> if (j.has(n.key)) fields[n.key]?.setText(j.optLong(n.key).toString()) }
        canNums.forEach { n ->
            val v = j.optInt(n.key, -1)
            fields[n.key]?.setText(if (v < 0) "" else v.toString())
        }
        fields["vmac"]?.setText(j.optString("vmac"))
        fields["bms"]?.setText(j.optString("bms"))
        val odo = j.optDouble("odo", 0.0)
        val odoTxt = String.format(Locale.US, "%.1f", odo)
        odoLabel?.text = "Set odometer (km) - leave empty to keep $odoTxt km"
        fields["odo"]?.apply { setText(""); hint = odoTxt }
        limitState?.text = "Now: limit " + (if (j.optInt("limit_on", 1) == 1) "ON" else "OFF")
    }

    // ---- validate + SET ----
    private val macRe = Regex("^([0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}$")

    private fun save() {
        val err = ArrayList<String>()
        val parts = ArrayList<String>()
        fun put(k: String, v: String) = parts.add(k + "=" + URLEncoder.encode(v, "UTF-8"))

        (limitNums + scooterNums).forEach { n ->
            val v = fields[n.key]!!.text.toString().trim()
            val x = v.toLongOrNull()
            if (x == null || x < n.min || x > n.max) err.add("${n.label}: ${n.min}-${n.max}") else put(n.key, v)
        }
        canNums.forEach { n ->
            val v = fields[n.key]!!.text.toString().trim()
            val x = if (v.isEmpty()) -1 else v.toLongOrNull()
            if (x == null || x < -1 || x > 253) err.add("${n.label}: 0-253 or empty") else put(n.key, if (x < 0) "" else v)
        }
        listOf("vmac" to "VESC Express address", "bms" to "BMS address").forEach { (k, l) ->
            val v = fields[k]!!.text.toString().trim()
            if (v.isNotEmpty() && !macRe.matches(v)) err.add("$l: AA:BB:CC:DD:EE:FF") else put(k, v)
        }
        val odo = fields["odo"]!!.text.toString().trim()
        if (odo.isNotEmpty()) {
            val x = odo.replace(',', '.').toDoubleOrNull()
            if (x == null || x < 0 || x >= 1_000_000) err.add("Odometer: 0-999999") else put("odo", x.toString())
        }

        if (err.isNotEmpty()) {
            saveMsg?.setTextColor(cRed)
            saveMsg?.text = "Not saved:\n" + err.joinToString("\n")
            return
        }
        saveMsg?.setTextColor(cText)
        saveMsg?.text = "Saving..."
        ble?.sendSettings(parts.joinToString("&"))
    }

    // ---- Bluetooth scan done by the display ----
    private var scanTarget: String? = null
    private val scanned = ArrayList<JSONObject>()

    private fun startDisplayScan(target: String) {
        if (scanTarget != null) return
        scanTarget = target
        scanned.clear()
        scanMsg(target)?.text = "scanning 5 s..."
        ble?.sendCommand("scan")
    }

    private fun scanMsg(target: String?) = if (target == "vmac") vescScanMsg else if (target == "bms") bmsScanMsg else null

    private fun showScanPicker(target: String) {
        val flag = if (target == "vmac") "v" else "j"
        val tag = if (target == "vmac") "[VESC] " else "[JBD] "
        val list = scanned.sortedWith(compareByDescending<JSONObject> { it.optInt(flag) }.thenByDescending { it.optInt("r") })
        if (list.isEmpty()) { scanMsg(target)?.text = "nothing found"; return }
        scanMsg(target)?.text = "${list.size} devices"
        val items = list.map { d ->
            val name = d.optString("n").ifEmpty { "(no name)" }
            (if (d.optInt(flag) == 1) tag else "") + name + "\n" + d.optString("a") + "   " + d.optInt("r") + " dBm"
        }.toTypedArray()
        AlertDialog.Builder(this)
            .setTitle(if (target == "vmac") "Pick the VESC Express" else "Pick the BMS")
            .setItems(items) { _, i -> fields[target]?.setText(list[i].optString("a").uppercase()) }
            .setNegativeButton("Cancel", null)
            .show()
    }

    // ---- status poll (link state only, no ride data) ----
    private val statusPoll = object : Runnable {
        override fun run() { ble?.readStatus(); main.postDelayed(this, 2000) }
    }

    // ============================================================ DfvBle.Listener
    override fun onReady() {
        main.removeCallbacks(statusPoll)
        main.postDelayed(statusPoll, 2000)
    }

    override fun onDisconnected(why: String) {
        main.removeCallbacks(statusPoll)
        ble = null
        scanTarget = null
        showFindScreen()
        findMsg?.text = "$why. Triple-click the display button if config mode has ended."
    }

    private var settingsShown = false

    override fun onConfig(json: String) {
        val j = try { JSONObject(json) } catch (_: Exception) { return }
        if (!settingsShown) showSettingsScreen()
        fill(j)
    }

    override fun onStatus(json: String) {
        val j = try { JSONObject(json) } catch (_: Exception) { return }
        j.optJSONObject("vesc")?.let { v ->
            var s = "Status: " + v.optString("msg")
            if (v.optString("found").isNotEmpty()) s += "\nCAN: " + v.optString("found")
            if (v.optInt("vesc1", -1) >= 0) {
                s += "\nUsing VESC 1 = " + v.optInt("vesc1")
                if (v.optInt("vesc2", -1) >= 0) s += ", VESC 2 = " + v.optInt("vesc2")
            }
            vescStatus?.text = s
            vescStatus?.setTextColor(if (v.optBoolean("up")) cGreen else cDim)
        }
        j.optJSONObject("bms")?.let { b ->
            var s = "Status: " + b.optString("msg")
            if (b.optInt("cells") > 0) s += " (" + b.optInt("cells") + " cells)"
            bmsStatus?.text = s
            bmsStatus?.setTextColor(if (b.optBoolean("up")) cGreen else cDim)
        }
    }

    override fun onSetReply(text: String) {
        saveMsg?.setTextColor(if (text.startsWith("Saved")) cGreen else cRed)
        saveMsg?.text = text
        ble?.readConfig()      // odometer placeholder, normalised addresses
        ble?.readStatus()
    }

    override fun onCmd(json: String) {
        val j = try { JSONObject(json) } catch (_: Exception) { return }
        when {
            j.has("a") -> scanned.add(j)
            j.has("scan_end") -> { val t = scanTarget; scanTarget = null; if (t != null) showScanPicker(t) }
            j.has("ok") -> {
                val m = j.optString("ok")
                if (m.startsWith("Odometer")) { saveMsg?.setTextColor(cText); saveMsg?.text = m; ble?.readConfig() }
                else brakeMsg?.text = m
            }
            j.has("err") -> {
                val m = j.optString("err")
                val t = scanTarget
                if (t != null) { scanTarget = null; scanMsg(t)?.text = m } else { saveMsg?.setTextColor(cRed); saveMsg?.text = m }
            }
        }
    }
}
