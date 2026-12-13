package io.github.n3tk0.loraota.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas as ACanvas
import android.graphics.Color as AColor
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.drawable.BitmapDrawable
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.layout.layout
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalInspectionMode
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.ble.Contact
import io.github.n3tk0.loraota.tools.ManualRoutes
import io.github.n3tk0.loraota.tools.PathMapModel
import io.github.n3tk0.loraota.tools.PathPoint
import io.github.n3tk0.loraota.tools.PathPointKind
import io.github.n3tk0.loraota.tools.SegmentTier
import org.osmdroid.tileprovider.tilesource.TileSourceFactory
import org.osmdroid.util.BoundingBox
import org.osmdroid.util.GeoPoint
import org.osmdroid.views.CustomZoomButtonsController
import org.osmdroid.views.MapView
import org.osmdroid.views.overlay.Marker
import org.osmdroid.views.overlay.Polyline
import java.util.Locale
import org.osmdroid.config.Configuration
import org.osmdroid.tileprovider.modules.SqlTileWriter
import org.osmdroid.util.MapTileIndex
import io.github.n3tk0.loraota.tools.RouteMapLogic
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

// The path of one repeater on a map: a small non-interactive one in the Path card and a full-screen read-only one.
// Nothing here talks to the radio; the points come from contacts and the directory (see AppViewModel.buildPathMap).

private fun tierArgb(t: SegmentTier): Int = when (t) {
    SegmentTier.GOOD -> AColor.rgb(0x2E, 0x9E, 0x44)
    SegmentTier.FAIR -> AColor.rgb(0xF5, 0x7C, 0x00)
    SegmentTier.BAD -> AColor.rgb(0xD3, 0x2F, 0x2F)
    SegmentTier.NONE -> AColor.rgb(0x9E, 0x9E, 0x9E)
}

private fun pointArgb(p: PathPoint): Int = when {
    !p.known -> AColor.rgb(0x9E, 0x9E, 0x9E)
    p.kind == PathPointKind.SELF -> AColor.rgb(0x1E, 0x88, 0xE5)
    p.kind == PathPointKind.TARGET -> AColor.rgb(0xD3, 0x2F, 0x2F)
    else -> AColor.rgb(0x45, 0x5A, 0x64)
}

private fun hasValidatedInternet(cm: ConnectivityManager): Boolean = runCatching {
    val caps = cm.getNetworkCapabilities(cm.activeNetwork)
    caps != null && caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) &&
        caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
}.getOrDefault(false)

/** True while the phone has a working internet connection (tiles can load); follows changes live; false in previews. */
@Composable
internal fun rememberHasInternet(): Boolean {
    if (LocalInspectionMode.current) return false
    val ctx = LocalContext.current
    val state = remember(ctx) { mutableStateOf(false) }
    DisposableEffect(ctx) {
        val cm = ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
        if (cm == null) {
            onDispose { }
        } else {
            state.value = hasValidatedInternet(cm)
            val cb = object : ConnectivityManager.NetworkCallback() {
                override fun onAvailable(network: android.net.Network) { state.value = hasValidatedInternet(cm) }
                override fun onLost(network: android.net.Network) { state.value = hasValidatedInternet(cm) }
                override fun onCapabilitiesChanged(network: android.net.Network, caps: NetworkCapabilities) {
                    state.value = hasValidatedInternet(cm)
                }
            }
            val ok = runCatching { cm.registerDefaultNetworkCallback(cb) }.isSuccess
            onDispose { if (ok) runCatching { cm.unregisterNetworkCallback(cb) } }
        }
    }
    return state.value
}

/** True when osmdroid's tile cache holds any tile over the path's box (zoom 8-14); reads the cache DB off the main thread. */
private suspend fun hasCachedTiles(ctx: Context, model: PathMapModel): Boolean = withContext(Dispatchers.IO) {
    runCatching {
        initOsmdroid(ctx)
        val writer = SqlTileWriter()
        try {
            val src = TileSourceFactory.MAPNIK
            RouteMapLogic.tilesCovering(model.points, 8..14).any { (z, x, y) ->
                writer.exists(src, MapTileIndex.getTileIndex(z, x, y))
            }
        } finally {
            writer.onDetach()
        }
    }.getOrDefault(false)
}

