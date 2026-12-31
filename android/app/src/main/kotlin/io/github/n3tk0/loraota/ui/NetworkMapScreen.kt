package io.github.n3tk0.loraota.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas as ACanvas
import android.graphics.Color as AColor
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Typeface
import android.graphics.drawable.BitmapDrawable
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.layout.layout
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import io.github.n3tk0.loraota.BuildConfig
import io.github.n3tk0.loraota.R
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.Spacer
import androidx.compose.material3.CircularProgressIndicator
import io.github.n3tk0.loraota.tools.ManualRoutes
import io.github.n3tk0.loraota.tools.MapBounds
import io.github.n3tk0.loraota.tools.MapLink
import io.github.n3tk0.loraota.tools.MapNode
import io.github.n3tk0.loraota.tools.MeshGeoTopology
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
import org.osmdroid.views.overlay.infowindow.InfoWindow
import java.io.File
import java.util.Locale
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

internal const val TILE_CACHE_MAX_BYTES = 100L * 1024 * 1024
internal const val TILE_CACHE_TRIM_BYTES = 80L * 1024 * 1024

/** osmdroid keeps its tiles inside the app's own storage (no storage permission); the user agent carries no personal data. */
internal fun initOsmdroid(ctx: Context) {
    val cfg = Configuration.getInstance()
    cfg.userAgentValue = "MeshCoreService/${BuildConfig.VERSION_NAME}"
    val base = File(ctx.filesDir, "osmdroid").apply { mkdirs() }
    cfg.osmdroidBasePath = base
    cfg.osmdroidTileCache = File(base, "tiles").apply { mkdirs() }
    // the tile cache stays small: osmdroid trims it to the second figure when it grows past the first
    cfg.tileFileSystemCacheMaxBytes = TILE_CACHE_MAX_BYTES
    cfg.tileFileSystemCacheTrimBytes = TILE_CACHE_TRIM_BYTES
}

private fun linkColor(c: SnrClass): Int = when (c) {
    SnrClass.GOOD -> AColor.rgb(0x2E, 0x9E, 0x44)
    SnrClass.FAIR -> AColor.rgb(0xF2, 0xA1, 0x00)
    SnrClass.BAD -> AColor.rgb(0xD3, 0x2F, 0x2F)
    SnrClass.UNKNOWN -> AColor.GRAY
}

private fun fmtSnr(v: Float?) = v?.let { String.format(Locale.ROOT, "%+.1f dB", it) } ?: "—"

private fun isTargetNode(n: MapNode, targetKeyNorm: String): Boolean {
    if (targetKeyNorm.isEmpty()) return false
    return n.key == targetKeyNorm ||
        (minOf(n.key.length, targetKeyNorm.length) >= 8 &&
            (n.key.startsWith(targetKeyNorm) || targetKeyNorm.startsWith(n.key)))
}

private fun isDirectNode(n: MapNode, directKeys: Set<String>): Boolean =
    directKeys.any {
        it.startsWith(n.key) || n.key.startsWith(it) ||
            (minOf(it.length, n.key.length) >= 8 && (it.startsWith(n.key) || n.key.startsWith(it)))
    }

private const val MIN_PIN_HIT_DP = 40

/** A round pin of [sizeDp] centered in a transparent square of at least [MIN_PIN_HIT_DP], so small pins are easy to tap. */
private fun buildPinDrawable(ctx: Context, fillArgb: Int, badge: String?, sizeDp: Int): BitmapDrawable {
    val density = ctx.resources.displayMetrics.density
    val sizePx = (sizeDp * density).roundToInt().coerceAtLeast(16)
    val boxPx = maxOf(sizePx, (MIN_PIN_HIT_DP * density).roundToInt())
    val bmp = Bitmap.createBitmap(boxPx, boxPx, Bitmap.Config.ARGB_8888)
    val canvas = ACanvas(bmp)
    val cx = boxPx / 2f
    val cy = boxPx / 2f
    val outerRadius = (sizePx / 2f) - (1f * density).coerceAtLeast(1f)
    val borderPx = (2f * density).coerceAtLeast(2f)

    val rimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = AColor.argb(0x44, 0x00, 0x00, 0x00)
        style = Paint.Style.FILL
    }
    canvas.drawCircle(cx, cy + (0.6f * density), outerRadius, rimPaint)

    val whitePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = AColor.WHITE
        style = Paint.Style.FILL
    }
    canvas.drawCircle(cx, cy, outerRadius, whitePaint)

    val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = fillArgb
        style = Paint.Style.FILL
    }
    canvas.drawCircle(cx, cy, (outerRadius - borderPx).coerceAtLeast(2f), fillPaint)

    if (!badge.isNullOrEmpty()) {
        val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = AColor.WHITE
            textAlign = Paint.Align.CENTER
            typeface = Typeface.DEFAULT_BOLD
            textSize = sizePx * 0.46f
        }
        val fm = textPaint.fontMetrics
        val baseline = cy - (fm.ascent + fm.descent) / 2f
        canvas.drawText(badge, cx, baseline, textPaint)
    }
    return BitmapDrawable(ctx.resources, bmp)
}

