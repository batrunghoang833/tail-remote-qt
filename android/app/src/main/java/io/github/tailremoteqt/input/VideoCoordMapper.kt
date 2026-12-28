package io.github.tailremoteqt.input

import kotlin.math.min

/**
 * Pure aspect-preserving coordinate mapper matching StreamInputFilter::computeVideoContentRect.
 */
object VideoCoordMapper {

    data class RectF(val left: Double, val top: Double, val width: Double, val height: Double)
    data class NormPoint(val x: Double, val y: Double)

    fun computeContentRect(
        viewWidth: Int,
        viewHeight: Int,
        videoWidth: Int,
        videoHeight: Int,
        density: Double,
        scaleMode: String,
    ): RectF {
        val vw = maxOf(1, viewWidth).toDouble()
        val vh = maxOf(1, viewHeight).toDouble()
        val fw = maxOf(1, videoWidth).toDouble()
        val fh = maxOf(1, videoHeight).toDouble()

        if (scaleMode == "stretch") {
            return RectF(0.0, 0.0, vw, vh)
        }
        if (scaleMode == "actual") {
            val dpr = if (density > 0.0) density else 1.0
            val logicalW = fw / dpr
            val logicalH = fh / dpr
            return RectF((vw - logicalW) * 0.5, (vh - logicalH) * 0.5, logicalW, logicalH)
        }

        val scale = min(vw / fw, vh / fh)
        val rw = fw * scale
        val rh = fh * scale
        return RectF((vw - rw) * 0.5, (vh - rh) * 0.5, rw, rh)
    }

    fun mapViewportPoint(
        x: Double,
        y: Double,
        viewWidth: Int,
        viewHeight: Int,
        videoWidth: Int,
        videoHeight: Int,
        density: Double,
        scaleMode: String,
        clampOutside: Boolean,
    ): NormPoint? {
        val rect = computeContentRect(viewWidth, viewHeight, videoWidth, videoHeight, density, scaleMode)
        if (rect.width <= 1.0 || rect.height <= 1.0) return null

        val inside = x >= rect.left && x <= rect.left + rect.width &&
            y >= rect.top && y <= rect.top + rect.height
        if (!clampOutside && !inside) return null

        val nx = ((x - rect.left) / maxOf(1.0, rect.width - 1.0)).coerceIn(0.0, 1.0)
        val ny = ((y - rect.top) / maxOf(1.0, rect.height - 1.0)).coerceIn(0.0, 1.0)
        return NormPoint(nx, ny)
    }
}