/** The path map in the card: loads off the main thread, taps open the full-screen view. */
@Composable
internal fun PathMapMini(
    vm: AppViewModel,
    rep: Contact,
    online: Boolean = rememberHasInternet(),
    previewModel: PathMapModel? = null,   // screenshots: the model without waiting for the background build
    hideNoneText: Boolean = false,        // the caller already says there is no path
) {
    val route = ManualRoutes.routeOf(rep.frame)
    if (route == null) {
        if (!hideNoneText) Text(
            stringResource(R.string.path_map_none), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        return
    }
    val tag = ManualRoutes.hex(rep.publicKey) + "|" + route.hopsHex() + "|" + route.hashSize
    val snr = vm.pathSnrFor(rep)
    val stamp = vm.routeInputsStamp
    val latest by rememberUpdatedState(rep)
    val result by produceState<Pair<String, PathMapModel?>?>(null, vm, tag, snr, stamp, previewModel) {
        // screenshots give the model: no background build (it reads strings off the main thread, which in the
        // renderer raced the next test's set-up: "initSystem called twice")
        if (previewModel == null) value = tag to vm.buildPathMapAsync(latest, snr)
    }
    // a result of the previous repeater / path is never shown for this one
    val model = previewModel ?: result?.takeIf { it.first == tag }?.second
    val desc = stringResource(R.string.path_map_desc)
    Box(Modifier.fillMaxWidth().height(160.dp).clip(RoundedCornerShape(12.dp)).background(MaterialTheme.colorScheme.surfaceVariant)) {
        if (model == null) {
            if (result?.first != tag) CircularProgressIndicator(Modifier.align(Alignment.Center).size(20.dp), strokeWidth = 2.dp)
            else Text(
                stringResource(R.string.path_map_none), style = MaterialTheme.typography.bodySmall,
                modifier = Modifier.align(Alignment.Center).padding(12.dp),
            )
        } else {
            Box(Modifier.matchParentSize().clearAndSetSemantics {}) {
                PathMapBody(model, interactive = false, online = online, fitTick = 0, compact = true)
            }
            // a plain overlay takes the tap (the map view under it gets no touches and never steals a list scroll)
            Box(
                Modifier.matchParentSize()
                    .semantics { contentDescription = desc }
                    .clickable(role = Role.Button, onClickLabel = desc) { vm.pathMapFor = rep },
            )
        }
    }
}

/** Loads the model of [c] for the full-screen view and shows it (or why there is nothing to show). */
@Composable
internal fun PathMapHost(vm: AppViewModel, c: Contact) {
    val route = ManualRoutes.routeOf(c.frame)
    val tag = ManualRoutes.hex(c.publicKey) + "|" + (route?.hopsHex() ?: "-") + "|" + (route?.hashSize ?: 0)
    val snr = vm.pathSnrFor(c)
    val stamp = vm.routeInputsStamp
    val latest by rememberUpdatedState(c)
    val result by produceState<Pair<String, PathMapModel?>?>(null, vm, tag, snr, stamp) {
        value = tag to vm.buildPathMapAsync(latest, snr)
    }
    val model = result?.takeIf { it.first == tag }?.second
    Surface(Modifier.fillMaxSize()) {
        if (model != null) {
            PathMapScreen(
                model, onBack = { vm.pathMapFor = null },
                onEdit = if (vm.busy || vm.reconnecting) null else {
                    { vm.pathMapFor = null; vm.openRoutePicker(c) }
                },
            )
        } else {
            BackHandler { vm.pathMapFor = null }
            PathMapFrame(c.name, onBack = { vm.pathMapFor = null }, actions = {}) {
                Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                    if (result?.first == tag) {
                        Text(stringResource(R.string.path_map_none), Modifier.padding(24.dp), style = MaterialTheme.typography.bodyMedium)
                    } else CircularProgressIndicator()
                }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun PathMapFrame(
    title: String,
    onBack: () -> Unit,
    actions: @Composable () -> Unit,
    bottomBar: (@Composable () -> Unit)? = null,
    content: @Composable () -> Unit,
) {
    Scaffold(
        modifier = Modifier.fillMaxSize(),
        contentWindowInsets = WindowInsets.safeDrawing,
        topBar = {
            TopAppBar(
                navigationIcon = {
                    IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.map_back)) }
                },
                title = {
                    Text(
                        stringResource(R.string.path_map_title) + if (title.isNotBlank()) " · $title" else "",
                        maxLines = 1, overflow = TextOverflow.Ellipsis,
                    )
                },
                actions = { actions() },
            )
        },
        bottomBar = { bottomBar?.invoke() },
    ) { inner -> Box(Modifier.padding(inner).fillMaxSize()) { content() } }
}

/** The read-only full-screen path map; Back closes it. */
@Composable
internal fun PathMapScreen(model: PathMapModel, onBack: () -> Unit, onEdit: (() -> Unit)? = null) {
    BackHandler { onBack() }
    var fitTick by remember { mutableIntStateOf(0) }
    val online = rememberHasInternet()
    val target = model.points.lastOrNull()?.label.orEmpty()
    PathMapFrame(
        title = target, onBack = onBack,
        actions = { TextButton(onClick = { fitTick++ }) { Text(stringResource(R.string.map_fit_short), maxLines = 1) } },
        bottomBar = if (onEdit == null) null else {
            {
                // this map only shows the path; picking hops happens in the picker map, which has Apply / Cancel
                Surface(tonalElevation = 4.dp, shadowElevation = 8.dp, modifier = Modifier.fillMaxWidth()) {
                    Button(
                        onClick = onEdit,
                        modifier = Modifier.fillMaxWidth()
                            .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Bottom + WindowInsetsSides.Horizontal))
                            .padding(horizontal = 14.dp, vertical = 10.dp),
                    ) { Text(stringResource(R.string.path_map_edit)) }
                }
            }
        },
    ) {
        Box(Modifier.fillMaxSize()) {
            PathMapBody(model, interactive = true, online = online, fitTick = fitTick, compact = false)
            Surface(
                color = Color(0xEBFFFFFF), shape = RoundedCornerShape(10.dp),
                border = BorderStroke(0.75.dp, Color(0x331C2630)),
                modifier = Modifier.align(Alignment.TopStart).padding(10.dp),
            ) {
                Row(
                    Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically,
                ) {
                    LegendDot(Color(tierArgb(SegmentTier.GOOD)), stringResource(R.string.map_legend_good))
                    LegendDot(Color(tierArgb(SegmentTier.FAIR)), stringResource(R.string.map_legend_fair))
                    LegendDot(Color(tierArgb(SegmentTier.BAD)), stringResource(R.string.map_legend_bad))
                    LegendDot(Color(tierArgb(SegmentTier.NONE)), stringResource(R.string.path_map_legend_none))
                }
            }
            if (model.points.any { !it.known }) {
                Surface(
                    color = MaterialTheme.colorScheme.surface.copy(alpha = 0.92f), shape = RoundedCornerShape(10.dp),
                    tonalElevation = 2.dp,
                    modifier = Modifier.align(Alignment.TopCenter).padding(10.dp).padding(top = 44.dp),
                ) {
                    Text(
                        stringResource(R.string.path_map_guess), style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
                    )
                }
            }
        }
    }
}

