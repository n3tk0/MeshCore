package io.github.n3tk0.loraota.ui

import android.content.Context
import android.graphics.Color as AColor
import android.graphics.DashPathEffect
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.layout.layout
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import io.github.n3tk0.loraota.BuildConfig
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.tools.ManualRoutes
import io.github.n3tk0.loraota.tools.MapBounds
import io.github.n3tk0.loraota.tools.MapLink
import io.github.n3tk0.loraota.tools.MapNode
import io.github.n3tk0.loraota.tools.NetworkMapData
import io.github.n3tk0.loraota.tools.SnrClass
import io.github.n3tk0.loraota.tools.TileMath
import org.osmdroid.config.Configuration
import org.osmdroid.tileprovider.cachemanager.CacheManager
import org.osmdroid.tileprovider.tilesource.TileSourceFactory
import org.osmdroid.util.BoundingBox
import org.osmdroid.util.GeoPoint
import org.osmdroid.views.MapView
import org.osmdroid.views.overlay.Marker
import org.osmdroid.views.overlay.Polyline
import java.io.File
import java.util.Locale
import kotlin.math.roundToInt

/** osmdroid keeps its tiles inside the app's own storage (no storage permission); the user agent carries no personal data. */
internal fun initOsmdroid(ctx: Context) {
    val cfg = Configuration.getInstance()
    cfg.userAgentValue = "MeshCoreService/${BuildConfig.VERSION_NAME}"
    val base = File(ctx.filesDir, "osmdroid").apply { mkdirs() }
    cfg.osmdroidBasePath = base
    cfg.osmdroidTileCache = File(base, "tiles").apply { mkdirs() }
}

private fun linkColor(c: SnrClass): Int = when (c) {
    SnrClass.GOOD -> AColor.rgb(0x2E, 0x9E, 0x44)
    SnrClass.FAIR -> AColor.rgb(0xF2, 0xA1, 0x00)
    SnrClass.BAD -> AColor.rgb(0xD3, 0x2F, 0x2F)
    SnrClass.UNKNOWN -> AColor.GRAY
}

private fun fmtSnr(v: Float?) = v?.let { String.format(Locale.ROOT, "%+.1f dB", it) } ?: "—"

private sealed interface DlState {
    data object Idle : DlState
    data class Confirm(val tiles: Long, val minZ: Int, val maxZ: Int, val bb: BoundingBox) : DlState
    data class TooMany(val tiles: Long) : DlState
    data class Running(val progress: Float) : DlState
    data class Done(val ok: Boolean) : DlState
}

class RouteMapPickerConfig(
    val targetKeyHex: String,
    val targetName: String,
    val companionCoords: Pair<Double, Double>?,
    val companionLabel: String,
    val hashSize: Int,
    val initialHopsText: String,
    val directKeys: Set<String>,
    val onApplyHopsText: (String) -> Unit,
)

@Composable
fun NetworkMapDialog(data: NetworkMapData, routePicker: RouteMapPickerConfig? = null, onDismiss: () -> Unit) {
    Dialog(
        onDismissRequest = onDismiss,
        properties = DialogProperties(usePlatformDefaultWidth = false),
    ) {
        Surface(Modifier.fillMaxSize()) {
            NetworkMapContent(data, onDismiss, routePicker)
        }
    }
}

