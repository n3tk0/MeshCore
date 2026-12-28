package io.github.n3tk0.loraota.ui

import android.content.Context
import android.graphics.Canvas as ACanvas
import android.graphics.Color as AColor
import android.graphics.Paint
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalInspectionMode
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.tools.GeoBox
import io.github.n3tk0.loraota.tools.L2Files
import io.github.n3tk0.loraota.tools.MapArea
import io.github.n3tk0.loraota.tools.Web
import io.github.n3tk0.loraota.tools.WebPieces
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.runInterruptible
import kotlinx.coroutines.withContext
import org.json.JSONObject
import org.osmdroid.tileprovider.tilesource.TileSourceFactory
import org.osmdroid.util.BoundingBox
import org.osmdroid.util.GeoPoint
import org.osmdroid.views.CustomZoomButtonsController
import org.osmdroid.views.MapView
import org.osmdroid.views.overlay.Overlay
import java.io.File
import java.net.Socket

/** A small map (and the heights under it) out of the ready ones of a country, prepared here and sent to an L2 Pro over Wi-Fi. */
class MapAreaController(private val ctx: Context, private val scope: CoroutineScope, private val str: (Int, Array<out Any>) -> String, private val keep: (Boolean, String) -> Unit) {
    enum class Step { CHOOSE, CUT, READY, SEND, DONE }

    var open by mutableStateOf(false)
    var step by mutableStateOf(Step.CHOOSE)
        private set
    /** What went wrong the last time, "" = nothing. */
    var error by mutableStateOf("")
        private set
    var progress by mutableStateOf(0f)
        private set
    /** Megabytes brought or sent so far. */
    var megabytes by mutableStateOf(0f)
        private set
    /** Of the files that wait to be sent. */
    var size by mutableStateOf(0f)
        private set
    /** Under which the device lists it. */
    var name by mutableStateOf("")
    // what was chosen and typed stays when a step fails or is stopped
    var km by mutableIntStateOf(25)
    var lat by mutableStateOf(Double.NaN)
    var lon by mutableStateOf(Double.NaN)
    var address by mutableStateOf(L2Files.OWN_ADDRESS)
    var code by mutableStateOf("")
    private var files: List<Pair<File, String>> = emptyList()       // and the end of their names
    private var job: Job? = null
    @Volatile private var hangUp: () -> Unit = {}                     // an interrupt does not wake a thread that waits for the network
    private val dir get() = File(ctx.cacheDir, "l2area").apply { mkdirs() }

    private fun mb(n: Long) = n / 1048576f

    private fun work(text: Int, then: Step, block: suspend CoroutineScope.() -> Unit) {
        val back = step
        val old = job
        job = scope.launch {
            old?.cancelAndJoin()                                      // its end must not stop the notification of this one
            error = ""
            progress = 0f
            megabytes = 0f
            keep(true, str(text, emptyArray()))
            try {
                block()
                step = then
            } catch (e: CancellationException) {
                step = back
                throw e
            } catch (e: Exception) {
                step = back
                if (isActive) error = why(e, back)                    // else it is the connection that was closed by stop()
            } finally {
                hangUp = {}
                keep(false, "")
            }
        }
    }

    private fun why(e: Exception, at: Step): String = when (e) {
        is L2Files.WrongCode -> str(if (e.shut) R.string.area_shut else R.string.area_wrong_code, emptyArray())
        is L2Files.Refused -> e.message.orEmpty()
        is NothingThere -> str(R.string.area_nothing, emptyArray())
        else -> str(if (at == Step.READY) R.string.area_no_device else R.string.area_no_net, emptyArray())
    }

    private class NothingThere : Exception()

    fun cut() {
        val (lat, lon) = lat to lon
        val km = km
        name = "%.2f %.2f %d km".format(java.util.Locale.ROOT, lat, lon, km)
        work(R.string.area_cutting, Step.READY) {
            step = Step.CUT
            val web = Web()
            hangUp = web::stop
            files = runInterruptible(Dispatchers.IO) {
                dir.listFiles()?.forEach { it.delete() }
                val list = JSONObject(web.get(BASE + "maps.json", null, 1 shl 20).second.toString(Charsets.UTF_8)).getJSONArray("maps")
                val box = GeoBox.around(lat, lon, km.toDouble())
                val made = ArrayList<Pair<File, String>>()
                var before = 0L
                var now = 0L
                for (end in listOf(".l2m", ".l2h")) for (i in 0 until list.length()) {
                    val m = list.getJSONObject(i)
                    val file = m.getString("file")
                    if (!file.endsWith(end) || made.any { it.second.endsWith(end) }) continue
                    val out = File(dir, "area$end")
                    val hear = { n: Long ->
                        if (Thread.interrupted()) throw InterruptedException()
                        now = n
                        megabytes = mb(before + n)
                    }
                    val some = if (end == ".l2m") MapArea.cutMap(WebPieces(web, BASE + file), m.getLong("size"), box, out, hear)
                    else MapArea.cutHeights(WebPieces(web, BASE + file), m.getLong("size"), box, out, hear)
                    if (some) made.add(out to end) else out.delete()
                    before += now
                    now = 0
                }
                made
            }
            if (files.none { it.second.endsWith(".l2m") }) throw NothingThere()
            size = mb(files.sumOf { it.first.length() })
        }
    }