/** Tiles when online (and some stop has a place), else the schematic paper-map look. */
@Composable
internal fun PathMapBody(model: PathMapModel, interactive: Boolean, online: Boolean, fitTick: Int, compact: Boolean) {
    val ctx = LocalContext.current
    val preview = LocalInspectionMode.current
    // offline: tiles still work when the cache has some over this path; else the schematic
    val cached by produceState(false, model, online) {
        value = !online && !model.schematic && !preview && hasCachedTiles(ctx, model)
    }
    if ((online || cached) && !model.schematic) {
        Box(Modifier.fillMaxSize()) {
            PathOsm(model, interactive, fitTick, compact)
            Text(
                "© OpenStreetMap contributors", style = MaterialTheme.typography.labelSmall, color = Color.Black,
                modifier = Modifier.align(Alignment.BottomStart).background(Color.White.copy(alpha = 0.78f))
                    .padding(horizontal = 4.dp, vertical = 1.dp),
            )
        }
    } else {
        PathSchematic(model, compact, Modifier.fillMaxSize())
    }
}

// ---- schematic (no tiles) ----

@Composable
private fun PathSchematic(model: PathMapModel, compact: Boolean, modifier: Modifier = Modifier) {
    BoxWithConstraints(modifier.background(Color(0xFFF2EFE6))) {
        val maxW = constraints.maxWidth
        val maxH = constraints.maxHeight
        val density = androidx.compose.ui.platform.LocalDensity.current.density
        val padX = 24f * density
        val padTop = (if (compact) 30f else 36f) * density
        val padBottom = 14f * density
        val pts = model.points
        val innerW = (maxW - 2 * padX).coerceAtLeast(1f)
        val innerH = (maxH - padTop - padBottom).coerceAtLeast(1f)
        val screen = RouteMapLogic.schematicLayout(pts, innerW.toDouble(), innerH.toDouble()).map { (x, y) ->
            Offset((padX + x).toFloat(), (padTop + y).toFloat())
        }
        Canvas(Modifier.fillMaxSize()) {
            drawSchematicBackdrop()
            val dash = PathEffect.dashPathEffect(floatArrayOf(18f, 12f), 0f)
            val width = (if (compact) 4f else 5f) * density
            for (sg in model.segments) {
                val a = screen[sg.from]
                val b = screen[sg.to]
                val fx = if (sg.dashed) dash else null
                drawLine(Color.White, a, b, strokeWidth = width + 3f * density, pathEffect = fx, cap = StrokeCap.Butt)
                drawLine(Color(tierArgb(sg.tier)), a, b, strokeWidth = width, pathEffect = fx, cap = StrokeCap.Butt)
            }
            for ((i, p) in pts.withIndex()) {
                val r = (if (p.kind == PathPointKind.HOP) 6f else 8f) * density
                drawCircle(Color.White, r + 2f * density, screen[i])
                drawCircle(Color(pointArgb(p)), r, screen[i])
            }
        }
        for ((i, p) in pts.withIndex()) {
            val pos = screen[i]
            Surface(
                color = Color(0xF2FFFFFF), shape = RoundedCornerShape(6.dp),
                border = BorderStroke(0.75.dp, Color(0x331C2630)),
                modifier = Modifier.layout { measurable, c ->
                    val pl = measurable.measure(c.copy(minWidth = 0, minHeight = 0, maxWidth = (maxW * 0.5f).roundToInt()))
                    val x = (pos.x - pl.width / 2f).roundToInt().coerceIn(2, max(2, maxW - pl.width - 2))
                    val y = (pos.y - pl.height - 12f * density).roundToInt().coerceIn(2, max(2, maxH - pl.height - 2))
                    layout(0, 0) { pl.placeRelative(IntOffset(x, y)) }
                },
            ) {
                Text(
                    p.label, style = MaterialTheme.typography.labelSmall, fontWeight = FontWeight.SemiBold,
                    color = Color(0xFF1C2630), maxLines = 1, overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(horizontal = 5.dp, vertical = 1.dp),
                )
            }
        }
    }
}