private data class PinKey(val fillArgb: Int, val badge: String?, val sizeDp: Int)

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
    /** 'List': hands the draft over (via [onApplyHopsText]) and shows the path sheet instead of the map; null: no such button. */
    val onShowList: (() -> Unit)? = null,
    /** The big Apply button: sets the picked path on the companion at once; null: only hands the draft over. */
    val onConfirmHopsText: ((String) -> Unit)? = null,
    /** Work running for the picker (e.g. reading the target's neighbours): shown on top of the map. */
    val busyText: String? = null,
    /** False while the app is busy or reconnecting: setting the path would be ignored then. */
    val canConfirm: Boolean = true,
)

@OptIn(ExperimentalComposeUiApi::class)
@Suppress("DEPRECATION")
@Composable
fun NetworkMapDialog(
    data: NetworkMapData,
    routePicker: RouteMapPickerConfig? = null,
    myCoords: Pair<Double, Double>? = null,
    onDismiss: () -> Unit,
) {
    Dialog(
        onDismissRequest = onDismiss,
        properties = DialogProperties(
            usePlatformDefaultWidth = false,
            decorFitsSystemWindows = false,
            dismissOnClickOutside = false,
        ),
    ) {
        Surface(Modifier.fillMaxSize()) {
            NetworkMapContent(data, onDismiss, routePicker, myCoords = myCoords)
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun NetworkMapContent(
    data: NetworkMapData,
    onBack: () -> Unit,
    routePicker: RouteMapPickerConfig? = null,
    schematicPreview: Boolean = false,
    initialSelectedLink: MapLink? = null,
    /** Our own place, for the 'Me' pin and the distances on the pins; the route picker brings its own. */
    myCoords: Pair<Double, Double>? = null,
) {
    val ctx = LocalContext.current
    val me = routePicker?.companionCoords ?: myCoords
    val lifecycleOwner = LocalLifecycleOwner.current
    var selected by remember { mutableStateOf(initialSelectedLink) }
    var dl by remember { mutableStateOf<DlState>(DlState.Idle) }
    var task by remember { mutableStateOf<CacheManager.CacheManagerTask?>(null) }
    var savedWriter by remember { mutableStateOf<org.osmdroid.tileprovider.modules.IFilesystemCache?>(null) }
    // frozen for as long as this map is open: a refreshed contact must not reset the draft being edited
    val frozenInitialHops = rememberSaveable { routePicker?.initialHopsText ?: "" }
    var draftText by rememberSaveable { mutableStateOf(frozenInitialHops) }
    val pickedTokens = remember(draftText) {
        draftText.split(',').map { it.trim().lowercase(Locale.ROOT) }.filter { it.isNotEmpty() }
    }
    val initialNorm = remember(frozenInitialHops) {
        frozenInitialHops.split(',').map { it.trim().lowercase(Locale.ROOT) }.filter { it.isNotEmpty() }.joinToString(",")
    }
    val draftNorm = remember(pickedTokens) { pickedTokens.joinToString(",") }
    val hasUnsavedChanges = routePicker != null && draftNorm != initialNorm
    var showUnsavedDialog by rememberSaveable { mutableStateOf(false) }

    fun requestClose() {
        if (hasUnsavedChanges) showUnsavedDialog = true else onBack()
    }

    BackHandler(enabled = !schematicPreview) { requestClose() }

    val targetKeyNorm = routePicker?.targetKeyHex?.trim()?.lowercase(Locale.ROOT).orEmpty()
    val ambiguousHops = remember(routePicker, data, pickedTokens, targetKeyNorm) {
        if (routePicker == null) {
            emptyList()
        } else {
            pickedTokens.distinct().mapNotNull { tok ->
                val count = data.nodes.count { !isTargetNode(it, targetKeyNorm) && it.key.startsWith(tok) }
                if (count > 1) tok to count else null
            }
        }
    }
    val ambiguousTokenSet = remember(ambiguousHops) { ambiguousHops.map { it.first }.toSet() }
    val pinCache = remember(ctx) { HashMap<PinKey, BitmapDrawable>() }
    fun cachedPin(fillArgb: Int, badge: String?, sizeDp: Int): BitmapDrawable =
        pinCache.getOrPut(PinKey(fillArgb, badge, sizeDp)) {
            buildPinDrawable(ctx, fillArgb, badge, sizeDp)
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
        // plain remember: the MapView is created anew after a rotation, so the fit has to happen again too
        var fitted by remember(mapView) { mutableStateOf(false) }
        val currentDraft by rememberUpdatedState(draftText)
        val currentPicker by rememberUpdatedState(routePicker)
        val markersByKey = remember(mapView) { LinkedHashMap<String, Pair<Marker, MapNode>>() }
        val routeLineHolder = remember(mapView) { arrayOfNulls<Polyline>(1) }

        fun styleMarker(m: Marker, n: MapNode, tokens: List<String>, ambiguous: Set<String>) {
            val picker = routePicker
            if (picker == null) {
                m.title = n.name
                m.icon = cachedPin(AColor.rgb(0x2E, 0x7D, 0x32), "•", 22)
            } else if (isTargetNode(n, targetKeyNorm)) {
                m.title = "🎯 ${n.name}"
                m.icon = cachedPin(AColor.rgb(0xD3, 0x2F, 0x2F), "T", 28)
            } else {
                val matchedIdx = tokens.indexOfFirst { tok -> n.key.startsWith(tok) }
                val isAmbiguous = matchedIdx >= 0 && tokens.any { tok -> n.key.startsWith(tok) && tok in ambiguous }
                val selectable = n.key.length >= picker.hashSize * 2
                val direct = selectable && isDirectNode(n, picker.directKeys)
                m.title = when {
                    isAmbiguous -> "⚠ [${matchedIdx + 1}] ${n.name}"
                    matchedIdx >= 0 -> "[${matchedIdx + 1}] ${n.name}"
                    direct -> "★ ${n.name}"
                    else -> n.name
                } + if (n.approx) " · " + ctx.getString(R.string.route_map_no_position) else ""
                m.icon = when {
                    isAmbiguous -> cachedPin(AColor.rgb(0xEF, 0x6C, 0x00), "${matchedIdx + 1}", 28)
                    matchedIdx >= 0 -> cachedPin(AColor.rgb(0x00, 0x91, 0xEA), "${matchedIdx + 1}", 28)
                    direct -> cachedPin(AColor.rgb(0x2E, 0x9E, 0x44), "★", 24)
                    n.approx -> cachedPin(AColor.rgb(0x9E, 0x9E, 0x9E), "?", 20)
                    else -> cachedPin(AColor.rgb(0x45, 0x5A, 0x64), null, 13)
                }
            }
        }

        // Links, pins and the companion follow the data (the Offline hub may still be loading when the map opens).
        // The picked route is drawn by the next effect, so a changed draft does not rebuild any of this.
        LaunchedEffect(mapView, data, me) {
            InfoWindow.closeAllInfoWindowsOn(mapView)
            mapView.overlays.clear()
            markersByKey.clear()
            routeLineHolder[0] = null
            selected?.let { sel ->
                if (data.links.none { it.a.key == sel.a.key && it.b.key == sel.b.key }) selected = null
            }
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
                // slot for the picked route's line: under the pins, filled in by the draft effect
                val slot = Polyline(mapView).apply {
                    outlinePaint.color = AColor.rgb(0x00, 0x91, 0xEA)
                    outlinePaint.strokeWidth = 14f
                    isEnabled = false
                }
                routeLineHolder[0] = slot
                mapView.overlays.add(slot)
            }
            me?.let { cc ->
                mapView.overlays.add(
                    Marker(mapView).apply {
                        position = GeoPoint(cc.first, cc.second)
                        title = routePicker?.companionLabel ?: ctx.getString(R.string.route_me)
                        icon = cachedPin(AColor.rgb(0x1E, 0x88, 0xE5), "•", 26)
                        setAnchor(Marker.ANCHOR_CENTER, Marker.ANCHOR_CENTER)
                    },
                )
            }
            for (n in data.nodes) {
                val marker = Marker(mapView).apply {
                    position = GeoPoint(n.lat, n.lon)
                    // a repeater without a position stands on a made-up place: no distance to it
                    val away = if (n.approx) null else me?.let { MeshGeoTopology.distanceAndBearing(it.first, it.second, n.lat, n.lon) }
                        ?.let { ctx.getString(R.string.distance_from_me, formatKm(it.distanceKm), it.cardinal) }
                    listOfNotNull(away, n.snippet.takeIf { it.isNotEmpty() }).joinToString(" · ").takeIf { it.isNotEmpty() }?.let { snippet = it }
                    setAnchor(Marker.ANCHOR_CENTER, Marker.ANCHOR_CENTER)
                }
                if (routePicker != null) {
                    if (isTargetNode(n, targetKeyNorm)) {
                        marker.setOnMarkerClickListener { m, _ -> m.showInfoWindow(); true }
                    } else if (n.key.length >= routePicker.hashSize * 2) {
                        val hopHex = n.key.take(routePicker.hashSize * 2).lowercase(Locale.ROOT)
                        marker.setOnMarkerClickListener { _, _ ->
                            val p = currentPicker
                            if (p != null) {
                                draftText = ManualRoutes.toggleHop(currentDraft, hopHex, ManualRoutes.maxHops(p.hashSize))
                            }
                            true
                        }
                    }
                }
                styleMarker(marker, n, pickedTokens, ambiguousTokenSet)
                markersByKey[n.key] = marker to n
                mapView.overlays.add(marker)
            }
            mapView.invalidate()
            if (!fitted && (data.bounds != null || routePicker?.companionCoords != null)) {
                fitted = true
                fit(mapView, data, routePicker, pickedTokens)
            }
        }

        // The draft: picked-hop badges on the pins and the planned route's line.
        LaunchedEffect(mapView, data, pickedTokens, ambiguousTokenSet, routePicker?.companionCoords) {
            for ((m, n) in markersByKey.values) styleMarker(m, n, pickedTokens, ambiguousTokenSet)
            val slot = routeLineHolder[0]
            if (routePicker != null && slot != null) {
                val plannedPoints = ArrayList<GeoPoint>()
                routePicker.companionCoords?.let { plannedPoints.add(GeoPoint(it.first, it.second)) }
                for (tok in pickedTokens) {
                    val matches = data.nodes.filter { !isTargetNode(it, targetKeyNorm) && (it.key == tok || it.key.startsWith(tok)) }
                    val hopNode = matches.firstOrNull { it.key == tok } ?: matches.singleOrNull()
                    hopNode?.let { plannedPoints.add(GeoPoint(it.lat, it.lon)) }
                }
                data.nodes.firstOrNull { isTargetNode(it, targetKeyNorm) }?.let { plannedPoints.add(GeoPoint(it.lat, it.lon)) }
                if (plannedPoints.size >= 2) {
                    slot.setPoints(plannedPoints)
                    slot.isEnabled = true
                } else {
                    slot.setPoints(emptyList())
                    slot.isEnabled = false
                }
            }
            mapView.invalidate()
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
                task?.cancel(true)
                task = null
                if (lifecycleOwner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) {
                    mapView.onPause()
                }
                mapView.onDetach()
            }
        }
    }

    fun fit() {
        if (mapView != null) fit(mapView, data, routePicker, pickedTokens)
    }

    Scaffold(
        modifier = Modifier.fillMaxSize(),
        contentWindowInsets = WindowInsets.safeDrawing,
        topBar = {
            Column {
                TopAppBar(
                    navigationIcon = {
                        IconButton(onClick = { requestClose() }) {
                            Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.map_back))
                        }
                    },
                    title = {
                        Text(
                            text = if (routePicker != null) {
                                stringResource(R.string.route_map_title, routePicker.targetName)
                            } else {
                                stringResource(R.string.map_title)
                            },
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    },
                    actions = {
                        routePicker?.onShowList?.let { showList ->
                            TextButton(
                                onClick = {
                                    routePicker.onApplyHopsText(draftText)
                                    showList()
                                },
                            ) { Text(stringResource(R.string.route_map_list), maxLines = 1) }
                        }
                        TextButton(onClick = { fit() }) {
                            Text(stringResource(R.string.map_fit_short), maxLines = 1)
                        }
                        if (routePicker == null) {
                            TextButton(
                                enabled = dl !is DlState.Running,
                                onClick = {
                                    val mv = mapView ?: return@TextButton
                                    val bb = mv.boundingBox
                                    val minZ = mv.zoomLevelDouble.toInt().coerceIn(3, 19)
                                    val area = MapBounds(bb.latNorth, bb.latSouth, bb.lonEast, bb.lonWest)
                                    val maxZ = TileMath.deepestAllowed(area, minZ)
                                    val n = TileMath.tileCount(area, minZ, maxZ)
                                    dl = if (TileMath.allowed(n)) DlState.Confirm(n, minZ, maxZ, bb) else DlState.TooMany(n)
                                },
                            ) {
                                Text(stringResource(R.string.map_save_offline_short), maxLines = 1)
                            }
                        }
                    },
                )
                (dl as? DlState.Running)?.let {
                    LinearProgressIndicator(progress = { it.progress }, modifier = Modifier.fillMaxWidth())
                }
            }
        },
        bottomBar = {
            if (routePicker != null) {
                val chainText = (
                    listOf(routePicker.companionLabel) +
                        pickedTokens.mapIndexed { i, tok ->
                            val resolved = data.nodes
                                .filter { !isTargetNode(it, targetKeyNorm) && it.key.startsWith(tok) }
                                .map { it.name }
                                .distinct()
                                .singleOrNull()
                            "${i + 1}. " + (resolved ?: tok.uppercase(Locale.ROOT))
                        } +
                        routePicker.targetName
                    ).joinToString(" → ")
                Surface(
                    tonalElevation = 4.dp,
                    shadowElevation = 8.dp,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Column(
                        Modifier
                            .fillMaxWidth()
                            .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Bottom + WindowInsetsSides.Horizontal))
                            .padding(horizontal = 14.dp, vertical = 10.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Row(
                            Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(4.dp),
                        ) {
                            Text(
                                stringResource(R.string.route_map_hint),
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.weight(1f),
                                maxLines = 2,
                            )
                            TextButton(
                                onClick = { draftText = ManualRoutes.reverse(draftText) },
                                enabled = pickedTokens.size >= 2,
                                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 4.dp),
                            ) { Text(stringResource(R.string.route_reverse), maxLines = 1) }
                            TextButton(
                                onClick = { draftText = "" },
                                enabled = pickedTokens.isNotEmpty(),
                                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 4.dp),
                            ) { Text(stringResource(R.string.route_clear), maxLines = 1) }
                        }
                        Text(
                            chainText,
                            style = MaterialTheme.typography.bodyMedium,
                            fontWeight = FontWeight.SemiBold,
                            maxLines = 2,
                            overflow = TextOverflow.Ellipsis,
                        )
                        if (ambiguousHops.isNotEmpty()) {
                            val warnColor = if (MaterialTheme.colorScheme.surface.luminance() < 0.5f) {
                                Color(0xFFFFB74D)
                            } else {
                                Color(0xFFE65100)
                            }
                            Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                                for ((tok, count) in ambiguousHops) {
                                    Text(
                                        stringResource(R.string.route_map_hop_ambiguous, tok.uppercase(Locale.ROOT), count),
                                        style = MaterialTheme.typography.labelSmall,
                                        color = warnColor,
                                    )
                                }
                            }
                        }
                        Row(
                            Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(10.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            OutlinedButton(
                                onClick = onBack,
                                modifier = Modifier.weight(1f),
                            ) { Text(stringResource(R.string.cancel), maxLines = 1) }
                            Button(
                                onClick = {
                                    routePicker.onApplyHopsText(draftText)
                                    routePicker.onConfirmHopsText?.invoke(draftText)
                                    onBack()
                                },
                                // while the app is busy (reading neighbours) setting the path would be ignored
                                enabled = routePicker.canConfirm,
                                modifier = Modifier.weight(1.35f),
                            ) {
                                Text(
                                    if (pickedTokens.isEmpty()) stringResource(R.string.route_map_apply_direct)
                                    else stringResource(R.string.route_map_apply, pickedTokens.size),
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                        }
                    }
                }
            }
        },
    ) { innerPadding ->
        Box(Modifier.padding(innerPadding).fillMaxSize()) {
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
            if (data.needsPosition) {
                Surface(
                    color = MaterialTheme.colorScheme.surface.copy(alpha = 0.92f),
                    shape = RoundedCornerShape(10.dp),
                    tonalElevation = 2.dp,
                    modifier = Modifier.align(Alignment.BottomCenter).padding(10.dp).padding(bottom = 22.dp),
                ) {
                    Text(
                        stringResource(R.string.map_need_position),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
                    )
                }
            }
            routePicker?.busyText?.let { t ->
                Surface(
                    color = MaterialTheme.colorScheme.surface.copy(alpha = 0.92f),
                    shape = RoundedCornerShape(10.dp),
                    tonalElevation = 2.dp,
                    modifier = Modifier.align(Alignment.TopCenter).padding(10.dp).padding(top = if (data.nodes.isEmpty()) 40.dp else 0.dp),
                ) {
                    Row(Modifier.padding(horizontal = 12.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                        CircularProgressIndicator(Modifier.size(14.dp), strokeWidth = 2.dp)
                        Spacer(Modifier.width(8.dp))
                        Text(t, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
            }
            if (data.nodes.isEmpty()) {
                Surface(
                    color = MaterialTheme.colorScheme.surface.copy(alpha = 0.92f),
                    shape = RoundedCornerShape(10.dp),
                    tonalElevation = 2.dp,
                    modifier = Modifier.align(Alignment.TopCenter).padding(10.dp),
                ) {
                    Text(
                        stringResource(R.string.map_no_nodes),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
                    )
                }
            }
            Text(
                "© OpenStreetMap contributors",
                style = MaterialTheme.typography.labelSmall,
                color = Color.Black,
                modifier = Modifier
                    .align(Alignment.BottomStart)
                    .background(Color.White.copy(alpha = 0.78f))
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
        }
    }

    if (showUnsavedDialog && routePicker != null) {
        AlertDialog(
            onDismissRequest = { showUnsavedDialog = false },
            title = { Text(stringResource(R.string.route_map_unsaved_title)) },
            text = { Text(stringResource(R.string.route_map_unsaved_text)) },
            confirmButton = {
                Button(
                    onClick = {
                        routePicker.onApplyHopsText(draftText)
                        showUnsavedDialog = false
                        onBack()
                    },
                ) { Text(stringResource(R.string.route_map_save_btn)) }
            },
            dismissButton = {
                TextButton(
                    onClick = {
                        showUnsavedDialog = false
                        onBack()
                    },
                ) { Text(stringResource(R.string.route_map_discard_btn)) }
            },
        )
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
                    // saved areas go to their own file (never trimmed), not into the 100 MB browsing cache
                    val saved = SavedAreaTiles.writer(ctx)
                    savedWriter = saved
                    task = CacheManager(mv, saved).downloadAreaAsync(
                        ctx, s.bb, s.minZ, s.maxZ,
                        object : CacheManager.CacheManagerCallback {
                            override fun onTaskComplete() { saved.onDetach(); dl = DlState.Done(true) }
                            override fun onTaskFailed(errors: Int) { saved.onDetach(); dl = DlState.Done(false) }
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
                TextButton(onClick = { task?.cancel(true); task = null; savedWriter?.onDetach(); savedWriter = null; dl = DlState.Idle }) {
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
    val north = maxLat + latSpan * 0.22
    val south = minLat - latSpan * 0.22
    val east = maxLon + lonSpan * 0.22
    val west = minLon - lonSpan * 0.22

    fun project(lat: Double, lon: Double, w: Float, h: Float): Offset {
        val x = (((lon - west) / (east - west)) * w).toFloat()
        val y = (((north - lat) / (north - south)) * h).toFloat()
        return Offset(x, y)
    }

    val ambiguousTokenSet = remember(routePicker, data, pickedTokens, targetKeyNorm) {
        if (routePicker == null) emptySet()
        else pickedTokens.distinct().filter { tok ->
            data.nodes.count { !isTargetNode(it, targetKeyNorm) && it.key.startsWith(tok) } > 1
        }.toSet()
    }
    val markerItems = remember(data, routePicker, pickedTokens, ambiguousTokenSet) {
        buildList {
            for (n in data.nodes) {
                val (color, label) = when {
                    routePicker == null -> Color(0xFF2E7D32) to n.name
                    isTargetNode(n, targetKeyNorm) -> Color(0xFFD32F2F) to "🎯 ${n.name}"
                    else -> {
                        val matchedIdx = pickedTokens.indexOfFirst { tok -> n.key.startsWith(tok) }
                        val isAmbiguous = matchedIdx >= 0 && pickedTokens.any { tok ->
                            n.key.startsWith(tok) && tok in ambiguousTokenSet
                        }
                        val direct = isDirectNode(n, routePicker.directKeys)
                        when {
                            isAmbiguous -> Color(0xFFEF6C00) to "⚠ [${matchedIdx + 1}] ${n.name}"
                            matchedIdx >= 0 -> Color(0xFF0091EA) to "[${matchedIdx + 1}] ${n.name}"
                            direct -> Color(0xFF2E9E44) to "★ ${n.name}"
                            else -> Color(0xFF455A64) to n.name
                        }
                    }
                }
                add(Triple(n.lat to n.lon, color, label))
            }
            routePicker?.companionCoords?.let { cc ->
                add(Triple(cc, Color(0xFF1E88E5), "📍 ${routePicker.companionLabel}"))
            }
        }
    }

    BoxWithConstraints(modifier.background(Color(0xFFF2EFE6))) {
        val maxW = constraints.maxWidth
        val maxH = constraints.maxHeight
        val wPx = maxW.toFloat().coerceAtLeast(1f)
        val hPx = maxH.toFloat().coerceAtLeast(1f)

        Canvas(Modifier.fillMaxSize()) {
            val w = size.width
            val h = size.height

            drawSchematicBackdrop()
            if (!hasCoords) return@Canvas

            // Mesh SNR links
            for (l in data.links) {
                val aPos = project(l.a.lat, l.a.lon, w, h)
                val bPos = project(l.b.lat, l.b.lon, w, h)
                drawLine(
                    color = Color.White.copy(alpha = 0.72f),
                    start = aPos,
                    end = bPos,
                    strokeWidth = if (l.asymmetric) 10f else 8f,
                    pathEffect = if (l.asymmetric) PathEffect.dashPathEffect(floatArrayOf(18f, 10f), 0f) else null,
                    cap = StrokeCap.Round,
                )
                drawLine(
                    color = Color(linkColor(l.snrClass)),
                    start = aPos,
                    end = bPos,
                    strokeWidth = if (l.asymmetric) 6.5f else 4.5f,
                    pathEffect = if (l.asymmetric) PathEffect.dashPathEffect(floatArrayOf(18f, 10f), 0f) else null,
                    cap = StrokeCap.Round,
                )
            }

            // White-cased planned route line + directional arrowheads toward target
            if (routePicker != null) {
                val plannedOffsets = ArrayList<Offset>()
                routePicker.companionCoords?.let {
                    plannedOffsets.add(project(it.first, it.second, w, h))
                }
                for (tok in pickedTokens) {
                    val matches = data.nodes.filter { !isTargetNode(it, targetKeyNorm) && (it.key == tok || it.key.startsWith(tok)) }
                    val hopNode = matches.firstOrNull { it.key == tok } ?: matches.singleOrNull()
                    hopNode?.let { plannedOffsets.add(project(it.lat, it.lon, w, h)) }
                }
                data.nodes.firstOrNull { isTargetNode(it, targetKeyNorm) }?.let {
                    plannedOffsets.add(project(it.lat, it.lon, w, h))
                }
                for (i in 0 until plannedOffsets.lastIndex) {
                    val a = plannedOffsets[i]
                    val b = plannedOffsets[i + 1]
                    drawLine(
                        color = Color.White,
                        start = a,
                        end = b,
                        strokeWidth = 15f,
                        cap = StrokeCap.Round,
                    )
                    drawLine(
                        color = Color(0xFF0091EA),
                        start = a,
                        end = b,
                        strokeWidth = 9f,
                        cap = StrokeCap.Round,
                    )
                    val dx = b.x - a.x
                    val dy = b.y - a.y
                    val len = kotlin.math.hypot(dx.toDouble(), dy.toDouble()).toFloat()
                    if (len > 40f) {
                        val angle = atan2(dy.toDouble(), dx.toDouble())
                        val tipX = a.x + dx * 0.56f
                        val tipY = a.y + dy * 0.56f
                        val arrowLen = 17f
                        val spread = 0.52
                        val left = Offset(
                            (tipX - arrowLen * cos(angle - spread)).toFloat(),
                            (tipY - arrowLen * sin(angle - spread)).toFloat(),
                        )
                        val right = Offset(
                            (tipX - arrowLen * cos(angle + spread)).toFloat(),
                            (tipY - arrowLen * sin(angle + spread)).toFloat(),
                        )
                        val arrow = Path().apply {
                            moveTo(tipX, tipY)
                            lineTo(left.x, left.y)
                            lineTo(right.x, right.y)
                            close()
                        }
                        drawPath(arrow, color = Color.White, style = Stroke(width = 4f, join = StrokeJoin.Round))
                        drawPath(arrow, color = Color(0xFF0091EA))
                    }
                }
            }

            for ((coords, markerColor, _) in markerItems) {
                val pos = project(coords.first, coords.second, w, h)
                drawCircle(color = Color(0x331C2630), radius = 19f, center = Offset(pos.x, pos.y + 1.5f))
                drawCircle(color = Color.White, radius = 17f, center = pos)
                drawCircle(color = markerColor, radius = 12.5f, center = pos)
            }
        }

        // Top-left SNR legend chip
        Surface(
            color = Color(0xEBFFFFFF),
            shape = RoundedCornerShape(10.dp),
            border = BorderStroke(0.75.dp, Color(0x331C2630)),
            modifier = Modifier.align(Alignment.TopStart).padding(10.dp),
        ) {
            Row(
                Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                LegendDot(Color(0xFF2E9E44), stringResource(R.string.map_legend_good))
                LegendDot(Color(0xFFF2A100), stringResource(R.string.map_legend_fair))
                LegendDot(Color(0xFFD32F2F), stringResource(R.string.map_legend_bad))
            }
        }

        if (hasCoords) {
            for ((coords, _, label) in markerItems) {
                val pos = project(coords.first, coords.second, wPx, hPx)
                Surface(
                    color = Color(0xF2FFFFFF),
                    shape = RoundedCornerShape(6.dp),
                    border = BorderStroke(0.75.dp, Color(0x331C2630)),
                    shadowElevation = 1.dp,
                    modifier = Modifier.layout { measurable, c ->
                        val p = measurable.measure(c.copy(minWidth = 0, minHeight = 0))
                        val x = (pos.x - p.width / 2f).roundToInt().coerceIn(8, (maxW - p.width - 8).coerceAtLeast(8))
                        val y = (pos.y - p.height - 22f).roundToInt().coerceIn(8, (maxH - p.height - 8).coerceAtLeast(8))
                        layout(0, 0) { p.placeRelative(x, y) }
                    },
                ) {
                    Text(
                        text = label,
                        style = MaterialTheme.typography.labelSmall,
                        fontWeight = FontWeight.SemiBold,
                        color = Color(0xFF1C2630),
                        maxLines = 1,
                        modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp),
                    )
                }
            }
        }
    }
}

/** The paper-map look of the offline map (hills, river, roads, grid) for a canvas of any size. */
internal fun DrawScope.drawSchematicBackdrop() {
    val w = size.width
    val h = size.height

    // Topographic hill/forest contour shapes
    val forestColor = Color(0xFFDDEBD3)
    val contourColor = Color(0xFFCFE3C1)
    val hillWest = Path().apply {
        moveTo(w * -0.05f, h * 0.34f)
        cubicTo(w * 0.16f, h * 0.28f, w * 0.36f, h * 0.40f, w * 0.42f, h * 0.56f)
        cubicTo(w * 0.46f, h * 0.72f, w * 0.25f, h * 0.86f, w * -0.05f, h * 0.82f)
        close()
    }
    drawPath(hillWest, color = forestColor)
    val hillWestInner = Path().apply {
        moveTo(w * 0.04f, h * 0.44f)
        cubicTo(w * 0.18f, h * 0.40f, w * 0.30f, h * 0.48f, w * 0.32f, h * 0.60f)
        cubicTo(w * 0.33f, h * 0.70f, w * 0.16f, h * 0.76f, w * 0.02f, h * 0.72f)
        close()
    }
    drawPath(hillWestInner, color = contourColor.copy(alpha = 0.7f))

    val hillEast = Path().apply {
        moveTo(w * 0.54f, h * 0.46f)
        cubicTo(w * 0.72f, h * 0.40f, w * 0.94f, h * 0.48f, w * 1.04f, h * 0.62f)
        lineTo(w * 1.04f, h * 0.98f)
        cubicTo(w * 0.78f, h * 1.02f, w * 0.52f, h * 0.88f, w * 0.50f, h * 0.68f)
        close()
    }
    drawPath(hillEast, color = forestColor)

    // River curve
    val river = Path().apply {
        moveTo(w * -0.05f, h * 0.19f)
        cubicTo(w * 0.28f, h * 0.24f, w * 0.54f, h * 0.14f, w * 0.76f, h * 0.30f)
        cubicTo(w * 0.90f, h * 0.40f, w * 0.96f, h * 0.50f, w * 1.05f, h * 0.54f)
    }
    drawPath(river, color = Color(0xFFC2DFF3), style = Stroke(width = 18f, cap = StrokeCap.Round, join = StrokeJoin.Round))

    // OSM-style white road curves with subtle casing
    val road1 = Path().apply {
        moveTo(w * 0.08f, h * -0.02f)
        cubicTo(w * 0.24f, h * 0.22f, w * 0.52f, h * 0.38f, w * 0.98f, h * 0.80f)
    }
    val road2 = Path().apply {
        moveTo(w * -0.04f, h * 0.60f)
        cubicTo(w * 0.30f, h * 0.54f, w * 0.62f, h * 0.42f, w * 1.04f, h * 0.20f)
    }
    val road3 = Path().apply {
        moveTo(w * 0.46f, h * -0.02f)
        cubicTo(w * 0.44f, h * 0.32f, w * 0.50f, h * 0.66f, w * 0.58f, h * 1.02f)
    }
    val roadCasing = Color(0xFFE0DACB)
    for (r in listOf(road1, road2, road3)) {
        drawPath(r, color = roadCasing, style = Stroke(width = 11f, cap = StrokeCap.Round))
        drawPath(r, color = Color.White, style = Stroke(width = 7f, cap = StrokeCap.Round))
    }

    // Faint coordinate grid
    val gridColor = Color(0xFF8D99A6).copy(alpha = 0.16f)
    val cols = 6
    val rows = 10
    for (i in 1 until cols) {
        val gx = w * i / cols
        drawLine(gridColor, Offset(gx, 0f), Offset(gx, h), strokeWidth = 1.25f)
    }
    for (j in 1 until rows) {
        val gy = h * j / rows
        drawLine(gridColor, Offset(0f, gy), Offset(w, gy), strokeWidth = 1.25f)
    }
}

@Composable
internal fun LegendDot(color: Color, label: String) {
    Row(
        horizontalArrangement = Arrangement.spacedBy(3.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(Modifier.size(7.dp).background(color, CircleShape))
        Text(
            text = label,
            style = MaterialTheme.typography.labelSmall,
            color = Color(0xFF1C2630),
        )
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

/** Zooms [mapView] to the route picker's active corridor (companion, picked hops, target, and direct neighbors within 45 km). */
private fun fit(
    mapView: MapView,
    data: NetworkMapData,
    routePicker: RouteMapPickerConfig?,
    pickedTokens: List<String>,
) {
    if (routePicker == null) {
        fit(mapView, data)
        return
    }
    val targetKeyNorm = routePicker.targetKeyHex.trim().lowercase(Locale.ROOT)
    val targetNode = data.nodes.firstOrNull { isTargetNode(it, targetKeyNorm) }
    val targetCoords = targetNode?.let { it.lat to it.lon }
    val focusPts = ArrayList<Pair<Double, Double>>()
    routePicker.companionCoords?.let { focusPts.add(it) }
    for (tok in pickedTokens) {
        val matches = data.nodes.filter { !isTargetNode(it, targetKeyNorm) && (it.key == tok || it.key.startsWith(tok)) }
        val hopNode = matches.firstOrNull { it.key == tok } ?: matches.singleOrNull()
        hopNode?.let { focusPts.add(it.lat to it.lon) }
    }
    targetCoords?.let { focusPts.add(it) }
    val refs = listOfNotNull(routePicker.companionCoords, targetCoords)
    if (refs.isNotEmpty()) {
        for (n in data.nodes) {
            if (!isDirectNode(n, routePicker.directKeys)) continue
            val near = refs.any { ref ->
                (MeshGeoTopology.distanceAndBearing(ref.first, ref.second, n.lat, n.lon)?.distanceKm ?: Double.MAX_VALUE) <= 45.0
            }
            if (near) focusPts.add(n.lat to n.lon)
        }
    }
    if (focusPts.isEmpty()) {
        fit(mapView, data)
        return
    }
    val minLat = focusPts.minOf { it.first }
    val maxLat = focusPts.maxOf { it.first }
    val minLon = focusPts.minOf { it.second }
    val maxLon = focusPts.maxOf { it.second }
    val padLat = ((maxLat - minLat) * 0.22).coerceAtLeast(0.04)
    val padLon = ((maxLon - minLon) * 0.22).coerceAtLeast(0.04)
    val bb = BoundingBox(
        (maxLat + padLat).coerceAtMost(85.0),
        (maxLon + padLon).coerceAtMost(180.0),
        (minLat - padLat).coerceAtLeast(-85.0),
        (minLon - padLon).coerceAtLeast(-180.0),
    )
    mapView.post {
        mapView.zoomToBoundingBox(bb, false, 96)
    }
}