@Composable
internal fun NetworkMapContent(
    data: NetworkMapData,
    onBack: () -> Unit,
    routePicker: RouteMapPickerConfig? = null,
    schematicPreview: Boolean = false,
    initialSelectedLink: MapLink? = null,
) {
    val ctx = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var selected by remember { mutableStateOf(initialSelectedLink) }
    var dl by remember { mutableStateOf<DlState>(DlState.Idle) }
    var task by remember { mutableStateOf<CacheManager.CacheManagerTask?>(null) }
    var draftText by remember(routePicker?.initialHopsText) { mutableStateOf(routePicker?.initialHopsText ?: "") }
    val pickedTokens = remember(draftText) {
        draftText.split(',').map { it.trim().lowercase(Locale.ROOT) }.filter { it.isNotEmpty() }
    }
    val targetKeyNorm = routePicker?.targetKeyHex?.trim()?.lowercase(Locale.ROOT).orEmpty()
    fun isTargetNode(n: MapNode): Boolean {
        if (targetKeyNorm.isEmpty()) return false
        return n.key == targetKeyNorm ||
            (minOf(n.key.length, targetKeyNorm.length) >= 8 &&
                (n.key.startsWith(targetKeyNorm) || targetKeyNorm.startsWith(n.key)))
    }

    val mapView: MapView? = remember(schematicPreview) {
        if (schematicPreview) {
            null
        } else {
            initOsmdroid(ctx)
            MapView(ctx).apply {
                setTileSource(TileSourceFactory.MAPNIK)
                setMultiTouchControls(true)
                minZoomLevel = 3.0
                maxZoomLevel = 19.0
                zoomController.setVisibility(org.osmdroid.views.CustomZoomButtonsController.Visibility.SHOW_AND_FADEOUT)
            }
        }
    }

    if (mapView != null) {
        // markers and links follow the data: the Offline hub may still be loading when the map opens
        var fitted by remember { mutableStateOf(false) }
        LaunchedEffect(mapView, data, draftText) {
            mapView.overlays.clear()
            selected = null
            for (l in data.links) {
                val line = Polyline(mapView).apply {
                    setPoints(listOf(GeoPoint(l.a.lat, l.a.lon), GeoPoint(l.b.lat, l.b.lon)))
                    outlinePaint.color = linkColor(l.snrClass)
                    outlinePaint.strokeWidth = if (l.asymmetric) 11f else 8f
                    if (l.asymmetric) outlinePaint.pathEffect = DashPathEffect(floatArrayOf(28f, 16f), 0f)
                    setOnClickListener { _, _, _ -> selected = l; true }
                }
                mapView.overlays.add(line)
            }
            if (routePicker != null) {
                val plannedPoints = ArrayList<GeoPoint>()
                routePicker.companionCoords?.let { plannedPoints.add(GeoPoint(it.first, it.second)) }
                for (tok in pickedTokens) {
                    val matches = data.nodes.filter { !isTargetNode(it) && (it.key == tok || it.key.startsWith(tok)) }
                    val hopNode = matches.firstOrNull { it.key == tok } ?: matches.singleOrNull()
                    hopNode?.let { plannedPoints.add(GeoPoint(it.lat, it.lon)) }
                }
                data.nodes.firstOrNull { isTargetNode(it) }?.let { plannedPoints.add(GeoPoint(it.lat, it.lon)) }
                if (plannedPoints.size >= 2) {
                    mapView.overlays.add(
                        Polyline(mapView).apply {
                            setPoints(plannedPoints)
                            outlinePaint.color = AColor.rgb(0x00, 0x91, 0xEA)
                            outlinePaint.strokeWidth = 14f
                        },
                    )
                }
                routePicker.companionCoords?.let { cc ->
                    mapView.overlays.add(
                        Marker(mapView).apply {
                            position = GeoPoint(cc.first, cc.second)
                            title = "📍 ${routePicker.companionLabel}"
                            setAnchor(Marker.ANCHOR_CENTER, Marker.ANCHOR_BOTTOM)
                        },
                    )
                }
            }
            for (n in data.nodes) {
                mapView.overlays.add(
                    Marker(mapView).apply {
                        position = GeoPoint(n.lat, n.lon)
                        if (routePicker == null) {
                            title = n.name
                        } else if (isTargetNode(n)) {
                            title = "🎯 ${n.name}"
                            setOnMarkerClickListener { marker, _ -> marker.showInfoWindow(); true }
                        } else if (n.key.length >= routePicker.hashSize * 2) {
                            val hopHex = n.key.take(routePicker.hashSize * 2).lowercase(Locale.ROOT)
                            val idx = pickedTokens.indexOf(hopHex)
                            val isDirect = routePicker.directKeys.any {
                                it.startsWith(n.key) || n.key.startsWith(it) ||
                                    (minOf(it.length, n.key.length) >= 8 && (it.startsWith(n.key) || n.key.startsWith(it)))
                            }
                            title = when {
                                idx >= 0 -> "[${idx + 1}] ${n.name}"
                                isDirect -> "★ ${n.name}"
                                else -> n.name
                            }
                            setOnMarkerClickListener { marker, _ ->
                                draftText = ManualRoutes.toggleHop(draftText, hopHex, ManualRoutes.maxHops(routePicker.hashSize))
                                marker.showInfoWindow()
                                true
                            }
                        } else {
                            title = n.name
                        }
                        if (n.snippet.isNotEmpty()) snippet = n.snippet
                        setAnchor(Marker.ANCHOR_CENTER, Marker.ANCHOR_BOTTOM)
                    },
                )
            }
            mapView.invalidate()
            if (!fitted && data.bounds != null) {
                fitted = true
                fit(mapView, data)
            }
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
            mapView.onResume()
            onDispose {
                lifecycleOwner.lifecycle.removeObserver(obs)
                task?.cancel(true)
                mapView.onPause()
                mapView.onDetach()
            }
        }
    }

    fun fit() {
        if (mapView != null) fit(mapView, data)
    }

    Column(Modifier.fillMaxSize().statusBarsPadding()) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            TextButton(onClick = onBack) { Text(stringResource(R.string.map_back)) }
            Text(
                stringResource(R.string.map_title),
                style = MaterialTheme.typography.titleMedium,
                modifier = Modifier.weight(1f),
            )
            TextButton(onClick = { fit() }) { Text(stringResource(R.string.map_fit)) }
            TextButton(
                enabled = dl !is DlState.Running,
                onClick = {
                    val mv = mapView ?: return@TextButton
                    val bb = mv.boundingBox
                    val minZ = mv.zoomLevelDouble.toInt().coerceIn(3, 19)
                    val maxZ = (minZ + 3).coerceAtMost(19)
                    val n = TileMath.tileCount(MapBounds(bb.latNorth, bb.latSouth, bb.lonEast, bb.lonWest), minZ, maxZ)
                    dl = if (TileMath.allowed(n)) DlState.Confirm(n, minZ, maxZ, bb) else DlState.TooMany(n)
                },
            ) { Text(stringResource(R.string.map_save_offline)) }
        }
        if (data.nodes.isEmpty()) {
            Text(
                stringResource(R.string.map_no_nodes),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
            )
        }
        (dl as? DlState.Running)?.let {
            LinearProgressIndicator(progress = { it.progress }, modifier = Modifier.fillMaxWidth())
        }
        Box(Modifier.weight(1f).fillMaxWidth()) {
            if (mapView == null) {
                SchematicMapPreview(
                    data = data,
                    routePicker = routePicker,
                    pickedTokens = pickedTokens,
                    modifier = Modifier.fillMaxSize(),
                )
            } else {
                AndroidView(factory = { mapView }, modifier = Modifier.fillMaxSize())
            }
            Text(
                "© OpenStreetMap contributors",
                style = MaterialTheme.typography.labelSmall,
                color = Color.Black,
                modifier = Modifier
                    .align(Alignment.BottomStart)
                    .background(Color.White.copy(alpha = 0.75f))
                    .padding(horizontal = 4.dp, vertical = 1.dp),
            )
            selected?.let { l ->
                Card(Modifier.align(Alignment.BottomCenter).padding(8.dp).padding(bottom = 18.dp).fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Text("${l.a.name} ↔ ${l.b.name}", style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
                            TextButton(onClick = { selected = null }) { Text(stringResource(R.string.map_close)) }
                        }
                        Text("${l.a.name}→${l.b.name}: ${fmtSnr(l.snrAtoBDb)}", style = MaterialTheme.typography.bodySmall)
                        Text("${l.b.name}→${l.a.name}: ${fmtSnr(l.snrBtoADb)}", style = MaterialTheme.typography.bodySmall)
                        l.distanceKm?.let { km ->
                            Text(
                                String.format(Locale.ROOT, "%.2f km, %d° %s", km, l.bearingDeg ?: 0, l.cardinal ?: ""),
                                style = MaterialTheme.typography.bodySmall,
                            )
                        }
                        if (l.asymmetric) {
                            Text(
                                stringResource(R.string.audit_topology_asym),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.error,
                            )
                        }
                    }
                }
            }
            if (routePicker != null && selected == null) {
                val chainText = (
                    listOf(routePicker.companionLabel) +
                        pickedTokens.mapIndexed { i, tok ->
                            val resolved = data.nodes
                                .filter { !isTargetNode(it) && it.key.startsWith(tok) }
                                .map { it.name }
                                .distinct()
                                .singleOrNull()
                            "${i + 1}." + (resolved ?: tok.uppercase(Locale.ROOT))
                        } +
                        routePicker.targetName
                    ).joinToString(" ↑ ")
                Card(Modifier.align(Alignment.BottomCenter).padding(8.dp).padding(bottom = 18.dp).fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(
                            stringResource(R.string.route_map_hint),
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        Text(chainText, style = MaterialTheme.typography.bodyMedium)
                        Row(
                            Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            TextButton(
                                onClick = { draftText = "" },
                                enabled = pickedTokens.isNotEmpty(),
                            ) { Text(stringResource(R.string.route_clear)) }
                            TextButton(
                                onClick = { draftText = ManualRoutes.reverse(draftText) },
                                enabled = pickedTokens.size >= 2,
                            ) { Text(stringResource(R.string.route_reverse)) }
                            Spacer(Modifier.weight(1f))
                            Button(
                                onClick = {
                                    routePicker.onApplyHopsText(draftText)
                                    onBack()
                                },
                            ) { Text(stringResource(R.string.route_map_apply, pickedTokens.size)) }
                        }
                    }
                }
            }
        }
    }

    when (val s = dl) {
        is DlState.Confirm -> AlertDialog(
            onDismissRequest = { dl = DlState.Idle },
            title = { Text(stringResource(R.string.map_save_offline)) },
            text = { Text(stringResource(R.string.map_save_confirm, s.tiles, s.minZ, s.maxZ)) },
            confirmButton = {
                TextButton(onClick = {
                    val mv = mapView ?: return@TextButton
                    dl = DlState.Running(0f)
                    task = CacheManager(mv).downloadAreaAsync(
                        ctx, s.bb, s.minZ, s.maxZ,
                        object : CacheManager.CacheManagerCallback {
                            override fun onTaskComplete() { dl = DlState.Done(true) }
                            override fun onTaskFailed(errors: Int) { dl = DlState.Done(false) }
                            override fun updateProgress(progress: Int, currentZoomLevel: Int, zoomMin: Int, zoomMax: Int) {
                                dl = DlState.Running((progress / 100f).coerceIn(0f, 1f))
                            }
                            override fun downloadStarted() {}
                            override fun setPossibleTilesInArea(total: Int) {}
                        },
                    )
                }) { Text(stringResource(R.string.map_download)) }
            },
            dismissButton = { TextButton(onClick = { dl = DlState.Idle }) { Text(stringResource(R.string.map_cancel)) } },
        )
        is DlState.TooMany -> AlertDialog(
            onDismissRequest = { dl = DlState.Idle },
            title = { Text(stringResource(R.string.map_save_offline)) },
            text = { Text(stringResource(R.string.map_save_too_many, s.tiles, TileMath.MAX_TILES)) },
            confirmButton = { TextButton(onClick = { dl = DlState.Idle }) { Text(stringResource(R.string.map_close)) } },
        )
        is DlState.Running -> AlertDialog(
            onDismissRequest = {},
            title = { Text(stringResource(R.string.map_saving)) },
            text = { LinearProgressIndicator(progress = { s.progress }, modifier = Modifier.fillMaxWidth()) },
            confirmButton = {
                TextButton(onClick = { task?.cancel(true); task = null; dl = DlState.Idle }) {
                    Text(stringResource(R.string.map_cancel))
                }
            },
        )
        is DlState.Done -> AlertDialog(
            onDismissRequest = { dl = DlState.Idle },
            text = { Text(stringResource(if (s.ok) R.string.map_save_done else R.string.map_save_failed)) },
            confirmButton = { TextButton(onClick = { dl = DlState.Idle }) { Text(stringResource(R.string.map_close)) } },
        )
        DlState.Idle -> {}
    }
}

