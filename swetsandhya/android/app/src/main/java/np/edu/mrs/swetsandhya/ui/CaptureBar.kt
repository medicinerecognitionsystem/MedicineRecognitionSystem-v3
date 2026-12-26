package np.edu.mrs.swetsandhya.ui

import androidx.compose.animation.core.animateDpAsState
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Button
import androidx.compose.material3.FilledTonalIconButton
import androidx.compose.material3.FilledTonalIconToggleButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import kotlin.math.PI
import kotlin.math.cos
import kotlinx.coroutines.delay
import np.edu.mrs.swetsandhya.R

private val SideButton = 56.dp

/** A second tap on the shutter this soon after the first is a double tap, not a change of mind. */
private const val DOUBLE_TAP_MILLIS = 800L

/** Choose a photo, capture, light. While scanning, the shutter stops the scan. */
@Composable
fun CaptureBar(
    onCapture: () -> Unit,
    onStop: () -> Unit,
    onPickPhoto: () -> Unit,
    onToggleTorch: () -> Unit,
    canCapture: Boolean,
    isBusy: Boolean,
    isTorchOn: Boolean,
    hasTorch: Boolean,
    modifier: Modifier = Modifier,
) {
    val colors = MaterialTheme.colorScheme
    Row(
        modifier = modifier.fillMaxWidth().padding(horizontal = 36.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        FilledTonalIconButton(
            onClick = onPickPhoto,
            enabled = !isBusy,
            modifier = Modifier.size(SideButton),
            colors = IconButtonDefaults.filledTonalIconButtonColors(
                containerColor = Color.White,
                contentColor = colors.primary,
                disabledContainerColor = Color.White.copy(alpha = 0.5f),
            ),
        ) {
            Icon(painterResource(R.drawable.ic_photo_library), "Choose a photo")
        }

        Shutter(onCapture, onStop, canCapture, isBusy)

        if (hasTorch) {
            FilledTonalIconToggleButton(
                checked = isTorchOn,
                onCheckedChange = { onToggleTorch() },
                enabled = !isBusy,
                modifier = Modifier.size(SideButton),
                colors = IconButtonDefaults.filledTonalIconToggleButtonColors(
                    containerColor = Color.White,
                    contentColor = colors.primary,
                    checkedContainerColor = colors.primary,
                    checkedContentColor = colors.onPrimary,
                    disabledContainerColor = Color.White.copy(alpha = 0.5f),
                ),
            ) {
                Icon(
                    painterResource(
                        if (isTorchOn) R.drawable.ic_flashlight_on else R.drawable.ic_flashlight_off,
                    ),
                    "Light",
                )
            }
        } else {
            // Keeps the shutter centred.
            Spacer(Modifier.size(SideButton))
        }
    }
}

/** The one orange thing on the screen. It shrinks into a spinner while scanning. */
@Composable
private fun Shutter(
    onCapture: () -> Unit,
    onStop: () -> Unit,
    canCapture: Boolean,
    isBusy: Boolean,
) {
    val canStop by produceState(false, isBusy) {
        value = false
        if (isBusy) {
            delay(DOUBLE_TAP_MILLIS)
            value = true
        }
    }
    val enabled = if (isBusy) canStop else canCapture
    val colors = MaterialTheme.colorScheme
    val core by animateDpAsState(if (isBusy) 28.dp else 66.dp, label = "shutter")
    val label = if (isBusy) "Scanning. Tap to stop" else "Scan"
    Box(
        modifier = Modifier
            .size(84.dp)
            .alpha(if (enabled || isBusy) 1f else 0.4f)
            .clip(CircleShape)
            .background(Color.White)
            .clickable(enabled = enabled, role = Role.Button) {
                if (isBusy) onStop() else onCapture()
            }
            .semantics { contentDescription = label },
        contentAlignment = Alignment.Center,
    ) {
        if (isBusy) {
            Spinner(colors.secondary, colors.primaryContainer, Modifier.size(76.dp))
        } else {
            Box(Modifier.size(84.dp).border(4.dp, colors.secondary, CircleShape))
        }
        Box(Modifier.size(core).background(colors.secondary, CircleShape))
    }
}

private const val TURN_MILLIS = 1_600L
private const val STRETCH_MILLIS = 2_400L

/** An arc that turns while it grows and shrinks, like Material's own but drawn less often. */
@Composable
private fun Spinner(color: Color, track: Color, modifier: Modifier) {
    val clock = rememberScanClock(isRunning = true)
    Canvas(modifier.semantics { progressBarRangeInfo = ProgressBarRangeInfo.Indeterminate }) {
        val stroke = Stroke(4.dp.toPx(), cap = StrokeCap.Round)
        val inset = stroke.width / 2
        val area = Size(size.width - stroke.width, size.height - stroke.width)
        val turned = clock.value % TURN_MILLIS * 360f / TURN_MILLIS
        val stretched = (1 - cos(clock.value % STRETCH_MILLIS * 2 * PI.toFloat() / STRETCH_MILLIS)) / 2
        drawCircle(track, radius = area.width / 2, style = Stroke(stroke.width))
        drawArc(color, turned - 90, 40 + 200 * stretched, false, Offset(inset, inset), area, style = stroke)
    }
}

/** Takes the shutter's place when there is no camera to use. */
@Composable
fun PickPhotoBar(onPickPhoto: () -> Unit, modifier: Modifier = Modifier) {
    Box(modifier.fillMaxWidth().padding(horizontal = 16.dp).height(84.dp), Alignment.Center) {
        PrimaryButton("Choose a photo", R.drawable.ic_photo_library, onPickPhoto)
    }
}

/** The full-width action of a screen or sheet. */
@Composable
fun PrimaryButton(text: String, icon: Int?, onClick: () -> Unit, modifier: Modifier = Modifier) {
    Button(onClick = onClick, modifier = modifier.fillMaxWidth().height(56.dp)) {
        if (icon != null) {
            Icon(painterResource(icon), contentDescription = null, modifier = Modifier.size(22.dp))
            Spacer(Modifier.width(10.dp))
        }
        Text(text, style = MaterialTheme.typography.titleMedium)
    }
}