    fun send() {
        val (address, code) = address to code
        val called = name.trim { it == ' ' || it == '.' }.ifEmpty { "area" }
        val all = files.sumOf { it.first.length() }.coerceAtLeast(1)
        work(R.string.area_sending, Step.DONE) {
            step = Step.SEND
            withContext(Dispatchers.IO) {
                var before = 0L
                // the smaller one first: when the map is in, the device shows it at once
                for ((f, end) in files.sortedBy { it.first.length() }) {
                    runInterruptible {
                        // asked for at every connection: after a break the network is another one
                        val to = L2Files(address, code) { wifi(address)?.socketFactory?.createSocket() ?: Socket() }
                        hangUp = to::stop
                        ensureActive()
                        to.send(f, called + end) {
                            ensureActive()
                            progress = (before + it).toFloat() / all
                            megabytes = mb(before + it)
                        }
                    }
                    before += f.length()
                }
            }
        }
    }

    /**
     * The Wi-Fi network that [address] is in; null = none (the phone may be the access point itself). It has to be named:
     * the device's own network has no internet, and Android would send everything over the mobile one.
     */
    private fun wifi(address: String): android.net.Network? {
        val cm = ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return null
        @Suppress("DEPRECATION")
        return cm.allNetworks.firstOrNull { n ->
            cm.getNetworkCapabilities(n)?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) == true &&
                cm.getLinkProperties(n)?.linkAddresses?.any { L2Files.together(it.address.address, it.prefixLength, address) } == true
        }
    }

    fun stop() {
        job?.cancel()
        val end = hangUp                                              // of this one, not of what starts next
        scope.launch(Dispatchers.IO) { end() }                        // closing may touch the network
    }

    fun again() {
        if (step == Step.CUT || step == Step.SEND) return
        error = ""
        step = Step.CHOOSE
    }

    companion object {
        const val BASE = "https://github.com/n3tk0/MeshCore/releases/download/l2pro-maps/"
        val SIZES = listOf(10, 25, MapArea.MAX_KM)
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun MapAreaScreen(c: MapAreaController) {
    val busy = c.step == MapAreaController.Step.CUT || c.step == MapAreaController.Step.SEND
    val back = { if (c.step == MapAreaController.Step.CHOOSE || busy) c.open = false else c.again() }     // the work goes on behind it
    BackHandler { back() }
    Surface(Modifier.fillMaxSize()) {
        Scaffold(
            contentWindowInsets = WindowInsets.safeDrawing,
            topBar = {
                TopAppBar(
                    navigationIcon = { IconButton(onClick = back) { Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.map_back)) } },
                    title = { Text(stringResource(R.string.area_title), maxLines = 1) },
                )
            },
        ) { inner ->
            Box(Modifier.padding(inner).fillMaxSize()) {
                when (c.step) {
                    MapAreaController.Step.CHOOSE -> AreaChoose(c)
                    MapAreaController.Step.CUT, MapAreaController.Step.SEND -> AreaWork(c)
                    MapAreaController.Step.READY -> AreaSend(c)
                    MapAreaController.Step.DONE -> Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                        Text(stringResource(R.string.area_done), style = MaterialTheme.typography.titleMedium)
                        Text(stringResource(R.string.area_done_text), style = MaterialTheme.typography.bodyMedium)
                        Button(onClick = { c.again() }, modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.area_another)) }
                    }
                }
            }
        }
    }
}

@Composable
private fun AreaError(c: MapAreaController) {
    if (c.error.isNotEmpty()) Text(c.error, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodyMedium)
}

@Composable
private fun AreaChoose(c: MapAreaController) {
    Column(Modifier.fillMaxSize()) {
        Box(Modifier.weight(1f).fillMaxWidth()) {
            AreaMap(c.km, c.lat, c.lon) { a, o -> c.lat = a; c.lon = o }
            Text(
                "© OpenStreetMap contributors", style = MaterialTheme.typography.labelSmall, color = Color.Black,
                modifier = Modifier.align(Alignment.BottomStart).background(Color.White.copy(alpha = 0.78f)).padding(horizontal = 4.dp, vertical = 1.dp),
            )
        }
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(stringResource(R.string.area_choose), style = MaterialTheme.typography.bodyMedium)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                for (k in MapAreaController.SIZES) FilterChip(selected = c.km == k, onClick = { c.km = k }, label = { Text(stringResource(R.string.area_km, k)) })
            }
            AreaError(c)
            Button(onClick = { c.cut() }, enabled = !c.lat.isNaN(), modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.area_prepare)) }
        }
    }
}