@Composable
private fun SchematicMapPreview(
    data: NetworkMapData,
    routePicker: RouteMapPickerConfig?,
    modifier: Modifier = Modifier,
    pickedTokens: List<String> = routePicker?.initialHopsText
        ?.split(',')
        ?.map { it.trim().lowercase(Locale.ROOT) }
        ?.filter { it.isNotEmpty() }
        .orEmpty(),
) {
    val targetKeyNorm = routePicker?.targetKeyHex?.trim()?.lowercase(Locale.ROOT).orEmpty()
    fun isTargetNode(n: MapNode): Boolean {
        if (targetKeyNorm.isEmpty()) return false
        return n.key == targetKeyNorm ||
            (minOf(n.key.length, targetKeyNorm.length) >= 8 &&
                (n.key.startsWith(targetKeyNorm) || targetKeyNorm.startsWith(n.key)))
    }

    val allLats = remember(data, routePicker?.companionCoords) {
        data.nodes.map { it.lat } + listOfNotNull(routePicker?.companionCoords?.first)
    }
    val allLons = remember(data, routePicker?.companionCoords) {
        data.nodes.map { it.lon } + listOfNotNull(routePicker?.companionCoords?.second)
    }
    val hasCoords = allLats.isNotEmpty() && allLons.isNotEmpty()
    val minLat = allLats.minOrNull() ?: 0.0
    val maxLat = allLats.maxOrNull() ?: 0.0
    val minLon = allLons.minOrNull() ?: 0.0
    val maxLon = allLons.maxOrNull() ?: 0.0
    val latSpan = (maxLat - minLat).coerceAtLeast(0.02)
    val lonSpan = (maxLon - minLon).coerceAtLeast(0.02)
    val north = maxLat + latSpan * 0.15
    val south = minLat - latSpan * 0.15
    val east = maxLon + lonSpan * 0.15
    val west = minLon - lonSpan * 0.15

    fun project(lat: Double, lon: Double, w: Float, h: Float): Offset {
        val x = (((lon - west) / (east - west)) * w).toFloat()
        val y = (((north - lat) / (north - south)) * h).toFloat()
        return Offset(x, y)
    }

    val markerItems = remember(data, routePicker, pickedTokens) {
        buildList {
            for (n in data.nodes) {
                val (color, label) = when {
                    routePicker == null -> Color(0xFF616161) to n.name
                    isTargetNode(n) -> Color(0xFFD32F2F) to "🎯 ${n.name}"
                    n.key.length >= routePicker.hashSize * 2 -> {
                        val hopHex = n.key.take(routePicker.hashSize * 2).lowercase(Locale.ROOT)
                        val idx = pickedTokens.indexOf(hopHex)
                        val isDirect = routePicker.directKeys.any {
                            it.startsWith(n.key) || n.key.startsWith(it) ||
                                (minOf(it.length, n.key.length) >= 8 && (it.startsWith(n.key) || n.key.startsWith(it)))
                        }
                        when {
                            idx >= 0 -> Color(0xFF0091EA) to "[${idx + 1}] ${n.name}"
                            isDirect -> Color(0xFF2E9E44) to "★ ${n.name}"
                            else -> Color(0xFF616161) to n.name
                        }
                    }
                    else -> Color(0xFF616161) to n.name
                }
                add(Triple(n.lat to n.lon, color, label))
            }
            routePicker?.companionCoords?.let { cc ->
                add(Triple(cc, Color(0xFF1E88E5), "📍 ${routePicker.companionLabel}"))
            }
        }
    }

    BoxWithConstraints(modifier.background(Color(0xFF1A232E))) {
        val maxW = constraints.maxWidth
        val maxH = constraints.maxHeight
        val wPx = maxW.toFloat().coerceAtLeast(1f)
        val hPx = maxH.toFloat().coerceAtLeast(1f)

        Canvas(Modifier.fillMaxSize()) {
            val gridColor = Color(0xFFB0BEC5).copy(alpha = 0.16f)
            val cols = 6
            val rows = 10
            for (i in 1 until cols) {
                val gx = size.width * i / cols
                drawLine(gridColor, Offset(gx, 0f), Offset(gx, size.height), strokeWidth = 1.5f)
            }
            for (j in 1 until rows) {
                val gy = size.height * j / rows
                drawLine(gridColor, Offset(0f, gy), Offset(size.width, gy), strokeWidth = 1.5f)
            }
            if (!hasCoords) return@Canvas

            for (l in data.links) {
                val aPos = project(l.a.lat, l.a.lon, size.width, size.height)
                val bPos = project(l.b.lat, l.b.lon, size.width, size.height)
                drawLine(
                    color = Color(linkColor(l.snrClass)),
                    start = aPos,
                    end = bPos,
                    strokeWidth = if (l.asymmetric) 6f else 4f,
                    pathEffect = if (l.asymmetric) PathEffect.dashPathEffect(floatArrayOf(18f, 10f), 0f) else null,
                    cap = StrokeCap.Round,
                )
            }

            if (routePicker != null) {
                val plannedOffsets = ArrayList<Offset>()
                routePicker.companionCoords?.let {
                    plannedOffsets.add(project(it.first, it.second, size.width, size.height))
                }
                for (tok in pickedTokens) {
                    val matches = data.nodes.filter { !isTargetNode(it) && (it.key == tok || it.key.startsWith(tok)) }
                    val hopNode = matches.firstOrNull { it.key == tok } ?: matches.singleOrNull()
                    hopNode?.let { plannedOffsets.add(project(it.lat, it.lon, size.width, size.height)) }
                }
                data.nodes.firstOrNull { isTargetNode(it) }?.let {
                    plannedOffsets.add(project(it.lat, it.lon, size.width, size.height))
                }
                for (i in 0 until plannedOffsets.lastIndex) {
                    drawLine(
                        color = Color(0xFF0091EA),
                        start = plannedOffsets[i],
                        end = plannedOffsets[i + 1],
                        strokeWidth = 9f,
                        cap = StrokeCap.Round,
                    )
                }
            }

            for ((coords, markerColor, _) in markerItems) {
                val pos = project(coords.first, coords.second, size.width, size.height)
                drawCircle(color = Color.White, radius = 16f, center = pos)
                drawCircle(color = markerColor, radius = 12f, center = pos)
            }
        }

        if (hasCoords) {
            for ((coords, _, label) in markerItems) {
                val pos = project(coords.first, coords.second, wPx, hPx)
                Surface(
                    color = Color(0xEB101720),
                    shape = RoundedCornerShape(6.dp),
                    modifier = Modifier.layout { measurable, c ->
                        val p = measurable.measure(c.copy(minWidth = 0, minHeight = 0))
                        val x = (pos.x - p.width / 2f).roundToInt().coerceIn(8, (maxW - p.width - 8).coerceAtLeast(8))
                        val y = (pos.y - p.height - 20f).roundToInt().coerceIn(8, (maxH - p.height - 8).coerceAtLeast(8))
                        layout(0, 0) { p.placeRelative(x, y) }
                    },
                ) {
                    Text(
                        text = label,
                        style = MaterialTheme.typography.labelSmall,
                        fontWeight = FontWeight.Medium,
                        color = Color.White,
                        maxLines = 1,
                        modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp),
                    )
                }
            }
        }
    }
}

/** Zooms [mapView] to all repeaters of [data] (a single one: zoom 14 around it). */
private fun fit(mapView: MapView, data: NetworkMapData) {
    val b = data.bounds ?: return
    mapView.post {
        if (b.north - b.south < 0.002 && b.east - b.west < 0.002) {
            mapView.controller.setZoom(14.0)
            mapView.controller.setCenter(GeoPoint((b.north + b.south) / 2, (b.east + b.west) / 2))
        } else {
            mapView.zoomToBoundingBox(BoundingBox(b.north, b.east, b.south, b.west), false, 96)
        }
    }
}