// ---- osmdroid ----

@Composable
private fun PathOsm(model: PathMapModel, interactive: Boolean, fitTick: Int, compact: Boolean) {
    val ctx = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    val mapView = remember(interactive) {
        initOsmdroid(ctx)
        MapView(ctx).apply {
            setTileSource(TileSourceFactory.MAPNIK)
            setMultiTouchControls(interactive)
            minZoomLevel = 3.0
            maxZoomLevel = 19.0
            zoomController.setVisibility(
                if (interactive) CustomZoomButtonsController.Visibility.SHOW_AND_FADEOUT else CustomZoomButtonsController.Visibility.NEVER,
            )
            if (!interactive) {
                isClickable = false
                isFocusable = false
            }
        }
    }
    LaunchedEffect(mapView, model, fitTick) {
        val d = ctx.resources.displayMetrics.density
        mapView.overlays.clear()
        val lineW = (if (compact) 4f else 5f) * d
        for (sg in model.segments) {
            val a = model.points[sg.from]
            val b = model.points[sg.to]
            mapView.overlays.add(
                Polyline(mapView).apply {
                    setPoints(listOf(GeoPoint(a.lat, a.lon), GeoPoint(b.lat, b.lon)))
                    outlinePaint.color = tierArgb(sg.tier)
                    outlinePaint.strokeWidth = lineW
                    outlinePaint.strokeCap = Paint.Cap.ROUND
                    if (sg.dashed) {
                        outlinePaint.strokeCap = Paint.Cap.BUTT
                        outlinePaint.pathEffect = DashPathEffect(floatArrayOf(10f * d, 7f * d), 0f)
                    }
                    setOnClickListener { _, _, _ -> false }   // no info window; (isEnabled = false would hide the line)
                },
            )
        }
        for (p in model.points) {
            val (icon, anchorY) = pathPin(ctx, p, d)
            mapView.overlays.add(
                Marker(mapView).apply {
                    position = GeoPoint(p.lat, p.lon)
                    this.icon = icon
                    setAnchor(Marker.ANCHOR_CENTER, anchorY)
                    setOnMarkerClickListener { _, _ -> true }
                },
            )
        }
        mapView.invalidate()
        val minLat = model.points.minOf { it.lat }
        val maxLat = model.points.maxOf { it.lat }
        val minLon = model.points.minOf { it.lon }
        val maxLon = model.points.maxOf { it.lon }
        val padLat = ((maxLat - minLat) * 0.15).coerceAtLeast(0.01)
        val padLon = ((maxLon - minLon) * 0.15).coerceAtLeast(0.01)
        val bb = BoundingBox(
            (maxLat + padLat).coerceAtMost(85.0), (maxLon + padLon).coerceAtMost(180.0),
            (minLat - padLat).coerceAtLeast(-85.0), (minLon - padLon).coerceAtLeast(-180.0),
        )
        val border = ((if (compact) 28 else 48) * d).toInt()
        if (mapView.width > 0 && mapView.height > 0) {
            mapView.post { mapView.zoomToBoundingBox(bb, false, border) }
        } else {
            mapView.addOnFirstLayoutListener { _, _, _, _, _ -> mapView.zoomToBoundingBox(bb, false, border) }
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
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(obs)
            if (lifecycleOwner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) mapView.onPause()
            mapView.onDetach()
        }
    }
    AndroidView(factory = { mapView }, modifier = Modifier.fillMaxSize())
}

