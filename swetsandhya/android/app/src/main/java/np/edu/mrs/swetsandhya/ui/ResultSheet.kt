package np.edu.mrs.swetsandhya.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.intl.LocaleList
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.Hyphens
import androidx.compose.ui.text.style.LineBreak
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.launch
import np.edu.mrs.swetsandhya.R
import np.edu.mrs.swetsandhya.data.LabelProblem
import np.edu.mrs.swetsandhya.data.Medicine
import np.edu.mrs.swetsandhya.data.ScanResult
import np.edu.mrs.swetsandhya.data.spokenSentences

/**
 * What was found, in a standard sheet that can be swiped away: the names at once,
 * and what their labels say as soon as it is there. Also why there is no name.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ResultSheet(
    done: ScanState.Done?,
    unresolved: ScanState.Unresolved?,
    photo: ImageBitmap?,
    speaker: Speaker,
    onTryAgain: () -> Unit,
    onDismiss: () -> Unit,
) {
    // As tall as its content, so the button is never below the edge.
    val sheet = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    val scope = rememberCoroutineScope()

    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheet,
        // Light enough to keep the live viewfinder visible above the sheet.
        scrimColor = Color.Black.copy(alpha = 0.12f),
    ) {
        Column(Modifier.padding(horizontal = 24.dp)) {
            Column(
                modifier = Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(28.dp),
            ) {
                if (done != null) {
                    done.result.medicines.forEachIndexed { index, medicine ->
                        if (index > 0) {
                            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                        }
                        MedicineDetails(medicine, done.problem, isFirst = index == 0, photo) {
                            SpeechButton(speaker, done.result)
                        }
                    }
                    if (done.canTryAgain) {
                        OutlinedButton(onTryAgain, Modifier.fillMaxWidth().height(48.dp)) {
                            Text(
                                "Try again",
                                color = MaterialTheme.colorScheme.primary,
                                style = MaterialTheme.typography.titleMedium,
                            )
                        }
                    }
                } else if (unresolved != null) {
                    Unresolved(unresolved.message, photo)
                }
            }
            // Outside the part that scrolls: a long label would hide it. It stays when
            // the rest is read, so that the sheet does not move.
            done?.restText()?.let {
                Status(it, Modifier.padding(top = 16.dp))
            }
            PrimaryButton(
                text = "Scan another",
                icon = R.drawable.ic_scan,
                onClick = { scope.launch { sheet.hide() }.invokeOnCompletion { onDismiss() } },
                modifier = Modifier.padding(vertical = 16.dp),
            )
        }
    }
}

/** Why there is no medicine to show, beside the photo it is about. */
@Composable
private fun Unresolved(message: String, photo: ImageBitmap?) = Row(
    horizontalArrangement = Arrangement.spacedBy(16.dp),
    verticalAlignment = Alignment.CenterVertically,
) {
    // Keeps its place while the photo loads: the sheet does not move up when it grows.
    Box(Modifier.size(THUMBNAIL)) { if (photo != null) Thumbnail(photo) }
    Text(
        message,
        style = MaterialTheme.typography.titleLarge,
        modifier = Modifier
            .weight(1f)
            .semantics { liveRegion = LiveRegionMode.Assertive },
    )
}

private val THUMBNAIL = 64.dp

@Composable
private fun Thumbnail(photo: ImageBitmap) = Image(
    bitmap = photo,
    contentDescription = "Your photo",
    contentScale = ContentScale.Crop,
    modifier = Modifier.size(THUMBNAIL).clip(MaterialTheme.shapes.medium),
)

/**
 * Only the first medicine gets the photo, the loud name and the [speechButton],
 * which covers them all.
 */
