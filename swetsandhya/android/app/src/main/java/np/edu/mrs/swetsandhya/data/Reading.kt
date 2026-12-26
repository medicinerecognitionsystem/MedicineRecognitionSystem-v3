package np.edu.mrs.swetsandhya.data

import org.json.JSONObject

/** What the phone read in one photo. No network was needed for it. */
class Reading(
    val outcome: Outcome,
    /** The names, with labels still to come. */
    val result: ScanResult = ScanResult(emptyList()),
    /** "Could be X or Y. Check the packet", when [outcome] is UNCERTAIN. */
    val message: String = "",
    /** Whether there were any letters at all. */
    val hasText: Boolean = true,
    /**
     * Only the largest lines were read so far. Then a name that was found is right,
     * but others may follow, and any other [outcome] means nothing yet.
     */
    val isEarly: Boolean = false,
    val scan: NativeScan? = null,
) {
    /** In no order: the first names can come in another one than all of them. */
    val names: Set<String> get() = result.names.toSet()

    enum class Outcome { FOUND, UNCERTAIN, NOTHING, BAD_IMAGE }

    companion object {
        /** From the core's `scan_json`; its README lists the fields. */
        fun fromJson(json: JSONObject, isEarly: Boolean = false, scan: NativeScan? = null): Reading {
            val lines = json.getJSONArray("lines")
            return Reading(
                outcome = when (json.getString("status")) {
                    "found" -> Outcome.FOUND
                    "uncertain" -> Outcome.UNCERTAIN
                    "bad_image" -> Outcome.BAD_IMAGE
                    else -> Outcome.NOTHING
                },
                result = ScanResult.ofNames(json.getJSONArray("medicines")),
                message = json.getString("message"),
                hasText = (0 until lines.length()).any { index ->
                    lines.getJSONObject(index).getString("text").any(Char::isLetter)
                },
                isEarly = isEarly,
                scan = scan,
            )
        }
    }
}

/** The names of a [Reading] with the labels that have arrived so far. */
data class Labels(
    val result: ScanResult,
    val isComplete: Boolean,
    /** Why a label is missing, if one could not be fetched. */
    val problem: LabelProblem? = null,
)

/** Why the label service gave nothing, for the person holding the phone. */
enum class LabelProblem(val text: String) {
    NO_CONNECTION("Can't reach the label service. Check your internet"),
    TIMEOUT("The label service took too long"),
    SERVICE("Can't reach the label service. Try again later"),
}

/** Null for an answer the core can use; 404 means that there is no such label. */
fun Answer.problem(): LabelProblem? = when (this) {
    Answer.Failed -> LabelProblem.NO_CONNECTION
    Answer.Timeout -> LabelProblem.TIMEOUT
    is Answer.Response -> if (status == 200 || status == 404) null else LabelProblem.SERVICE
}