/** A dot with the stop's label above it; the second value is the dot's centre as a fraction of the icon's height. */
private fun pathPin(ctx: Context, p: PathPoint, d: Float): Pair<BitmapDrawable, Float> {
    val r = (if (p.kind == PathPointKind.HOP) 6f else 8f) * d
    val text = if (p.label.length > 18) p.label.take(17) + "…" else p.label
    val tp = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = 11f * d
        color = AColor.rgb(0x1C, 0x26, 0x30)
        isFakeBoldText = true
    }
    val padX = 4f * d
    val padY = 2f * d
    val fm = tp.fontMetrics
    val boxW = tp.measureText(text) + 2 * padX
    val boxH = fm.descent - fm.ascent + 2 * padY
    val gap = 2f * d
    val w = (max(boxW, 2 * r + 4 * d) + 2).toInt()
    val h = (boxH + gap + 2 * r + 4 * d + 2).toInt()
    val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
    val c = ACanvas(bmp)
    val bg = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = AColor.argb(0xE6, 0xFF, 0xFF, 0xFF) }
    val left = (w - boxW) / 2f
    c.drawRoundRect(RectF(left, 0f, left + boxW, boxH), 5f * d, 5f * d, bg)
    c.drawText(text, left + padX, padY - fm.ascent, tp)
    val cy = boxH + gap + r + 2 * d
    bg.color = AColor.WHITE
    c.drawCircle(w / 2f, cy, r + 2 * d, bg)
    bg.color = pointArgb(p)
    c.drawCircle(w / 2f, cy, r, bg)
    return BitmapDrawable(ctx.resources, bmp) to (cy / h)
}