@Composable
private fun MedicineDetails(
    medicine: Medicine,
    problem: LabelProblem?,
    isFirst: Boolean,
    photo: ImageBitmap?,
    speechButton: @Composable () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    val type = MaterialTheme.typography
    val isPurposeBesidePhoto = isFirst && medicine.hasShortPurpose
    Column(verticalArrangement = Arrangement.spacedBy(20.dp)) {
        Row(
            horizontalArrangement = Arrangement.spacedBy(16.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            // The photo beside the name: is this the box in your hand?
            if (isFirst && photo != null) Thumbnail(photo)
            Column(Modifier.weight(1f), Arrangement.spacedBy(2.dp)) {
                MedicineName(
                    medicine.genericName,
                    style = if (isFirst) type.headlineLarge else type.titleLarge,
                )
                if (isPurposeBesidePhoto) {
                    Text(
                        medicine.purposeText,
                        style = type.bodyLarge,
                        color = colors.onSurfaceVariant,
                    )
                }
            }
            // Its circle ends where the warning block ends.
            if (isFirst) speechButton()
        }

        // A long one needs the full width, and so do those of the other medicines.
        if (medicine.hasPurpose && !isPurposeBesidePhoto) {
            Paragraph(medicine.purposeText, colors.onSurfaceVariant)
        }

        if (medicine.hasWarning) {
            Surface(
                color = colors.primaryContainer,
                contentColor = colors.onPrimaryContainer,
                shape = MaterialTheme.shapes.large,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Column(Modifier.padding(20.dp), Arrangement.spacedBy(8.dp)) {
                    Row(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Icon(painterResource(R.drawable.ic_warning), null, tint = colors.primary)
                        Text(medicine.warningTitle, style = type.titleMedium)
                    }
                    Paragraph(medicine.warningText, colors.onSurface)
                }
            }
        }

        if (medicine.isLabelPending) {
            LabelOnItsWay()
        } else if (medicine.isLabelUnreachable) {
            Status((problem ?: LabelProblem.SERVICE).text)
        } else if (!medicine.hasPurpose && !medicine.hasWarning) {
            Status("No label details")
        }
    }
}

/** Stands where the purpose and the warnings will be. */
@Composable
private fun LabelOnItsWay() = Row(
    horizontalArrangement = Arrangement.spacedBy(12.dp),
    verticalAlignment = Alignment.CenterVertically,
) {
    CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.5.dp)
    Text("Fetching information from openFDA", style = MaterialTheme.typography.bodyLarge)
}

private fun ScanState.Done.restText(): String? = when (rest) {
    ScanState.Rest.READING -> "Still reading the packet"
    ScanState.Rest.FAILED -> "Couldn't read the rest of the packet"
    ScanState.Rest.READ ->
        if (added.isEmpty()) "Whole packet read" else "Also in the packet: ${added.joinToString(", ")}"
    null -> null
}

@Composable
private fun Status(text: String, modifier: Modifier = Modifier) = Text(
    text,
    style = MaterialTheme.typography.bodyLarge,
    color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = modifier.semantics { liveRegion = LiveRegionMode.Polite },
)

/**
 * Text with both edges straight, and space between lines that the core gives
 * separately, because each is a point of its own on the label. Hyphens keep long medical words from leaving
 * wide gaps, and need to know that the text is English on any phone.
 */
@Composable
private fun Paragraph(text: String, color: Color) =
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        text.split('\n').forEach { Point(it, color) }
    }

@Composable
private fun Point(text: String, color: Color) = Text(
    text,
    style = MaterialTheme.typography.bodyLarge.copy(
        textAlign = TextAlign.Justify,
        lineBreak = LineBreak.Paragraph,
        hyphens = Hyphens.Auto,
        localeList = LocaleList("en-US"),
    ),
    color = color,
    modifier = Modifier.fillMaxWidth(),
)

/**
 * A name that shrinks just enough to keep its longest word whole. Compose's own
 * auto-sizing would break a word before shrinking it.
 */
@Composable
private fun MedicineName(name: String, style: TextStyle) {
    val measurer = rememberTextMeasurer()
    BoxWithConstraints(Modifier.semantics(mergeDescendants = true) { heading() }) {
        val longest = name.split(' ').maxOf { measurer.measure(it, style).size.width }
        // A little slack, because text does not scale in exact proportion.
        val scale = ((constraints.maxWidth - 2f) / longest.coerceAtLeast(1)).coerceIn(0.6f, 1f)
        Text(name, style = style.copy(fontSize = style.fontSize * scale))
    }
}

/** Shows whether the result is being read out, and changes it. */
@Composable
private fun SpeechButton(speaker: Speaker, result: ScanResult) {
    if (speaker.state == Speaker.State.UNAVAILABLE) return
    val isSpeaking = speaker.state == Speaker.State.SPEAKING
    FilledIconButton(
        onClick = {
            if (isSpeaking) speaker.stop() else speaker.speak(result.spokenSentences())
        },
        modifier = Modifier.size(48.dp),
        colors = IconButtonDefaults.filledIconButtonColors(
            containerColor = MaterialTheme.colorScheme.secondaryContainer,
            contentColor = MaterialTheme.colorScheme.primary,
        ),
    ) {
        Icon(
            painterResource(if (isSpeaking) R.drawable.ic_volume_on else R.drawable.ic_volume_off),
            contentDescription = if (isSpeaking) "Stop reading aloud" else "Read aloud",
        )
    }
}
