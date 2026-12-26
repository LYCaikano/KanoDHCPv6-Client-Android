package li.lyc.dhcpv6.ui.icons

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.path
import androidx.compose.ui.unit.dp

object KanoIcons {
    val Shield: ImageVector by lazy {
        icon("Shield") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(12f, 2f)
                lineTo(4f, 5.5f)
                verticalLineTo(11.5f)
                curveTo(4f, 16.8f, 7.4f, 21.6f, 12f, 23f)
                curveTo(16.6f, 21.6f, 20f, 16.8f, 20f, 11.5f)
                verticalLineTo(5.5f)
                close()
                moveTo(10.6f, 16.2f)
                lineTo(7.4f, 13f)
                lineTo(8.8f, 11.6f)
                lineTo(10.6f, 13.4f)
                lineTo(15.2f, 8.8f)
                lineTo(16.6f, 10.2f)
                close()
            }
        }
    }

    val Bolt: ImageVector by lazy {
        icon("Bolt") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(11f, 21f)
                horizontalLineTo(10f)
                lineTo(11f, 14f)
                horizontalLineTo(6.5f)
                lineTo(13f, 3f)
                horizontalLineTo(14f)
                lineTo(13f, 10f)
                horizontalLineTo(17.5f)
                close()
            }
        }
    }

    val Wifi: ImageVector by lazy {
        icon("Wifi") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(12f, 18f)
                lineTo(15.5f, 14.2f)
                curveTo(13.6f, 12.6f, 10.4f, 12.6f, 8.5f, 14.2f)
                close()
                moveTo(12f, 4f)
                curveTo(7.3f, 4f, 3.1f, 5.8f, 0.4f, 8.8f)
                lineTo(2.4f, 10.9f)
                curveTo(4.7f, 8.5f, 8.1f, 7f, 12f, 7f)
                curveTo(15.9f, 7f, 19.3f, 8.5f, 21.6f, 10.9f)
                lineTo(23.6f, 8.8f)
                curveTo(20.9f, 5.8f, 16.7f, 4f, 12f, 4f)
                close()
                moveTo(12f, 9.5f)
                curveTo(9.1f, 9.5f, 6.5f, 10.6f, 4.6f, 12.5f)
                lineTo(6.6f, 14.6f)
                curveTo(8.0f, 13.2f, 9.9f, 12.4f, 12f, 12.4f)
                curveTo(14.1f, 12.4f, 16.0f, 13.2f, 17.4f, 14.6f)
                lineTo(19.4f, 12.5f)
                curveTo(17.5f, 10.6f, 14.9f, 9.5f, 12f, 9.5f)
                close()
            }
        }
    }

    val Lan: ImageVector by lazy {
        icon("Lan") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(13f, 22f)
                horizontalLineTo(21f)
                verticalLineTo(15f)
                horizontalLineTo(18f)
                verticalLineTo(11f)
                horizontalLineTo(13f)
                verticalLineTo(9f)
                horizontalLineTo(16f)
                verticalLineTo(2f)
                horizontalLineTo(8f)
                verticalLineTo(9f)
                horizontalLineTo(11f)
                verticalLineTo(11f)
                horizontalLineTo(6f)
                verticalLineTo(15f)
                horizontalLineTo(3f)
                verticalLineTo(22f)
                horizontalLineTo(11f)
                verticalLineTo(15f)
                horizontalLineTo(8f)
                verticalLineTo(13f)
                horizontalLineTo(16f)
                verticalLineTo(15f)
                horizontalLineTo(13f)
                close()
            }
        }
    }

    val Tune: ImageVector by lazy {
        icon("Tune") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(3f, 17f)
                verticalLineTo(19f)
                horizontalLineTo(9f)
                verticalLineTo(17f)
                horizontalLineTo(3f)
                close()
                moveTo(3f, 5f)
                verticalLineTo(7f)
                horizontalLineTo(13f)
                verticalLineTo(5f)
                horizontalLineTo(3f)
                close()
                moveTo(13f, 21f)
                verticalLineTo(19f)
                horizontalLineTo(21f)
                verticalLineTo(17f)
                horizontalLineTo(13f)
                verticalLineTo(15f)
                horizontalLineTo(11f)
                verticalLineTo(21f)
                horizontalLineTo(13f)
                close()
                moveTo(7f, 9f)
                verticalLineTo(11f)
                horizontalLineTo(3f)
                verticalLineTo(13f)
                horizontalLineTo(7f)
                verticalLineTo(15f)
                horizontalLineTo(9f)
                verticalLineTo(9f)
                horizontalLineTo(7f)
                close()
                moveTo(21f, 13f)
                verticalLineTo(11f)
                horizontalLineTo(11f)
                verticalLineTo(13f)
                horizontalLineTo(21f)
                close()
                moveTo(15f, 9f)
                horizontalLineTo(17f)
                verticalLineTo(7f)
                horizontalLineTo(21f)
                verticalLineTo(5f)
                horizontalLineTo(17f)
                verticalLineTo(3f)
                horizontalLineTo(15f)
                verticalLineTo(9f)
                close()
            }
        }
    }

    val Terminal: ImageVector by lazy {
        icon("Terminal") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(20f, 4f)
                horizontalLineTo(4f)
                curveTo(2.9f, 4f, 2f, 4.9f, 2f, 6f)
                verticalLineTo(18f)
                curveTo(2f, 19.1f, 2.9f, 20f, 4f, 20f)
                horizontalLineTo(20f)
                curveTo(21.1f, 20f, 22f, 19.1f, 22f, 18f)
                verticalLineTo(6f)
                curveTo(22f, 4.9f, 21.1f, 4f, 20f, 4f)
                close()
                moveTo(20f, 18f)
                horizontalLineTo(4f)
                verticalLineTo(8f)
                horizontalLineTo(20f)
                verticalLineTo(18f)
                close()
                moveTo(18f, 17f)
                horizontalLineTo(12f)
                verticalLineTo(15f)
                horizontalLineTo(18f)
                verticalLineTo(17f)
                close()
                moveTo(7.5f, 17f)
                lineTo(6.1f, 15.6f)
                lineTo(8.7f, 13f)
                lineTo(6.1f, 10.4f)
                lineTo(7.5f, 9f)
                lineTo(11.5f, 13f)
                close()
            }
        }
    }

    val Refresh: ImageVector by lazy {
        icon("Refresh") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(17.65f, 6.35f)
                curveTo(16.2f, 4.9f, 14.21f, 4f, 12f, 4f)
                curveTo(7.58f, 4f, 4.01f, 7.58f, 4.01f, 12f)
                curveTo(4.01f, 16.42f, 7.58f, 20f, 12f, 20f)
                curveTo(15.73f, 20f, 18.84f, 17.45f, 19.73f, 14f)
                horizontalLineTo(17.65f)
                curveTo(16.83f, 16.33f, 14.61f, 18f, 12f, 18f)
                curveTo(8.69f, 18f, 6f, 15.31f, 6f, 12f)
                curveTo(6f, 8.69f, 8.69f, 6f, 12f, 6f)
                curveTo(13.66f, 6f, 15.14f, 6.69f, 16.22f, 7.78f)
                lineTo(13f, 11f)
                horizontalLineTo(20f)
                verticalLineTo(4f)
                close()
            }
        }
    }

    val Copy: ImageVector by lazy {
        icon("Copy") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(16f, 1f)
                horizontalLineTo(4f)
                curveTo(2.9f, 1f, 2f, 1.9f, 2f, 3f)
                verticalLineTo(17f)
                horizontalLineTo(4f)
                verticalLineTo(3f)
                horizontalLineTo(16f)
                verticalLineTo(1f)
                close()
                moveTo(19f, 5f)
                horizontalLineTo(8f)
                curveTo(6.9f, 5f, 6f, 5.9f, 6f, 7f)
                verticalLineTo(21f)
                curveTo(6f, 22.1f, 6.9f, 23f, 8f, 23f)
                horizontalLineTo(19f)
                curveTo(20.1f, 23f, 21f, 22.1f, 21f, 21f)
                verticalLineTo(7f)
                curveTo(21f, 5.9f, 20.1f, 5f, 19f, 5f)
                close()
                moveTo(19f, 21f)
                horizontalLineTo(8f)
                verticalLineTo(7f)
                horizontalLineTo(19f)
                verticalLineTo(21f)
                close()
            }
        }
    }

    val DeleteSweep: ImageVector by lazy {
        icon("DeleteSweep") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(15f, 16f)
                horizontalLineTo(19f)
                verticalLineTo(18f)
                horizontalLineTo(15f)
                verticalLineTo(16f)
                close()
                moveTo(15f, 8f)
                horizontalLineTo(22f)
                verticalLineTo(10f)
                horizontalLineTo(15f)
                verticalLineTo(8f)
                close()
                moveTo(15f, 12f)
                horizontalLineTo(21f)
                verticalLineTo(14f)
                horizontalLineTo(15f)
                verticalLineTo(12f)
                close()
                moveTo(3f, 18f)
                curveTo(3f, 19.1f, 3.9f, 20f, 5f, 20f)
                horizontalLineTo(11f)
                curveTo(12.1f, 20f, 13f, 19.1f, 13f, 18f)
                verticalLineTo(8f)
                horizontalLineTo(3f)
                verticalLineTo(18f)
                close()
                moveTo(14f, 5f)
                horizontalLineTo(11f)
                lineTo(10f, 4f)
                horizontalLineTo(6f)
                lineTo(5f, 5f)
                horizontalLineTo(2f)
                verticalLineTo(7f)
                horizontalLineTo(14f)
                verticalLineTo(5f)
                close()
            }
        }
    }

    val Github: ImageVector by lazy {
        icon("Github") {
            path(fill = SolidColor(Color.Black)) {
                moveTo(12f, 2f)
                curveTo(6.477f, 2f, 2f, 6.484f, 2f, 12.017f)
                curveTo(2f, 16.442f, 4.865f, 20.197f, 8.839f, 21.521f)
                curveTo(9.339f, 21.613f, 9.521f, 21.304f, 9.521f, 21.038f)
                curveTo(9.521f, 20.8f, 9.512f, 20.005f, 9.508f, 19.163f)
                curveTo(6.726f, 19.769f, 6.139f, 17.979f, 6.139f, 17.979f)
                curveTo(5.685f, 16.821f, 5.029f, 16.513f, 5.029f, 16.513f)
                curveTo(4.121f, 15.891f, 5.098f, 15.904f, 5.098f, 15.904f)
                curveTo(6.101f, 15.974f, 6.629f, 16.937f, 6.629f, 16.937f)
                curveTo(7.521f, 18.468f, 8.97f, 18.026f, 9.539f, 17.77f)
                curveTo(9.631f, 17.122f, 9.889f, 16.68f, 10.175f, 16.43f)
                curveTo(7.954f, 16.176f, 5.62f, 15.317f, 5.62f, 11.477f)
                curveTo(5.62f, 10.383f, 6.01f, 9.488f, 6.649f, 8.788f)
                curveTo(6.546f, 8.534f, 6.203f, 7.515f, 6.747f, 6.137f)
                curveTo(6.747f, 6.137f, 7.586f, 5.868f, 9.497f, 7.164f)
                curveTo(10.295f, 6.942f, 11.15f, 6.83f, 12f, 6.826f)
                curveTo(12.85f, 6.83f, 13.705f, 6.942f, 14.505f, 7.164f)
                curveTo(16.414f, 5.868f, 17.251f, 6.137f, 17.251f, 6.137f)
                curveTo(17.797f, 7.515f, 17.454f, 8.534f, 17.351f, 8.788f)
                curveTo(17.991f, 9.488f, 18.379f, 10.383f, 18.379f, 11.477f)
                curveTo(18.379f, 15.327f, 16.041f, 16.173f, 13.813f, 16.422f)
                curveTo(14.172f, 16.733f, 14.492f, 17.345f, 14.492f, 18.282f)
                curveTo(14.492f, 19.625f, 14.48f, 20.706f, 14.48f, 21.038f)
                curveTo(14.48f, 21.307f, 14.66f, 21.618f, 15.168f, 21.52f)
                curveTo(19.138f, 20.193f, 22f, 16.44f, 22f, 12.017f)
                curveTo(22f, 6.484f, 17.522f, 2f, 12f, 2f)
                close()
            }
        }
    }

    private fun icon(name: String, builder: ImageVector.Builder.() -> Unit): ImageVector =
        ImageVector.Builder(
            name = name,
            defaultWidth = 24.dp,
            defaultHeight = 24.dp,
            viewportWidth = 24f,
            viewportHeight = 24f,
        ).apply(builder).build()
}