@Composable
private fun AreaWork(c: MapAreaController) {
    val send = c.step == MapAreaController.Step.SEND
    Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(stringResource(if (send) R.string.area_sending else R.string.area_cutting), style = MaterialTheme.typography.titleMedium)
        if (send) LinearProgressIndicator(progress = { c.progress }, modifier = Modifier.fillMaxWidth()) else LinearProgressIndicator(Modifier.fillMaxWidth())
        Text(stringResource(R.string.area_mb, c.megabytes), style = MaterialTheme.typography.bodyMedium)
        OutlinedButton(onClick = { c.stop() }) { Text(stringResource(R.string.map_cancel)) }
    }
}

@Composable
private fun AreaSend(c: MapAreaController) {
    Column(Modifier.verticalScroll(rememberScrollState()).padding(16.dp).imePadding(), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(stringResource(R.string.area_ready, c.size), style = MaterialTheme.typography.titleMedium)
        Text(stringResource(R.string.area_how), style = MaterialTheme.typography.bodyMedium)
        OutlinedTextField(
            c.name, { c.name = it.filter { x -> x.isLetterOrDigit() || x in " .-_" }.take(28) }, label = { Text(stringResource(R.string.area_name)) },
            singleLine = true, modifier = Modifier.fillMaxWidth(),
        )
        OutlinedTextField(
            c.address, { c.address = it.replace(',', '.').filter { x -> x.isDigit() || x == '.' }.take(15) }, label = { Text(stringResource(R.string.area_address)) },
            singleLine = true, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri), modifier = Modifier.fillMaxWidth(),
        )
        OutlinedTextField(
            c.code, { c.code = it.filter(Char::isDigit).take(6) }, label = { Text(stringResource(R.string.area_code)) },
            singleLine = true, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number), modifier = Modifier.fillMaxWidth(),
        )
        AreaError(c)
        Button(onClick = { c.send() }, enabled = c.code.length == 6 && L2Files.local(c.address), modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.area_send)) }
    }
}

/** The map with the square that will be taken around its middle. */
@Composable
private fun AreaMap(km: Int, lat: Double, lon: Double, moved: (Double, Double) -> Unit) {
    if (LocalInspectionMode.current) {
        Box(Modifier.fillMaxSize().background(Color(0xFFF2EFE6)))
        return
    }
    val ctx = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    val frame = remember { AreaFrame() }
    val mapView = remember {
        initOsmdroid(ctx)
        MapView(ctx).apply {
            setTileSource(TileSourceFactory.MAPNIK)
            setMultiTouchControls(true)
            minZoomLevel = 6.0
            maxZoomLevel = 17.0
            zoomController.setVisibility(CustomZoomButtonsController.Visibility.SHOW_AND_FADEOUT)
            val here = runCatching { readLastKnownLocation(ctx) }.getOrNull()
            val at = when {
                !lat.isNaN() -> GeoPoint(lat, lon)
                here != null -> GeoPoint(here.latitude, here.longitude)
                else -> GeoPoint(42.70, 25.30)
            }
            controller.setCenter(at)
            controller.setZoom(9.0)
            overlays.add(frame)
        }
    }
    frame.km = km
    frame.moved = moved
    LaunchedEffect(mapView, km) {
        val fit = {
            val p = mapView.mapCenter
            val b = GeoBox.around(p.latitude, p.longitude, km * 1.25)
            mapView.zoomToBoundingBox(BoundingBox(b.north, b.east, b.south, b.west), false)
        }
        if (mapView.width > 0) fit() else mapView.addOnFirstLayoutListener { _, _, _, _, _ -> fit() }
    }
    DisposableEffect(lifecycleOwner, mapView) {
        val obs = LifecycleEventObserver { _, e ->
            when (e) {
                Lifecycle.Event.ON_RESUME -> mapView.onResume()
                Lifecycle.Event.ON_PAUSE -> mapView.onPause()
                else -> {}
            }
        }
        lifecycleOwner.lifecycle.addObserver(obs)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(obs)
            mapView.onDetach()
        }
    }
    AndroidView(factory = { mapView }, update = { it.invalidate() }, modifier = Modifier.fillMaxSize())
}

private class AreaFrame : Overlay() {
    var km = 25
    var moved: (Double, Double) -> Unit = { _, _ -> }
    private var last: Pair<Double, Double>? = null
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; color = AColor.rgb(0xB6, 0x37, 0x0C) }
    private val fill = Paint().apply { color = AColor.argb(0x22, 0xB6, 0x37, 0x0C) }

    override fun draw(c: ACanvas, map: MapView, shadow: Boolean) {
        if (shadow) return
        val p = map.mapCenter
        val b = GeoBox.around(p.latitude, p.longitude, km.toDouble())
        val from = map.projection.toPixels(GeoPoint(b.north, b.west), null)
        val to = map.projection.toPixels(GeoPoint(b.south, b.east), null)
        line.strokeWidth = 3 * map.resources.displayMetrics.density
        c.drawRect(from.x.toFloat(), from.y.toFloat(), to.x.toFloat(), to.y.toFloat(), fill)
        c.drawRect(from.x.toFloat(), from.y.toFloat(), to.x.toFloat(), to.y.toFloat(), line)
        val at = p.latitude to p.longitude
        if (at != last) {
            last = at
            map.post { moved(at.first, at.second) }          // not while it draws
        }
    }
}
